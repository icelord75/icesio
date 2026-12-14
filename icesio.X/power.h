/*
 * File:   power.h
 *
 * Main loop timing and low-power sleep.
 * The CPU sleeps between TICK_MS ticks instead of spinning in __delay_ms().
 */

#ifndef POWER_H
#define POWER_H

/* Switch off (PMD) the peripheral modules the firmware never uses.
   Call right after SYSTEM_Initialize(). */
void Power_DisableUnusedModules(void);

void Power_Init(void);
/* Sleep until the next TICK_MS tick. Returns right away if the tick is
   already over (the work took longer than a tick). */
void Power_WaitTick(void);

#endif  /* POWER_H */
