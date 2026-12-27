"""End-to-end scenarios against the compiled firmware modules."""
import json
import os
from datetime import datetime, timedelta
from pathlib import Path
import subprocess
import tempfile
import unittest

from run import build


class SensorTests(unittest.TestCase):
    def test_sensor_transfers(self):
        here = Path(__file__).resolve().parent
        fw = here.parent / "icesio.X"
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "sensors"
            subprocess.run(["gcc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                            "-I", here, "-I", fw, here / "test_sensors.c", fw / "i2c.c",
                            fw / "mma8451.c", fw / "bme280.c", "-o", binary], check=True)
            subprocess.run([binary], check=True, timeout=3)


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

    def start(self, i2c_fault=None, tick_real_ms=None):
        env = dict(os.environ)
        env.pop("ICESIO_I2C_FAULT", None)
        env.pop("ICESIO_TICK_REAL_MS", None)
        if i2c_fault:
            env["ICESIO_I2C_FAULT"] = i2c_fault
        if tick_real_ms:
            env["ICESIO_TICK_REAL_MS"] = str(tick_real_ms)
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

    def run_ticks(self, count):
        """Any number of ticks, in requests of at most 600"""
        while count > 0:
            self.tick(min(count, 600))
            count -= 600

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
        for _ in range(4):
            self.tap("MODE")                            # time -> alarm -> stopwatch -> timer -> keypad test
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
        self.alarm_to_time()

    def alarm_to_time(self):
        for _ in range(4):
            self.tap("MODE")                            # -> stopwatch -> timer -> keypad test -> time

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
        self.type_keys("=======+.")
        image = self.eeprom.read_bytes()
        self.assertEqual(image[:3], bytes([0xC5, 1, 0]))
        self.stop(self.process)
        self.start()
        self.tap("PRGM")
        self.type_keys("=======")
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
                self.type_keys("====")                   # to the date fields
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
            self.type_keys(f"===={26:02}12{day:02}.")            # Monday 14.12.2026 + n
        set_date(14)
        self.assertEqual(self.state["segments"][2:5], [0, 6, 102])         # date "14" by default
        self.tap("PRGM")
        self.type_keys("========+.")                             # upper digits: dAY
        self.assertEqual(self.eeprom.read_bytes()[3], 0x01)
        for lang in ("ru", "en"):
            if lang == "en":
                self.tap("PRGM")
                self.type_keys("=========+.")                  # language: En
                self.assertEqual(self.eeprom.read_bytes()[3], 0x03)
            for n in range(7):
                with self.subTest(lang=lang, day=14 + n):
                    set_date(14 + n)
                    self.assertEqual(self.state["segments"][2:5], names[lang][n])
        self.stop(self.process)
        self.start()                                            # kept in the EEPROM
        self.assertEqual(self.state["segments"][2:5], names["en"][6])

    def test_12_hour_display_with_am_pm(self):
        self.tap("PRGM")
        self.type_keys("===+.")                          # after the seconds: 24H -> 12H
        self.assertEqual(self.eeprom.read_bytes()[3] & 0x04, 0x04)
        for hour, shown, sign in ((0, 12, 1), (9, 9, 1), (12, 12, 2), (13, 1, 2), (23, 11, 2)):
            with self.subTest(hour=hour):
                self.set_time(hour, 30, 0)
                self.assertEqual(self.pair(0), shown)
                self.assertEqual(self.state["segments"][0] & 3, sign)   # AM = 1, PM = 2
                if shown < 10:
                    self.assertEqual(self.state["segments"][5], 0)      # no leading zero
        self.tap("PRGM")                                # setting: hours typed as 00..23
        self.type_keys("1")
        self.tap("4")
        self.assertEqual(self.state["segments"][0] & 3, 2)              # 14 -> PM
        self.tap(".")
        self.set_alarm(1, 19, 15)                       # alarm screen in 12 h
        self.tap("MODE")
        self.tap("1")
        self.assertEqual(self.pair(0), 7)
        self.assertEqual(self.state["segments"][0] & 0x13, 0x10 | 2)    # ALM and PM
        self.alarm_to_time()
        self.stop(self.process)
        self.start()                                    # kept in the EEPROM
        self.assertIn(self.state["segments"][0] & 3, (1, 2))
        self.tap("PRGM")
        self.type_keys("===+.")                  # back to 24H
        self.set_time(13, 0, 0)
        self.assertEqual(self.pair(0), 13)
        self.assertEqual(self.state["segments"][0] & 3, 0)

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
        self.type_keys("====261219.")                            # Saturday 19.12.2026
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
        self.alarm_to_time()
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
        self.alarm_to_time()
        for hour, inside in ((22, True), (2, True), (6, False), (5, True), (12, False)):
            with self.subTest(hour=(hour + 1) % 24):
                self.set_time(hour, 59, 58)
                self.tick(30)
                self.assertEqual(self.state["alarm"]["toneTicks"] > 0, inside)

    def test_signal_light_only_is_silent(self):
        self.tap("MODE")
        self.type_keys("++++++")                                # AL: signal kind
        self.type_keys("..")                                    # SOUnd -> bOtH -> LIGHt
        self.alarm_to_time()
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
                self.alarm_to_time()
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

    # ---------- stopwatch and timers ----------

    DIGITS = [0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x27, 0x7F, 0x6F]

    def digit(self, index):
        """Main digit 0..7 as a number (blank = 0), the DP ignored"""
        value = self.state["segments"][5 + index] & 0x7F
        return 0 if value == 0 else self.DIGITS.index(value)

    def pair(self, index):
        return self.digit(index) * 10 + self.digit(index + 1)

    def stopwatch_reading(self):
        """Tenths shown: h:mm.ss.t"""
        h, m, s = self.pair(0), self.pair(3), self.pair(5)
        return ((h * 60 + m) * 60 + s) * 10 + self.digit(7)

    def timer_left(self):
        return (self.pair(0) * 60 + self.pair(3)) * 60 + self.pair(6)

    def to_stopwatch(self):
        self.tap("MODE"); self.tap("MODE")
        self.assertEqual(self.state["segments"][3:5], [0x6D, 0x78])     # "St"

    def to_timer(self):
        for _ in range(3):
            self.tap("MODE")
        self.assertEqual(self.state["segments"][3], 0x78)              # "t"

    def test_stopwatch_counts_tenths_on_rtcc_seconds(self):
        self.to_stopwatch()
        self.assertEqual(self.stopwatch_reading(), 0)
        self.tap("=")                                   # key on the 1st tick of 4
        self.run_ticks(1249)
        self.tap("=")
        self.assertIn(self.stopwatch_reading(), range(1250, 1254))  # 125.0 s + the taps
        stopped = self.stopwatch_reading()
        self.tick(77)                                   # stopped: stays
        self.assertEqual(self.stopwatch_reading(), stopped)
        self.tap("=")                                   # on from the shown tenth
        self.run_ticks(36000)                           # one hour
        self.tap("=")
        self.assertIn(self.stopwatch_reading() - stopped, range(36000, 36006))
        self.tap("-")                                   # reset
        self.assertEqual(self.stopwatch_reading(), 0)

    def test_stopwatch_follows_the_rtcc_when_the_tick_drifts(self):
        for real in (93, 108):                          # LFINTOSC 7 % fast, 8 % slow
            with self.subTest(tick_ms=real):
                self.stop(self.process)
                self.start(tick_real_ms=real)
                self.to_stopwatch()
                self.tap("=")
                ticks = 36000 * 100 // real            # one hour of the RTCC
                self.run_ticks(ticks)
                self.tap("=")
                rtcc_tenths = (ticks + 4) * real // 100
                # ticks alone would be off by 7-8 % (~4-5 minutes)
                self.assertLessEqual(abs(self.stopwatch_reading() - rtcc_tenths), 2)
                self.tap("-")

    def test_stopwatch_split_and_lap(self):
        self.to_stopwatch()
        self.tap("=")
        self.tick(100)
        self.tap(".")                                   # split 1 at ~10 s
        split1 = self.stopwatch_reading()
        self.assertEqual(self.state["segments"][3:5], [0x3F, 0x06])     # lap 01
        self.tick(50)
        self.assertEqual(self.stopwatch_reading(), split1)              # frozen
        self.tap(".")                                   # running time again
        self.assertGreater(self.stopwatch_reading(), split1 + 50)
        self.tick(196)
        self.tap(".")                                   # split 2 at ~30 s
        split2 = self.stopwatch_reading()
        self.assertEqual(self.state["segments"][3:5], [0x3F, 0x5B])     # lap 02
        self.assertIn(split2 - split1, range(250, 256))     # 50 + 4 (tap) + 196 + 4
        self.tap("+")                                   # lap: this lap only, "L"
        self.assertEqual(self.stopwatch_reading(), split2 - split1)
        self.assertEqual(self.state["segments"][7], 0x38)
        self.tap("+")
        self.assertEqual(self.stopwatch_reading(), split2)
        self.tap("-")                                   # running: no reset
        self.assertEqual(self.state["errors"], 1)
        self.tap("=")
        self.tap("-")
        self.assertEqual(self.stopwatch_reading(), 0)
        self.assertEqual(self.state["segments"][3:5], [0x6D, 0x78])     # "St", laps gone

    def test_stopwatch_stops_at_99_hours(self):
        self.to_stopwatch()
        self.tap("=")
        self.run_ticks(100 * 3600 * 10)
        self.assertEqual(self.stopwatch_reading(), (99 * 3600 + 59 * 60 + 59) * 10 + 9)
        self.tap("=")                                   # full: reset first
        self.assertEqual(self.state["errors"], 1)

    def set_timer(self, number, hms, extra=""):
        """On the timer screen: timer `number` to hh mm ss, then `extra`
        keys on the repeat / sound / colour fields, then done"""
        self.tap(str(number))
        self.tap("PRGM")
        self.type_keys(hms + extra + ".")

    def test_timer_rings_with_its_sound_and_colour(self):
        self.to_timer()
        self.set_timer(1, "000005")
        self.assertEqual(self.timer_left(), 5)
        self.tap("=")
        self.tick(30)
        self.assertIn(self.timer_left(), (1, 2))        # counting down
        self.tick(25)
        self.assertTrue(self.state["timer"]["ringing"])
        led = self.state["led"]
        tone, lit = 0, False
        for _ in range(10):                             # one second of the ring
            self.tick(1)
            tone += self.state["alarm"]["toneTicks"]
            led = self.state["led"]
            lit = lit or (led["on"] and led["r"] == 31 and led["g"] == 0 and led["b"] == 0)
        self.assertEqual(tone, 2)                       # rhythm 1: two short
        self.assertTrue(lit)                            # timer 1: red by default
        self.tap("5")                                   # any key stops it
        self.assertFalse(self.state["timer"]["ringing"])
        self.assertFalse(self.lit())
        self.assertEqual(self.timer_left(), 5)          # back to its duration, stopped
        self.tick(30)
        self.assertEqual(self.timer_left(), 5)

    def test_timer_settings_preview_and_eeprom(self):
        self.to_timer()
        self.tap("2")
        self.tap("PRGM")
        self.type_keys("011530")                        # 1:15 30
        self.tap("+")                                   # repeat on
        self.tap("=")
        self.tick(30)                                   # rhythm 2 preview done
        self.tap("4")                                   # sound 4: plays at once
        self.assertGreater(self.state["alarm"]["toneTicks"], 0)
        self.tick(20)
        self.tap("=")
        self.tap("6")                                   # colour 6: pink = red + blue
        led = self.state["led"]
        self.assertTrue(led["on"] and led["r"] == 31 and led["g"] == 0 and led["b"] == 31)
        self.tap(".")
        self.assertEqual(self.timer_left(), (1 * 60 + 15) * 60 + 30)
        self.assertEqual(self.state["segments"][0] & 8, 8)             # SIG: repeats
        image = self.eeprom.read_bytes()
        self.assertEqual(image[0x30], 0xB3)
        self.assertEqual(tuple(image[0x31 + 4: 0x31 + 8]), (1, 15, 30, 0x80 | 0x60 | 4))
        self.stop(self.process)
        self.start()
        self.to_timer()
        self.tap("2")
        self.assertEqual(self.timer_left(), (1 * 60 + 15) * 60 + 30)

    def test_three_timers_ring_in_turn_and_repeat(self):
        self.to_timer()
        self.set_timer(1, "000004")
        self.set_timer(2, "000004", "+")                # repeats
        self.set_timer(3, "000004")
        for n in "123":
            self.tap(n)
            self.tap("=")
        self.tick(40)
        rung = []
        for _ in range(3):
            self.assertTrue(self.state["timer"]["ringing"])
            rung.append(self.state["timer"]["ringing"])
            self.tap("0")                               # stop; the next one is due within a second
            self.tick(12)
        self.assertEqual(rung, [1, 2, 3])               # in turn
        self.assertEqual(self.state["timer"]["ringing"], 2)     # timer 2 has gone round again
        self.tap("0")
        self.tap("2"); self.tap("=")                    # pause timer 2
        self.tick(60)
        self.assertFalse(self.state["timer"]["ringing"])

    def test_timer_waits_for_a_ringing_alarm(self):
        self.set_alarm(1, 7, 0)
        self.set_time(6, 59, 50)
        self.to_timer()
        self.set_timer(1, "000015")
        self.tap("=")                                   # due ~07:00:10, the alarm rings till ~07:00:20
        self.assertTrue(self.wait_ring(30))
        self.tick(150)                                  # ~07:00:15: the timer is due
        self.assertTrue(self.state["alarm"]["ringing"])
        self.assertFalse(self.state["timer"]["ringing"])
        self.tap("PRGM")                                # alarm off
        self.tick(2)
        self.assertFalse(self.state["alarm"]["ringing"])
        self.assertTrue(self.state["timer"]["ringing"])

    # ---------- fixes in pic16-0.9.1 ----------

    def restart_with_correction(self, cor):
        """Restart with the rate correction `cor` s/day in the EEPROM"""
        self.stop(self.process)
        image = bytearray(self.eeprom.read_bytes()) if self.eeprom.exists() else bytearray([0xFF] * 256)
        image[0:3] = bytes([0xC5, cor & 0xFF, (cor >> 8) & 0xFF])
        self.eeprom.write_bytes(bytes(image))
        self.start()

    def test_seconds_reset_takes_the_live_time(self):
        # MODE on the seconds field: 00 of the current minute, of the next one
        # from 30 s on (pressed just before the time signal); the hour and
        # minute are not the ones seen when the setting began
        for wait, expected in ((25, "12:35:00"), (55, "12:36:00")):
            with self.subTest(wait=wait):
                self.set_time(12, 34, 40)
                self.tap("PRGM")
                self.type_keys("==")                    # hour -> minute -> seconds
                self.run_ticks(wait * 10)               # the RTCC runs on
                self.tap("MODE")
                self.assertTrue(self.state["rtcc"].endswith(expected), self.state["rtcc"])
                self.tap(".")
        self.set_time(12, 34, 40)
        self.tap("PRGM")
        self.type_keys("=")
        self.type_keys("50")                            # minute typed: no rounding
        self.run_ticks(400)
        self.tap("MODE")
        self.assertTrue(self.state["rtcc"].endswith("12:50:00"), self.state["rtcc"])

    def test_correction_runs_on_every_screen(self):
        self.restart_with_correction(864)               # the watch is slow: +1 s every 99 s
        self.to_stopwatch()                             # a screen that never returns by itself
        before = datetime.fromisoformat(self.state["rtcc"])
        self.run_ticks(10000)                           # 1000 s
        gained = (datetime.fromisoformat(self.state["rtcc"]) - before).total_seconds() - 1000
        self.assertIn(gained, (9, 10, 11))

    def test_stopwatch_follows_the_corrected_clock(self):
        for cor in (864, -864):
            with self.subTest(cor=cor):
                self.restart_with_correction(cor)
                self.to_stopwatch()
                before = datetime.fromisoformat(self.state["rtcc"])
                self.tap("=")
                self.run_ticks(10000)
                self.tap("=")
                clock = (datetime.fromisoformat(self.state["rtcc"]) - before).total_seconds()
                # corrected: a second every 99 s (slow) or 101 s (fast), whole seconds read
                self.assertIn(abs(clock - 1000), range(8, 13))
                self.assertAlmostEqual(self.stopwatch_reading() / 10, clock, delta=1.5)

    def test_alarm_over_a_ringing_timer_owns_the_light(self):
        # Alarm with SOUnd only: no light while it rings, whatever the timer
        # it cut off was showing at that moment (the phase depends on the tick)
        for real in (93, 100, 108):
            for length in (3, 5, 7):
                with self.subTest(tick_ms=real, timer_s=length):
                    self.eeprom.unlink(missing_ok=True)
                    self.start(tick_real_ms=real)
                    self.set_alarm(1, 7, 0)
                    self.set_time(6, 59, 50)
                    self.to_timer()
                    self.set_timer(1, f"0000{length:02}")       # red
                    self.tap("=")
                    self.assertTrue(self.wait_ring(20))
                    lit = False
                    for _ in range(20):
                        self.tick(1)
                        lit = lit or self.lit()
                    self.assertFalse(lit)

    # ---------- fixes in pic16-0.9.2 ----------

    def test_manual_time_does_not_advance_stopwatch(self):
        for value in ("00", "20", "21", "23", "59"):
            with self.subTest(seconds=value):
                self.start()
                self.set_time(12, 0, 16)
                self.to_stopwatch()
                self.tap("=")
                for _ in range(3):
                    self.tap("MODE")
                self.tap("PRGM")
                self.type_keys("==" + value + ".")
                self.to_stopwatch()
                self.tap("=")
                self.assertEqual(self.stopwatch_reading(), 48)  # 12 taps at 4 ticks each

    def test_clock_set_preserves_elapsed_phase_with_drift(self):
        for ms in (93, 100, 108):
            for correction in (-864, 0, 864):
                with self.subTest(ms=ms, correction=correction):
                    self.restart_with_correction(correction)
                    self.stop(self.process)
                    self.start(tick_real_ms=ms)
                    self.to_stopwatch()
                    self.tap("=")
                    for _ in range(3):
                        self.tap("MODE")
                    self.set_time(23, 59, 50)
                    self.to_stopwatch()
                    self.run_ticks(10000)
                    self.tap("=")
                    # 14 taps and the two extra ticks in set_time, across midnight.
                    expected = 10058 * ms / 100 * 86400 / (86400 - correction)
                    tolerance = 2 if not correction else 12  # correction steps by 1 s
                    self.assertAlmostEqual(self.stopwatch_reading(), expected, delta=tolerance)

    def test_repeated_seconds_reset_during_countdown(self):
        self.to_timer()
        self.set_timer(1, "000030")
        self.tap("=")
        self.tap("MODE")
        self.tap("MODE")
        self.tap("PRGM")
        self.type_keys("==" + "+" * 20 + ".")  # restart the RTCC every 400 ms
        self.to_timer()
        self.assertIn(self.timer_left(), (18, 19))  # 29 taps, 11.6 seconds

    def test_interrupted_shutdown_retried_after_preview(self):
        for fault in ("drop-off", "nack-off"):
            with self.subTest(fault=fault):
                self.start(i2c_fault=fault)
                self.to_timer()
                self.tap("PRGM")
                self.type_keys("=====1")
                self.assertTrue(self.lit())
                self.tick(3)
                self.assertTrue(self.lit())  # first attempt failed
                self.tap(".")
                self.run_ticks(620 if fault == "drop-off" else 20)
                self.assertFalse(self.lit())
                self.assertFalse(self.state["led"]["on"])
                writes = self.state["i2c"]["writes"]
                self.tick(50)
                self.assertEqual(self.state["i2c"]["writes"], writes)

    def test_dead_i2c_bus_is_tried_again_after_a_minute(self):
        self.start(i2c_fault="stuck")
        self.to_timer()
        self.tap("PRGM")
        self.type_keys("=====")                         # -> colour
        self.tap("1")                                   # red preview: the transfer never ends
        self.assertFalse(self.state["i2c"]["ok"])
        self.tap(".")
        writes = self.state["i2c"]["writes"]
        self.run_ticks(480)
        self.assertEqual(self.state["i2c"]["writes"], writes)  # no busy retry
        self.run_ticks(220)
        # A pending shutdown is now retried automatically, even with no key press.
        self.assertEqual(self.state["i2c"]["writes"], writes + 1)
        self.assertFalse(self.state["i2c"]["ok"])  # still stuck, back in cooldown
        self.run_ticks(600)
        self.assertEqual(self.state["i2c"]["writes"], writes + 2)

    # ---------- fixes in pic16-0.9.3 ----------

    def test_second_reset_rounds_after_a_typed_minute(self):
        self.set_time(12, 34, 40)
        self.tap("PRGM")
        self.type_keys("=50")                           # minute typed -> seconds
        self.tap("MODE")
        self.assertTrue(self.state["rtcc"].endswith("12:50:00"), self.state["rtcc"])
        self.run_ticks(580)
        self.tap("MODE")                                # the next time signal
        self.assertTrue(self.state["rtcc"].endswith("12:51:00"), self.state["rtcc"])
        self.tap(".")
        self.assertIn(" 12:51:0", self.state["rtcc"])

    def test_snooze_ends_with_its_alarm(self):
        def ring_and_snooze():
            self.start()
            self.set_alarm(1, 7, 0)
            self.set_time(6, 59, 58)
            self.assertTrue(self.wait_ring(5))
            self.tap("5")
            self.assertTrue(self.state["alarm"]["snoozed"])
            self.tap("MODE")                            # -> alarm screen, alarm 1

        ring_and_snooze()
        self.tap(".")                                   # switched off
        self.assertFalse(self.state["alarm"]["snoozed"])
        self.assertFalse(self.wait_ring(10 * 60))

        ring_and_snooze()
        self.tap("PRGM")
        self.type_keys("0730.")                         # moved to 07:30
        self.assertFalse(self.state["alarm"]["snoozed"])
        self.assertTrue(self.wait_ring(31 * 60))
        self.assertIn(" 07:30:0", self.state["rtcc"])

        ring_and_snooze()
        self.tap("PRGM")
        self.tap(".")                                   # looked at, nothing changed
        self.tap("2")
        self.tap(".")                                   # another alarm switched on
        self.assertTrue(self.state["alarm"]["snoozed"])
        self.assertTrue(self.wait_ring(6 * 60))
        self.assertIn(" 07:05:0", self.state["rtcc"])

    def set_date(self, year, month, day):
        self.tap("PRGM")
        self.type_keys(f"===={year:02}{month:02}{day:02}.")

    def test_date_edit_across_midnight(self):
        # (date before, keys from the year field on, date after midnight)
        cases = (((26, 12, 10), "+-", "2026-12-11"),
                 ((26, 12, 10), "+", "2027-12-11"),
                 ((26, 12, 31), "+", "2028-01-01"),
                 ((26, 1, 31), "=+", "2026-03-01"),     # 31 Jan -> 28 Feb -> midnight
                 ((26, 12, 10), "==15", "2026-12-16"))
        for before, keys, after in cases:
            with self.subTest(before=before, keys=keys):
                self.start()
                self.set_date(*before)
                self.set_time(23, 59, 50)
                self.tap("PRGM")
                self.type_keys("====" + keys)
                self.run_ticks(150)
                if self.state["setting"]:
                    self.tap(".")
                self.assertTrue(self.state["rtcc"].startswith(after + " 00:00"), self.state["rtcc"])
        # Seconds reset just before midnight: the day turns once, not twice
        self.start()
        self.set_date(26, 12, 31)
        self.set_time(23, 59, 40)
        self.tap("PRGM")
        self.type_keys("==")
        self.tap("MODE")                                # rounds to 00:00:00
        self.type_keys("==+-.")                         # year changed and put back
        self.assertTrue(self.state["rtcc"].startswith("2027-01-01 00:00"), self.state["rtcc"])

    def test_key_rollover_is_one_press(self):
        plus, one = (1 << "789/456*123-0.=+".index(key) for key in "+1")
        self.set_time(12, 34, 40)
        self.tap("PRGM")
        for keys in (plus, plus | one, plus, 0):
            self.tick(3, keys=keys)
        self.tap(".")
        self.assertIn(" 13:34:", self.state["rtcc"])
        # Rolling from one key to the next still gives both
        self.tap("PRGM")
        zero, nine = (1 << "789/456*123-0.=+".index(key) for key in "09")
        for keys in (zero, zero | nine, nine, 0):
            self.tick(3, keys=keys)
        self.tap(".")
        self.assertIn(" 09:34:", self.state["rtcc"])

    def test_light_wakes_without_the_previous_colour(self):
        self.to_timer()
        self.tap("PRGM")
        self.type_keys("=====1")                        # red preview
        self.assertTrue(self.lit())
        self.run_ticks(30)
        self.assertFalse(self.state["led"]["on"])
        self.tap("2")                                   # the next colour
        self.assertTrue(self.lit())
        self.assertEqual(self.state["led"]["stale"], 0)


    # ---------- review fixes 2026-12-27 ----------

    def test_correction_hold_keeps_stepping(self):
        # MODE held on the Cor field: after 3 s the step is 10 and it must not
        # stop after 25 s of holding (the old 8-bit hold counter ran out)
        self.tap("PRGM")
        self.type_keys("=======")                       # hour -> ... -> Cor
        self.tick(count=400, buttons=1)                 # MODE held down
        self.tap(".")
        image = self.eeprom.read_bytes()
        value = image[1] | (image[2] << 8)
        self.assertGreaterEqual(value, 1800)            # had stopped at ~1140
        self.assertLessEqual(value, 1999)               # still in range: no wrap

    def test_correction_timeout_starts_after_release(self):
        for key in ("+", "-", "MODE"):
            with self.subTest(key=key):
                self.start()
                self.tap("PRGM")
                self.type_keys("=======")
                hold = ({"buttons": 1} if key == "MODE" else
                        {"keys": 1 << "789/456*123-0.=+".index(key)})
                self.tick(600, **hold)
                self.tick(10, **hold)
                self.assertTrue(self.state["setting"])
                before = self.state["segments"]
                self.tick(20, **hold)
                self.assertNotEqual(self.state["segments"], before)
                self.tick(590)
                self.assertTrue(self.state["setting"])
                self.tick(15)
                self.assertFalse(self.state["setting"])

    def test_typed_digit_is_dropped_by_dot(self):
        # One typed digit, then '.': the clock keeps its time and the time
        # screen shows the running seconds, not the half-typed "d_"
        self.set_time(12, 34, 40)
        self.tap("PRGM")
        self.tap("1")                                   # "1_" in the hour field
        self.tap(".")                                   # finish: the digit is dropped
        self.tick(15)
        self.assertIn(" 12:34:4", self.state["rtcc"])
        self.assertEqual(self.pair(6), int(self.state["rtcc"][-2:]))


if __name__ == "__main__":
    unittest.main()
