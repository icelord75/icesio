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
/* true while the time setting mode is active */
bool Clock_IsSetting(void);

#endif  /* CLOCK_H */
