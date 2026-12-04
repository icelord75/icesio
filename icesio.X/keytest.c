/*
 * File:   keytest.c
 *
 * Keypad test screen, one MODE press after the time screen:
 *
 *   "KEY   --"   no key pressed yet
 *   "KEY    7"   last pressed key ('0'..'9', '.', '=', '+', '-', '*', '/')
 *
 * The lit key stays on the screen, so the layout in keypad.c can be checked
 * key by key against the printing on the case.
 */

#include "lcd.h"
#include "keytest.h"

static void Show(char key)
{
        char text[9] = "KEY   --";

        if (key) {
                text[6] = ' ';
                text[7] = key;
        }
        ClearDisplay();
        DisplayPrint(text);
        DrawDisplay();
}

void KeyTest_Enter(void)
{
        Show(0);
}

void KeyTest_Tick(uint8_t pressed, char key)
{
        (void)pressed;
        if (key) Show(key);
}
