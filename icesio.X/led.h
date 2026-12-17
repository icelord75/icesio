/*
 * File:   led.h
 * Author: ice
 *
 * NCP5623C RGB LED driver (I2C 0x39). PWM values are 0..31.
 * Created on January 14, 2019, 5:14 PM
 */
#ifndef LED_H
#define LED_H

#include <stdint.h>
#include <stdbool.h>

extern bool led_init(void);
extern void led_shutdown(void);
extern void led_set(uint8_t R, uint8_t G, uint8_t B);

/* The one owner of the light after power-up: backlight, alarm and timers
   call this with the colour they want (PWM 0..31 per channel, all 0 = off),
   as often as they like - only a change goes to the driver. */
void Led_Show(uint8_t R, uint8_t G, uint8_t B);

#endif  /* LED_H */
