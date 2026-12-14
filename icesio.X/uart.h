/*
 * File:   uart.h
 *
 * Debug UART (see debug.h). Use the DBG_ macros, not these functions.
 */

#ifndef UART_H
#define UART_H

#include <stdint.h>

/* DEBUG builds: switch the EUSART2 transmitter on.
   Normal builds: switch EUSART2 off completely and free RG1 for the keypad. */
void Uart_Init(void);

/* Only in DEBUG builds */
void print(const char *string);
void print_dec(int32_t value);      /* signed decimal */
void print_hex(uint8_t value);      /* two hex digits */

#endif  /* UART_H */
