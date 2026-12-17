/*
 * File:   stopwatch.c
 *
 * Stopwatch, one MODE press after the alarm screens (see stopwatch.h).
 *
 *   " 0:01.23.4"   hours : minutes . seconds . tenths, "St" on top
 *
 *   =   start / stop
 *   .   running: split - the reading stops, the stopwatch runs on, the lap
 *       number on top; again: back to the running time
 *   +   while a split is shown: split (from the start) / lap (this lap, "L")
 *   -   stopped: reset
 *
 * Accuracy. The main tick comes from LFINTOSC, which is off by a few per cent,
 * so counting ticks alone would drift by tens of seconds an hour. Whole
 * seconds come from the RTCC instead (the watch's own accuracy, with the rate
 * correction); the tick only counts tenths inside the RTCC second.
 *   The reading is seconds + (secondTicks - startTick) mod 10: startTick is
 * where in the RTCC second the stopwatch was started, so the tenths run on
 * from the start press and the seconds step when they wrap, one RTCC second
 * after the previous step.
 *   When the rate correction moves the RTCC seconds, the stopwatch and the
 * timers follow it: a second skipped forward counts, one moved back does not.
 */

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "lcd.h"
#include "rtc.h"
#include "beep.h"
#include "stopwatch.h"

#define TICKS_PER_S     (1000 / TICK_MS)
#define MAX_HOURS       99
#define MAX_LAPS        99

uint8_t secondTicks;

static uint8_t  offset;                     // phase carried across manual RTCC writes
static bool     advanced;                   // already counted this RTCC second early
static int8_t   lastSecond = -1;
static uint8_t  owed;                       // RTCC moved back by the rate correction: seconds not to count
static bool     running;
static uint8_t  hours, minutes, seconds;   // whole seconds counted
static uint8_t  tenths;                     // shown while stopped
static uint8_t  startTick;                  // secondTicks at the tenth 0
static bool     stepDue;                    // the RTCC second changed, the seconds still due
static uint8_t  lapNo;                      // splits taken since the reset
static bool     splitShown, showLap;
static uint32_t splitAt, lastSplitAt;       // tenths
static uint8_t  shown[4];                   // split or lap on display: h, m, s, tenths

/* ---------- counting ---------- */

static uint8_t RunningTenths(void)
{
        return (uint8_t)(secondTicks >= startTick ? secondTicks - startTick
                                                  : secondTicks + TICKS_PER_S - startTick);
}

static void StepSecond(void)
{
        stepDue = false;
        if (++seconds < 60) return;
        seconds = 0;
        if (++minutes < 60) return;
        minutes = 0;
        if (++hours <= MAX_HOURS) return;
        hours = MAX_HOURS;                      // 99:59:59.9 is the end
        minutes = seconds = 59;
        tenths = 9;
        running = false;
}

void Stopwatch_ClockSet(uint8_t second)
{
        // Rtc_Write restarts the divider. Keep the fraction already elapsed
        // and ignore the change in wall time, including a write of the same SS.
        lastSecond = (int8_t)second;
        offset = secondTicks;
        advanced = false;
        owed = 0;
}

uint8_t Stopwatch_Count(void)
{
        RtcTime t;
        uint8_t steps = 0;

        if (Rtc_Read(&t) && (int8_t)t.second != lastSecond) {
                if (lastSecond >= 0) {
                        int8_t d = (int8_t)t.second - lastSecond;
                        if (d < 0) d += 60;
                        // +1: a second; +2: the rate correction moved the seconds
                        // on (or a tick was late); -1: moved back, the next second
                        // is owed. Anything else is a new time set by hand: one step.
                        if (d == 59)     owed++;
                        else if (d == 2) steps = 2;
                        else             steps = 1;
                        while (steps && owed) {
                                steps--;
                                owed--;
                        }
                }
                lastSecond = (int8_t)t.second;
                if (advanced) {
                        if (steps) steps--;
                        else owed++;
                }
                advanced = false;
                secondTicks = offset;
        } else if (advanced) {
                // A fast tick can reach the next RTCC edge early. Wait there.
                if (secondTicks + 1 < offset) secondTicks++;
        } else if (secondTicks < TICKS_PER_S - 1) {
                secondTicks++;
        } else if (offset) {
                // The elapsed second ends before the next RTCC edge.
                secondTicks = 0;
                advanced = true;
                if (owed) owed--;
                else steps = 1;
        }

        if (running && steps) {
                if (stepDue) StepSecond();              // slow tick: last step not reached yet
                for (uint8_t i = 1; i < steps; i++) StepSecond();      // the correction's extra second
                stepDue = true;
        }
        if (running && stepDue && secondTicks >= startTick) StepSecond();
        return steps;
}

static uint8_t Tenths(void)
{
        return running ? RunningTenths() : tenths;
}

static uint32_t Total(void)
{
        uint16_t m = (uint16_t)(hours * 60u + minutes);
        return ((uint32_t)m * 60u + seconds) * 10u + Tenths();
}

/* ---------- drawing ---------- */

static void Put(uint8_t h, uint8_t m, uint8_t s, uint8_t t)
{
        LCD_Put2(&Display.digit0, &Display.digit1, h, true);
        LCD_Put2(&Display.digit3, &Display.digit4, m, false);
        LCD_Put2(&Display.digit5, &Display.digit6, s, false);
        Display.digit4 |= DP;
        Display.digit6 |= DP;
        Display.digit7 = numfont[t];
        Display.sign2 = COLON;
}

static void Render(void)
{
        ClearDisplay();
        if (splitShown) {
                Put(shown[0], shown[1], shown[2], shown[3]);
                LCD_Put2(&Display.digit9, &Display.digit10, lapNo, false);
                if (showLap) Display.digit2 = ASCII['L' - 32];
        } else {
                Put(hours, minutes, seconds, Tenths());
                LCD_Upper('S', 't');
        }
        DrawDisplay();
}

/* ---------- keys ---------- */

static void StartStop(void)
{
        if (running) {
                tenths = RunningTenths();
                running = false;
                return;
        }
        if (hours == MAX_HOURS && minutes == 59 && seconds == 59 && tenths == 9) {
                Beep_Error();                   // full: reset first
                return;
        }
        // Go on from the shown tenth: the tenth 0 sits at startTick
        startTick = (uint8_t)(secondTicks >= tenths ? secondTicks - tenths
                                                    : secondTicks + TICKS_PER_S - tenths);
        stepDue = secondTicks < startTick;      // the wrap comes later in this RTCC second
        running = true;
}

/* Split or lap into shown[]: the divisions run once per press, not per tick */
static void Show(void)
{
        uint32_t v = showLap ? splitAt - lastSplitAt : splitAt;
        shown[3] = (uint8_t)(v % 10u);
        v /= 10u;
        shown[2] = (uint8_t)(v % 60u);
        v /= 60u;
        shown[1] = (uint8_t)(v % 60u);
        shown[0] = (uint8_t)(v / 60u);
}

static void Split(void)
{
        if (splitShown) {                       // back to the running time
                splitShown = false;
                return;
        }
        if (!running) {
                Beep_Error();
                return;
        }
        lastSplitAt = splitAt;
        splitAt = Total();
        if (lapNo < MAX_LAPS) lapNo++;
        splitShown = true;
        showLap = false;
        Show();
}

static void Reset(void)
{
        if (running) {
                Beep_Error();
                return;
        }
        hours = minutes = seconds = tenths = 0;
        lapNo = 0;
        splitShown = false;
        splitAt = lastSplitAt = 0;
}

void Stopwatch_Enter(void)
{
        Render();
}

void Stopwatch_Tick(uint8_t pressed, char key)
{
        (void)pressed;
        if (key == '=')         StartStop();
        else if (key == '.')    Split();
        else if (key == '+' && splitShown) {
                showLap = !showLap;
                Show();
        }
        else if (key == '-')    Reset();
        Render();                               // every tick: the tenths run
}
