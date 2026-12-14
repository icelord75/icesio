/*
 * File:   alarm.c
 *
 * Alarms, snooze and the hourly signal (see alarm.h).
 *
 * The RTCC hardware alarm is not used: it holds one alarm only, and the CPU
 * wakes every TICK_MS anyway. Every tick reads the RTCC; on each new minute
 * the enabled alarms are compared with the time and the weekday.
 *
 * Ringing: ALARM_RING_S seconds of "beep-beep-beep-beep, pause" (and/or the
 * backlight flashing, see SIGNAL_*), the alarm time and ALM blinking.
 *   keypad key - snooze: ring again in SNOOZE_MIN minutes (SNOOZE_TIMES times)
 *   MODE/PRGM  - stop, no snooze
 *   no press   - snooze as well, while snoozes are left
 * Hourly signal: two short beeps at hh:00 inside the chimeFrom..chimeTo window.
 *
 * Data EEPROM from EE_ALARM: magic, 5 x (hour, minute, on << 7 | days),
 * chime on, chime from, chime to, signal kind.
 */

#include <xc.h>
#include <stdbool.h>
#include <stdint.h>
#include "mcc_generated_files/memory.h"   // DATAEE_ReadByte / DATAEE_WriteByte
#include "main.h"
#include "lcd.h"
#include "rtc.h"
#include "beep.h"
#include "buttons.h"
#include "led.h"
#include "mode.h"
#include "alarm.h"

#define ALARM_RING_S        20
#define SNOOZE_MIN          5
#define SNOOZE_TIMES        3

#define EE_ALARM            0xF010
#define EE_ALARM_MAGIC      0xA7

#define RING_TICKS          (ALARM_RING_S * (1000 / TICK_MS))
#define TICKS_PER_S         (1000 / TICK_MS)
#define RING_PATTERN        0x0055u     // per second: on at ticks 0, 2, 4, 6
#define NO_SNOOZE           0xFFFFu
#define MINUTES_PER_DAY     1440u

AlarmSettings alarmSet;

static RtcTime  now;
static int8_t   lastMinute = -1;
static uint8_t  ringing;                // 1..ALARM_COUNT while ringing, 0 = quiet
static uint8_t  ringTicks;
static uint8_t  secondTick;             // 0..TICKS_PER_S-1 inside the ringing second
static uint8_t  snoozeAlarm;            // 1..ALARM_COUNT
static uint8_t  snoozesLeft;
static uint16_t snoozeAt = NO_SNOOZE;   // minute of the day
static uint8_t  chimeStep;              // 0 = quiet, else steps of the double beep
static bool     toneOn, lightOn;

/* ---------- settings ---------- */

static void Defaults(void)
{
        for (uint8_t i = 0; i < ALARM_COUNT; i++) {
                alarmSet.alarm[i].hour   = 7;
                alarmSet.alarm[i].minute = 0;
                alarmSet.alarm[i].flags  = DAYS_ALL;            // every day, off
        }
        alarmSet.chimeOn   = 0;
        alarmSet.chimeFrom = 8;
        alarmSet.chimeTo   = 22;
        alarmSet.signal    = SIGNAL_SOUND;
}

void Alarm_Init(void)
{
        uint8_t *p = (uint8_t *)&alarmSet;

        if (DATAEE_ReadByte(EE_ALARM) == EE_ALARM_MAGIC)
                for (uint8_t i = 0; i < sizeof alarmSet; i++)
                        p[i] = DATAEE_ReadByte((uint16_t)(EE_ALARM + 1 + i));

        // Anything out of range (an older layout, a blank EEPROM): defaults
        bool ok = alarmSet.chimeOn <= 1 && alarmSet.chimeFrom <= 23 && alarmSet.chimeTo <= 23
                  && alarmSet.signal < SIGNAL_KINDS && DATAEE_ReadByte(EE_ALARM) == EE_ALARM_MAGIC;
        for (uint8_t i = 0; i < ALARM_COUNT; i++) {
                const AlarmDef *a = &alarmSet.alarm[i];
                if (a->hour > 23 || a->minute > 59 || (a->flags & DAYS_ALL) == 0) ok = false;
        }
        if (!ok) Defaults();
}

void Alarm_Save(void)
{
        // Only the bytes that changed: the data EEPROM wears out
        const uint8_t *p = (const uint8_t *)&alarmSet;
        for (uint8_t i = 0; i < sizeof alarmSet; i++) {
                uint16_t addr = (uint16_t)(EE_ALARM + 1 + i);
                if (DATAEE_ReadByte(addr) != p[i]) DATAEE_WriteByte(addr, p[i]);
        }
        if (DATAEE_ReadByte(EE_ALARM) != EE_ALARM_MAGIC) DATAEE_WriteByte(EE_ALARM, EE_ALARM_MAGIC);
}

/* ---------- sound and light ---------- */

static void Tone(bool on)
{
        if (on == toneOn) return;
        if (on) Beep_Start();
        else    Beep_Stop();
        toneOn = on;
}

static void Light(bool on)
{
#ifndef ICESIO_SIM_BASIC                // no I2C in MPLAB SIM
        if (on == lightOn) return;
        if (on) {
                if (led_init()) led_set(31, 31, 31);
        } else {
                led_set(0, 0, 0);
                led_shutdown();
        }
#endif
        lightOn = on;
}

/* ---------- ringing ---------- */

static uint16_t MinuteOfDay(void)
{
        return (uint16_t)(now.hour * 60u + now.minute);
}

static void StartRing(uint8_t number)
{
        ringing = number;
        ringTicks = 0;
        secondTick = 0;
        chimeStep = 0;
}

static void StopRing(bool snooze)
{
        ringing = 0;
        Tone(false);
        Light(false);
        if (snooze && snoozesLeft) {
                snoozesLeft--;
                snoozeAt = MinuteOfDay() + SNOOZE_MIN;
                if (snoozeAt >= MINUTES_PER_DAY) snoozeAt -= MINUTES_PER_DAY;
        } else {
                snoozeAt = NO_SNOOZE;
        }
        Mode_Redraw();
}

static void DrawRinging(bool lit)
{
        const AlarmDef *a = &alarmSet.alarm[ringing - 1];
        ClearDisplay();
        LCD_Upper('A', (char)('0' + ringing));
        if (lit) {
                LCD_Put2(&Display.digit0, &Display.digit1, a->hour, true);
                LCD_Put2(&Display.digit3, &Display.digit4, a->minute, false);
                Display.sign2 = COLON;
                Display.sign1 = ALM;
        }
        DrawDisplay();
}

static bool Ring(uint8_t pressed, char key)
{
        if (pressed & (BTN_MODE | BTN_PRGM)) {
                StopRing(false);
                return true;
        }
        if (key) {
                StopRing(true);
                return true;
        }

        bool firstHalf = secondTick < TICKS_PER_S / 2;
        Tone(alarmSet.signal != SIGNAL_LIGHT && (RING_PATTERN >> secondTick) & 1);
        Light(alarmSet.signal != SIGNAL_SOUND && firstHalf);
        if (secondTick == 0 || secondTick == TICKS_PER_S / 2) DrawRinging(firstHalf);

        if (++secondTick >= TICKS_PER_S) secondTick = 0;
        if (++ringTicks >= RING_TICKS) StopRing(true);  // nobody answered: snooze
        return true;
}

/* ---------- every minute ---------- */

static bool ChimeHour(uint8_t h)
{
        if (alarmSet.chimeFrom <= alarmSet.chimeTo)
                return h >= alarmSet.chimeFrom && h <= alarmSet.chimeTo;
        return h >= alarmSet.chimeFrom || h <= alarmSet.chimeTo;   // across midnight
}

static void NewMinute(void)
{
        uint8_t dayBit = (uint8_t)(1u << (now.weekday == 0 ? 6 : now.weekday - 1));   // RTCC: 0 = Sunday

        for (uint8_t i = 0; i < ALARM_COUNT; i++) {
                const AlarmDef *a = &alarmSet.alarm[i];
                if ((a->flags & ALARM_ON) && a->hour == now.hour && a->minute == now.minute && (a->flags & dayBit)) {
                        snoozesLeft = SNOOZE_TIMES;
                        snoozeAt = NO_SNOOZE;
                        StartRing((uint8_t)(i + 1));
                        return;
                }
        }
        if (snoozeAt == MinuteOfDay()) {
                snoozeAt = NO_SNOOZE;
                StartRing(snoozeAlarm);
                return;
        }
        if (alarmSet.chimeOn && now.minute == 0 && ChimeHour(now.hour)) chimeStep = 4;
}

bool Alarm_Tick(uint8_t pressed, char key)
{
        if (Rtc_Read(&now) && (int8_t)now.minute != lastMinute) {
                bool first = lastMinute < 0;
                lastMinute = (int8_t)now.minute;
                if (!first) NewMinute();
        }

        if (ringing) {
                snoozeAlarm = ringing;
                return Ring(pressed, key);
        }

        if (chimeStep) {                        // on, off, on, off: two short beeps
                Tone(chimeStep == 4 || chimeStep == 2);
                chimeStep--;
        }
        return false;
}

bool Alarm_AnyOn(void)
{
        for (uint8_t i = 0; i < ALARM_COUNT; i++)
                if (alarmSet.alarm[i].flags & ALARM_ON) return true;
        return false;
}

bool Alarm_Snoozed(void)
{
        return snoozeAt != NO_SNOOZE;
}

bool Alarm_Ringing(void)
{
        return ringing != 0;
}

bool Alarm_SoundOn(void)
{
        return toneOn;
}
