/*
 * File:   timer.c
 *
 * Countdown timers (see timer.h).
 *
 * Counting: one step per RTCC second. A timer started in the second half of
 * an RTCC second skips the first change, so a run is its duration +-0.5 s.
 * At zero the timer rings (one at a time, after any alarm), then starts over
 * if it repeats, or goes back to its duration and stops.
 *
 * Ringing: TIMER_RING_S seconds of the timer's rhythm and its colour flashing,
 * "t1".."t3" and "End" blinking. Any key or button stops it.
 *
 * Data EEPROM from EE_TIMER: magic, 3 x (hour, minute, second, flags).
 */

#include <xc.h>
#include <stdbool.h>
#include <stdint.h>
#include "mcc_generated_files/memory.h"   // DATAEE_ReadByte / DATAEE_WriteByte
#include "main.h"
#include "lcd.h"
#include "beep.h"
#include "led.h"
#include "mode.h"
#include "stopwatch.h"
#include "timer.h"

#define TIMER_RING_S        10
#define EE_TIMER            0xF030
#define EE_TIMER_MAGIC      0xB3

#define TICKS_PER_S         (1000 / TICK_MS)
#define RING_TICKS          (TIMER_RING_S * TICKS_PER_S)
#define LED_LEVEL           31

/* Rhythms, one bit per tick of a second (bit 0 first) */
static const uint16_t rhythm[TIMER_SOUNDS + 1] = {
        0x0000,         // silent
        0x0005,         // two short
        0x0015,         // three short
        0x001F,         // one long
        0x0333,         // trill: pairs
};

/* Colours: red, green, blue bits */
static const uint8_t colorRgb[TIMER_COLORS + 1] = {
        0, 0x4, 0x2, 0x1, 0x6, 0x3, 0x5, 0x7    // off R G B Y(RG) C(GB) M(RB) W
};

TimerDef timerSet[TIMER_COUNT];

static uint8_t  left[TIMER_COUNT][3];   // hour, minute, second
static uint8_t  run;                    // bit n: timer n runs
static uint8_t  skip;                   // bit n: ignore the next RTCC second
static uint8_t  due;                    // bit n: reached zero, waits to ring
static uint8_t  ringing;                // 1..TIMER_COUNT, 0 = quiet
static uint8_t  ringTicks, secondTick;
static uint8_t  previewTicks, previewSound, previewColor;
static bool     toneOn;
static uint8_t  lightRgb;

/* ---------- settings ---------- */

static void Defaults(void)
{
        static const TimerDef def[TIMER_COUNT] = {
                { 0, 3, 0,  1 | (1 << TIMER_COLOR_S) },         // 3 min, rhythm 1, red
                { 0, 10, 0, 2 | (2 << TIMER_COLOR_S) },         // 10 min, rhythm 2, green
                { 1, 0, 0,  3 | (3 << TIMER_COLOR_S) },         // 1 h, rhythm 3, blue
        };
        for (uint8_t i = 0; i < TIMER_COUNT; i++) timerSet[i] = def[i];
}

static bool Valid(const TimerDef *t)
{
        return t->hour <= 23 && t->minute <= 59 && t->second <= 59
               && (t->flags & TIMER_SOUND) <= TIMER_SOUNDS && !(t->flags & 0x08);
}

void Timer_Init(void)
{
        uint8_t *p = (uint8_t *)timerSet;
        bool ok = DATAEE_ReadByte(EE_TIMER) == EE_TIMER_MAGIC;

        if (ok)
                for (uint8_t i = 0; i < sizeof timerSet; i++)
                        p[i] = DATAEE_ReadByte((uint16_t)(EE_TIMER + 1 + i));
        for (uint8_t i = 0; i < TIMER_COUNT; i++)
                if (!Valid(&timerSet[i])) ok = false;
        if (!ok) Defaults();
        for (uint8_t i = 0; i < TIMER_COUNT; i++) Timer_Reset(i);
}

void Timer_Save(void)
{
        const uint8_t *p = (const uint8_t *)timerSet;
        for (uint8_t i = 0; i < sizeof timerSet; i++) {
                uint16_t addr = (uint16_t)(EE_TIMER + 1 + i);
                if (DATAEE_ReadByte(addr) != p[i]) DATAEE_WriteByte(addr, p[i]);
        }
        if (DATAEE_ReadByte(EE_TIMER) != EE_TIMER_MAGIC) DATAEE_WriteByte(EE_TIMER, EE_TIMER_MAGIC);
}

/* ---------- running ---------- */

void Timer_Reset(uint8_t n)
{
        uint8_t bit = (uint8_t)(1u << n);
        run  &= (uint8_t)~bit;
        due  &= (uint8_t)~bit;
        left[n][0] = timerSet[n].hour;
        left[n][1] = timerSet[n].minute;
        left[n][2] = timerSet[n].second;
}

void Timer_StartStop(uint8_t n)
{
        uint8_t bit = (uint8_t)(1u << n);
        if (run & bit) {
                run &= (uint8_t)~bit;
                return;
        }
        if (!(left[n][0] | left[n][1] | left[n][2])) {
                Beep_Error();                   // 00:00 00: nothing to count
                return;
        }
        run |= bit;
        if (secondTicks >= TICKS_PER_S / 2) skip |= bit;
        else skip &= (uint8_t)~bit;
}

bool Timer_Running(uint8_t n)
{
        return (run >> n) & 1;
}

void Timer_Left(uint8_t n, uint8_t hms[3])
{
        hms[0] = left[n][0];
        hms[1] = left[n][1];
        hms[2] = left[n][2];
}

/* One second off; true at zero */
static bool CountDown(uint8_t *t)
{
        if (t[2]) t[2]--;
        else {
                t[2] = 59;
                if (t[1]) t[1]--;
                else {
                        t[1] = 59;
                        t[0]--;
                }
        }
        return !(t[0] | t[1] | t[2]);
}

void Timer_Count(bool newSecond)
{
        if (!newSecond) return;
        for (uint8_t n = 0; n < TIMER_COUNT; n++) {
                uint8_t bit = (uint8_t)(1u << n);
                if (!(run & bit)) continue;
                if (skip & bit) {
                        skip &= (uint8_t)~bit;
                        continue;
                }
                if (!CountDown(left[n])) continue;
                due |= bit;
                if (timerSet[n].flags & TIMER_REPEAT) {         // the next round, at once
                        left[n][0] = timerSet[n].hour;
                        left[n][1] = timerSet[n].minute;
                        left[n][2] = timerSet[n].second;
                } else {
                        Timer_Reset(n);
                        due |= bit;
                }
        }
}

/* ---------- sound and light ---------- */

static void Tone(bool on)
{
        if (on == toneOn) return;
        if (on) Beep_Start();
        else    Beep_Stop();
        toneOn = on;
}

static void Light(uint8_t color)
{
        uint8_t rgb = colorRgb[color];
        if (rgb == lightRgb) return;
#ifndef ICESIO_SIM_BASIC                // no I2C in MPLAB SIM
        if (rgb) {
                if (!lightRgb) led_init();
                led_set((rgb & 4) ? LED_LEVEL : 0, (rgb & 2) ? LED_LEVEL : 0, (rgb & 1) ? LED_LEVEL : 0);
        } else {
                led_set(0, 0, 0);
                led_shutdown();
        }
#endif
        lightRgb = rgb;
}

/* The tick of a second: rhythm and colour (on in the first half) */
static void Signal(uint8_t sound, uint8_t color)
{
        Tone((rhythm[sound] >> secondTick) & 1);
        Light(secondTick < TICKS_PER_S / 2 ? color : 0);
        if (++secondTick >= TICKS_PER_S) secondTick = 0;
}

static void Quiet(void)
{
        Tone(false);
        Light(0);
}

void Timer_Preview(uint8_t sound, uint8_t color)
{
        previewSound = sound;
        previewColor = color;
        previewTicks = TICKS_PER_S;
        secondTick = 0;
}

/* ---------- ringing ---------- */

static void DrawRinging(bool lit)
{
        ClearDisplay();
        if (lit) {
                LCD_Upper('t', (char)('0' + ringing));
                DisplayPrint("  End   ");
        }
        DrawDisplay();
}

static void StopRing(void)
{
        ringing = 0;
        Quiet();
        Mode_Redraw();
}

bool Timer_Tick(uint8_t pressed, char key)
{
        if (!ringing && due) {
                uint8_t n = 0;
                while (!((due >> n) & 1)) n++;
                due &= (uint8_t)~(1u << n);
                ringing = (uint8_t)(n + 1);
                ringTicks = 0;
                secondTick = 0;
                previewTicks = 0;
        }

        if (!ringing) {
                if (previewTicks) {
                        Signal(previewSound, previewColor);
                        if (--previewTicks == 0) Quiet();
                }
                return false;
        }

        if (pressed || key) {
                StopRing();
                return true;
        }
        uint8_t flags = timerSet[ringing - 1].flags;
        bool firstHalf = secondTick < TICKS_PER_S / 2;
        if (secondTick == 0 || secondTick == TICKS_PER_S / 2) DrawRinging(firstHalf);
        Signal(flags & TIMER_SOUND, (flags & TIMER_COLOR) >> TIMER_COLOR_S);
        if (++ringTicks >= RING_TICKS) StopRing();
        return true;
}

uint8_t Timer_Ringing(void)
{
        return ringing;
}

bool Timer_SoundOn(void)
{
        return toneOn;
}
