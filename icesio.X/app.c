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
#include "alarm.h"
#include "stopwatch.h"
#include "timer.h"
#include "app.h"

#define KEY_BEEP            1   // 1 - click the buzzer on every button / key press (not on auto-repeat)
#define BACKLIGHT_ON_KEYS   0   // 1 - backlight on any key; off for now: TODO decide how it should work

void App_Tick(void)
{
        uint8_t pressed = Buttons_Poll();
        char    key     = Keypad_Poll();

#if KEY_BEEP
        if (Buttons_Pressed() || key) Beep_Click();
#endif
#if BACKLIGHT_ON_KEYS && !defined(ICESIO_SIM_BASIC)
        // Backlight: on with any key, off BACKLIGHT_S after the last one
        Backlight_Tick(Buttons_Held() || Keypad_Held() || key);
#endif

        // Stopwatch and timers count in the background, on RTCC seconds
        Timer_Count(Stopwatch_Count());

        // A ringing alarm or timer owns the screen and the keys; otherwise the current screen
        if (!Alarm_Tick(pressed, key) && !Timer_Tick(pressed, key))
                Mode_Tick(pressed, key);
}
