/*
 * File:   alarmui.h
 *
 * Alarm screens (a mode of mode.c), see alarmui.c.
 */

#ifndef ALARMUI_H
#define ALARMUI_H

#include <stdbool.h>
#include <stdint.h>

void AlarmUi_Enter(void);
void AlarmUi_Tick(uint8_t pressed, char key);
bool AlarmUi_IsSetting(void);

#endif  /* ALARMUI_H */
