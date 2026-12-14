/*
 * File:   uart.c
 *
 * EUSART2 (TX on RG1, 19200 bps) is used only for debug output (debug.h).
 * MCC still initialises it in SYSTEM_Initialize(); Uart_Init() then either
 * enables the transmitter (DEBUG) or shuts the module down.
 */

#include <xc.h>
#include "debug.h"
#include "uart.h"

#ifdef DEBUG
#include "mcc_generated_files/eusart2.h"

void Uart_Init(void){
    TX2STAbits.TXEN = 1;        // MCC leaves the transmitter off
}

void print(const char *string){
    while (*string)
        EUSART2_Write((uint8_t)*string++);
}

void print_dec(int32_t value){
    char digits[11];
    uint8_t n = 0;
    uint32_t v = (uint32_t)value;

    if (value < 0) {
        EUSART2_Write('-');
        v = 0u - v;
    }
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        EUSART2_Write((uint8_t)digits[--n]);
}

void print_hex(uint8_t value){
    static const char hex[] = "0123456789ABCDEF";
    EUSART2_Write((uint8_t)hex[value >> 4]);
    EUSART2_Write((uint8_t)hex[value & 15]);
}

#else

void Uart_Init(void){
    TX2STAbits.TXEN = 0;
    RC2STAbits.SPEN = 0;        // pins back to I/O
    RG1PPS = 0x00;              // RG1 driven by LATG1 (keypad row K2)
    PMD4bits.UART2MD = 1;       // module clock off
}

#endif
