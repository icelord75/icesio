"""Execute an XC8 Intel HEX image in the MPLAB X PIC16F19197 simulator."""

import json
import os
from pathlib import Path
import re
import selectors
import shutil
import signal
import subprocess
import time


FIELDS = ("sign1", "sign2", "digit8", "digit9", "digit10",
          *(f"digit{i}" for i in range(8)))
BITS = {name: i for i, name in enumerate("As Bs Cs Ds Es Fs Gs DPs".split())}
BITS.update({name: i for i, name in enumerate("AMs PMs Ks SIGs ALMs DIVs MULs MINUSs".split())})
BITS.update(PLUSs=0, COLONs=1)
LCD_ADDRESS = 0x1D18
RG0PPS_ADDRESS = 0x1E40
PWM3_OUTPUT = 0x0B
T2PR_ADDRESS = 0x28D
PWM3CON_ADDRESS = 0x316
PIC_CYCLE_HZ = 250_000         # Fcy = Fosc / 4, Fosc = 1 MHz
# MPLAB SIM does not model the PIC16F19197 RTCC (see SimPeripheralSupport.csv),
# so the emulator advances its registers: YEAR, MONTH, WEEKDAY, DAY, HOURS,
# MINUTES, SECONDS at 0xC10..0xC16, BCD, the same layout the firmware writes.
RTCCON_ADDRESS = 0xC0C
RTCC_ADDRESS = 0xC10
RTCEN = 0x80
DAYS_IN_MONTH = (31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)


def _from_bcd(value):
    return (value >> 4) * 10 + (value & 0x0F)


def _to_bcd(value):
    return (value // 10) << 4 | value % 10


def rtcc_add_seconds(registers, seconds):
    """Return the 7 RTCC registers advanced by `seconds`, as the hardware counts."""
    year, month, weekday, day, hours, minutes, secs = map(_from_bcd, registers)
    if not (1 <= month <= 12 and 1 <= day <= 31 and hours < 24 and minutes < 60 and secs < 60):
        return list(registers)          # not initialised yet: the RTCC would not count either
    total = secs + seconds
    secs, carry = total % 60, total // 60
    total = minutes + carry
    minutes, carry = total % 60, total // 60
    total = hours + carry
    hours, days = total % 24, total // 24
    for _ in range(days):
        weekday = (weekday + 1) % 7
        length = 29 if month == 2 and year % 4 == 0 else DAYS_IN_MONTH[month - 1]
        day += 1
        if day > length:
            day, month = 1, month + 1
            if month > 12:
                month, year = 1, (year + 1) % 100
    return [_to_bcd(v) for v in (year, month, weekday, day, hours, minutes, secs)]


def load_lcd_map(source):
    table = source.split("static const uint8_t segmap[][2] = {", 1)[1].split("};", 1)[0]
    return [
        (6 * int(com) + int(seg) // 8, 1 << (int(seg) % 8),
         FIELDS.index(field), 1 << BITS[bit])
        for seg, com, field, bit in re.findall(
            r"SEG\(\s*(\d+),\s*(\d+),\s*(\w+),\s*(\w+)\)", table
        )
    ]


def decode_lcd(registers, mapping):
    segments = [0] * len(FIELDS)
    for register, mask, field, bit in mapping:
        if registers[register] & mask:
            segments[field] |= bit
    return segments


def find_mdb():
    existing = shutil.which("mdb.sh")
    if existing:
        return existing
    installed = sorted(Path("/opt/microchip/mplabx").glob("v*/mplab_platform/bin/mdb.sh"),
                       key=lambda path: tuple(map(int, re.findall(r"\d+", path.parts[-4]))))
    return installed[-1] if installed else None


class MDB:
    def __init__(self, executable, directory):
        self.log = (directory / "mdb.log").open("wb")
        self.selector = selectors.DefaultSelector()
        self.buffer = b""
        self.process = None
        try:
            # Own process group: mdb.sh starts a JVM, which must go with it
            self.process = subprocess.Popen([executable], cwd=directory, stdin=subprocess.PIPE,
                                            stdout=subprocess.PIPE, stderr=self.log,
                                            start_new_session=True)
            self.selector.register(self.process.stdout, selectors.EVENT_READ)
            self.read_prompt(20)
        except BaseException:
            self.close()
            raise

    def read_prompt(self, timeout):
        deadline = time.monotonic() + timeout
        while True:
            prompt = re.search(rb"(?:^|\r?\n)>[ \t]*(?:\r?\n|$)", self.buffer)
            if prompt:
                result = self.buffer[:prompt.start()]
                self.buffer = self.buffer[prompt.end():]
                return result.decode(errors="replace")
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not self.selector.select(remaining):
                raise OSError("Timed out waiting for MPLAB MDB")
            data = os.read(self.process.stdout.fileno(), 8192)
            if not data:
                raise OSError("MPLAB MDB exited")
            self.buffer += data

    def command(self, line, timeout=10):
        self.process.stdin.write((line + "\n").encode())
        self.process.stdin.flush()
        result = self.read_prompt(timeout)
        if re.search(r"(?im)^\s*(?:error\b|invalid command|unknown command)", result):
            raise OSError(f"MDB rejected {line}: {result.strip()}")
        return result

    def memory(self, address, count):
        response = self.command(f"x /{count}rxb 0x{address:x}")
        values = [int(word, 16) for line in response.splitlines()
                  if re.fullmatch(r"\s*(?:[0-9a-fA-F]{2}\s*)+", line)
                  for word in line.split()]
        if len(values) != count:
            raise OSError(f"MDB did not return {count} bytes at {address:#x}: {response.strip()}")
        return values

    def close(self):
        self.selector.close()
        if self.process is not None:
            if self.process.poll() is None:
                try:
                    self.process.stdin.write(b"Quit\n")
                    self.process.stdin.flush()
                    self.process.wait(timeout=3)
                except (OSError, subprocess.TimeoutExpired):
                    pass
            try:                                # the JVM too, not only mdb.sh
                os.killpg(self.process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            self.process.wait()
            self.process.stdin.close()
            self.process.stdout.close()
        self.log.close()


class PicModel:
    # 25000 instruction cycles per 100 ms at Fosc = 1 MHz. Allow headroom for
    # the scan and LCD work so each UI sample spans a firmware poll.
    INSTRUCTIONS_PER_TICK = 32000
    # A long MDB Stepi batch can cross both watchpoint hits before it
    # returns. A short batch keeps the transitions of the 30 ms click apart.
    INSTRUCTIONS_PER_SLICE = 1600

    def __init__(self, executable, directory, firmware, lcd_source):
        self.elapsed_ms = 0
        self.buttons = None
        self.keys = None
        self.directory = directory
        self.pc = None
        self.tone_start = None
        self.beeps = []
        self.rtcc_cycle = None          # stopwatch count of the last RTCC second
        self.mapping = load_lcd_map(lcd_source.read_text())
        if len(self.mapping) != 92:
            raise ValueError("Expected the iCESIO LCD mapping to contain 92 segments")
        shutil.copyfile(firmware, directory / "firmware.hex")
        self.mdb = MDB(executable, directory)
        try:
            self.mdb.command("Device PIC16F19197")
            self.mdb.command("Hwtool SIM", timeout=30)
            result = self.mdb.command("Program firmware.hex", timeout=30)
            if "Program succeeded" not in result:
                raise OSError(f"Could not load HEX: {result.strip()}")
            self.set_buttons(0)
            self.set_keys(0)
            self.step_instructions(8 * self.INSTRUCTIONS_PER_TICK)
            self.tick_rtcc()            # start counting RTCC seconds from here
            watchpoint = self.mdb.command("Watch RG0PPS W")
            if not re.search(r"Watchpoint\s+\d+", watchpoint):
                raise OSError(f"MDB could not watch RG0PPS: {watchpoint.strip()}")
            self.state = self.snapshot()
        except BaseException:
            self.close()
            raise

    def set_buttons(self, buttons):
        if buttons != self.buttons:
            for bit, pin in enumerate(("RH0", "RH1")):
                self.mdb.command(f"write pin {pin} {'low' if buttons & (1 << bit) else 'high'}")
            self.buttons = buttons

    def set_keys(self, keys):
        if keys == self.keys:
            return
        columns = ("RC7", "RC6", "RC0", "RC1")
        rows = ("TRISF.TRISF7", "TRISG.TRISG3", "TRISG.TRISG2", "TRISG.TRISG1")
        # The browser serialises individual presses. An API chord is treated
        # as released, consistent with the current firmware's input policy.
        single = keys != 0 and keys.bit_count() == 1
        if single:
            row, column = divmod(keys.bit_length() - 1, 4)
            pin, selected = columns[column], rows[row]
            lines = [f"    {other} <= '1';" for other in columns if other != pin]
            lines += [f"    if {selected} == '0' then", f"      {pin} <= '0';",
                      "    else", f"      {pin} <= '1';", "    end if;",
                      f"    wait on {selected.split('.')[0]};"]
            stimulus = ["testbench for \"PIC16F19197\" is", "begin", "  process is",
                        "  begin", *lines, "  end process;", "end testbench;"]
            (self.directory / "keypad.scl").write_text("\n".join(stimulus) + "\n")
            self.mdb.command("Stim keypad.scl")
        else:
            self.mdb.command("Stim")
            for pin in columns:
                self.mdb.command(f"write pin {pin} high")
        self.keys = keys

    def step_instructions(self, count):
        response = self.mdb.command(f"Stepi {count}", timeout=30)
        match = re.search(r"address:\s*(0x[\da-fA-F]+)", response)
        if match:
            self.pc = match[1]
        return response

    def cycles(self):
        match = re.search(r"Stopwatch cycle count = (\d+)", self.mdb.command("Stopwatch"))
        if not match:
            raise OSError("MDB did not report a stopwatch cycle count")
        return int(match[1])

    def tick_rtcc(self):
        """Count RTCC seconds from the simulated instruction cycles."""
        cycle = self.cycles()
        if self.rtcc_cycle is None:
            self.rtcc_cycle = cycle
            return
        seconds = (cycle - self.rtcc_cycle) // PIC_CYCLE_HZ
        if seconds <= 0:
            return
        self.rtcc_cycle += seconds * PIC_CYCLE_HZ
        control, = self.mdb.memory(RTCCON_ADDRESS, 1)
        if not control & RTCEN:
            return                      # stopped, e.g. half-way through RTCC_TimeSet()
        # Read just before writing, so values the firmware set (time setting,
        # rate correction) are the base the elapsed seconds are added to.
        now = self.mdb.memory(RTCC_ADDRESS, 7)
        later = rtcc_add_seconds(now, seconds)
        if later != now:
            self.mdb.command("write /r 0x%x %s" % (RTCC_ADDRESS, " ".join(f"0x{v:02x}" for v in later)))

    def capture_tone(self):
        pps, = self.mdb.memory(RG0PPS_ADDRESS, 1)
        cycle = self.cycles()
        if pps == PWM3_OUTPUT:
            if self.tone_start is None:
                period, control, _, clock = self.mdb.memory(T2PR_ADDRESS, 4)
                pwm3, = self.mdb.memory(PWM3CON_ADDRESS, 1)
                if clock == 1 and control & 0x80 and pwm3 & 0x80:
                    prescale = 1 << ((control >> 4) & 7)
                    hz = PIC_CYCLE_HZ / (prescale * (period + 1))
                    self.tone_start = cycle, round(hz)
        elif self.tone_start is not None:
            start, hz = self.tone_start
            ms = round((cycle - start) * 1000 / PIC_CYCLE_HZ)
            if ms > 0:
                self.beeps.append({"ms": ms, "hz": hz})
            self.tone_start = None

    def advance(self, ticks):
        self.beeps = []
        slices = ticks * (self.INSTRUCTIONS_PER_TICK // self.INSTRUCTIONS_PER_SLICE)
        for _ in range(slices):
            response = self.step_instructions(self.INSTRUCTIONS_PER_SLICE)
            if re.search(r"breakpoint:\s*@0x1e40\b", response, re.IGNORECASE):
                self.capture_tone()
        self.tick_rtcc()
        self.elapsed_ms += ticks * 100

    def snapshot(self):
        registers = self.mdb.memory(LCD_ADDRESS, 24)
        year, month, _, day, hours, minutes, seconds = self.mdb.memory(0xC10, 7)
        return json.dumps({
            "backend": "pic16", "pc": self.pc, "tickMs": 100, "elapsedMs": self.elapsed_ms,
            "rtcc": f"20{year:02x}-{month:02x}-{day:02x} {hours:02x}:{minutes:02x}:{seconds:02x}",
            "setting": None, "beeps": self.beeps,
            "segments": decode_lcd(registers, self.mapping),
        }).encode()

    def tick(self, count, buttons, keys):
        self.set_buttons(buttons)
        self.set_keys(keys)
        self.advance(min(count, 10))
        self.state = self.snapshot()
        return self.state

    def close(self):
        self.mdb.close()
