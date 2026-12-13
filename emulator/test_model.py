"""End-to-end scenarios against the compiled firmware modules."""
import json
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

    def start(self):
        self.process = subprocess.Popen(
            [self.binary, self.eeprom], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, text=True,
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


if __name__ == "__main__":
    unittest.main()
