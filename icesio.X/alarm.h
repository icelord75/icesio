/*
 * File:   alarm.h
 *
 * Alarms, snooze and the hourly signal (the engine; the screens are in
 * alarmui.c). Settings live in the PIC data EEPROM.
 */

#ifndef ALARM_H
#define ALARM_H

#include <stdbool.h>
#include <stdint.h>

#define ALARM_COUNT     5

/* Days: bit 0 = Monday ... bit 6 = Sunday */
#define DAYS_ALL        0x7F
#define DAYS_WORK       0x1F
#define DAYS_WEEKEND    0x60

/* How an alarm signals */
#define SIGNAL_SOUND    0
#define SIGNAL_BOTH     1       // sound and the backlight flashing
#define SIGNAL_LIGHT    2
#define SIGNAL_KINDS    3

#define ALARM_ON        0x80            // in AlarmDef.flags, with the days in bits 0..6

/* Byte for byte the layout in the data EEPROM (after a magic byte), so
   loading and saving are plain copies */
typedef struct {
        uint8_t hour, minute, flags;    // flags: ALARM_ON | days
} AlarmDef;

typedef struct {
        AlarmDef alarm[ALARM_COUNT];
        uint8_t  chimeOn;               // hourly signal, 0 / 1
        uint8_t  chimeFrom, chimeTo;    // hours, inclusive; from > to wraps midnight
        uint8_t  signal;                // SIGNAL_SOUND / BOTH / LIGHT
} AlarmSettings;

extern AlarmSettings alarmSet;          // edited by alarmui.c, then Alarm_Save()

void Alarm_Init(void);                  // load the settings from EEPROM
void Alarm_Save(void);                  // write the bytes that changed

/* Call once per TICK_MS before the screens. While an alarm rings it owns the
   screen and the input: returns true, and the caller skips Mode_Tick().
   A keypad key snoozes (5 min, up to 3 times), MODE / PRGM stop it. */
bool Alarm_Tick(uint8_t pressed, char key);

bool Alarm_AnyOn(void);                 // ALM sign
bool Alarm_Snoozed(void);               // ALM sign blinks
bool Alarm_Ringing(void);
bool Alarm_SoundOn(void);               // a tone is playing: no full Sleep

#endif  /* ALARM_H */
