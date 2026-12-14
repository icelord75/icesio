/*
 * File:   app.c
 *
 * One main-loop tick (see app.h). Hardware set-up, sensor polling and
 * the wait between ticks stay in main.c.
 */

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "buttons.h"
#include "keypad.h"
#include "beep.h"
#include "backlight.h"
#include "mode.h"
#include "app.h"

#define KEY_BEEP    1   // 1 - click the buzzer on every button / key press (not on auto-repeat)

void App_Tick(void)
{
        uint8_t pressed = Buttons_Poll();
        char    key     = Keypad_Poll();

#if KEY_BEEP
        if (Buttons_Pressed() || key) Beep_Click();
#endif
#ifndef ICESIO_SIM_BASIC
        // Backlight: on with any key, off BACKLIGHT_S after the last one
        Backlight_Tick(Buttons_Held() || Keypad_Held() || key);
#endif

        // Current screen: time, keypad test...
        Mode_Tick(pressed, key);
}
