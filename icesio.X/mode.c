/*
 * File:   mode.c
 *
 * Mode switching with the MODE button. New screens (alarm, stopwatch,
 * timer, calculator, sensors...) are added to the modes[] table; the first
 * entry is the time screen, where the watch returns after MODE_RETURN_S
 * without a press for modes with autoReturn.
 */

#include <stddef.h>
#include "main.h"
#include "buttons.h"
#include "clock.h"
#include "keytest.h"
#include "alarmui.h"
#include "stopwatch.h"
#include "timerui.h"
#include "debug.h"
#include "mode.h"

#define MODE_RETURN_S       120
#define MODE_RETURN_TICKS   ((uint16_t)MODE_RETURN_S * (1000 / TICK_MS))

static const ModeDef modes[] = {
        { Clock_Enter,   Clock_Tick,   Clock_IsSetting, false },   // must be first
        { AlarmUi_Enter, AlarmUi_Tick, AlarmUi_IsSetting, true  },
        { Stopwatch_Enter, Stopwatch_Tick, NULL,          false },   // stays while it runs
        { TimerUi_Enter, TimerUi_Tick, TimerUi_IsSetting, false },
#if defined(DEBUG) || defined(ICESIO_KEYTEST)   // board check; the emulator keeps it too
        { KeyTest_Enter, KeyTest_Tick, NULL,            true  },
#endif
};
#define MODE_COUNT  (sizeof(modes) / sizeof(modes[0]))

static uint8_t  current;
static uint16_t idleTicks;

static void Switch(uint8_t m)
{
        current = m;
        idleTicks = 0;
        modes[current].enter();
}

void Mode_Init(void)
{
        Switch(0);
}

void Mode_Redraw(void)
{
        modes[current].enter();
}

void Mode_Tick(uint8_t pressed, char key)
{
        const ModeDef *m = &modes[current];
        bool busy = m->busy && m->busy();

        // A fresh MODE press (not auto-repeat) switches to the next screen
        if ((Buttons_Pressed() & BTN_MODE) && !busy) {
                Switch((uint8_t)((current + 1) % MODE_COUNT));
                return;
        }

        if (pressed || key || Buttons_Held()) {
                idleTicks = 0;
        } else if (m->autoReturn && !busy && ++idleTicks >= MODE_RETURN_TICKS) {
                Switch(0);
                return;
        }

        m->tick(pressed, key);
}
