/*
 * File:   beep.h
 *
 * Piezo buzzer of the CASIO 3208 module, driven by PWM3 through T1.
 */

#ifndef BEEP_H
#define BEEP_H

#include <stdbool.h>

void Beep_Init(void);
void Beep_Start(void);
void Beep_Stop(void);
/* Tone on / off for a signal that sets it every tick (alarm, chime, timers).
   The state is kept here, so a click or another signal in between can't
   leave it wrong. */
void Beep_Tone(bool on);
bool Beep_IsOn(void);           // a tone is playing: Fosc must run (Idle, not Sleep)
/* Short key click, blocks for BEEP_CLICK_MS */
void Beep_Click(void);
/* Long beep for a rejected input, blocks for BEEP_ERROR_MS */
void Beep_Error(void);

#endif  /* BEEP_H */
