/*
 * File:   backlight.h
 *
 * RGB backlight through the NCP5623C: lit on a key press, off (and the
 * driver shut down) BACKLIGHT_S seconds after the last key is released.
 */

#ifndef BACKLIGHT_H
#define BACKLIGHT_H

#include <stdbool.h>

void Backlight_Init(void);
/* Call once per TICK_MS; active = a button or key is pressed or held */
void Backlight_Tick(bool active);
bool Backlight_IsOn(void);

#endif  /* BACKLIGHT_H */
