/*
 * File:   clock.c
 *
 * Timekeeping screen and time setting with the side buttons.
 * One of the modes in mode.c; the buttons and keypad are polled in main().
 *
 *   Time mode:     PRGM - enter setting mode
 *                  MODE - next screen (mode.c)
 *   Setting mode:  PRGM - next field:
 *                         hour -> minute -> second -> 24H / 12H -> year ->
 *                         month -> day -> rate correction (COR) ->
 *                         upper digits (dAtE / dAY) -> weekday language (rU / En)
 *                         -> exit
 *                  MODE - change the blinking field (+1, hold for auto-repeat);
 *                         on seconds - reset to 00 and start the clock
 *                         right away (press it on the time signal); from
 *                         30 s on the minute goes up by one
 *   Keypad in setting mode:
 *                  0..9 - type the field: two digits set it and move on to
 *                         the next field ("1_" after the first digit);
 *                         hours are typed as 00..23 (also in 12H: "14"
 *                         shows " 2" PM), the year as 00..99;
 *                         typing seconds starts the clock at hh:mm:ss
 *                  =    - like PRGM (a single typed digit is taken as 0x)
 *                  + -  - change the field by one (on seconds: reset to 00)
 *                  .    - finish setting
 *                  An impossible value (hour 25, 31 April...) is rejected
 *                  with a long beep.
 *   COR field:     rate correction in seconds per day, "Cor  -12":
 *                  MODE / + : +1, - : -1; hold to repeat, after 3 s in
 *                  steps of 10. Positive = the watch is slow (adds time).
 *                  Kept in data EEPROM.
 *   Setting mode is also left (keeping the changes) after SET_TIMEOUT_S
 *   seconds without a press.
 *
 * Screens (main digits 0..7, extra digits 9..10):
 *
 *   digit:  0 1 2 3 4 5 6 7     9 10
 *   time:   H H : M M   S S     D  D    (D D - day of month)
 *   date:   D D - M M - Y Y              (only while setting the date)
 */

#include <xc.h>
#include <stdbool.h>
#include <stdint.h>
#include "mcc_generated_files/memory.h"   // DATAEE_ReadByte / DATAEE_WriteByte
#include "main.h"
#include "lcd.h"
#include "buttons.h"
#include "beep.h"
#include "keypad.h"
#include "rtc.h"
#include "stopwatch.h"
#include "alarm.h"

#define Put2 LCD_Put2
#include "clock.h"

#define SET_TIMEOUT_S       60  // leave setting mode after this many seconds without a press

/* Rate correction: the RTCC runs from MFINTOSC (no 32 kHz crystal), which can
   be off by up to ~2 % (~1700 s/day). RTCCAL only reaches about +-6 s/day,
   so the correction is done in software: every elapsed second adds COR to an
   accumulator, and each time it reaches one day (86400) the RTCC seconds are
   moved by one. Clock_Count() does it every tick, on any screen. */
#define COR_MAX             1999                        // s/day, display "COR-1999"
#define COR_REPEAT_TICKS    (600 / TICK_MS)             // hold before auto-repeat
#define COR_FAST_TICKS      (3000 / TICK_MS)            // hold before steps of 10
#define EE_COR              0xF000                      // data EEPROM: magic, low, high
#define EE_COR_MAGIC        0xC5

#define COLON_ON_TICKS      (500 / TICK_MS)             // colon is lit for the first half of each second
#define BLINK_PERIOD_TICKS  (1000 / TICK_MS)            // blinking of the field being set
#define BLINK_ON_TICKS      (600 / TICK_MS)
#define SET_TIMEOUT_TICKS   (SET_TIMEOUT_S * (1000 / TICK_MS))

/* States: one byte, not an int-sized enum */
#define CLK_TIME        0       // normal time display
#define CLK_SET_HOUR    1
#define CLK_SET_MIN     2
#define CLK_SET_SEC     3
#define CLK_SET_H12     4       // 24-hour / 12-hour with AM, PM
#define CLK_SET_YEAR    5
#define CLK_SET_MON     6
#define CLK_SET_DAY     7
#define CLK_SET_COR     8
#define CLK_SET_TOP     9       // upper digits on the time screen: date / weekday
#define CLK_SET_LANG    10      // weekday names: RU / EN
#define CLK_LAST_FIELD  CLK_SET_LANG

/* Display preferences, one byte in data EEPROM after the rate correction */
#define EE_PREFS            0xF003
#define PREF_WEEKDAY        0x01        // upper digits show the weekday, not the date
#define PREF_ENGLISH        0x02        // weekday names in English
#define PREF_12H            0x04        // 12-hour display with AM / PM
#define PREF_MASK           0x07
typedef uint8_t ClockState;

static ClockState state = CLK_TIME;
static RtcTime    now;          // last time read from RTCC
static RtcTime    edit;         // time being set
static uint8_t    liveDay;      // day of month in the RTCC that `edit` follows
static bool       hourEdited;   // hour changed and not written yet
static bool       minEdited;    // minute changed and not written yet
static bool       dateEdited;   // year, month or day changed
static int8_t     lastSec = -1; // second shown on the display last time
static uint8_t    ticks;        // colon / blink phase
static uint16_t   idleTicks;    // ticks since the last press in setting mode
static uint8_t    entryCount;   // digits typed into the current field (0 or 1)
static uint8_t    entryValue;   // the digit typed so far

static int16_t    corr;         // rate correction, s/day (+ = watch is slow)
static int16_t    corrSaved;    // value in EEPROM
static uint8_t    prefs;        // PREF_* bits
static uint8_t    prefsSaved;

/* Weekday names for the upper cluster: {digit8, digit9, digit10}, segments
   (A=1 ... G=0x40, DP=0x80); index = RTCC weekday, 0 = Sunday.
   digit8 is the "C" frame (A, F, D only) left of digit9. It joins digit9
   into English capitals: A + digit9 A|E|F = T, A|F + П = M, D|F + U = W.
   The DP of digit10 is the small wedge at its top-left corner: wedge + A + F + E
   is a capital Т. Russian В looks like 8. Drawn in the segment editor. */
#define CAP_T   0xB1                    // DP | A | F | E, digit10 only
static const uint8_t dayName[2][7][3] = {
        {       // RU: ВС ПН ВТ СР ЧТ ПТ СБ
                {0, 0x7F, 0x39}, {0, 0x37, 0x76}, {0, 0x7F, CAP_T}, {0, 0x39, 0x73},
                {0, 0x66, CAP_T}, {0, 0x37, CAP_T}, {0, 0x39, 0x7D}
        },
        {       // EN: SU MO TU WE TH Fr SA
                {0, 0x6D, 0x3E}, {0x21, 0x37, 0x3F}, {0x01, 0x31, 0x3E}, {0x28, 0x1E, 0x79},
                {0x01, 0x31, 0x76}, {0, 0x71, 0x50}, {0, 0x6D, 0x77}
        }
};
static int32_t    corrAcc;      // accumulated error, 1/86400 s
static int8_t     corrLastSec = -1;
static uint16_t   corHold;      // COR field: ticks the +/- input is held

/* ---------- calendar helpers (years 2000..2099) ---------- */

/* year 0..99 = 2000..2099: every fourth one is a leap year */
static uint8_t DaysInMonth(uint8_t mon, uint8_t year)
{
        static const uint8_t dim[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
        if (mon == 2 && (year & 3) == 0) return 29;
        return dim[mon - 1];
}

/* Day of week, 0 = Sunday. Sakamoto's method for 2000..2099: the terms
   2000 + 2000/4 - 2000/100 + 2000/400 add up to a multiple of 7, and for
   January/February of 2000 the year becomes -1 (1999), which still works. */
static uint8_t WeekDay(uint8_t y, uint8_t m, uint8_t d)
{
        static const uint8_t t[12] = {0,3,2,5,0,3,5,1,4,6,2,4};
        int8_t yy = (int8_t)y - (m < 3);
        uint8_t w = (uint8_t)(yy + (yy >> 2) + t[m - 1] + d + 7);
        while (w >= 7) w -= 7;
        return w;
}

/* One day on, with the carry into month and year */
static void AddDay(RtcTime *t)
{
        if (++t->day <= DaysInMonth(t->month, t->year)) return;
        t->day = 1;
        if (++t->month <= 12) return;
        t->month = 1;
        if (++t->year > 99) t->year = 0;
}

/* One minute on, with the carry into hour and date */
static void AddMinute(RtcTime *t)
{
        if (++t->minute < 60) return;
        t->minute = 0;
        if (++t->hour < 24) return;
        t->hour = 0;
        AddDay(t);
}

static void ClampDay(RtcTime *t)
{
        uint8_t dim = DaysInMonth(t->month, t->year);
        if (t->day > dim) t->day = dim;
        if (t->day < 1)   t->day = 1;
}

/* Rtc_Read() fails while the RTCC registers are updating (RTCSYNC) */
static void ReadTime(RtcTime *t)
{
        while (!Rtc_Read(t));
}

static void WriteTime(RtcTime *t)
{
        t->weekday = WeekDay(t->year, t->month, t->day);
        Rtc_Write(t);
        Stopwatch_ClockSet(t->second);
}

/* ---------- rate correction ---------- */

static void CorrLoad(void)
{
        corr = 0;
        if (DATAEE_ReadByte(EE_COR) == EE_COR_MAGIC) {
                int16_t v = (int16_t)(DATAEE_ReadByte(EE_COR + 1) | (DATAEE_ReadByte(EE_COR + 2) << 8));
                if (v >= -COR_MAX && v <= COR_MAX) corr = v;
        }
        corrSaved = corr;
}

static void PrefsLoad(void)
{
        prefs = DATAEE_ReadByte(EE_PREFS);
        if (prefs & (uint8_t)~PREF_MASK) prefs = 0;     // blank EEPROM (0xFF): date, RU
        prefsSaved = prefs;
}

static void PrefsSave(void)
{
        if (prefs == prefsSaved) return;
        DATAEE_WriteByte(EE_PREFS, prefs);
        prefsSaved = prefs;
}

/* Upper digits of the time screen: day of month or weekday name */
static void PutTop(const RtcTime *t)
{
        if (prefs & PREF_WEEKDAY) {
                const uint8_t *n = dayName[(prefs & PREF_ENGLISH) ? 1 : 0][t->weekday < 7 ? t->weekday : 0];
                Display.digit8  = n[0];
                Display.digit9  = n[1];
                Display.digit10 = n[2];
        } else {
                Display.digit8 = 0;
                Put2(&Display.digit9, &Display.digit10, t->day, false);
        }
}

static void CorrSave(void)
{
        if (corr == corrSaved) return;          // spare the EEPROM
        DATAEE_WriteByte(EE_COR + 1, (uint8_t)corr);
        DATAEE_WriteByte(EE_COR + 2, (uint8_t)((uint16_t)corr >> 8));
        DATAEE_WriteByte(EE_COR, EE_COR_MAGIC);
        corrSaved = corr;
        corrAcc = 0;
}

/* Call with every fresh RTCC reading while not in setting mode.
   Returns true if the seconds were moved (the screen needs a redraw).
   The seconds are moved right after a seconds change, far from the next
   rollover (RTCSYNC = 0), and only when the minute is not affected. */
static bool CorrTick(const RtcTime *t)
{
        int8_t sec = (int8_t)t->second;

        if (corrLastSec < 0) {                  // first reading after start / setting
                corrLastSec = sec;
                return false;
        }
        int8_t elapsed = sec - corrLastSec;
        if (elapsed < 0) elapsed += 60;
        if (elapsed == 0) return false;
        corrLastSec = sec;

        if (corr == 0) {
                corrAcc = 0;
                return false;
        }
        while (elapsed--) corrAcc += corr;      // usually 1: avoids a 32-bit multiply

        // COR is the drift per real day. A watch off by COR s/day counts
        // 86400 - COR of its own seconds in a real day, so that is the
        // threshold (using 86400 would leave an error of COR^2/86400 s/day).
        int32_t day = 86400L - corr;

        // Only nudge within the minute (seconds 0..58 up, 1..59 down);
        // otherwise wait for the next second
        if (corrAcc >= day && sec <= 58 && !RTCCONbits.RTCSYNC) {
                corrAcc -= day;
                corrLastSec = sec + 1;
                Rtc_SetSeconds((uint8_t)(sec + 1));
                return true;
        }
        if (corrAcc <= -day && sec >= 1 && !RTCCONbits.RTCSYNC) {
                corrAcc += day;
                corrLastSec = sec - 1;
                Rtc_SetSeconds((uint8_t)(sec - 1));
                return true;
        }
        return false;
}

/* COR field input: +1 / -1 with auto-repeat, steps of 10 after a long hold.
   Wraps around so the side buttons alone (MODE = +) can reach negative values. */
static void CorrStep(int8_t by)
{
        int16_t v = corr + by;
        if (v > COR_MAX)  v -= 2 * COR_MAX + 1;
        if (v < -COR_MAX) v += 2 * COR_MAX + 1;
        corr = v;
}

static void CorrInput(char key)
{
        int8_t dir;
        bool fresh = (Buttons_Pressed() & BTN_MODE) || key == '+' || key == '-';

        // What is pressed now: a keypad event or a button / key still held
        if (key == '+')                                                dir = +1;
        else if (key == '-')                                           dir = -1;
        else if ((Buttons_Held() & BTN_MODE) || Keypad_Held() == '+') dir = +1;
        else if (Keypad_Held() == '-')                                 dir = -1;
        else                                                           dir = 0;

        if (fresh) {
                corHold = 0;
                CorrStep(dir);
        } else if (dir) {
                if (corHold < 0xFFFF) corHold++;        // 16 bits: the steps of 10 keep going while held
                if (corHold >= COR_REPEAT_TICKS && ((corHold - COR_REPEAT_TICKS) & 1) == 0)
                        CorrStep((int8_t)(corHold >= COR_FAST_TICKS ? dir * 10 : dir));
        } else {
                corHold = 0;
        }
}

/* ---------- display ---------- */

/* Hour in digits 0-1, tens blanked when zero like the original CASIO firmware.
   12-hour display: 1..12 and the AM / PM sign (shown even while the hour blinks) */
void Clock_PutHour(uint8_t hour, bool hide)
{
        if (prefs & PREF_12H) {
                Display.sign1 |= (hour >= 12) ? PM : AM;
                if (hour >= 12) hour -= 12;
                if (hour == 0) hour = 12;
        }
        if (!hide) Put2(&Display.digit0, &Display.digit1, hour, true);
}

/* field - the field to hide (blink), CLK_TIME for none */
static void Render(const RtcTime *t, ClockState screen, ClockState field, bool colon)
{
        ClearDisplay();

        if (screen >= CLK_SET_TOP || screen == CLK_SET_H12) {
                // Main digits: the choice; upper digits: what the time screen will show
                if (field != screen) {
                        if (screen == CLK_SET_TOP) DisplayPrint((prefs & PREF_WEEKDAY) ? "dAY     " : "dAtE    ");
                        else if (screen == CLK_SET_LANG) DisplayPrint((prefs & PREF_ENGLISH) ? "LAnG  En" : "LAnG  rU");
                        else                       DisplayPrint((prefs & PREF_12H) ? "12H     " : "24H     ");
                } else if (screen == CLK_SET_LANG) {
                        DisplayPrint("LAnG    ");
                }
                PutTop(t);
        } else if (screen == CLK_SET_COR) {
                // "COR" and the value right-aligned, "-" in front if negative
                Display.digit0 = ASCII['C' - 32];
                Display.digit1 = ASCII['o' - 32];      // capital O would look like 0
                Display.digit2 = ASCII['R' - 32];
                if (field != CLK_SET_COR) {
                        // Right-aligned in digits 4..7, digit by digit without division
                        static const uint16_t place[4] = {1000, 100, 10, 1};
                        uint16_t v = (uint16_t)(corr < 0 ? -corr : corr);
                        uint8_t *d = &Display.digit4;
                        bool started = false;
                        for (uint8_t i = 0; i < 4; i++, d++) {
                                uint8_t n = 0;
                                while (v >= place[i]) {
                                        v -= place[i];
                                        n++;
                                }
                                if (n || started || i == 3) {
                                        if (!started && corr < 0) d[-1] = G;
                                        *d = numfont[n];
                                        started = true;
                                }
                        }
                }
        } else if (screen >= CLK_SET_YEAR) {
                // Date screen: DD-MM-YY
                if (field != CLK_SET_DAY)  Put2(&Display.digit0, &Display.digit1, t->day, false);
                Display.digit2 = G;
                if (field != CLK_SET_MON)  Put2(&Display.digit3, &Display.digit4, t->month, false);
                Display.digit5 = G;
                if (field != CLK_SET_YEAR) Put2(&Display.digit6, &Display.digit7, t->year, false);
        } else {
                Clock_PutHour(t->hour, field == CLK_SET_HOUR);
                if (field != CLK_SET_MIN)  Put2(&Display.digit3, &Display.digit4, t->minute, false);
                if (field != CLK_SET_SEC)  Put2(&Display.digit6, &Display.digit7, t->second, false);
                Display.sign2 = colon ? COLON : 0;
                if (screen == CLK_TIME) {
                        PutTop(t);
                        // ALM: an alarm is on (blinks while snoozed); SIG: hourly signal
                        if (Alarm_AnyOn() && (colon || !Alarm_Snoozed())) Display.sign1 |= ALM;
                        if (alarmSet.chimeOn) Display.sign1 |= SIG;
                }
        }

        // One digit typed into the field being set: show it as "d_"
        if (entryCount && screen == state && state != CLK_TIME) {
                uint8_t *hi, *lo;
                switch (state) {
                case CLK_SET_HOUR: case CLK_SET_DAY:  hi = &Display.digit0; lo = &Display.digit1; break;
                case CLK_SET_MIN:  case CLK_SET_MON:  hi = &Display.digit3; lo = &Display.digit4; break;
                default:                              hi = &Display.digit6; lo = &Display.digit7; break;
                }
                *hi = numfont[entryValue];
                *lo = D;                        // underscore: waiting for the second digit
        }

        DrawDisplay();
}

/* ---------- setting mode ---------- */

static void EnterSetting(void)
{
        ReadTime(&edit);
        liveDay = edit.day;
        hourEdited = minEdited = dateEdited = false;
        state = CLK_SET_HOUR;
        entryCount = 0;
        ticks = 0;
        idleTicks = 0;
}

/* Midnight while setting: the date being set turns together with the clock */
static void FollowDay(const RtcTime *live)
{
        if (live->day == liveDay) return;
        liveDay = live->day;
        AddDay(&edit);
}

static void LeaveSetting(void)
{
        RtcTime cur;

        // The RTCC kept running while we were editing, so start from the live
        // time and put back only what the user has changed
        ReadTime(&cur);
        FollowDay(&cur);
        if (hourEdited) cur.hour   = edit.hour;     // live seconds
        if (minEdited)  cur.minute = edit.minute;
        if (dateEdited) {
                cur.year  = edit.year;
                cur.month = edit.month;
                cur.day   = edit.day;
        }
        if (hourEdited || minEdited || dateEdited)
                WriteTime(&cur);

        CorrSave();
        PrefsSave();
        corrLastSec = -1;   // restart counting from the new time
        entryCount = 0;     // a single typed digit is dropped, not left on the time screen
        state = CLK_TIME;
        lastSec = -1;       // force a redraw
}

/* Seconds field: start the clock at `second` now. The RTCC kept running
   while setting, so the hour, minute and date are the live ones unless the
   user changed them. nextMinute: MODE on the time signal - from 30 s on it is
   the next minute (pressed a little early), unless hour or minute was set. */
static void StartAt(uint8_t second, bool nextMinute)
{
        RtcTime cur;

        ReadTime(&cur);
        if (nextMinute && !hourEdited && !minEdited && cur.second >= 30) AddMinute(&cur);
        if (hourEdited) cur.hour   = edit.hour;
        if (minEdited)  cur.minute = edit.minute;
        cur.second = second;
        WriteTime(&cur);
        edit = cur;                     // the screen shows what was written
        liveDay = cur.day;
        hourEdited = minEdited = false; // done: the next time signal rounds the live minute
}

/* Add +1 / -1 to a value in 0..n-1, wrapping around */
static uint8_t Wrap(uint8_t val, int8_t by, uint8_t n)
{
        if (by > 0) return (uint8_t)(val + 1 >= n ? 0 : val + 1);
        return (uint8_t)(val == 0 ? n - 1 : val - 1);
}

/* Change the current field by +1 / -1 */
static void Step(int8_t dir)
{
        entryCount = 0;
        switch (state) {
        case CLK_SET_TOP:
                prefs ^= PREF_WEEKDAY;
                break;
        case CLK_SET_LANG:
                prefs ^= PREF_ENGLISH;
                break;
        case CLK_SET_H12:
                prefs ^= PREF_12H;
                break;
        case CLK_SET_HOUR:
                edit.hour = Wrap(edit.hour, dir, 24);
                hourEdited = true;
                break;
        case CLK_SET_MIN:
                edit.minute = Wrap(edit.minute, dir, 60);
                minEdited = true;
                break;
        case CLK_SET_SEC:
                // Reset seconds and start counting from this moment
                StartAt(0, true);
                break;
        case CLK_SET_YEAR:
                edit.year = Wrap(edit.year, dir, 100);
                ClampDay(&edit);
                dateEdited = true;
                break;
        case CLK_SET_MON:
                edit.month = Wrap(edit.month - 1, dir, 12) + 1;
                ClampDay(&edit);
                dateEdited = true;
                break;
        case CLK_SET_DAY:
                edit.day = Wrap(edit.day - 1, dir, DaysInMonth(edit.month, edit.year)) + 1;
                dateEdited = true;
                break;
        default:
                break;
        }
}

/* Set the current field to a typed value. false if the value is impossible. */
static bool SetField(uint8_t v)
{
        switch (state) {
        case CLK_SET_HOUR:
                if (v > 23) return false;
                edit.hour = v;
                hourEdited = true;
                break;
        case CLK_SET_MIN:
                if (v > 59) return false;
                edit.minute = v;
                minEdited = true;
                break;
        case CLK_SET_SEC:
                if (v > 59) return false;
                StartAt(v, false);              // start the clock at hh:mm:ss now
                break;
        case CLK_SET_YEAR:
                if (v > 99) return false;
                edit.year = v;
                ClampDay(&edit);
                dateEdited = true;
                break;
        case CLK_SET_MON:
                if (v < 1 || v > 12) return false;
                edit.month = v;
                ClampDay(&edit);
                dateEdited = true;
                break;
        case CLK_SET_DAY:
                if (v < 1 || v > DaysInMonth(edit.month, edit.year)) return false;
                edit.day = v;
                dateEdited = true;
                break;
        default:
                return false;
        }
        return true;
}

/* Go to the next field. true if setting mode was left. */
static bool NextField(void)
{
        entryCount = 0;
        if (state == CLK_LAST_FIELD) {
                LeaveSetting();
                return true;
        }
        state++;
        return false;
}

/* PRGM / '=': take a pending single digit, then move on. true if setting mode was left. */
static bool Confirm(void)
{
        if (entryCount && !SetField(entryValue)) {
                entryCount = 0;
                Beep_Error();
                return false;
        }
        return NextField();
}

/* A digit key. true if setting mode was left. */
static bool Digit(uint8_t d)
{
        if (entryCount == 0) {
                entryValue = d;
                entryCount = 1;
                return false;
        }
        entryCount = 0;
        if (!SetField((uint8_t)((entryValue << 3) + (entryValue << 1) + d))) {
                Beep_Error();
                return false;
        }
        return NextField();
}

/* ---------- public ---------- */

void Clock_Init(void)
{
        CorrLoad();
        PrefsLoad();
        RTCCAL = 0;                     // no hardware calibration, see CorrTick()
        state = CLK_TIME;
        lastSec = -1;
        corrLastSec = -1;
}

void Clock_Count(void)
{
        RtcTime t;

        if (state != CLK_TIME) return;          // being set: LeaveSetting() restarts the count
        if (Rtc_Read(&t) && CorrTick(&t))
                lastSec = -1;                   // seconds moved: redraw the time screen
}

void Clock_Enter(void)
{
        lastSec = -1;                   // redraw the time at the next tick
        ticks = 0;
}

bool Clock_IsSetting(void)
{
        return state != CLK_TIME;
}

void Clock_Tick(uint8_t pressed, char key)
{
        if (state == CLK_TIME) {
                if (pressed & BTN_PRGM) {
                        EnterSetting();
                        Render(&edit, state, CLK_TIME, true);
                        return;
                }
                if (!Rtc_Read(&now)) return;            // RTCC registers are updating
                // Redraw on every second change, blink the colon at 1 Hz
                if ((int8_t)now.second != lastSec) {
                        lastSec = (int8_t)now.second;
                        ticks = 0;
                        Render(&now, CLK_TIME, CLK_TIME, true);
                } else if (++ticks == COLON_ON_TICKS) {
                        Render(&now, CLK_TIME, CLK_TIME, false);
                }
                return;
        }

        /* Setting mode */
        RtcTime live;
        if (Rtc_Read(&live)) FollowDay(&live);
        // Keypad auto-repeat in Cor is generated locally, without new key events.
        bool holdingCor = state == CLK_SET_COR &&
                ((Buttons_Held() & BTN_MODE) || Keypad_Held() == '+' || Keypad_Held() == '-');
        bool input = pressed || key || holdingCor;
        if (input) {
                idleTicks = 0;
                ticks = 0;                      // show the field right after a press
        } else if (++idleTicks >= SET_TIMEOUT_TICKS) {
                LeaveSetting();
                return;
        }

        bool left = false;
        if (state == CLK_SET_COR && !(pressed & BTN_PRGM) && key != '=' && key != '.') {
                CorrInput(key);
        } else if ((pressed & BTN_PRGM) || key == '=') {
                left = Confirm();
        } else if ((pressed & BTN_MODE) || key == '+') {
                Step(+1);
        } else if (key == '-') {
                Step(-1);
        } else if (key >= '0' && key <= '9' && state <= CLK_SET_DAY && state != CLK_SET_H12) {
                left = Digit((uint8_t)(key - '0'));
        } else if (key == '.') {
                LeaveSetting();
                left = true;
        }
        if (left) return;                       // the time screen redraws itself

        // Redraw only when something changes: a press or a blink phase switch.
        // The field doesn't blink while MODE is held or a digit is pending.
        if (input || ticks == 0 || ticks == BLINK_ON_TICKS) {
                bool hide = (ticks >= BLINK_ON_TICKS) && !(Buttons_Held() & BTN_MODE) && !Keypad_Held() && !entryCount;
                Render(&edit, state, hide ? state : CLK_TIME, true);
        }
        if (++ticks >= BLINK_PERIOD_TICKS) ticks = 0;
}
