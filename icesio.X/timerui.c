/*
 * File:   timerui.c
 *
 * Timer screens, one MODE press after the stopwatch.
 *
 *   " 0:03 00"  t1..t3  time left (the set duration when reset)
 *
 * Viewing:  + / -      next / previous timer       1..3   timer 1..3
 *           =          start / pause
 *           .          paused: back to the set duration
 *           PRGM       set (stops the timer): hours -> minutes -> seconds ->
 *                      repeat -> sound -> colour
 *           MODE       next screen
 * Setting:  0..9 type two digits (sound: 0..4, colour: 0..7 at once),
 *           + / - and MODE step, PRGM / = next field, . done.
 *           A new sound or colour plays for a second.
 *           Left after SET_TIMEOUT_S without a press, keeping the changes.
 */

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "lcd.h"
#include "beep.h"
#include "buttons.h"
#include "keypad.h"
#include "timer.h"
#include "timerui.h"

#define F_HOUR      1
#define F_MIN       2
#define F_SEC       3
#define F_REPEAT    4
#define F_SOUND     5
#define F_COLOR     6

#define SET_TIMEOUT_S       60
#define SET_TIMEOUT_TICKS   (SET_TIMEOUT_S * (1000 / TICK_MS))
#define BLINK_PERIOD_TICKS  (1000 / TICK_MS)
#define BLINK_ON_TICKS      (600 / TICK_MS)

static const char * const colorText[TIMER_COLORS + 1] = {
        "CoL  oFF", "CoL  rEd", "CoL  grn", "CoL  bLu",
        "CoL  yEL", "CoL  CyA", "CoL  PnK", "CoL  uHt"
};

static uint8_t  sel;            // timer 0..TIMER_COUNT-1
static uint8_t  field;          // 0 = viewing
static uint8_t  entryCount, entryValue;
static uint8_t  ticks;
static uint16_t idleTicks;

static uint8_t Sound(void)
{
        return timerSet[sel].flags & TIMER_SOUND;
}

static uint8_t Color(void)
{
        return (uint8_t)((timerSet[sel].flags & TIMER_COLOR) >> TIMER_COLOR_S);
}

static void SetSound(uint8_t v)
{
        TimerDef *t = &timerSet[sel];
        t->flags = (uint8_t)((t->flags & ~TIMER_SOUND) | v);
        Timer_Preview(v, 0);
}

static void SetColor(uint8_t v)
{
        TimerDef *t = &timerSet[sel];
        t->flags = (uint8_t)((t->flags & ~TIMER_COLOR) | (v << TIMER_COLOR_S));
        Timer_Preview(0, v);
}

/* ---------- drawing ---------- */

static void Render(bool hide)
{
        uint8_t blank = hide ? field : 0;
        const TimerDef *t = &timerSet[sel];

        ClearDisplay();
        LCD_Upper('t', (char)('1' + sel));
        if (field == F_REPEAT) {
                if (blank != F_REPEAT) DisplayPrint((t->flags & TIMER_REPEAT) ? "rEP   on" : "rEP   oF");
        } else if (field == F_SOUND) {
                DisplayPrint("SOUnd   ");
                if (blank != F_SOUND) {
                        if (Sound()) Display.digit7 = numfont[Sound()];
                        else { Display.digit6 = ASCII['o' - 32]; Display.digit7 = ASCII['F' - 32]; }
                }
        } else if (field == F_COLOR) {
                if (blank != F_COLOR) DisplayPrint((char *)colorText[Color()]);
        } else {
                uint8_t hms[3];
                if (field) { hms[0] = t->hour; hms[1] = t->minute; hms[2] = t->second; }
                else Timer_Left(sel, hms);
                if (blank != F_HOUR) LCD_Put2(&Display.digit0, &Display.digit1, hms[0], true);
                if (blank != F_MIN)  LCD_Put2(&Display.digit3, &Display.digit4, hms[1], false);
                if (blank != F_SEC)  LCD_Put2(&Display.digit6, &Display.digit7, hms[2], false);
                // Running: the colon blinks with the seconds, like the time screen
                if (field || !Timer_Running(sel) || ticks < BLINK_PERIOD_TICKS / 2)
                        Display.sign2 = COLON;
                if (entryCount) {               // one digit typed: "d_"
                        if (field == F_HOUR)     { Display.digit0 = numfont[entryValue]; Display.digit1 = D; }
                        else if (field == F_MIN) { Display.digit3 = numfont[entryValue]; Display.digit4 = D; }
                        else                     { Display.digit6 = numfont[entryValue]; Display.digit7 = D; }
                }
        }
        if (t->flags & TIMER_REPEAT) Display.sign1 = SIG;
        DrawDisplay();
}

/* ---------- setting ---------- */

static uint8_t *FieldValue(uint8_t *limit)
{
        TimerDef *t = &timerSet[sel];
        *limit = field == F_HOUR ? 24 : 60;
        return field == F_HOUR ? &t->hour : field == F_MIN ? &t->minute : &t->second;
}

static void Step(int8_t dir)
{
        entryCount = 0;
        if (field == F_REPEAT) {
                timerSet[sel].flags ^= TIMER_REPEAT;
        } else if (field == F_SOUND) {
                uint8_t v = Sound();
                SetSound(dir > 0 ? (v >= TIMER_SOUNDS ? 0 : v + 1) : (v == 0 ? TIMER_SOUNDS : v - 1));
        } else if (field == F_COLOR) {
                uint8_t v = Color();
                SetColor(dir > 0 ? (v >= TIMER_COLORS ? 0 : v + 1) : (v == 0 ? TIMER_COLORS : v - 1));
        } else {
                uint8_t limit, *v = FieldValue(&limit);
                if (dir > 0) *v = (uint8_t)(*v + 1 >= limit ? 0 : *v + 1);
                else         *v = (uint8_t)(*v == 0 ? limit - 1 : *v - 1);
        }
}

static void Finish(void)
{
        entryCount = 0;
        field = 0;
        Timer_Save();
        Timer_Reset(sel);
}

static void NextField(void)
{
        entryCount = 0;
        if (field >= F_COLOR) Finish();
        else field++;
}

static void Digit(uint8_t d)
{
        if (field == F_REPEAT) { Beep_Error(); return; }
        if (field == F_SOUND) {
                if (d <= TIMER_SOUNDS) SetSound(d);
                else Beep_Error();
                return;
        }
        if (field == F_COLOR) {
                if (d <= TIMER_COLORS) SetColor(d);
                else Beep_Error();
                return;
        }
        if (entryCount == 0) {
                entryValue = d;
                entryCount = 1;
                return;
        }
        entryCount = 0;
        uint8_t limit, *v = FieldValue(&limit);
        uint8_t value = (uint8_t)((entryValue << 3) + (entryValue << 1) + d);
        if (value >= limit) {
                Beep_Error();
                return;
        }
        *v = value;
        NextField();
}

static void Confirm(void)
{
        if (entryCount) {               // one digit typed: that value
                uint8_t limit, *v = FieldValue(&limit);
                entryCount = 0;
                *v = entryValue;
        }
        NextField();
}

/* ---------- viewing ---------- */

static void ViewInput(uint8_t pressed, char key)
{
        if (key == '+')      sel = (uint8_t)(sel + 1 >= TIMER_COUNT ? 0 : sel + 1);
        else if (key == '-') sel = (uint8_t)(sel == 0 ? TIMER_COUNT - 1 : sel - 1);
        else if (key >= '1' && key <= '0' + TIMER_COUNT) sel = (uint8_t)(key - '1');
        else if (key == '=') Timer_StartStop(sel);
        else if (key == '.') {
                if (Timer_Running(sel)) Beep_Error();
                else Timer_Reset(sel);
        }
        else if (pressed & BTN_PRGM) {
                Timer_Reset(sel);
                field = F_HOUR;
                entryCount = 0;
                idleTicks = 0;
                ticks = 0;
        }
}

/* ---------- mode interface ---------- */

void TimerUi_Enter(void)
{
        ticks = 0;
        Render(false);
}

bool TimerUi_IsSetting(void)
{
        return field != 0;
}

void TimerUi_Tick(uint8_t pressed, char key)
{
        if (field == 0) {
                ViewInput(pressed, key);
                Render(false);                  // the time left runs
                if (++ticks >= BLINK_PERIOD_TICKS) ticks = 0;
                return;
        }

        bool input = pressed || key;
        if (input) {
                idleTicks = 0;
                ticks = 0;
        } else if (++idleTicks >= SET_TIMEOUT_TICKS) {
                Finish();
                Render(false);
                return;
        }

        if ((pressed & BTN_PRGM) || key == '=')          Confirm();
        else if ((pressed & BTN_MODE) || key == '+')     Step(+1);
        else if (key == '-')                             Step(-1);
        else if (key >= '0' && key <= '9')               Digit((uint8_t)(key - '0'));
        else if (key == '.')                             Finish();

        if (input || ticks == 0 || ticks == BLINK_ON_TICKS) {
                bool hide = field && ticks >= BLINK_ON_TICKS && !(Buttons_Held() & BTN_MODE)
                            && !Keypad_Held() && !entryCount;
                Render(hide);
        }
        if (++ticks >= BLINK_PERIOD_TICKS) ticks = 0;
}
