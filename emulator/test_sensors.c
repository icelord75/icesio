/* Run the real startup and debug paths against a scripted MCC bus. */
#include <assert.h>
#include <string.h>
#include <xc.h>
#include "bme280.h"
#include "mma8451.h"
#include "i2c.h"

static enum { OK, STUCK_WRITE, STUCK_READ, NACK, RESET_BUSY } fault;
static unsigned calls, resets;

void I2C1_Reset(void) { resets++; }

void I2C1_MasterWrite(uint8_t *data, uint8_t length, uint16_t address, I2C1_MESSAGE_STATUS *flag)
{
    assert(length == 2 && data && (address == 0x1c || address == 0x76));
    calls++;
    *flag = fault == STUCK_WRITE ? I2C1_MESSAGE_PENDING :
            fault == NACK ? I2C1_MESSAGE_ADDRESS_NO_ACK : I2C1_MESSAGE_COMPLETE;
}

void I2C1_MasterTRBInsert(uint8_t count, I2C1_TRANSACTION_REQUEST_BLOCK *tr, I2C1_MESSAGE_STATUS *flag)
{
    assert(count == 2 && tr[0].length == 1 && tr[0].address == tr[1].address);
    calls++;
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
    } else assert(tr[0].address == 0x76);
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
    return 0;
}
