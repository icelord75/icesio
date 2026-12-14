/*
 * File:   backlight.c
 *
 * RGB backlight (see backlight.h).
 *
 * The NCP5623C is shut down while the light is off: it only draws its
 * standby current then. Turning on sets the peak current and the PWM of
 * each colour; turning off zeroes the PWM and shuts the chip down. If the
 * driver does not answer (NACK or a dead bus) the light just stays off.
 */

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "led.h"
#include "backlight.h"

#define BACKLIGHT_S         3                   // stays on after the last key is released
#define BACKLIGHT_TICKS     (BACKLIGHT_S * (1000 / TICK_MS))
#define BACKLIGHT_R         24                  // colour, PWM 0..31 per channel
#define BACKLIGHT_G         24
#define BACKLIGHT_B         24

static bool    lit;
static uint8_t ticksLeft;

void Backlight_Init(void)
{
        lit = false;
        ticksLeft = 0;
        led_shutdown();
}

void Backlight_Tick(bool active)
{
        if (active) {
                if (!lit && led_init()) {
                        led_set(BACKLIGHT_R, BACKLIGHT_G, BACKLIGHT_B);
                        lit = true;
                }
                ticksLeft = BACKLIGHT_TICKS;
                return;
        }
        if (lit && --ticksLeft == 0) {
                led_set(0, 0, 0);
                led_shutdown();
                lit = false;
        }
}

bool Backlight_IsOn(void)
{
        return lit;
}
