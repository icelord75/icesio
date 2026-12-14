"""Checks of the real XC8 firmware in MPLAB SIM (binary mode).

Builds a copy of icesio.X twice - production and ICESIO_SIM_BASIC - and runs
the SIM_BASIC HEX through PicModel. Catches what the C model cannot see:
code size, how long a main-loop pass takes, whether short presses register,
the buzzer tone and RTCC counting. Needs MPLAB X (MDB) and XC8; skipped
without them. Slow: a few minutes.

    PYTHONDONTWRITEBYTECODE=1 python3 emulator/test_pic.py
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from pic import PIC_CYCLE_HZ, PicModel, find_mdb

HERE = Path(__file__).resolve().parent
FIRMWARE = HERE.parent / "icesio.X"
FLASH_WORDS = 0x8000
RAM_BYTES = 0x1000
TICK_CYCLES = PIC_CYCLE_HZ // 10            # the 100 ms main-loop tick
MAX_WORK_CYCLES = TICK_CYCLES * 8 // 10     # loop work must leave 20 % of the tick
PRESS_TICKS = 4                             # what the browser panel holds a press for
TRIALS = 12


def build(directory, defines):
    """Build a copy of the MPLAB project; return (hex path, map text, build log)."""
    project = directory / "icesio.X"
    shutil.copytree(FIRMWARE, project, ignore=shutil.ignore_patterns(
        "build", "dist", "debug", "_build", "cmake", "out", "*.bak-*"))
    log = subprocess.run(
        ["make", "-f", "nbproject/Makefile-default.mk", "CONF=default", "SUBPROJECTS=",
         f"MP_EXTRA_CC_PRE={defines}", ".build-conf"],
        cwd=project, capture_output=True, text=True)
    output = log.stdout + log.stderr
    if log.returncode:
        raise AssertionError(f"XC8 build failed ({defines or 'production'}):\n{output[-3000:]}")
    production = project / "dist/default/production"
    return (production / "icesio.X.production.hex",
            (production / "icesio.X.production.map").read_text(errors="replace"), output)


def used(log, space):
    match = re.search(rf"{space}\s+used\s+\w+h\s*\(\s*(\d+)\)", log)
    if not match:
        raise AssertionError(f"No '{space}' line in the XC8 output")
    return int(match[1])


def symbol(map_text, name):
    match = re.search(rf"^_{name}\s+\S+\s+([0-9A-F]+)\s*$", map_text, re.M)
    if not match:
        raise AssertionError(f"_{name} not in the map file")
    return int(match[1], 16)


@unittest.skipUnless(find_mdb() and (FIRMWARE / "nbproject/Makefile-local-default.mk").exists(),
                     "needs MPLAB X (mdb.sh) and a configured MPLAB X project with XC8")
class PicTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        root = Path(cls.temp.name)
        (root / "production").mkdir()
        (root / "sim").mkdir()
        _, _, cls.production_log = build(root / "production", "")
        cls.hex, cls.map, _ = build(root / "sim", "-DICESIO_SIM_BASIC")
        cls.poll = symbol(cls.map, "Buttons_Poll")
        cls.mode = symbol(cls.map, "current")          # mode.c: current screen
        cls.clock_state = symbol(cls.map, "state")      # clock.c: 0 = time, 1.. = setting

    def model(self):
        directory = Path(tempfile.mkdtemp(dir=self.temp.name))
        model = PicModel(find_mdb(), directory, self.hex, FIRMWARE / "lcd.c")
        self.addCleanup(model.close)
        return model

    def press(self, model, buttons, key=None):
        tones = []
        keys = 1 << "789/456*123-0.=+".index(key) if key else 0
        for tick in range(2 * PRESS_TICKS):
            down = tick < PRESS_TICKS
            model.set_buttons(buttons if down else 0)
            model.set_keys(keys if down else 0)
            model.advance(1)
            tones += model.beeps
        return tones

    def test_emulator_clock_matches_firmware(self):
        # Every cycle count above assumes Fcy = Fosc / 4 = PIC_CYCLE_HZ
        config = (FIRMWARE / "mcc_generated_files/device_config.h").read_text()
        xtal = int(re.search(r"#define\s+_XTAL_FREQ\s+(\d+)", config)[1])
        self.assertEqual(xtal // 4, PIC_CYCLE_HZ, "update PIC_CYCLE_HZ in pic.py")

    def test_production_fits(self):
        flash = used(self.production_log, "Program space")
        ram = used(self.production_log, "Data space")
        self.assertLess(flash, FLASH_WORDS * 9 // 10, f"program memory {flash} words")
        self.assertLess(ram, RAM_BYTES * 9 // 10, f"data memory {ram} bytes")

    def test_main_loop_fits_in_the_tick(self):
        self.check_loop_work(self.model())

    def test_main_loop_fits_with_the_stopwatch_running(self):
        model = self.model()
        self.press(model, 1)                                    # time -> alarm
        self.press(model, 1)                                    # -> stopwatch
        self.press(model, 0, "=")                               # start: redraws every tick
        self.check_loop_work(model)

    def check_loop_work(self, model):
        model.mdb.command(f"break *0x{self.poll:x}")
        polls = []
        while len(polls) < 14:                          # covers a display redraw
            response = model.step_instructions(model.INSTRUCTIONS_PER_SLICE)
            if re.search(rf"@0x0*{self.poll:x}\b", response, re.I):
                polls.append(model.cycles())
        model.mdb.command("delete")
        # SIM_BASIC waits 100 ms with __delay_ms(); what is left is the loop's work
        work = [b - a - TICK_CYCLES for a, b in zip(polls, polls[1:])]
        self.assertLessEqual(max(work), MAX_WORK_CYCLES,
                             f"loop work {[w * 1000 // PIC_CYCLE_HZ for w in work]} ms")

    def test_mode_registers_every_short_press_with_a_click(self):
        model = self.model()
        switched, clicks = 0, []
        for trial in range(TRIALS):
            model.step_instructions(2900 * trial + 300)          # vary the loop phase
            before, = model.mdb.memory(self.mode, 1)
            clicks += self.press(model, 1)
            after, = model.mdb.memory(self.mode, 1)
            switched += after != before
        self.assertEqual(switched, TRIALS)
        self.assertEqual(len(clicks), TRIALS)
        self.assertEqual({tone["hz"] for tone in clicks}, {4167})
        for tone in clicks:
            self.assertTrue(20 <= tone["ms"] <= 45, tone)        # 30 ms, slice resolution

    def test_prgm_opens_time_setting(self):
        model = self.model()
        for trial in range(6):
            model.step_instructions(2900 * trial + 300)
            self.press(model, 2)
            state, = model.mdb.memory(self.clock_state, 1)
            self.assertNotEqual(state, 0, f"trial {trial}: PRGM did not open the setting")
            for _ in range(10):                                  # back to the time screen
                if model.mdb.memory(self.clock_state, 1)[0] == 0:
                    break
                self.press(model, 2)
            self.assertEqual(model.mdb.memory(self.clock_state, 1)[0], 0)

    def test_alarm_rings_with_real_tones(self):
        model = self.model()
        self.press(model, 1)                                    # time -> alarm screen
        self.press(model, 2)                                    # PRGM: set alarm 1
        for key in "0700.":
            self.press(model, 0, key)
        for _ in range(3):
            self.press(model, 1)                                # -> stopwatch -> timer -> time
        # Monday 14.12.2026 06:59:58
        model.mdb.command("write /r 0xc10 0x26 0x12 0x01 0x14 0x06 0x59 0x58")
        tones = []
        for _ in range(40):
            model.advance(1)
            tones += model.beeps
        # A beep lasts one main-loop pass: 100 ms on the board (Timer0); in
        # ICESIO_SIM_BASIC the pass is __delay_ms(100) plus the loop's work
        rings = [t for t in tones if t["ms"] < 80 or t["ms"] > 180]
        beeps = [t for t in tones if 80 <= t["ms"] <= 180]
        self.assertGreaterEqual(len(beeps), 4, tones)           # beep-beep-beep-beep...
        self.assertEqual({t["hz"] for t in beeps}, {4167})
        self.assertFalse(rings, f"unexpected tone lengths: {rings}")

    def test_timer_rings_with_its_rhythm(self):
        model = self.model()
        for _ in range(3):
            self.press(model, 1)                                # time -> alarm -> stopwatch -> timer
        self.press(model, 2)                                    # PRGM: set timer 1
        for key in "000003.":                                   # 0:00 03
            self.press(model, 0, key)
        self.press(model, 0, "=")                               # start
        tones = []
        for _ in range(60):
            model.advance(1)
            tones += model.beeps
        beeps = [t for t in tones if 80 <= t["ms"] <= 180]
        self.assertGreaterEqual(len(beeps), 4, tones)           # rhythm 1: two short a second
        self.assertEqual({t["hz"] for t in beeps}, {4167})

    def test_rtcc_counts_across_new_year(self):
        model = self.model()
        model.mdb.command("write /r 0xc10 0x26 0x12 0x04 0x31 0x23 0x59 0x55")
        state = None
        for _ in range(8):
            model.advance(10)
            state = model.snapshot().decode()
        self.assertIn('"rtcc": "2027-01-01 00:00:', state)


if __name__ == "__main__":
    unittest.main()
