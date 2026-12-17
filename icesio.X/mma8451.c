
/* Yangosoft  */
/* https://github.com/yangosoft/pic_mma8451 */

#include "mma8451.h"
#include "debug.h"

#include "i2c.h"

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
    if (!WriteReg(MMA8451_REG_CTRL_REG2, 0x40)) return false;
    // A responsive device can still leave its reset bit set indefinitely.
    for (uint8_t tries = 32; ; tries--) {
        if (!tries || !I2C_ReadReg(MMA8451_DEFAULT_ADDRESS, MMA8451_REG_CTRL_REG2, &value, 1))
            return false;
        if (!(value & 0x40)) break;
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
        && WriteReg(MMA8451_REG_CTRL_REG1, 0xC5); // active, low noise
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
