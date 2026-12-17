# iCESIO

**A replacement brain for the CASIO 3208 module** — the one inside the CA-53W and CA-506 calculator watches.
iCESIO keeps the original case, LCD, keypad and buzzer, and swaps the stock chip for a PIC16 microcontroller
with an accelerometer, a compass, an environmental sensor and a full RGB backlight.

<p align="center">
  <img src="front.png" alt="iCESIO board, top side" height="280">
  &nbsp;&nbsp;
  <img src="back.png" alt="iCESIO board, bottom side" height="280">
</p>

> **Status:** work in progress. The hardware (rev. V2) is done; the firmware shows and sets the time,
> beeps and talks to the sensors over I²C. Most of the watch features listed below are still to come.

---

## Contents

- [Hardware](#hardware)
- [Firmware](#firmware)
  - [What works](#what-works)
  - [Using the watch](#using-the-watch)
  - [Building](#building)
  - [Configuration](#configuration)
- [Browser emulator](#browser-emulator)
- [Repository layout](#repository-layout)
- [Known issues](#known-issues)
- [Roadmap](#roadmap)
- [Related projects](#related-projects)
- [License](#license)

---

## Hardware

| Function       | Part                                                              | Notes                                         |
|----------------|-------------------------------------------------------------------|-----------------------------------------------|
| MCU            | Microchip **PIC16F19197**                                         | 8-bit, 56 KB flash, 4 KB RAM, 256 B EEPROM, LCD driver, RTCC |
| EEPROM         | Microchip **24CW1280T-I/CS0668**                                  | 16 KB, WLCSP                                  |
| Accelerometer  | NXP **MMA8451QT**                                                 | 3-axis, 14-bit / 8-bit                        |
| Compass        | Honeywell **HMC5883L** or Isentek **IST8310**                     | 3-axis magnetometer                           |
| Environment    | Bosch **BME280**                                                  | temperature, humidity, pressure               |
| RGB backlight  | ON Semi **NCP5623CMUTBG** + Songxin **SX-0402-RGB**               | I²C triple LED driver, 0404 RGB LED           |
| Battery        | **CR2016**                                                        | CR2020 / CR2025 / CR2320 might fit            |

The MCU runs at **Fosc = 1 MHz** (HFINTOSC, 250 000 instructions/s) and sleeps between 100 ms ticks.
All peripherals share one I²C bus. A 19200 bps TTL UART is available for debugging.

<p align="center">
  <a href="schematic.png"><img src="schematic.png" alt="iCESIO V2 schematic" width="800"></a>
</p>

### Connections to the CASIO module

| CASIO pad      | MCU pin          | Use                                                      |
|----------------|------------------|----------------------------------------------------------|
| MODE           | RH0              | side button, active low (connects to GND, weak pull-up)  |
| PRGM           | RH1              | side button, active low (connects to GND, weak pull-up)  |
| SIG            | RG0 (PWM3 via PPS) | buzzer, through T1 (PDTC114) and the coil L1           |
| K2…K5          | RG1, RG2, RG3, RF7 | keypad rows (driven low)                               |
| K6…K9          | RC7, RC6, RC0, RC1 | keypad columns (inputs, weak pull-ups)                 |
| LCD_S0…S30, C0…C3 | LCD SEG/COM pins | 4-COM multiplexed LCD                                |

---

## Firmware

MPLAB X project in [`icesio.X/`](icesio.X), written in C for **MPLAB XC8**. Peripheral setup is generated
by MPLAB Code Configurator (`icesio.mc3`, [`mcc_generated_files/`](icesio.X/mcc_generated_files)).
After regenerating with MCC, add back `I2C1_Reset()` at the end of `mcc_generated_files/i2c1.c`
(it is not generated; `i2c.c` needs it, so the build fails without it).

| Module                                   | What it does                                                        |
|------------------------------------------|---------------------------------------------------------------------|
| [`main.c`](icesio.X/main.c)              | power-on self test over UART, main loop (100 ms tick)               |
| [`app.c`](icesio.X/app.c)                | one main-loop tick: input, key click, backlight, current screen (shared with the emulator) |
| [`mode.c`](icesio.X/mode.c)              | screens switched with MODE, return to the time screen when idle     |
| [`power.c`](icesio.X/power.c)            | CPU sleeps between ticks, woken by Timer0 on LFINTOSC               |
| [`keytest.c`](icesio.X/keytest.c)        | keypad test screen (`DEBUG` builds and the emulator only)           |
| [`alarm.c`](icesio.X/alarm.c)            | alarms, snooze, hourly signal; settings in the data EEPROM          |
| [`alarmui.c`](icesio.X/alarmui.c)        | alarm screens: A1…A5, hourly signal, signal kind                    |
| [`stopwatch.c`](icesio.X/stopwatch.c)    | stopwatch with split and lap; RTCC-second time base for the timers  |
| [`timer.c`](icesio.X/timer.c)            | 3 countdown timers, their rhythms and colours; settings in EEPROM   |
| [`timerui.c`](icesio.X/timerui.c)        | timer screens: t1…t3, setting duration, repeat, sound, colour       |
| [`clock.c`](icesio.X/clock.c)            | time screen and time / date setting                                 |
| [`rtc.c`](icesio.X/rtc.c)                | direct RTCC register access (replaces the MCC `RTCC_TimeGet/Set`)   |
| [`buttons.c`](icesio.X/buttons.c)        | MODE / PRGM debouncing, auto-repeat                                 |
| [`beep.c`](icesio.X/beep.c)              | buzzer: ~4 kHz hardware PWM, key click                              |
| [`keypad.c`](icesio.X/keypad.c)          | 4×4 keypad matrix scan with debouncing                              |
| [`lcd.c`](icesio.X/lcd.c)                | 7-segment font and table-driven LCD segment mapping                 |
| [`led.c`](icesio.X/led.c)                | NCP5623C RGB LED driver; `Led_Show()` keeps the one light state     |
| [`backlight.c`](icesio.X/backlight.c)    | backlight: on with any key, off 3 s after the last one              |
| [`i2c.c`](icesio.X/i2c.c)                | blocking I²C writes with a timeout, so a missing chip cannot hang the watch; a dead bus is reset and tried again after a minute |
| [`bme280.c`](icesio.X/bme280.c)          | BME280 temperature / humidity / pressure                            |
| [`mma8451.c`](icesio.X/mma8451.c)        | MMA8451 accelerometer (based on [yangosoft/pic_mma8451](https://github.com/yangosoft/pic_mma8451)) |
| [`compass.c`](icesio.X/compass.c)        | HMC5883L compass (disabled for now)                                 |
| [`uart.c`](icesio.X/uart.c), [`debug.h`](icesio.X/debug.h) | minimal debug output: `DBG_PRINT()`, `DBG_DEC()`, `DBG_HEX()` (no printf), compiled only with `DEBUG` |

### What works

- [x] Power-on self test with progress on the debug UART (`DEBUG` builds)
- [x] Time display with a blinking colon and the day of month
- [x] Setting time and date with the side buttons or the keypad
- [x] Rate correction in s/day, stored in EEPROM
- [x] Upper digits show the date or the weekday, weekday names in Russian or English
- [x] 24- or 12-hour display (AM / PM signs), also on the alarm screens
- [x] Key click on the buzzer
- [x] RGB backlight driver (lighting on key presses is switched off for now: how it should work is a TODO)
- [x] Screens switched with MODE (time, alarm, stopwatch, timer), back to the time after 2 min idle on the alarm screens
- [x] 5 alarms with days (every day, Mon–Fri, Sat–Sun or one weekday), snooze 5 min × 3, sound / sound and
  light / light only; hourly signal with a configurable window of hours
- [x] CPU asleep between 100 ms ticks (Timer0 on LFINTOSC wakes it; LCD and RTCC keep running)
- [x] 4×4 keypad driver (test mode shows the pressed key)
- [x] RGB LED, BME280, MMA8451 and HMC5883L drivers
- [x] Stopwatch to 1/10 s with split and lap, up to 99:59:59.9; seconds from the RTCC, so it does not
  drift with the LFINTOSC tick
- [x] 3 countdown timers up to 23:59:59, running in the background, each with repeat, its own rhythm
  (4 kinds or silent) and backlight colour (7 or none)
- [ ] Calculator, sensors… — see the [roadmap](#roadmap)

### Using the watch

The full user manual (in Russian, CASIO-style) is [docs/manual.md](docs/manual.md). Summary:

```
digit:  0 1 2 3 4 5 6 7     9 10
time:   H H : M M   S S     D  D      D D = day of month
date:   D D - M M - Y Y               shown while setting the date
```

| Mode        | Button   | Action                                                                 |
|-------------|----------|------------------------------------------------------------------------|
| Time        | **PRGM** | enter setting mode                                                     |
| Any screen  | **MODE** | next screen: time → alarm → stopwatch → timer → time (not while setting) |
| Setting     | **PRGM** | next field: hour → minute → second → 24H / 12H → year → month → day → rate correction → upper digits → language → done |
| Setting     | **MODE** | +1 to the blinking field; hold to scroll                               |
| Seconds     | **MODE** | reset to `00` and start the clock right away — press it on the time signal |
| Setting     | **0…9**  | type the field: two digits set it and jump to the next field (`1_` after the first digit) |
| Setting     | **=**    | same as PRGM; a single typed digit counts as `0x`                      |
| Setting     | **+ / −** | +1 / −1 to the field (on seconds: reset to `00`)                      |
| Setting     | **.**    | finish setting                                                         |
| Correction  | **MODE / +**, **−** | rate correction ±1 s/day; hold to repeat, after 3 s in steps of 10 |

### Alarms

```
alarm:   H H : M M   o n     A 1      A1…A5, "on" / "oF"
days:    d A Y   1 - 5       A 1      dAILy, dAY 1-5, dAY 6-7, dAY n (1 = Monday)
hourly:  S I G       o n     H r      window "08-22" while setting
signal:  S O U n d           A L      SOUnd / bOtH / LIGHt
```

| Screen   | Key        | Action                                                                  |
|----------|------------|-------------------------------------------------------------------------|
| Alarm    | **+ / −**  | next / previous entry: A1…A5, Hr (hourly signal), AL (signal kind)      |
| Alarm    | **1…5**    | alarm 1…5                                                               |
| Alarm    | **.**      | on / off (on AL: next signal kind)                                      |
| Alarm    | **PRGM, =** | set: alarm hour → minute → days; hourly window from → to. A set alarm is switched on |
| Setting  | **0…9**, **+ / −**, **MODE**, **.** | as for the time; on the days field **1…7** picks one weekday |
| Ringing  | any key    | snooze: rings again in 5 min (3 times; also when nobody answers in 20 s) |
| Ringing  | **MODE / PRGM** | stop                                                               |

On the time screen **ALM** shows that an alarm is on (it blinks while snoozed) and **SIG** that the hourly
signal is on. An alarm rings in any screen, even while the time is being set.

### Stopwatch and timers

```
stopwatch:  H : M M . S S . t     S t      "St"; while a split is shown: lap number 01…99
lap:        H L M M . S S . t     0 2      "L": time of this lap only
timer:      H H : M M   S S       t 1      time left; the colon blinks while it runs
```

| Screen    | Key        | Action                                                                  |
|-----------|------------|-------------------------------------------------------------------------|
| Stopwatch | **=**      | start / stop                                                            |
| Stopwatch | **.**      | running: split (the reading stops, counting goes on); again: running time |
| Stopwatch | **+**      | while a split is shown: split ↔ lap                                     |
| Stopwatch | **−**      | stopped: reset                                                          |
| Timer     | **+ / −**, **1…3** | next / previous timer, timer 1…3                                |
| Timer     | **=**      | start / pause                                                           |
| Timer     | **.**      | paused: back to the set duration                                        |
| Timer     | **PRGM**   | set: hours → minutes → seconds → repeat (`rEP`) → sound (`SOUnd oF`, `1…4`) → colour (`CoL oFF`, `rEd grn bLu yEL CyA PnK uHt`) |
| Ringing   | any key    | stop (timers ring 10 s, one after another, after any alarm)            |

The stopwatch and the timers keep counting on any screen. A new sound or colour plays for a second
while it is chosen. **SIG** on the timer screen means that the timer repeats.

Keypad (from the goodwatch firmware for the same module, matches the CA-53W):

|        | K6 | K7 | K8 | K9 |
|--------|:--:|:--:|:--:|:--:|
| **K5** | 7  | 8  | 9  | ÷  |
| **K4** | 4  | 5  | 6  | ×  |
| **K3** | 1  | 2  | 3  | −  |
| **K2** | 0  | .  | =  | +  |

The keypad test screen (`DEBUG` builds and the emulator; the last screen before the time) shows the last pressed key as `KEY    7`, to check
this layout on the board. It returns to the time after 2 minutes without a press.

Typed values are checked: hours 00–23, minutes and seconds 00–59, year 00–99, month 01–12, and the day
must exist in that month (no 31 April, 29 February only in leap years). An impossible value is rejected
with a long beep. Typing the seconds starts the clock at the entered time immediately.

### Rate correction

Without a 32.768 kHz crystal the clock runs from the internal MFINTOSC, which can be off by up to ~2 %
(about ±1700 s/day). The last setting field, `Cor  -12`, holds a correction in **seconds per day**
(−1999…+1999), saved in the data EEPROM:

1. Set the time exactly and note how many seconds the watch gains or loses over a day or more.
2. Enter the measured drift per day with the opposite sign: the watch **gains** 12 s/day → `Cor -12`;
   it **loses** 300 s/day → `Cor 300`.

The firmware then moves the RTCC seconds by one every 86400 / |Cor| seconds, so the watch stays within
about a second. (The hardware `RTCCAL` register only reaches about ±6 s/day, too little for MFINTOSC.)

Setting mode also ends after 60 s without a press; changes are kept. Only the fields you changed are
written back, so entering and leaving setting mode never makes the clock lose time. The day of the week
is calculated automatically.

### Building

Requirements:

- [MPLAB X IDE](https://www.microchip.com/mplab/mplab-x-ide) (tested with v6.35)
- [MPLAB XC8](https://www.microchip.com/mplab/compilers) **v3.10**
- Device pack **PIC16F1xxxx_DFP 1.7.146**

Open `icesio.X` in MPLAB X and build, or from the command line (after MPLAB X has generated
`nbproject/Makefile-local-default.mk` for your machine):

```bash
cd icesio.X
make -f nbproject/Makefile-default.mk CONF=default .build-conf
```

Current size: **~7.7 K of 32 K words** program memory (24 %), **~325 B** RAM; with `DEBUG` ~12.3 K (the sensor
dump pulls in the BME280 and MMA8451 code).

### Configuration

Compile-time switches, all at the top of their source files:

| Define              | File        | Default | Meaning                                                    |
|---------------------|-------------|---------|------------------------------------------------------------|
| `CLOCK_24H`         | `clock.c`   | `1`     | 24-hour display; `0` for 12-hour with AM/PM                 |
| `KEY_BEEP`          | `app.c`     | `1`     | click on every button / key press                          |
| `BACKLIGHT_ON_KEYS` | `app.c`     | `0`     | backlight on key presses (off until the TODO is settled)   |
| `ALARM_RING_S`      | `alarm.c`   | `20`    | how long an alarm rings, s                                 |
| `SNOOZE_MIN`, `SNOOZE_TIMES` | `alarm.c` | `5`, `3` | snooze interval and count                     |
| `BACKLIGHT_S`       | `backlight.c` | `3`   | backlight stays on after the last key, s                   |
| `BACKLIGHT_R/G/B`   | `backlight.c` | `24`  | backlight colour, PWM 0..31 per channel                    |
| `MODE_RETURN_S`     | `mode.c`    | `120`   | back to the time screen after this many seconds idle       |
| `KEYPAD_ROW_K2`     | `keypad.c`  | `1`     | scan the bottom row on RG1; `0` keeps RG1 as UART TX       |
| `SET_TIMEOUT_S`     | `clock.c`   | `60`    | leave setting mode after this many seconds                 |
| `BTN_ACTIVE_LOW`    | `buttons.c` | `1`     | buttons connect to GND (`1`, as on goodwatch) or to + (`0`) |
| `BTN_SOFT_PULLDOWN` | `buttons.c` | `1`     | with `BTN_ACTIVE_LOW 0` only: software pull-down (no resistors to GND) |
| `BEEP_PR`           | `beep.c`    | `59`    | tone: 250 kHz / (`BEEP_PR` + 1) ≈ 4167 Hz                  |
| `BEEP_CLICK_MS`     | `beep.c`    | `30`    | key click length                                           |
| `USE_COMPASS`       | `main.c`    | `0`     | initialise and poll the compass                            |
| `DEBUG`             | `debug.h`   | off     | self-test log and a sensor dump every second on the UART (19200 bps, RG1) |
| `COR_MAX`           | `clock.c`   | `1999`  | rate correction limit, s/day                               |

---

## Browser emulator

**Time screen**

![iCESIO emulator showing the running time and day of the month](emulator/screenshots/lcd-running.png)

**All segments**

![iCESIO emulator with all digits, punctuation, and LCD indicators lit](emulator/screenshots/lcd-all-segments.png)

The browser can display a compiled **PIC16F19197 HEX** executed by MPLAB SIM. The binary
drives the LCD registers and reads the virtual side buttons and 4×4 matrix:

```sh
python3 -B emulator/run.py --firmware /path/to/icesio.X.production.hex
```

Requires Python 3 and MPLAB X. For the current firmware, build with `ICESIO_SIM_BASIC`
to skip board peripherals during startup and keep the CPU awake. See the
[binary-mode build instructions](emulator/README.md#запуск-готового-hex).
The emulator reconstructs buzzer tones from PWM3/TMR2 register activity. Sound is on by
default and starts after the first interaction with the page. MPLAB SIM does not model the
PIC16F19197 RTCC, so the emulator advances the RTCC registers itself from the simulated cycle
count. Asynchronous wake-up and external devices remain outside this mode.

For fast logic tests with a simulated RTCC and EEPROM, install Python 3 and GCC and
run `python3 -B emulator/run.py` to use the C model.

The same server has a segment editor at `/segments`: click segments and indicators on
the LCD drawing to get ready-to-paste C lines (`Display.digit9 = 0x37;  // A|B|C|E|F`).
It can also grab the current emulator screen and load such lines back.

Open [the emulator on localhost](http://127.0.0.1:8765/). If that port is occupied, add
`--port 8766` and open the address printed in the terminal.
Press **MODE** to switch screens or **PRGM** to set the time. Use the on-screen
keypad or type on your keyboard (M for MODE, P for PRGM). The toolbar can pause
and step execution. The C model also supports accelerated time. **Все сегменты** lights all LCD elements for inspection.

The two modes check different things. The **C model** is the everyday tool: it runs the
firmware's own `App_Tick()` with the I²C chips modelled and has fast automated tests. The
**binary mode** checks the real XC8 build before a firmware commit: code size, how long a
main-loop pass takes, whether short presses register, the buzzer tone and RTCC counting.

Run the tests with:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 emulator/test_model.py   # C model, under a second
PYTHONDONTWRITEBYTECODE=1 python3 emulator/test_rtcc.py    # RTCC counting
PYTHONDONTWRITEBYTECODE=1 python3 emulator/test_pic.py     # XC8 + MPLAB SIM, about a minute
```

Sleep current, Timer0 wake-up, and electrical behaviour still require a board.
See the [emulator guide](emulator/README.md) for controls and EEPROM storage.

---

## Repository layout

```
icesio.X/              firmware (MPLAB X project)
emulator/              browser emulator, C model, and tests
hardware/              rev. V2 in KiCad: open icesio_V2.kicad_pro
icesio2_2019-03-12.zip Gerber + drill files of the 2019-03-12 board
front.png, back.png    board renders
schematic.png          schematic, rev. V2
```

---

## Known issues

- **Fosc 1 MHz set by hand.** The clock was raised from 250 kHz to 1 MHz so the main loop fits in 100 ms,
  first in `mcc_generated_files/` (`OSCCON1`, `_XTAL_FREQ`, UART divider), then in `icesio.mc3` (HFINTOSC
  divider 1:1, EUSART2 19200 bps). The `.mc3` edit was not checked in MCC: open it there and compare the
  regenerated files with git before relying on a regeneration.
- **RTCC runs from MFINTOSC.** The SOSC crystal pins are used by the keypad, so the clock runs from the
  internal oscillator (about ±1–2 %, and it drifts with temperature). The [rate correction](#rate-correction)
  compensates the average error; a 32.768 kHz crystal is planned for the next board revision.
- **SEG17 / SEG20 share the ICSP CLK / DAT pins.** Eight segments are lost while debugging
  (`#ifndef __DEBUG` in `lcd.c`). To be rerouted in the next revision.
- **Debug UART vs. keypad.** K2 (RG1) is also the EUSART2 TX pin. The UART exists only in `DEBUG` builds;
  normal builds switch EUSART2 off and give RG1 to the keypad, debug builds keep the UART there and don't
  scan the bottom row (0 . = +).
- **Unused peripherals are off (PMD).** `Power_DisableUnusedModules()` switches off every module the firmware
  does not use. FVR is left as it is: it is already off
  (FVREN = 0 after reset), and the LCD runs from the charge pump only (LCDVSRC = 0110), which does not use it
  (Microchip TB3205: only LCDVSRC = 0011 takes VLCD3 from the FVR).
- **SOSC and LCD pins used by the keypad.** `Keypad_Init()` switches off the secondary oscillator
  (RC0/RC1) and the unused LCD segments SEG27/SEG28 (RC6/RC7) that MCC had enabled.
- The keypad layout comes from goodwatch and has not been checked on this board yet.

---

## Roadmap

- **Controls:** 2 side buttons + 4×4 keypad
- **Timekeeping:** home and world time with automatic DST and assisted calibration
- **Perpetual calendar** up to 2199
- **Calculator:** infix, prefix or RPN (configurable), ±9.9999999 × 10<sup>99</sup> (8-digit mantissa)
- **Alarm:** 5 daily + 5 weekly alarms, hourly signal
- **Stopwatch:** ~~1/10 s, split and lap~~ (done); 0.01 s resolution
- **Timer:** ~~3 countdown timers up to 23:59:59~~ (done)
- **Signals:** RTTTL melodies for alarms and timers; minute repeater
- **Backlight:** full RGB, ~~separate colours for timers~~ (done) and for alarms
- **Sun and Moon:** sunrise / sunset (latitude presets + time zone), precise Moon phase, equation of time
- **Accelerometer:** tap control, tilt sensor, speedometer, 0–100 km/h timing
- **Compass:** regular compass, angle finder
- **Environment:** temperature (°C / °F), humidity, barometer (hPa, mbar, at, atm, Torr, mmHg, PSI, inHg),
  with hour / 12 h / 24 h trends

---

## Related projects

- [**goodwatch**](https://github.com/travisgoodspeed/goodwatch) — replacement board for the same CASIO 3208
  module (CA-53W, CA-506), based on the CC430
- [**Pluto**](https://github.com/carrotIndustries/pluto) — replacement PCB for the CASIO F-91W, based on an MSP430

---

## License

[MIT](LICENSE) © icelord75 — firmware, hardware design files and documentation.

Exceptions: files in [`icesio.X/mcc_generated_files/`](icesio.X/mcc_generated_files) are generated by
MPLAB Code Configurator and covered by Microchip's license terms in their headers;
[`mma8451.c`](icesio.X/mma8451.c) is based on [yangosoft/pic_mma8451](https://github.com/yangosoft/pic_mma8451).
