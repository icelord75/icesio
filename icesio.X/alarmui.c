/*
 * File:   alarmui.c
 *
 * Alarm screens, one MODE press after the time screen (a row of modes[]).
 *
 *   " 7:30 on"  A1..A5  alarm time, on / oF
 *   "SIG   on"  Hr      hourly signal
 *   "SOUnd"     AL      how alarms signal: SOUnd / bOtH (sound + light) / LIGHt
 *
 * Viewing:  + / -      next / previous entry       1..5   alarm 1..5
 *           .          on / off (signal kind: next kind)
 *           PRGM, =    set: alarm hour -> minute -> days; hourly window from -> to
 *           MODE       next screen
 * Setting:  0..9 type two digits (days: 1..7 = that weekday only), + / - and
 *           MODE step, PRGM / = next field, . done. A set alarm is switched on.
 *           Left after SET_TIMEOUT_S without a press, keeping the changes.
 */

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "lcd.h"
#include "beep.h"
#include "buttons.h"
#include "keypad.h"
#include "alarm.h"
#include "alarmui.h"

#define DAY_CHOICES         10
#define ENTRY_CHIME         ALARM_COUNT         // after the alarms
#define ENTRY_SIGNAL        (ALARM_COUNT + 1)
#define ENTRIES             (ALARM_COUNT + 2)

#define SET_TIMEOUT_S       60
#define SET_TIMEOUT_TICKS   (SET_TIMEOUT_S * (1000 / TICK_MS))
#define BLINK_PERIOD_TICKS  (1000 / TICK_MS)
#define BLINK_ON_TICKS      (600 / TICK_MS)

/* Day choices, in the order + steps through them */
static const uint8_t dayChoice[DAY_CHOICES] = {
        DAYS_ALL, DAYS_WORK, DAYS_WEEKEND, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40
};
static const char * const signalText[SIGNAL_KINDS] = { "SOUnd   ", "bOtH    ", "LIGHt   " };

static uint8_t  sel;            // entry: 0..ALARM_COUNT-1, ENTRY_CHIME, ENTRY_SIGNAL
static uint8_t  field;          // 0 = viewing, 1.. = field being set
static uint8_t  entryCount, entryValue;     // a pending typed digit
static uint8_t  ticks;          // blink phase
static uint16_t idleTicks;

static uint8_t DayIndex(uint8_t days)
{
        for (uint8_t i = 0; i < DAY_CHOICES; i++)
                if (dayChoice[i] == days) return i;
        return 0;
}

static uint8_t LastField(void)
{
        return sel < ALARM_COUNT ? 3 : 2;       // alarm: hour, minute, days; chime: from, to
}

/* ---------- drawing ---------- */

static void Render(bool hide)
{
        uint8_t blank = hide ? field : 0;       // the field to leave dark

        ClearDisplay();
        if (sel < ALARM_COUNT) {
                const AlarmDef *a = &alarmSet.alarm[sel];
                LCD_Upper('A', (char)('1' + sel));
                if (field == 3) {
                        if (blank != 3) {
                                uint8_t d = DayIndex(a->flags & DAYS_ALL);
                                if (d == 0)      DisplayPrint("dAILy   ");
                                else if (d == 1) DisplayPrint("dAY  1-5");
                                else if (d == 2) DisplayPrint("dAY  6-7");
                                else {
                                        DisplayPrint("dAY     ");
                                        Display.digit7 = numfont[d - 2];    // 1 = Monday
                                }
                        }
                } else {
                        if (blank != 1) LCD_Put2(&Display.digit0, &Display.digit1, a->hour, true);
                        if (blank != 2) LCD_Put2(&Display.digit3, &Display.digit4, a->minute, false);
                        Display.sign2 = COLON;
                        if (field == 0) {
                                Display.digit6 = ASCII['o' - 32];
                                Display.digit7 = ASCII[((a->flags & ALARM_ON) ? 'n' : 'F') - 32];
                        }
                }
                if (a->flags & ALARM_ON) Display.sign1 = ALM;
        } else if (sel == ENTRY_CHIME) {
                LCD_Upper('H', 'r');
                if (field == 0) {
                        DisplayPrint(alarmSet.chimeOn ? "SIG   on" : "SIG   oF");
                } else {
                        if (blank != 1) LCD_Put2(&Display.digit0, &Display.digit1, alarmSet.chimeFrom, false);
                        Display.digit2 = G;
                        if (blank != 2) LCD_Put2(&Display.digit3, &Display.digit4, alarmSet.chimeTo, false);
                }
                if (alarmSet.chimeOn) Display.sign1 = SIG;
        } else {
                LCD_Upper('A', 'L');
                DisplayPrint((char *)signalText[alarmSet.signal]);
        }

        // One digit typed: "d_" in the field being set
        if (entryCount) {
                if (field == 1) { Display.digit0 = numfont[entryValue]; Display.digit1 = D; }
                else            { Display.digit3 = numfont[entryValue]; Display.digit4 = D; }
        }
        DrawDisplay();
}

/* ---------- setting ---------- */

static uint8_t *FieldValue(uint8_t *limit)
{
        *limit = 24;
        if (sel == ENTRY_CHIME) return field == 1 ? &alarmSet.chimeFrom : &alarmSet.chimeTo;
        if (field == 2) {
                *limit = 60;
                return &alarmSet.alarm[sel].minute;
        }
        return &alarmSet.alarm[sel].hour;
}

static void Step(int8_t dir)
{
        entryCount = 0;
        if (sel < ALARM_COUNT && field == 3) {
                AlarmDef *a = &alarmSet.alarm[sel];
                uint8_t d = DayIndex(a->flags & DAYS_ALL);
                if (dir > 0) d = (uint8_t)(d + 1 >= DAY_CHOICES ? 0 : d + 1);
                else         d = (uint8_t)(d == 0 ? DAY_CHOICES - 1 : d - 1);
                a->flags = (uint8_t)((a->flags & ALARM_ON) | dayChoice[d]);
                return;
        }
        uint8_t limit, *v = FieldValue(&limit);
        if (dir > 0) *v = (uint8_t)(*v + 1 >= limit ? 0 : *v + 1);
        else         *v = (uint8_t)(*v == 0 ? limit - 1 : *v - 1);
}

static void Finish(void)
{
        entryCount = 0;
        if (sel < ALARM_COUNT) alarmSet.alarm[sel].flags |= ALARM_ON;   // a set alarm is meant to ring
        field = 0;
        Alarm_Save();
}

static void NextField(void)
{
        entryCount = 0;
        if (field >= LastField()) Finish();
        else field++;
}

/* Two-digit entry; false (and an error beep) for an impossible value */
static void Digit(uint8_t d)
{
        if (sel < ALARM_COUNT && field == 3) {          // days: one weekday
                if (d >= 1 && d <= 7) {
                        AlarmDef *a = &alarmSet.alarm[sel];
                        a->flags = (uint8_t)((a->flags & ALARM_ON) | (1u << (d - 1)));
                }
                else Beep_Error();
                return;
        }
        if (entryCount == 0) {
                entryValue = d;
                entryCount = 1;
                return;
        }
        entryCount = 0;
        uint8_t limit, *v = FieldValue(&limit);
        uint8_t value = (uint8_t)((entryValue << 3) + (entryValue << 1) + d);
        if (value >= limit) {
                Beep_Error();
                return;
        }
        *v = value;
        NextField();
}

static void Confirm(void)
{
        if (entryCount) {
                uint8_t limit, *v = FieldValue(&limit);
                entryCount = 0;
                if (field == 3 && sel < ALARM_COUNT) { NextField(); return; }
                if (entryValue >= limit) { Beep_Error(); return; }
                *v = entryValue;
        }
        NextField();
}

/* ---------- viewing ---------- */

static void Toggle(void)
{
        if (sel < ALARM_COUNT)      alarmSet.alarm[sel].flags ^= ALARM_ON;
        else if (sel == ENTRY_CHIME) alarmSet.chimeOn = !alarmSet.chimeOn;
        else alarmSet.signal = (uint8_t)(alarmSet.signal + 1 >= SIGNAL_KINDS ? 0 : alarmSet.signal + 1);
        Alarm_Save();
}

static void ViewInput(uint8_t pressed, char key)
{
        if (key == '+')      sel = (uint8_t)(sel + 1 >= ENTRIES ? 0 : sel + 1);
        else if (key == '-') sel = (uint8_t)(sel == 0 ? ENTRIES - 1 : sel - 1);
        else if (key >= '1' && key <= '0' + ALARM_COUNT) sel = (uint8_t)(key - '1');
        else if (key == '.') Toggle();
        else if ((pressed & BTN_PRGM) || key == '=') {
                if (sel == ENTRY_SIGNAL) Toggle();
                else {
                        field = 1;
                        entryCount = 0;
                        idleTicks = 0;
                        ticks = 0;
                }
        }
        else return;
        Render(false);
}

/* ---------- mode interface ---------- */

void AlarmUi_Enter(void)
{
        Render(false);
}

bool AlarmUi_IsSetting(void)
{
        return field != 0;
}

void AlarmUi_Tick(uint8_t pressed, char key)
{
        if (field == 0) {
                ViewInput(pressed, key);
                return;
        }

        bool input = pressed || key;
        if (input) {
                idleTicks = 0;
                ticks = 0;
        } else if (++idleTicks >= SET_TIMEOUT_TICKS) {
                Finish();
                Render(false);
                return;
        }

        if ((pressed & BTN_PRGM) || key == '=')          Confirm();
        else if ((pressed & BTN_MODE) || key == '+')     Step(+1);
        else if (key == '-')                             Step(-1);
        else if (key >= '0' && key <= '9')               Digit((uint8_t)(key - '0'));
        else if (key == '.')                             Finish();

        if (input || ticks == 0 || ticks == BLINK_ON_TICKS) {
                bool hide = field && ticks >= BLINK_ON_TICKS && !(Buttons_Held() & BTN_MODE)
                            && !Keypad_Held() && !entryCount;
                Render(hide);
        }
        if (++ticks >= BLINK_PERIOD_TICKS) ticks = 0;
}
