/*
 * File:   rtc.c
 *
 * RTCC register access (see rtc.h). The 7 time registers YEAR..SECONDS are
 * consecutive (0xC10..0xC16) and hold BCD; they are walked with a pointer.
 * RTCC_Initialize() from MCC still sets the clock source and the first
 * time at power-up.
 */

#include <xc.h>
#include "rtc.h"

static uint8_t FromBcd(uint8_t bcd)
{
        return (uint8_t)((bcd >> 4) * 10 + (bcd & 0x0F));
}

static uint8_t ToBcd(uint8_t value)
{
        uint8_t tens = 0;
        while (value >= 10) {           // no division: value is 0..99
                value -= 10;
                tens += 0x10;
        }
        return (uint8_t)(tens | value);
}

bool Rtc_Read(RtcTime *t)
{
        if (RTCCONbits.RTCSYNC) return false;
        volatile uint8_t *reg = &YEAR;
        uint8_t *out = &t->year;
        for (uint8_t i = 0; i < sizeof(RtcTime); i++)
                out[i] = FromBcd(reg[i]);
        return true;
}

void Rtc_Write(const RtcTime *t)
{
        volatile uint8_t *reg = &YEAR;
        const uint8_t *in = &t->year;

        RTCCONbits.RTCWREN = 1;
        RTCCONbits.RTCEN = 0;
        for (uint8_t i = 0; i < sizeof(RtcTime); i++)
                reg[i] = ToBcd(in[i]);
        RTCCONbits.RTCEN = 1;
        while (!RTCCONbits.RTCEN);      // really running before the write lock goes back on
        RTCCONbits.RTCWREN = 0;
}

void Rtc_SetSeconds(uint8_t second)
{
        RTCCONbits.RTCWREN = 1;
        SECONDS = ToBcd(second);
        RTCCONbits.RTCWREN = 0;
}
