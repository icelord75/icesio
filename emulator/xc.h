#ifndef ICESIO_SIM_XC_H
#define ICESIO_SIM_XC_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* Suppress the generated peripheral declarations in the host build. */
#define MCC_H
#define LCD_H
#define _I2C1_H

/* The MCC I2C1 API that i2c.c uses, served by the host bus in model.c */
typedef enum {
    I2C1_MESSAGE_COMPLETE, I2C1_MESSAGE_FAIL, I2C1_MESSAGE_PENDING,
    I2C1_STUCK_START, I2C1_MESSAGE_ADDRESS_NO_ACK, I2C1_DATA_NO_ACK, I2C1_LOST_STATE
} I2C1_MESSAGE_STATUS;
void I2C1_MasterWrite(uint8_t *data, uint8_t length, uint16_t address, I2C1_MESSAGE_STATUS *flag);

extern struct port_h { uint8_t RH0, RH1; } PORTHbits;
extern struct pullups_h { uint8_t WPUH0, WPUH1; } WPUHbits;
extern struct lcd_control { uint8_t LCDEN; } LCDCONbits;
extern struct oscillator_enable { uint8_t SOSCEN; } OSCENbits;
extern struct rtcc_control { uint8_t RTCSYNC, RTCWREN; } RTCCONbits;
extern uint8_t ANSELH, ANSELC, ANSELF, ANSELG, TRISC, TRISF, TRISG;
extern uint8_t LATF, LATG, WPUC, LCDSE3, RG1PPS, SECONDS, RTCCAL;
extern volatile uint8_t sim_lcd[24];

uint8_t Sim_PortC(void);
#define PORTC (Sim_PortC())
#define LCDDATA0 (sim_lcd[0])
#define NOP() ((void)0)
#define __builtin_write_RTCWREN() (RTCCONbits.RTCWREN = 1)
#define __builtin_clear_RTCWREN() (RTCCONbits.RTCWREN = 0)

bool RTCC_TimeGet(struct tm *time);
void RTCC_TimeSet(struct tm *time);
uint8_t DATAEE_ReadByte(uint16_t address);
void DATAEE_WriteByte(uint16_t address, uint8_t value);

#endif
