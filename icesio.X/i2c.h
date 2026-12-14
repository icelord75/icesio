/*
 * File:   i2c.h
 *
 * Blocking I2C transfers with a timeout on top of the MCC I2C1 driver.
 * A device that NACKs returns false at once; a bus that never completes
 * (no MSSP interrupts, stuck SDA) returns false after I2C_TIMEOUT_LOOPS and
 * marks the bus dead, so later calls fail at once instead of hanging the watch.
 */

#ifndef I2C_H
#define I2C_H

#include <stdbool.h>
#include <stdint.h>

bool I2C_Write(uint8_t address, uint8_t *data, uint8_t length);
/* false after a timeout: the bus is not used until reset */
bool I2C_BusOk(void);

#endif  /* I2C_H */
