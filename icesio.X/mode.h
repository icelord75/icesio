/*
 * File:   mode.h
 *
 * Screens (modes) of the watch, switched with the MODE button like on the
 * original CASIO: time -> ... -> back to time.
 *
 * Each mode gets the button and key events of every TICK_MS tick. While a
 * mode is busy (time setting, a running edit...), MODE is passed to it
 * instead of switching screens.
 */

#ifndef MODE_H
#define MODE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
        /* Called when the mode is shown. Draws the screen. */
        void (*enter)(void);
        /* Called every TICK_MS while the mode is shown.
           pressed: Buttons_Poll() events, key: Keypad_Poll() key or 0 */
        void (*tick)(uint8_t pressed, char key);
        /* true while MODE belongs to the mode (NULL: never busy) */
        bool (*busy)(void);
        /* go back to the time screen after MODE_RETURN_S without a press */
        bool autoReturn;
} ModeDef;

void Mode_Init(void);
/* Draw the current screen again (after an alarm took the display) */
void Mode_Redraw(void);
/* Call once per TICK_MS with the polled input */
void Mode_Tick(uint8_t pressed, char key);

#endif  /* MODE_H */
