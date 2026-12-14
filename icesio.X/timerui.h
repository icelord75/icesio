/*
 * File:   timerui.h
 *
 * Timer screens (a row of modes[]), see timerui.c.
 */

#ifndef TIMERUI_H
#define TIMERUI_H

#include <stdbool.h>
#include <stdint.h>

void TimerUi_Enter(void);
void TimerUi_Tick(uint8_t pressed, char key);
bool TimerUi_IsSetting(void);

#endif  /* TIMERUI_H */
