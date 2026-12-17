/**
 *  Main Source File
 *
 * For iCESIO hardware V.1pic16
 *
 *   Replacement board for CASIO 3208 modules (CA-53, CA-506 watches)
 *   MCU: Microchip PIC16F19197 - 56kB flash, 4K RAM, 256b EEPROM
 *   Accelerometer: NXP MMA8451QT - 3-axis, 14-bit/8-bit digital accelerometer
 *   Compass: Honeywell HMC5883L - 3-Axis Digital Compass
 *   Environment: BOSCH BME280 - Digital humidity, pressure and temperature sensor
 *   EEPROM: Microchip 24CW1280T-I/CS0668 - 16KB, WLCSP package
 *   LED: ON Semiconductor NCP5623CMUTBG - Triple Output I2C Controlled RGB LED Driver
 *
 */
#define __VERSION "pic16-0.9.1"

#define POST_DELAY  100
#define UDELAY 2000

#include "main.h"
#include "mcc_generated_files/mcc.h"
#include "lcd.h"
#include "led.h"
#include "compass.h"
#include "bme280.h"
#include "debug.h"
#include "uart.h"
#include "mma8451.h"
#include "clock.h"
#include "beep.h"
#include "keypad.h"
#include "backlight.h"
#include "app.h"
#include "alarm.h"
#include "timer.h"
#include "buttons.h"
#include "mode.h"
#include "power.h"

/*
   Main application
 */

#define USE_COMPASS 0   // 1 - init and poll HMC5883L, 0 - compass disabled for now
void main(void)
{
        
        // initialize the device
        SYSTEM_Initialize();
        // Peripheral modules the firmware never uses: off (PMD)
        Power_DisableUnusedModules();

        // Enable the Global Interrupts
        INTERRUPT_GlobalInterruptEnable();

        // Enable the Peripheral Interrupts
        INTERRUPT_PeripheralInterruptEnable();

        // Disable the Global Interrupts
        //INTERRUPT_GlobalInterruptDisable();

        // Disable the Peripheral Interrupts
        //INTERRUPT_PeripheralInterruptDisable();

        // POST Process....

        // UART: debug output in DEBUG builds, switched off otherwise
        Uart_Init();
#ifdef DEBUG
        uint8_t dbgTicks = 0;
#endif
        // Init console
        DBG_PRINT("\r\n\n\n\n\niCESIO v." __VERSION"\r\n");
        DBG_PRINT("POST: \r\n");
/*        RTCC_SetCallback(RTCC_Callback);
        rtccTimeDate currentTime;
        currentTime.tm_year = 24;    // 2024
        currentTime.tm_mon = 4;      // Апрель
        currentTime.tm_mday = 15;    // 15-е
        currentTime.tm_hour = 14;
        currentTime.tm_min = 0;
        currentTime.tm_sec = 0;
*/
//        RTCC_TimeSet(&currentTime);
  //      RTCC_DateSet(&currentTime);

        // Init LCD
        DBG_PRINT("\rLCD...");
        LCD_Initialize();
        ClearDisplay();
        LCD_Enable();
        DisplayPrint(" ICESIO ");
        DrawDisplay();

#ifndef ICESIO_SIM_BASIC
        // Init RGB LED
        DBG_PRINT("\rLED...");
        if (led_init()) {
                led_set(15,0,0);  // RED led while initialize
                DBG_PRINT("OK");
        } else DBG_PRINT("FAILED\r\n");

#if USE_COMPASS
        // Init Compass
        DBG_PRINT("\rCOMPASS...");
        if (HMC5883L_Init()) DBG_PRINT("OK");
                        else DBG_PRINT("FAILED\r\n");
#endif

        // Init EEPROM
//        DBG_PRINT("\rEEPROM...");
        
        // Init Environment
        DBG_PRINT("\rENVIR...");
        BME280_Init();
        
        // Init Accelerometer
        DBG_PRINT("\rACCEL...");
        if (MMAInit(10)) DBG_PRINT("OK");
                    else DBG_PRINT("FAILED\r\n");

#endif

        // Init RTC
        DBG_PRINT("\rRTC...");
        RTCC_Enable();


// POST Completed
#ifndef ICESIO_SIM_BASIC
        // All done: red LED off, driver shut down until the backlight is needed
        led_set(0,0,0);
        Backlight_Init();
#endif

        // Buzzer
        DBG_PRINT("\rBEEP...");
        Beep_Init();

        // Side buttons and clock
        Buttons_Init();
        Clock_Init();
        Alarm_Init();
        Timer_Init();

        DBG_PRINT("\rcomplete.\r\n");

        // Keypad last: it may take RG1 (UART TX) over
        Keypad_Init();

        // Screens, then the Sleep-paced main loop
        Mode_Init();
#ifndef ICESIO_SIM_BASIC
        Power_Init();
#endif

        while(1) {
                // Input, key click, backlight and the current screen (app.c)
                App_Tick();

#if USE_COMPASS && !defined(ICESIO_SIM_BASIC)
                HMC5883L_Read();
#endif

#ifdef DEBUG
                // Sensor dump once a second
                if (++dbgTicks >= 1000 / TICK_MS) {
                        int16_t x, y, z;
                        dbgTicks = 0;
#if USE_COMPASS
                        DBG_PRINT("C X:"); DBG_DEC(X_axis);
                        DBG_PRINT(" Y:");  DBG_DEC(Y_axis);
                        DBG_PRINT(" Z:");  DBG_DEC(Z_axis); DBG_PRINT("\r\n");
#endif
                        BME280_UpdateValues();
                        DBG_PRINT("T:");  DBG_DEC(BME280_Temperature());  // 0.01 C
                        DBG_PRINT(" P:"); DBG_DEC(BME280_Pressure());     // Pa * 256
                        DBG_PRINT(" H:"); DBG_DEC(BME280_Humidity());     // %RH * 1024
                        DBG_PRINT("\r\n");
                        MMAGetAccel(&x, &y, &z);
                        DBG_PRINT("A X:"); DBG_DEC(x);
                        DBG_PRINT(" Y:");  DBG_DEC(y);
                        DBG_PRINT(" Z:");  DBG_DEC(z); DBG_PRINT("\r\n");
                }
#endif

#ifdef ICESIO_SIM_BASIC
                // Keep the CPU running while asynchronous wake-up is outside the model.
                __delay_ms(TICK_MS);
#else
                Power_WaitTick();
#endif
        }

}
/**
   End of File
 */
