/*
 * File:   stopwatch.h
 *
 * Stopwatch with split and lap, 1/10 s, up to 99:59:59.9, and the time base
 * it shares with the timers: whole seconds from the RTCC, tenths from the
 * main tick inside the current RTCC second.
 */

#ifndef STOPWATCH_H
#define STOPWATCH_H

#include <stdbool.h>
#include <stdint.h>

/* Full RTCC writes restart its fractional second. Preserve elapsed time. */
void Stopwatch_ClockSet(uint8_t second);

/* Phase of the shared elapsed second, 0..9 */
extern uint8_t secondTicks;

/* Call once per TICK_MS before the screens, after Clock_Count(): reads the
   RTCC and runs the stopwatch. Returns the seconds to count on this tick:
   usually 0 or 1; 2 or 0 where the rate correction moved the RTCC seconds. */
uint8_t Stopwatch_Count(void);

/* Screen (a row of modes[]) */
void Stopwatch_Enter(void);
void Stopwatch_Tick(uint8_t pressed, char key);

#endif  /* STOPWATCH_H */
