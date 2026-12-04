/*
 * File:   keytest.h
 *
 * Keypad test screen: shows the last pressed key, to check the keypad
 * layout on the real board.
 */

#ifndef KEYTEST_H
#define KEYTEST_H

#include <stdint.h>

void KeyTest_Enter(void);
void KeyTest_Tick(uint8_t pressed, char key);

#endif  /* KEYTEST_H */
