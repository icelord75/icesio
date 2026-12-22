
/* Yangosoft  */
/* https://github.com/yangosoft/pic_mma8451 */

#include <xc.h>
#include "mcc_generated_files/mcc.h"    // _XTAL_FREQ for __delay_ms
#include "mma8451.h"
#include "debug.h"

#include "i2c.h"

/* CTRL_REG1: sleep rate 1.56 Hz, 800 Hz, low noise; bit 0 = active. Only the
   DEBUG build reads the sensor. Active it takes up to 165 uA, in standby
   1.8 uA, so it stays in standby until something uses it. */
#ifdef DEBUG
#define CTRL_REG1_VAL   0xC5
#else
#define CTRL_REG1_VAL   0xC4
#endif

static bool WriteReg(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return I2C_Write(MMA8451_DEFAULT_ADDRESS, data, sizeof(data));
}

bool MMAInit(uint8_t wakeupTreshold)
{
    uint8_t value;
    if (!I2C_ReadReg(MMA8451_DEFAULT_ADDRESS, MMA8451_REG_WHOAMI, &value, 1)
        || value != 0x1a) return false;

    DBG_PRINT("MMA reset\r\n");
    // The reset takes the sensor's I2C block down at once: neither this byte
    // nor the first reads have to be acknowledged. Poll until the bit clears.
    WriteReg(MMA8451_REG_CTRL_REG2, 0x40);
    for (uint8_t tries = 32; ; tries--) {
        if (!tries) return false;
        __delay_ms(1);
        if (I2C_ReadReg(MMA8451_DEFAULT_ADDRESS, MMA8451_REG_CTRL_REG2, &value, 1)
            && !(value & 0x40)) break;
    }

    return WriteReg(MMA8451_REG_XYZ_DATA_CFG, MMA8451_RANGE_2_G)
        && WriteReg(MMA8451_REG_CTRL_REG2, 0x06)
        && WriteReg(MMA8451_REG_MOTION_CFG, 0x58)
        && WriteReg(MMA8451_REG_THRESHOLD, 0x80 | wakeupTreshold)
        && WriteReg(MMA8451_REG_CTRL_REG3, 0x08)  // motion wake-up
        && WriteReg(MMA8451_REG_ASLP_COUNT, 10)
        && WriteReg(MMA8451_REG_CTRL_REG4, 0x04)
        && WriteReg(MMA8451_REG_CTRL_REG5, 0x00)
        && WriteReg(MMA8451_REG_PL_CFG, 0x40)
        && WriteReg(MMA8451_REG_CTRL_REG1, CTRL_REG1_VAL);
}

void MMAGetAccel(int16_t *x, int16_t *y, int16_t *z)
{
    uint8_t data[6];
    if (!I2C_ReadReg(MMA8451_DEFAULT_ADDRESS, MMA8451_REG_OUT_X_MSB, data, sizeof(data))) {
        *x = *y = *z = 0;
        return;
    }
    *x = (int16_t)((uint16_t)data[0] << 8 | data[1]) >> 2;
    *y = (int16_t)((uint16_t)data[2] << 8 | data[3]) >> 2;
    *z = (int16_t)((uint16_t)data[4] << 8 | data[5]) >> 2;
}
