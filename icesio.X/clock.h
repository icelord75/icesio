/*
 * File:   clock.h
 *
 * Timekeeping screen and time setting with the PRGM / MODE buttons.
 */

#ifndef CLOCK_H
#define CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/* Loads the rate correction; call after Buttons_Init() / Keypad_Init() */
void Clock_Init(void);
/* The time screen is shown (mode.c) */
void Clock_Enter(void);
/* Call once per TICK_MS with the polled buttons / key: updates the display */
void Clock_Tick(uint8_t pressed, char key);
/* Every tick, on any screen, before Stopwatch_Count(): the rate correction
   (moves the RTCC seconds by one now and then) */
void Clock_Count(void);
/* Hour of the day into digits 0-1, 24- or 12-hour with AM / PM as set;
   hide - leave the digits dark (blinking field), the sign still shows */
void Clock_PutHour(uint8_t hour, bool hide);
/* true while the time setting mode is active */
bool Clock_IsSetting(void);

#endif  /* CLOCK_H */
