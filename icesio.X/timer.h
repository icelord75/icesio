/*
 * File:   timer.h
 *
 * Three countdown timers (the engine; the screens are in timerui.c). Each has
 * its own duration, repeat, sound rhythm and backlight colour. They count in
 * the background, on whole RTCC seconds (see stopwatch.h).
 */

#ifndef TIMER_H
#define TIMER_H

#include <stdbool.h>
#include <stdint.h>

#define TIMER_COUNT     3
#define TIMER_SOUNDS    4       // rhythms 1..4, 0 = silent
#define TIMER_COLORS    7       // colours 1..7, 0 = no light

/* TimerDef.flags */
#define TIMER_REPEAT    0x80
#define TIMER_SOUND     0x07    // bits 0..2
#define TIMER_COLOR     0x70    // bits 4..6
#define TIMER_COLOR_S   4

/* Byte for byte the layout in the data EEPROM (after a magic byte) */
typedef struct {
        uint8_t hour, minute, second, flags;
} TimerDef;

extern TimerDef timerSet[TIMER_COUNT];  // edited by timerui.c, then Timer_Save()

void Timer_Init(void);                  // load the settings from EEPROM
void Timer_Save(void);                  // write the bytes that changed

/* Call once per TICK_MS after Stopwatch_Count(), with its result */
void Timer_Count(bool newSecond);

/* Call after Alarm_Tick() when no alarm rings. While a timer rings it owns
   the screen and the input: returns true, and the caller skips Mode_Tick().
   Any key or button stops it. */
bool Timer_Tick(uint8_t pressed, char key);

void Timer_StartStop(uint8_t n);        // run / pause
void Timer_Reset(uint8_t n);            // back to the set duration, stopped
bool Timer_Running(uint8_t n);
void Timer_Left(uint8_t n, uint8_t hms[3]);     // time left: hour, minute, second

/* One second of a sound and a colour, for choosing them in the settings */
void Timer_Preview(uint8_t sound, uint8_t color);

uint8_t Timer_Ringing(void);              // the timer ringing, 1..TIMER_COUNT, 0 = quiet
bool Timer_SoundOn(void);               // a tone is playing: no full Sleep

#endif  /* TIMER_H */
