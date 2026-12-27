/* Run the real startup and debug paths against a scripted MCC bus. */
#include <assert.h>
#include <string.h>
#include <xc.h>
#include "bme280.h"
#include "mma8451.h"
#include "i2c.h"

static enum { OK, STUCK_WRITE, STUCK_READ, NACK, RESET_BUSY, RESET_SILENT } fault;
static unsigned calls, resets;
static unsigned silent;         /* RESET_SILENT: reads left without ACK after a sensor reset */
static uint8_t ctrl1;           /* MMA8451 CTRL_REG1 as last written */

/* BME280 registers 0x88..0xA1, 0xE1..0xE7 and 0xF7..0xFE. The temperature
   is the Bosch datasheet example; dig_H5 is negative. */
static uint8_t bme[256];
static void BmeSet(int h4, int h5, uint16_t adc_h)
{
    const uint8_t t[] = {0x70, 0x6B, 0x43, 0x67, 0x18, 0xFC};  /* 27504, 26435, -1000 */
    memcpy(bme + 0x88, t, sizeof t);
    bme[0xA1] = 75;                                            /* H1 */
    bme[0xE1] = 355 & 0xFF; bme[0xE2] = 355 >> 8;              /* H2 */
    bme[0xE3] = 0;                                             /* H3 */
    bme[0xE4] = (uint8_t)((h4 & 0xFFF) >> 4);
    bme[0xE5] = (uint8_t)((h4 & 15) | (h5 & 15) << 4);
    bme[0xE6] = (uint8_t)((h5 & 0xFFF) >> 4);
    bme[0xE7] = 30;                                            /* H6 */
    bme[0xFA] = 0x7E; bme[0xFB] = 0xED; bme[0xFC] = 0x00;      /* adc_T = 519888 */
    bme[0xFD] = adc_h >> 8; bme[0xFE] = adc_h & 0xFF;          /* adc_H */
}

/* The floating-point formula of the datasheet, %RH */
static double Humidity(double h4, double h5, double adc_h)
{
    double v = 128422.0 - 76800.0;                             /* t_fine of the example */
    v = (adc_h - (h4 * 64.0 + h5 / 16384.0 * v)) * (355.0 / 65536.0 * (1.0 + 30.0 / 67108864.0 * v));
    return v * (1.0 - 75.0 * v / 524288.0);
}

void I2C1_Reset(void) { resets++; }

void I2C1_MasterWrite(uint8_t *data, uint8_t length, uint16_t address, I2C1_MESSAGE_STATUS *flag)
{
    assert(length == 2 && data && (address == 0x1c || address == 0x76));
    calls++;
    *flag = fault == STUCK_WRITE ? I2C1_MESSAGE_PENDING :
            fault == NACK ? I2C1_MESSAGE_ADDRESS_NO_ACK : I2C1_MESSAGE_COMPLETE;
    /* Reset takes the sensor's I2C block down with it: no ACK for a while */
    if (address == 0x1c && data[0] == MMA8451_REG_CTRL_REG2 && data[1] == 0x40
        && fault == RESET_SILENT) {
        silent = 3;
        *flag = I2C1_DATA_NO_ACK;
    }
    if (address == 0x1c && data[0] == MMA8451_REG_CTRL_REG1) ctrl1 = data[1];
}

void I2C1_MasterTRBInsert(uint8_t count, I2C1_TRANSACTION_REQUEST_BLOCK *tr, I2C1_MESSAGE_STATUS *flag)
{
    assert(count == 2 && tr[0].length == 1 && tr[0].address == tr[1].address);
    calls++;
    if (silent) {
        silent--;
        *flag = I2C1_MESSAGE_ADDRESS_NO_ACK;
        return;
    }
    *flag = fault == STUCK_READ ? I2C1_MESSAGE_PENDING :
            fault == NACK ? I2C1_MESSAGE_ADDRESS_NO_ACK : I2C1_MESSAGE_COMPLETE;
    if (*flag != I2C1_MESSAGE_COMPLETE) return;
    memset(tr[1].data, 0, tr[1].length);
    if (tr[0].address == 0x1c) {
        switch (*tr[0].data) {
        case MMA8451_REG_WHOAMI: *tr[1].data = 0x1a; break;
        case MMA8451_REG_CTRL_REG2: *tr[1].data = fault == RESET_BUSY ? 0x40 : 0; break;
        case MMA8451_REG_OUT_X_MSB:
            assert(tr[1].length == 6);
            tr[1].data[0] = 0xff;
            tr[1].data[3] = 4;
            break;
        default: assert(0);
        }
    } else {
        assert(tr[0].address == 0x76 && *tr[0].data + tr[1].length <= 256);
        memcpy(tr[1].data, bme + *tr[0].data, tr[1].length);
    }
}

int main(void)
{
    int16_t x, y, z;
    for (fault = STUCK_WRITE; fault <= STUCK_READ; fault++) {
        for (unsigned sensor = 0; sensor < 2; sensor++) {
            unsigned before = resets;
            if (sensor) assert(!MMAInit(10));
            else BME280_Init();
            assert(!I2C_BusOk() && resets > before);
            unsigned stopped = calls;
            I2C_Count(59);
            BME280_UpdateValues();
            MMAGetAccel(&x, &y, &z);
            assert(calls == stopped);
            I2C_Count(1);
            assert(I2C_BusOk());
        }
    }
    fault = NACK;
    assert(!MMAInit(10));
    BME280_Init();
    assert(I2C_BusOk());
    fault = RESET_BUSY;
    assert(!MMAInit(10));
    fault = OK;
    BME280_Init();
    assert(MMAInit(10));
    MMAGetAccel(&x, &y, &z);
    assert(x == -64 && y == 1 && z == 0);
    assert(!(ctrl1 & 1));                   /* standby: nothing reads it outside DEBUG */
    fault = RESET_SILENT;
    assert(MMAInit(10));
    assert(silent == 0 && I2C_BusOk());
    fault = OK;
    const struct { int h4, h5; uint16_t adc_h; } cal[] = {
        {313, 50, 30000}, {313, -50, 30000}, {-20, 50, 30000}, {-1, -1, 30000},
        {-20, 50, 6000},  /* negative H4 below saturation */
        {-2048, 0, 30000}, {2047, 0, 30000}  /* signed 12-bit H4 limits */
    };
    for (unsigned i = 0; i < sizeof cal / sizeof cal[0]; i++) {
        BmeSet(cal[i].h4, cal[i].h5, cal[i].adc_h);
        BME280_Init();
        BME280_UpdateValues();
        double want = Humidity(cal[i].h4, cal[i].h5, cal[i].adc_h);
        if (want < 0.0) want = 0.0;
        if (want > 100.0) want = 100.0;
        double got = BME280_Humidity() / 1024.0;
        assert(BME280_Temperature() == 2508);
        assert(got > want - 0.1 && got < want + 0.1);
    }
    return 0;
}
