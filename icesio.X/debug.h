/*
 * File:   debug.h
 *
 * Minimal debug output on the UART (EUSART2 TX, 19200 bps, pin RG1):
 * strings, decimal and hex numbers. No printf: ~1400 words less in DEBUG builds.
 *
 * Off by default: the macros compile to nothing, so the strings and the
 * UART code take no program memory.
 *
 * To enable, uncomment DEBUG below or add DEBUG to the compiler macros.
 * With DEBUG the transmitter is switched on in main() and the keypad leaves
 * RG1 to the UART (its bottom row 0 . = + is not scanned).
 *
 * The UART is meant for bringing up the I2C chips on the real board, which
 * the emulator cannot do; it may be removed once that is done.
 */

#ifndef DEBUG_H
#define DEBUG_H

//#define DEBUG

#ifdef DEBUG
#include "uart.h"
#define DBG_PRINT(s)        print(s)
#define DBG_DEC(v)          print_dec((int32_t)(v))
#define DBG_HEX(v)          print_hex((uint8_t)(v))
#else
#define DBG_PRINT(s)        ((void)0)
#define DBG_DEC(v)          ((void)0)
#define DBG_HEX(v)          ((void)0)
#endif

#endif  /* DEBUG_H */
