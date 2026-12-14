"""RTCC timekeeping that the emulator adds on top of MPLAB SIM."""
from datetime import datetime, timedelta
import unittest

from pic import rtcc_add_seconds


def bcd(value):
    return (value // 10) << 4 | value % 10


def regs(when):
    # YEAR, MONTH, WEEKDAY (0 = Sunday), DAY, HOURS, MINUTES, SECONDS
    return [bcd(when.year % 100), bcd(when.month), bcd(when.isoweekday() % 7),
            bcd(when.day), bcd(when.hour), bcd(when.minute), bcd(when.second)]


class RtccTests(unittest.TestCase):
    def check(self, start, seconds):
        expected = start + timedelta(seconds=seconds)
        self.assertEqual(rtcc_add_seconds(regs(start), seconds), regs(expected),
                         f"{start} + {seconds} s")

    def test_rollovers(self):
        self.check(datetime(2026, 12, 14, 23, 59, 59), 1)     # midnight
        self.check(datetime(2026, 4, 30, 23, 59, 59), 1)      # 30-day month
        self.check(datetime(2026, 12, 31, 23, 59, 59), 1)     # new year
        self.check(datetime(2028, 2, 28, 23, 59, 59), 1)      # leap year: 29 Feb
        self.check(datetime(2028, 2, 29, 23, 59, 59), 1)
        self.check(datetime(2027, 2, 28, 23, 59, 59), 1)      # common year: 1 Mar
        self.check(datetime(2099, 12, 31, 23, 59, 59), 1)     # 2-digit year wraps
        self.check(datetime(2019, 3, 10, 19, 0, 26), 3 * 86400 + 7)

    def test_matches_calendar_over_a_year(self):
        start = datetime(2027, 6, 1, 12, 0, 0)
        state = regs(start)
        for hour in range(1, 24 * 400, 7):
            state = rtcc_add_seconds(state, 7 * 3600)
            self.assertEqual(state, regs(start + timedelta(hours=hour + 6)))

    def test_bad_registers_left_alone(self):
        garbage = [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00]   # cleared RTCC: month 0
        self.assertEqual(rtcc_add_seconds(garbage, 5), garbage)


if __name__ == "__main__":
    unittest.main()
