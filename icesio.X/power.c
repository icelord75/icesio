/*
 * File:   power.c
 *
 * Main loop tick with the CPU asleep in between.
 *
 * Timer0 counts LFINTOSC (31 kHz) asynchronously, so it keeps running in
 * Sleep and its overflow wakes the CPU every TICK_MS. Everything that has
 * to live through Sleep already runs from LFINTOSC / MFINTOSC:
 *   - LCD: clock LFINTOSC, SLPEN = 0 (keeps driving the glass in Sleep)
 *   - RTCC: clock MFINTOSC
 * HFINTOSC (Fosc) stops in Sleep and restarts on wake-up within microseconds.
 *
 * The CPU is awake for a few ms per tick (key scan, display update), so the
 * average current drops from the run current at Fosc = 1 MHz to roughly
 * the Sleep current of the LCD + RTCC.
 *
 * Timer0 has no handler in the MCC interrupt manager, so its interrupt is
 * never enabled while GIE is set: Sleep runs with GIE = 0 and the wake-up
 * does not vector. Other enabled interrupts (keypad IOC on RC0/RC1, RTCC)
 * may also wake the CPU early: their ISR is let run, then the CPU goes back
 * to sleep until the tick.
 */

#include <xc.h>
#include <stdint.h>
#include "mcc_generated_files/mcc.h"
#include "main.h"
#include "debug.h"
#include "power.h"
#include "alarm.h"
#include "timer.h"

/* LFINTOSC 31 kHz / 16 = 1937.5 Hz; period = TMR0H + 1 counts */
#define T0_PRESCALE_LOG2    4                                   // 1:16
#define T0_RATE_HZ          (31000UL >> T0_PRESCALE_LOG2)
#define T0_PERIOD           ((T0_RATE_HZ * TICK_MS + 500) / 1000)   // 194 for 100 ms

#if T0_PERIOD < 2 || T0_PERIOD > 256
#error "TICK_MS out of range for Timer0 at this prescaler"
#endif

void Power_DisableUnusedModules(void)
{
        /* Kept on: SYSC (clock to all peripherals - never switch it off),
           IOC (keypad wake-up), NVM (data EEPROM), FVR (left alone: it is
           already off - FVRCON is never written, FVREN = 0 after reset - and
           the LCD runs from the charge pump, LCDVSRC = 0110, which does not
           use the FVR (only LCDVSRC = 0011 does, Microchip TB3205), so
           FVRMD would save nothing),
           TMR0 (sleep tick), TMR2 + PWM3 (buzzer), RTCC, MSSP1 (I2C),
           LCD. EUSART2 is switched off by Uart_Init() outside DEBUG. */
        PMD0bits.ACTMD   = 1;           // active clock tuning
        PMD1bits.TMR1MD  = 1;
        PMD1bits.TMR4MD  = 1;
        PMD2bits.ZCDMD   = 1;           // zero-cross detector
        PMD2bits.CMP1MD  = 1;
        PMD2bits.CMP2MD  = 1;
        PMD2bits.ADCMD   = 1;
        PMD2bits.DACMD   = 1;
        PMD3bits.CCP1MD  = 1;
        PMD3bits.CCP2MD  = 1;
        PMD3bits.CCP4MD  = 1;           // PWM4
        PMD4bits.CWG1MD  = 1;
        PMD4bits.UART1MD = 1;           // EUSART1
        PMD5bits.CLC1MD  = 1;
        PMD5bits.CLC2MD  = 1;
        PMD5bits.CLC3MD  = 1;
        PMD5bits.CLC4MD  = 1;
        PMD5bits.SMT1MD  = 1;
}

void Power_Init(void)
{
        PIE0bits.TMR0IE = 0;
        T0CON0bits.T0EN = 0;

        T0CON1bits.T0CS    = 0b100;     // LFINTOSC
        T0CON1bits.T0ASYNC = 1;         // not synchronised to Fosc: runs in Sleep
        T0CON1bits.T0CKPS  = T0_PRESCALE_LOG2;
        T0CON0bits.T016BIT = 0;         // 8-bit, TMR0H is the period
        T0CON0bits.T0OUTPS = 0;         // postscaler 1:1
        TMR0H = (uint8_t)(T0_PERIOD - 1);
        TMR0L = 0;
        PIR0bits.TMR0IF = 0;

        CPUDOZEbits.IDLEN = 0;          // SLEEP is full Sleep, not Idle

        T0CON0bits.T0EN = 1;
}

void Power_WaitTick(void)
{
#ifdef DEBUG
        while (!TX2STAbits.TRMT);       // let the UART finish: Fosc stops in Sleep
#endif
        uint8_t gie = INTCONbits.GIE;

        // A tone (TMR2 + PWM3) needs Fosc: Idle keeps it running, Sleep stops it
        CPUDOZEbits.IDLEN = (Alarm_SoundOn() || Timer_SoundOn()) ? 1 : 0;

        INTCONbits.GIE = 0;
        PIE0bits.TMR0IE = 1;            // wake-up source (no ISR: GIE is off)
        while (!PIR0bits.TMR0IF) {
                SLEEP();
                NOP();
                if (gie) {              // woken early by another interrupt:
                        INTCONbits.GIE = 1;     // let its ISR clear the flag,
                        NOP();                  // or Sleep would return at once
                        INTCONbits.GIE = 0;
                }
        }
        PIR0bits.TMR0IF = 0;
        PIE0bits.TMR0IE = 0;
        INTCONbits.GIE = gie;           // pending IOC / RTCC interrupts run now
}
