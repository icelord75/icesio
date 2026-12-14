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

    def on_time_screen(self):
        # Day of month (10th) in the small upper digits: only the time screen shows it
        return self.state["segments"][3:5] == [6, 63]

    def keypad_test(self):
        self.tap("MODE")                                # time -> alarm
        self.tap("MODE")                                # alarm -> keypad test
        self.assertEqual(self.state["segments"][-2:], [64, 64])

    def set_time(self, hour, minute, second):
        self.tap("PRGM")
        self.type_keys(f"{hour:02}{minute:02}{second:02}.")
        self.tick()

    def set_alarm(self, number, hour, minute, day_steps=0):
        """From the time screen: alarm `number` to hh:mm, `day_steps` presses
        of + on the days field (0 = every day, 1 = Mon-Fri, 2 = Sat-Sun)"""
        self.tap("MODE")
        self.tap(str(number))
        self.tap("PRGM")
        self.type_keys(f"{hour:02}{minute:02}")
        self.type_keys("+" * day_steps)
        self.tap(".")
        self.tap("MODE")                                # -> keypad test
        self.tap("MODE")                                # -> time

    def minutes(self, count):
        for _ in range(count):
            self.tick(600)

    def test_mode_and_matrix(self):
        initial = self.state["segments"]
        self.keypad_test()
        self.assertNotEqual(self.state["segments"], initial)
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
        self.assertTrue(self.on_time_screen())                  # back after 2 min idle
        self.keypad_test()
        self.tap("MODE")
        self.assertTrue(self.on_time_screen())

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

    def lit(self):
        led = self.state["led"]
        return bool(led["on"] and (led["r"] or led["g"] or led["b"]))

    def test_top_digits_date_or_weekday_in_two_languages(self):
        names = {       # digit8, digit9, digit10
            "ru": [[0, 0x37, 0x76], [0, 0x7F, 0xB1], [0, 0x39, 0x73], [0, 0x66, 0xB1],
                   [0, 0x37, 0xB1], [0, 0x39, 0x7D], [0, 0x7F, 0x39]],      # ПН ВТ СР ЧТ ПТ СБ ВС
            "en": [[0x21, 0x37, 0x3F], [0x01, 0x31, 0x3E], [0x28, 0x1E, 0x79], [0x01, 0x31, 0x76],
                   [0, 0x71, 0x50], [0, 0x6D, 0x77], [0, 0x6D, 0x3E]],      # MO TU WE TH Fr SA SU
        }
        def set_date(day):
            self.tap("PRGM")
            self.type_keys(f"==={26:02}12{day:02}.")            # Monday 14.12.2026 + n
        set_date(14)
        self.assertEqual(self.state["segments"][2:5], [0, 6, 102])         # date "14" by default
        self.tap("PRGM")
        self.type_keys("=======+.")                             # upper digits: dAY
        self.assertEqual(self.eeprom.read_bytes()[3], 0x01)
        for lang in ("ru", "en"):
            if lang == "en":
                self.tap("PRGM")
                self.type_keys("========+.")                  # language: En
                self.assertEqual(self.eeprom.read_bytes()[3], 0x03)
            for n in range(7):
                with self.subTest(lang=lang, day=14 + n):
                    set_date(14 + n)
                    self.assertEqual(self.state["segments"][2:5], names[lang][n])
        self.stop(self.process)
        self.start()                                            # kept in the EEPROM
        self.assertEqual(self.state["segments"][2:5], names["en"][6])

    def test_no_backlight_on_keys(self):
        # BACKLIGHT_ON_KEYS is off until we decide how the backlight should work
        self.tap("5")
        self.tick(count=10, buttons=1)
        self.assertFalse(self.lit())

    def seconds(self, count):
        self.tick(10 * count)

    def wait_ring(self, limit_s):
        """Tick a second at a time until an alarm rings; True if it did"""
        for _ in range(limit_s):
            if self.state["alarm"]["ringing"]:
                return True
            self.seconds(1)
        return self.state["alarm"]["ringing"]

    def test_alarm_rings_snoozes_and_stops(self):
        self.set_alarm(1, 7, 0)
        self.set_time(6, 59, 50)
        self.seconds(8)
        self.assertFalse(self.state["alarm"]["ringing"])        # 06:59:58
        self.seconds(3)
        self.assertTrue(self.state["alarm"]["ringing"])         # 07:00:01
        self.assertTrue(self.state["rtcc"].endswith("07:00:01"))
        self.assertGreater(self.state["alarm"]["toneTicks"], 0)
        self.tap("5")                                           # keypad key: snooze
        self.assertFalse(self.state["alarm"]["ringing"])
        self.assertTrue(self.state["alarm"]["snoozed"])
        self.assertTrue(self.wait_ring(6 * 60))                 # 07:05
        self.assertIn(" 07:05:0", self.state["rtcc"])
        self.seconds(21)                                        # nobody answers: 20 s, then snooze
        self.assertFalse(self.state["alarm"]["ringing"])
        self.assertTrue(self.state["alarm"]["snoozed"])
        self.assertTrue(self.wait_ring(6 * 60))                 # 07:10
        self.assertIn(" 07:10:0", self.state["rtcc"])
        self.tap("MODE")                                        # side button: stop for good
        self.assertFalse(self.state["alarm"]["ringing"])
        self.assertFalse(self.state["alarm"]["snoozed"])
        self.assertFalse(self.wait_ring(30 * 60))

    def test_alarm_snooze_runs_out(self):
        self.set_alarm(2, 7, 0)
        self.set_time(6, 59, 59)
        rings, was = 0, False
        for _ in range(40 * 60):                                # 40 minutes, nobody answers
            self.seconds(1)
            now = self.state["alarm"]["ringing"]
            rings += now and not was
            was = now
        self.assertEqual(rings, 4)                              # the alarm and 3 snoozes
        self.assertFalse(self.state["alarm"]["snoozed"])

    def test_alarm_days(self):
        self.set_alarm(3, 7, 0, day_steps=1)                    # Mon-Fri
        self.tap("PRGM")
        self.type_keys("===261219.")                            # Saturday 19.12.2026
        self.set_time(6, 59, 0)
        self.assertFalse(self.wait_ring(3 * 60))                # Saturday
        self.minutes(24 * 60)
        self.assertFalse(self.wait_ring(3 * 60))                # Sunday
        self.minutes(24 * 60 - 7)
        self.assertTrue(self.wait_ring(5 * 60))                 # Monday 07:00
        self.assertTrue(self.state["rtcc"].startswith("2026-12-21 07:00"))

    def test_alarm_settings_persist(self):
        self.set_alarm(4, 21, 45, day_steps=2)                  # Sat-Sun
        image = self.eeprom.read_bytes()
        self.assertEqual(image[0x10], 0xA7)
        self.assertEqual(tuple(image[0x10 + 1 + 3 * 3: 0x10 + 1 + 3 * 4]), (21, 45, 0x80 | 0x60))
        self.stop(self.process)
        self.start()
        self.tap("MODE")
        self.tap("4")
        self.assertEqual(self.state["segments"][-2:], [92, 84])  # "on"

    def test_hourly_signal_window(self):
        self.tap("MODE")
        self.type_keys("+++++")                                 # A1 -> Hr
        self.tap(".")                                           # on, window 08..22 by default
        self.tap("MODE"); self.tap("MODE")
        for hour, inside in ((8, True), (21, True), (22, False), (23, False), (7, True)):
            with self.subTest(hour=hour + 1):
                self.set_time(hour, 59, 58)
                self.tick(30)                                   # one request across hh:00:00
                self.assertEqual(self.state["alarm"]["toneTicks"] > 0, inside)
                self.assertFalse(self.state["alarm"]["ringing"])

    def test_hourly_window_across_midnight(self):
        self.tap("MODE")
        self.type_keys("+++++")                                 # Hr
        self.tap(".")                                           # on
        self.tap("PRGM")
        self.type_keys("2206")                                  # 22..06
        self.tap("MODE"); self.tap("MODE")
        for hour, inside in ((22, True), (2, True), (6, False), (5, True), (12, False)):
            with self.subTest(hour=(hour + 1) % 24):
                self.set_time(hour, 59, 58)
                self.tick(30)
                self.assertEqual(self.state["alarm"]["toneTicks"] > 0, inside)

    def test_signal_light_only_is_silent(self):
        self.tap("MODE")
        self.type_keys("++++++")                                # AL: signal kind
        self.type_keys("..")                                    # SOUnd -> bOtH -> LIGHt
        self.tap("MODE"); self.tap("MODE")
        self.set_alarm(1, 7, 0)
        self.set_time(6, 59, 58)
        self.assertTrue(self.wait_ring(5))
        lit, tone = False, 0
        for _ in range(10):
            self.tick(1)
            lit = lit or self.lit()
            tone += self.state["alarm"]["toneTicks"]
        self.assertTrue(lit)
        self.assertEqual(tone, 0)

    def test_signal_light_and_missing_led_driver(self):
        for fault in (None, "nack", "stuck"):
            with self.subTest(fault=fault):
                self.eeprom.unlink(missing_ok=True)     # fresh settings: signal back to SOUnd
                self.start(i2c_fault=fault)
                self.tap("MODE")
                for _ in range(6):
                    self.tap("+")                       # -> AL: signal kind
                self.tap(".")                           # SOUnd -> bOtH
                self.tap("MODE"); self.tap("MODE")
                self.set_alarm(5, 7, 0)
                self.set_time(6, 59, 58)
                self.assertTrue(self.wait_ring(5))
                lit, tone = False, 0
                for _ in range(10):                     # one second of ringing, tick by tick
                    self.tick(1)
                    lit = lit or self.lit()
                    tone += self.state["alarm"]["toneTicks"]
                self.assertEqual(lit, fault is None)    # flashing, if the LED answers
                self.assertEqual(tone, 4)               # beep-beep-beep-beep
                self.tap("PRGM")
                self.assertFalse(self.state["alarm"]["ringing"])
                self.assertFalse(self.lit())
                self.assertEqual(self.state["i2c"]["ok"], fault != "stuck")


if __name__ == "__main__":
    unittest.main()
