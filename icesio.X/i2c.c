/*
 * File:   i2c.c
 *
 * Blocking I2C transfers with a timeout (see i2c.h).
 *
 * A transfer that times out marks the bus dead: later calls fail at once.
 * A minute later I2C_Count() resets the driver and the bus is used again.
 *
 * The MCC driver is interrupt driven and keeps a pointer to the status
 * variable until the transfer ends. The status is a static here, not a
 * local, so a transfer that completes after a timeout writes to memory
 * that still belongs to this module.
 */

#include <xc.h>
#include "mcc_generated_files/i2c1.h"
#include "i2c.h"

/* One loop pass is a few instructions (~30-40 us at Fosc = 1 MHz), so this
   is roughly 60-80 ms. A 4-byte transfer at 62.5 kHz takes about 0.7 ms. */
#define I2C_TIMEOUT_LOOPS   2000u

#define I2C_RETRY_S         60  // a dead bus is reset and tried again after this

void I2C1_Reset(void);          // added to mcc_generated_files/i2c1.c

static volatile I2C1_MESSAGE_STATUS status;
static bool dead;
static uint8_t deadSeconds;

bool I2C_Write(uint8_t address, uint8_t *data, uint8_t length)
{
        if (dead) return false;

        status = I2C1_MESSAGE_PENDING;
        I2C1_MasterWrite(data, length, address, (I2C1_MESSAGE_STATUS *)&status);

        for (uint16_t loops = I2C_TIMEOUT_LOOPS; status == I2C1_MESSAGE_PENDING; ) {
                if (--loops == 0) {
                        dead = true;
                        deadSeconds = 0;
                        return false;
                }
        }
        return status == I2C1_MESSAGE_COMPLETE;
}

bool I2C_BusOk(void)
{
        return !dead;
}

void I2C_Count(uint8_t seconds)
{
        if (!dead) return;
        deadSeconds += seconds;
        if (deadSeconds < I2C_RETRY_S) return;
        I2C1_Reset();                   // a glitch, or a device that came back: try again
        dead = false;
}
