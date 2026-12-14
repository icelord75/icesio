/*
 * File:   app.h
 *
 * One main-loop tick of the watch: input, key click, backlight and the
 * current screen. main.c calls it every TICK_MS; the emulator's C model
 * calls the same function, so it always tests the code that ships.
 */

#ifndef APP_H
#define APP_H

void App_Tick(void);

#endif  /* APP_H */
