/*
 * File:   rtc.h
 *
 * Direct access to the PIC16F19197 RTCC registers, replacing the MCC
 * RTCC_TimeGet() / RTCC_TimeSet(): those went through struct tm (int fields)
 * and converted every BCD byte to decimal digits and back with divisions,
 * which cost ~480 words. Here a time is 7 bytes in binary.
 */

#ifndef RTC_H
#define RTC_H

#include <stdbool.h>
#include <stdint.h>

/* Same order as the RTCC registers YEAR..SECONDS. Binary, not BCD:
   year 0..99 (2000..2099), month 1..12, weekday 0..6 (0 = Sunday),
   day 1..31, hour 0..23, minute and second 0..59. */
typedef struct {
        uint8_t year, month, weekday, day, hour, minute, second;
} RtcTime;

/* false while the RTCC is updating its registers (RTCSYNC): try again later */
bool Rtc_Read(RtcTime *t);
/* Stops the RTCC, writes all fields, restarts it. weekday is taken as given. */
void Rtc_Write(const RtcTime *t);
/* Sets only the seconds without stopping the RTCC (rate correction) */
void Rtc_SetSeconds(uint8_t second);

#endif  /* RTC_H */
