"""End-to-end scenarios against the compiled firmware modules."""
import json
import os
from datetime import datetime, timedelta
from pathlib import Path
import subprocess
import tempfile
import unittest

from run import build


class ModelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = Path(cls.temp.name) / "model"
        build(cls.binary)

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.eeprom = Path(temporary.name) / "eeprom"
        self.start()

    def start(self, i2c_fault=None):
        env = dict(os.environ)
        env.pop("ICESIO_I2C_FAULT", None)
        if i2c_fault:
            env["ICESIO_I2C_FAULT"] = i2c_fault
        self.process = subprocess.Popen(
            [self.binary, self.eeprom], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, text=True, env=env,
        )
        self.addCleanup(self.stop, self.process)
        self.state = json.loads(self.process.stdout.readline())

    @staticmethod
    def stop(process):
        process.stdin.close()
        process.wait(timeout=5)
        process.stdout.close()

    def tick(self, count=2, buttons=0, keys=0):
        self.process.stdin.write(f"{count} {buttons} {keys}\n")
        self.process.stdin.flush()
        self.state = json.loads(self.process.stdout.readline())
        return self.state

    def tap(self, control):
        buttons = {"MODE": 1, "PRGM": 2}.get(control, 0)
        keys = 0 if buttons else 1 << "789/456*123-0.=+".index(control)
        self.tick(buttons=buttons, keys=keys)
        self.tick()

    def type_keys(self, keys):
        for key in keys:
            self.tap(key)

    def test_mode_and_matrix(self):
        initial = self.state["segments"]
        self.tap("MODE")
        self.assertNotEqual(self.state["segments"], initial)
        self.assertEqual(self.state["segments"][-2:], [64, 64])
        for key in "789/456*123-0.=+":
            clicks = self.state["clicks"]
            self.tap(key)
            self.assertEqual(self.state["clicks"], clicks + 1)
        clicks = self.state["clicks"]
        self.tick(keys=3)
        self.tick()
        self.assertEqual(self.state["clicks"], clicks)
        self.tick(600)
        self.tick(600)
        self.assertTrue(self.state["segments"][1] & 2)
        self.tap("MODE")
        self.assertEqual(self.state["segments"][-2:], [64, 64])
        self.tap("MODE")
        self.assertTrue(self.state["segments"][1] & 2)

    def test_setting_and_midnight(self):
        self.tap("PRGM")
        self.assertTrue(self.state["setting"])
        self.type_keys("25")
        self.assertEqual(self.state["errors"], 1)
        self.type_keys("235958.")
        self.assertFalse(self.state["setting"])
        self.assertEqual(self.state["rtcc"], "2019-03-10 23:59:58")
        self.tick(20)
        self.assertEqual(self.state["rtcc"], "2019-03-11 00:00:00")

    def test_correction_persists_and_changes_rate(self):
        self.tap("PRGM")
        self.type_keys("======+.")
        image = self.eeprom.read_bytes()
        self.assertEqual(image[:3], bytes([0xC5, 1, 0]))
        self.stop(self.process)
        self.start()
        self.tap("PRGM")
        self.type_keys("======")
        self.assertEqual(self.state["segments"][-1], 6)
        self.type_keys(".")
        self.tick()
        before = datetime.fromisoformat(self.state["rtcc"])
        for _ in range(1441):
            self.tick(600)
        self.assertEqual(datetime.fromisoformat(self.state["rtcc"]),
                         before + timedelta(seconds=1441 * 60 + 1))

    def test_weekday_follows_the_calendar(self):
        # The firmware computes the weekday when the date is set; check it
        # against Python's calendar over a spread of dates, leap days included
        for year, month, day in ((2000, 1, 1), (2000, 2, 29), (2000, 3, 1), (2026, 11, 17),
                                 (2027, 2, 18), (2028, 2, 29), (2099, 12, 31), (2048, 7, 4)):
            with self.subTest(date=f"{year}-{month:02}-{day:02}"):
                self.tap("PRGM")
                self.type_keys("===")                   # to the date fields
                self.type_keys(f"{year % 100:02}{month:02}{day:02}.")
                self.tick()
                expected = datetime(year, month, day).isoweekday() % 7   # 0 = Sunday
                self.assertEqual(self.state["weekday"], expected)
                self.assertTrue(self.state["rtcc"].startswith(f"{year}-{month:02}-{day:02}"))

    def test_backlight_on_key_and_timeout(self):
        led = self.state["led"]
        self.assertFalse(led["on"] and (led["r"] or led["g"] or led["b"]))
        self.tap("5")
        led = self.state["led"]
        self.assertTrue(led["on"])
        self.assertEqual((led["current"], led["r"], led["g"], led["b"]), (9, 24, 24, 24))
        self.tick(28)                                   # 2 s after the release: still lit
        self.assertTrue(self.state["led"]["on"])
        self.tick(2)                                    # 3 s: off and shut down
        led = self.state["led"]
        self.assertFalse(led["on"])
        self.assertEqual((led["r"], led["g"], led["b"]), (0, 0, 0))

    def test_backlight_stays_on_while_held(self):
        self.tick(count=60, buttons=1)                  # MODE held 6 s
        self.assertTrue(self.state["led"]["on"])
        self.tick(29)
        self.assertTrue(self.state["led"]["on"])
        self.tick(2)
        self.assertFalse(self.state["led"]["on"])

    def test_missing_led_driver_does_not_stop_the_watch(self):
        for fault in ("nack", "stuck"):
            with self.subTest(fault=fault):
                self.start(i2c_fault=fault)
                self.tap("MODE")
                self.assertEqual(self.state["segments"][-2:], [64, 64])   # keypad test screen
                self.assertFalse(self.state["led"]["r"] or self.state["led"]["g"])
                self.assertEqual(self.state["i2c"]["ok"], fault != "stuck")
                writes = self.state["i2c"]["writes"]
                self.tap("MODE")                        # back to the time
                self.assertNotEqual(self.state["segments"][-2:], [64, 64])
                if fault == "stuck":                    # a dead bus is not retried
                    self.assertEqual(self.state["i2c"]["writes"], writes)


if __name__ == "__main__":
    unittest.main()
