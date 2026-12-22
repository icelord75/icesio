/*
 * File:   bme280.c
 * Author: ice
 *
 * Created on May 4, 2019, 7:59 PM
 */

#include <xc.h>
#include "mcc_generated_files/mcc.h"
#include "i2c.h"
#include "bme280.h"
#include "debug.h"

#define ADR_I2C_BME280 0x76

static bool BMERead(uint8_t reg, uint8_t length, uint8_t *data)
{
    return I2C_ReadReg(ADR_I2C_BME280, reg, data, length);
}

static bool BMEWrite(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return I2C_Write(ADR_I2C_BME280, data, sizeof(data));
}

typedef uint32_t BME280_U32_t;
typedef int32_t BME280_S32_t;typedef int64_t BME280_S64_t;

#define ID_ADR          0xD0
#define RESET_ADR       0xE0
#define RESET_VAL       0xB6
#define CTRL_HUM_ADR    0xF2
#define CTRL_HUM_VAL    0x01 //  1x samples of humidity
#define STATUS_ADR      0xF3
#define CTRL_MEAS_ADR   0xF4
#define CTRL_MEAS_VAL   0b00100101// 1x samples of temp and pressure in force mode
#define CONFIG_ADR      0xF5
#define CONFIG_VAL      0x00    // no filter and forced trigger //0b10101100 // 1Hz, 8x filter Coeff

#define DATA_BLK_ADR    0xF7
#define DATA_BLK_LEN    8

uint8_t dataRaw[DATA_BLK_LEN];

uint32_t    pressure;
int32_t    temperature;
uint32_t    humidity;

//starts at 0x88
#define COMP_BLK1_ADR 0x88
#define COMP_BLK1_LEN sizeof(Blk1_t)
typedef struct {
    uint16_t    dig_T1;
    int16_t     dig_T2;
    int16_t     dig_T3;
    uint16_t    dig_P1;
    int16_t     dig_P2;
    int16_t     dig_P3;
    int16_t     dig_P4;
    int16_t     dig_P5;
    int16_t     dig_P6;
    int16_t     dig_P7;
    int16_t     dig_P8;
    int16_t     dig_P9;
    uint8_t     unused; //0xA0
    uint8_t     dig_H1;
}Blk1_t;

// starts at 0xE1
#define COMP_BLK2_ADR 0xE1
#define COMP_BLK2_LEN sizeof(Blk2_t)
typedef struct {
    int16_t     dig_H2;
    uint8_t     dig_H3;
}Blk2_t;

// starts at 0xE4
#define COMP_BLK3_ADR 0xE4


typedef struct {
    int16_t     dig_H4;
    int16_t     dig_H5;
    uint8_t     dig_H6;
}Blk3_t;

static Blk1_t blk1;
static Blk2_t blk2;
static Blk3_t blk3;

void BME280_Init(void) {
    
#ifdef DEBUG
    uint8_t bme_id;
    if (!BMERead(ID_ADR, 1, &bme_id)) return;
    DBG_PRINT("BME id "); DBG_HEX(bme_id); DBG_PRINT("\r\n");   // 60 expected
#endif

    if (!BMEWrite(RESET_ADR, RESET_VAL)) return;
    __delay_us(2000);
    
    if (!BMERead(COMP_BLK1_ADR, COMP_BLK1_LEN, (uint8_t *)&blk1)) return;
    if (!BMERead(COMP_BLK2_ADR, COMP_BLK2_LEN, (uint8_t *)&blk2)) return;

    uint8_t rawData[4];
    if (!BMERead(COMP_BLK3_ADR, sizeof(rawData), rawData)) return;
    // now fix up blk3, someone went too far to save a byte
    // (two signed 12-bit values: the high byte carries the sign)
    blk3.dig_H4 = (int16_t)(int8_t)rawData[0] * 16 + (rawData[1] & 0x0F);
    blk3.dig_H5 = (int16_t)(int8_t)rawData[2] * 16 + (rawData[1] >> 4);
    blk3.dig_H6 = rawData[3];
    
    if (!BMEWrite(CONFIG_ADR, CONFIG_VAL)) return;
    if (!BMEWrite(CTRL_HUM_ADR, CTRL_HUM_VAL)) return;
    BMEWrite(CTRL_MEAS_ADR, CTRL_MEAS_VAL);
}

BME280_S32_t t_fine;


// Returns temperature in DegC, resolution is 0.01 DegC. Output value of ?5123? equals 51.23 DegC.
// t_fine carries fine temperature as global value
BME280_S32_t BME280_compensate_T_int32(BME280_S32_t adc_T) {
    BME280_S32_t var1, var2, T;
    var1 = ((((adc_T >> 3) - ((BME280_S32_t) blk1.dig_T1 << 1))) * ((BME280_S32_t) blk1.dig_T2)) >> 11;
    var2 = (((((adc_T >> 4) - ((BME280_S32_t) blk1.dig_T1)) * ((adc_T >> 4) - ((BME280_S32_t) blk1.dig_T1))) >> 12) *
            ((BME280_S32_t) blk1.dig_T3)) >> 14;
    t_fine = var1 + var2;
    T = (t_fine * 5 + 128) >> 8;
    return T;
}

// Returns pressure in Pa as unsigned 32 bit integer in Q24.8 format (24 integer bits and 8 fractional bits).
// Output value of ?24674867? represents 24674867/256 = 96386.2 Pa = 963.862 hPa
BME280_U32_t BME280_compensate_P_int64(BME280_S32_t adc_P) {
    BME280_S64_t var1, var2, p;
    var1 = (BME280_S64_t)t_fine - (BME280_S64_t)128000;
    var2 = var1 * var1 * (BME280_S64_t) blk1.dig_P6;
    var2 = var2 + ((var1 * (BME280_S64_t) blk1.dig_P5) << 17);
    var2 = var2 + (((BME280_S64_t) blk1.dig_P4) << 35);
    var1 = ((var1 * var1 * (BME280_S64_t) blk1.dig_P3) >> 8) + ((var1 * (BME280_S64_t) blk1.dig_P2) << 12);
    var1 = (((((BME280_S64_t) 1) << 47) + var1))*((BME280_S64_t) blk1.dig_P1) >> 33;
    if (var1 == 0) {
        return 0; // avoid exception caused by division by zero
    }
    p = 1048576 - adc_P;
    p = (((p << 31) - var2)*3125) / var1;
    var1 = (((BME280_S64_t) blk1.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((BME280_S64_t) blk1.dig_P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((BME280_S64_t) blk1.dig_P7) << 4);
    return (BME280_U32_t) p;
}

// Returns humidity in %RH as unsigned 32 bit integer in Q22.10 format (22 integer and 10 fractional bits).
// Output value of ?47445? represents 47445/1024 = 46.333 %RH
BME280_U32_t bme280_compensate_H_int32(BME280_S32_t adc_H) {
    BME280_S32_t v_x1_u32r;
    v_x1_u32r = t_fine - (BME280_S32_t)76800;
    v_x1_u32r = (((((adc_H << 14) - (((BME280_S32_t) blk3.dig_H4) << 20) - (((BME280_S32_t) blk3.dig_H5) * v_x1_u32r)) +
            ((BME280_S32_t) 16384)) >> 15) * (((((((v_x1_u32r * ((BME280_S32_t) blk3.dig_H6)) >> 10) * (((v_x1_u32r *
            ((BME280_S32_t) blk2.dig_H3)) >> 11) + ((BME280_S32_t) 32768))) >> 10) + ((BME280_S32_t) 2097152)) *
            ((BME280_S32_t) blk2.dig_H2) + 8192) >> 14));
    v_x1_u32r = (v_x1_u32r - (((((v_x1_u32r >> 15) * (v_x1_u32r >> 15)) >> 7) * ((BME280_S32_t) blk1.dig_H1)) >> 4));
    v_x1_u32r = (v_x1_u32r < 0 ? 0 : v_x1_u32r);
    v_x1_u32r = (v_x1_u32r > (BME280_S32_t)419430400 ? (BME280_S32_t)419430400 : v_x1_u32r);
    return (BME280_U32_t) (v_x1_u32r >> 12);
}

void BME280_UpdateValues(void) {
    uint8_t status;
    if (!BMEWrite(CTRL_HUM_ADR, CTRL_HUM_VAL)) return;
    if (!BMEWrite(CTRL_MEAS_ADR, CTRL_MEAS_VAL)) return;
    for (uint8_t tries = 0; tries < 20; tries++) {
        if (!BMERead(STATUS_ADR, 1, &status)) return;
        if (status & 0x09) continue;
        if (!BMERead(DATA_BLK_ADR, DATA_BLK_LEN, dataRaw)) return;

        uint32_t pressureRaw, temperatureRaw, humidityRaw;
        pressureRaw = ((uint32_t)dataRaw[0] << 12) +  ((uint32_t)dataRaw[1] << 4) + ((uint32_t)dataRaw[2] >> 4);
        temperatureRaw = ((uint32_t)dataRaw[3] << 12) +  ((uint32_t)dataRaw[4] << 4) + ((uint32_t)dataRaw[5] >> 4);
        humidityRaw = ((uint32_t)dataRaw[6] << 8) + dataRaw[7];
       
        temperature = BME280_compensate_T_int32(temperatureRaw);
        pressure = BME280_compensate_P_int64(pressureRaw);
        humidity = bme280_compensate_H_int32(humidityRaw);
        return;

    }
}

int32_t BME280_Temperature(void) {return temperature;}
uint32_t BME280_Pressure(void) {return pressure; /* /25600.0 */ }
uint32_t BME280_Humidity(void) {return humidity; /* /1024 */ }
