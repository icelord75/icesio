#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xc.h>
#include "main.h"
#include "buttons.h"
#include "keypad.h"
#include "clock.h"
#include "mode.h"
#include "lcd.h"
#include "beep.h"
#include "led.h"
#include "backlight.h"
#include "i2c.h"
#include "app.h"
#include "alarm.h"
#include "timer.h"

struct port_h PORTHbits = {1, 1};
struct pullups_h WPUHbits;
struct lcd_control LCDCONbits = {1};
struct oscillator_enable OSCENbits = {1};
static struct rtcc_control rtccon = {.RTCEN = 1};
static bool rtcc_stopped;           /* RTCEN was seen at 0 since the last tick */

struct rtcc_control *Sim_Rtccon(void)
{
    if (!rtccon.RTCEN) rtcc_stopped = true;
    return &rtccon;
}
uint8_t ANSELH, ANSELC, ANSELF, ANSELG, TRISC, TRISF, TRISG;
uint8_t LATF, LATG, WPUC, LCDSE3, RG1PPS, RTCCAL;
volatile uint8_t sim_rtcc[7];
volatile uint8_t sim_lcd[24];

static uint16_t contacts;
static uint8_t eeprom[256];
static bool eeprom_dirty;
static struct tm watch = {.tm_year=2019, .tm_mon=3, .tm_mday=10,
                          .tm_hour=19, .tm_sec=26};
static unsigned phase_ms, beep_ms, clicks, errors;
/* Real length of a main tick, ms: LFINTOSC is off by a few per cent.
   ICESIO_TICK_REAL_MS=95 makes the tick fast against the RTCC. */
static unsigned tick_real_ms = TICK_MS;
static bool tone_on;                    /* Beep_Start() .. Beep_Stop() */
static unsigned tone_ticks;             /* ticks with a tone in the last request */

/* I2C bus: the devices answer by 7-bit address. ICESIO_I2C_FAULT=nack makes
   every device absent; =stuck never completes a transfer (bus hang). */
static enum { BUS_OK, BUS_NACK, BUS_STUCK } bus_fault;
static const char *off_fault;
static unsigned i2c_writes, i2c_nacks;

/* NCP5623C RGB LED driver at 0x39: write-only, one command per byte,
   bits 7..5 = register, 4..0 = value. PWM1 = blue, PWM2 = green, PWM3 = red
   on the iCESIO board (led_set() writes R to PWM3). */
#define NCP5623C_ADDRESS 0x39
static struct {
    bool running;           /* out of shut-down */
    uint8_t current;        /* ILED step 0..31 */
    uint8_t pwm[3];         /* PWM1..PWM3 */
    unsigned stale;         /* woken up with an old colour still in PWM */
} ncp;

static void Ncp5623Command(uint8_t byte)
{
    uint8_t value = byte & 31;
    switch (byte >> 5) {
    case 0: ncp.running = false; break;                 /* shut down */
    case 1:
        if (!ncp.running && (ncp.pwm[0] | ncp.pwm[1] | ncp.pwm[2])) ncp.stale++;
        ncp.current = value;
        ncp.running = true;
        break;
    case 2: case 3: case 4: ncp.pwm[(byte >> 5) - 2] = value; break;
    default: break;                                     /* gradual dimming: not modelled */
    }
}

void I2C1_MasterWrite(uint8_t *data, uint8_t length, uint16_t address, I2C1_MESSAGE_STATUS *flag)
{
    i2c_writes++;
    /* Interrupt the first switch-off of the red timer preview. */
    if (off_fault && ncp.running && ncp.pwm[2] && length == 1 &&
        (data[0] == 0x80 || data[0] == 0)) {
        *flag = strcmp(off_fault, "drop-off") == 0 ? I2C1_MESSAGE_PENDING : I2C1_MESSAGE_ADDRESS_NO_ACK;
        off_fault = NULL;
        return;
    }
    if (bus_fault == BUS_STUCK) {
        *flag = I2C1_MESSAGE_PENDING;                   /* never completes */
        return;
    }
    if (bus_fault == BUS_NACK || address != NCP5623C_ADDRESS) {
        i2c_nacks++;
        *flag = I2C1_MESSAGE_ADDRESS_NO_ACK;
        return;
    }
    for (uint8_t i = 0; i < length; i++) Ncp5623Command(data[i]);
    *flag = I2C1_MESSAGE_COMPLETE;
}
/* Sensor reads are exercised separately in test_sensors.c. */
void I2C1_MasterTRBInsert(uint8_t count, I2C1_TRANSACTION_REQUEST_BLOCK *tr, I2C1_MESSAGE_STATUS *flag)
{
    (void)count;
    (void)tr;
    *flag = I2C1_MESSAGE_ADDRESS_NO_ACK;
}

/* I2C1_Reset() (added to the MCC driver): a stuck bus stays stuck */
void I2C1_Reset(void) { }

static unsigned long elapsed_ms;

uint8_t Sim_PortC(void)
{
    const uint8_t columns[] = {0x80, 0x40, 0x01, 0x02};
    const uint8_t rows_g[] = {0, 8, 4, 2};
    uint8_t low_rows = !(TRISF & 0x80) && !(LATF & 0x80);
    uint8_t low_columns = 0;
    for (unsigned row = 1; row < 4; row++) {
        if (!((TRISG | LATG) & rows_g[row])) low_rows |= 1u << row;
    }

    /* Propagate low levels through closed switches, including ghost paths. */
    uint8_t previous;
    do {
        previous = low_rows;
        for (unsigned row = 0; row < 4; row++) {
            uint8_t keys = (contacts >> (4 * row)) & 15;
            if (low_rows & (1u << row)) low_columns |= keys;
            if (low_columns & keys) low_rows |= 1u << row;
        }
    } while (previous != low_rows);

    uint8_t port = WPUC;
    for (unsigned col = 0; col < 4; col++) {
        if (low_columns & (1u << col)) port &= (uint8_t)~columns[col];
    }
    return port;
}

/* The RTCC registers are the clock; watch is a decoded copy for the
   model's own calendar arithmetic and for the JSON output. */
static int FromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t ToBcd(int v) { return (uint8_t)((v / 10) << 4 | (v % 10)); }

static void LoadWatch(void)
{
    watch.tm_year = 2000 + FromBcd(YEAR);
    watch.tm_mon  = FromBcd(MONTH);
    watch.tm_wday = FromBcd(WEEKDAY);
    watch.tm_mday = FromBcd(DAY);
    watch.tm_hour = FromBcd(HOURS);
    watch.tm_min  = FromBcd(MINUTES);
    watch.tm_sec  = FromBcd(SECONDS);
}

static void StoreWatch(void)
{
    YEAR    = ToBcd(watch.tm_year % 100);
    MONTH   = ToBcd(watch.tm_mon);
    WEEKDAY = ToBcd(watch.tm_wday);
    DAY     = ToBcd(watch.tm_mday);
    HOURS   = ToBcd(watch.tm_hour);
    MINUTES = ToBcd(watch.tm_min);
    SECONDS = ToBcd(watch.tm_sec);
}



uint8_t DATAEE_ReadByte(uint16_t address)
{
    return eeprom[(uint8_t)address];
}

void DATAEE_WriteByte(uint16_t address, uint8_t value)
{
    eeprom[(uint8_t)address] = value;
    eeprom_dirty = true;
}

void Beep_Start(void) { tone_on = true; }
void Beep_Stop(void)  { tone_on = false; }
void Beep_Tone(bool on) { tone_on = on; }
bool Beep_IsOn(void) { return tone_on; }

void Beep_Click(void)
{
    clicks++;
    beep_ms = 30;
}

void Beep_Error(void)
{
    errors++;
    beep_ms = 250;
}

static void AdvanceClock(void)
{
    elapsed_ms += TICK_MS;
    if (!rtccon.RTCEN) return;
    if (rtcc_stopped) {                 /* a time write restarted the RTCC */
        rtcc_stopped = false;
        phase_ms = 0;
    }
    phase_ms += tick_real_ms;
    if (phase_ms < 1000) return;
    phase_ms -= 1000;
    LoadWatch();
    if (++watch.tm_sec == 60) {
        watch.tm_sec = 0;
        if (++watch.tm_min == 60) {
            watch.tm_min = 0;
            if (++watch.tm_hour == 24) {
                const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
                int limit = days[watch.tm_mon - 1];
                if (watch.tm_mon == 2 && watch.tm_year % 4 == 0) limit++;
                watch.tm_hour = 0;
                watch.tm_wday = (watch.tm_wday + 1) % 7;
                if (++watch.tm_mday > limit) {
                    watch.tm_mday = 1;
                    if (++watch.tm_mon == 13) {
                        watch.tm_mon = 1;
                        watch.tm_year = 2000 + (watch.tm_year - 1999) % 100;
                    }
                }
            }
        }
    }
    StoreWatch();
}

static void Tick(void)
{
    AdvanceClock();
    App_Tick();             /* the firmware's own main-loop tick (app.c) */
    if (tone_on) tone_ticks++;
}

static void Show(void)
{
    const unsigned char *segments = (const unsigned char *)&Display;
    LoadWatch();
    printf("{\"tickMs\":%u,\"elapsedMs\":%lu,\"weekday\":%d,\"rtcc\":"
           "\"%04d-%02d-%02d %02d:%02d:%02d\",\"setting\":%s,"
           "\"beepMs\":%u,\"clicks\":%u,\"errors\":%u,"
           "\"alarm\":{\"ringing\":%s,\"snoozed\":%s,\"toneTicks\":%u},"
           "\"timer\":{\"ringing\":%u},"
           "\"led\":{\"on\":%s,\"current\":%u,\"r\":%u,\"g\":%u,\"b\":%u,\"stale\":%u},"
           "\"i2c\":{\"writes\":%u,\"nacks\":%u,\"ok\":%s},\"segments\":[",
           (unsigned)TICK_MS, elapsed_ms, watch.tm_wday, watch.tm_year, watch.tm_mon, watch.tm_mday,
           watch.tm_hour, watch.tm_min, watch.tm_sec,
           Clock_IsSetting() ? "true" : "false", beep_ms, clicks, errors,
           Alarm_Ringing() ? "true" : "false", Alarm_Snoozed() ? "true" : "false", tone_ticks,
           Timer_Ringing(),
           ncp.running ? "true" : "false", ncp.current, ncp.pwm[2], ncp.pwm[1], ncp.pwm[0], ncp.stale,
           i2c_writes, i2c_nacks, I2C_BusOk() ? "true" : "false");
    for (size_t i = 0; i < sizeof Display; i++) {
        printf("%s%u", i ? "," : "", segments[i]);
    }
    puts("]}");
    fflush(stdout);
}

static bool Save(const char *path)
{
    if (!eeprom_dirty) return true;
    char temporary[4096];
    int length = snprintf(temporary, sizeof temporary, "%s.tmp", path);
    if (length < 0 || (size_t)length >= sizeof temporary) return false;
    FILE *file = fopen(temporary, "wb");
    if (!file) return false;
    bool ok = fwrite(eeprom, 1, sizeof eeprom, file) == sizeof eeprom;
    if (fclose(file) != 0) ok = false;
    if (ok && rename(temporary, path) == 0) {
        eeprom_dirty = false;
        return true;
    }
    remove(temporary);
    return false;
}

int main(int argc, char **argv)
{
    if (argc != 2) return EXIT_FAILURE;
    memset(eeprom, 0xff, sizeof eeprom);
    FILE *file = fopen(argv[1], "rb");
    if (file) {
        if (fread(eeprom, 1, sizeof eeprom, file) != sizeof eeprom) {
            memset(eeprom, 0xff, sizeof eeprom);
        }
        fclose(file);
    }
    const char *real = getenv("ICESIO_TICK_REAL_MS");
    if (real && atoi(real) >= 50 && atoi(real) <= 200) tick_real_ms = (unsigned)atoi(real);
    const char *fault = getenv("ICESIO_I2C_FAULT");
    if (fault && strcmp(fault, "nack") == 0) bus_fault = BUS_NACK;
    if (fault && strcmp(fault, "stuck") == 0) bus_fault = BUS_STUCK;
    if (fault && (!strcmp(fault, "drop-off") || !strcmp(fault, "nack-off"))) off_fault = fault;
    ncp.running = true;                                 /* power-on state */
    StoreWatch();                       /* power-up time, as RTCC_Initialize() sets it */
    Backlight_Init();
    Buttons_Init();
    Keypad_Init();
    Clock_Init();
    Alarm_Init();
    Timer_Init();
    Mode_Init();
    Mode_Tick(0, 0);
    Show();

    char line[80];
    while (fgets(line, sizeof line, stdin)) {
        unsigned count, buttons, keys;
        if (sscanf(line, "%u %u %u", &count, &buttons, &keys) != 3 ||
            count > 600 || buttons > 3 || keys > 65535) return EXIT_FAILURE;
        PORTHbits.RH0 = !(buttons & BTN_MODE);
        PORTHbits.RH1 = !(buttons & BTN_PRGM);
        contacts = (uint16_t)keys;
        beep_ms = 0;
        tone_ticks = 0;
        while (count--) Tick();
        if (!Save(argv[1])) {
            fputs("Could not save simulated EEPROM\n", stderr);
            return EXIT_FAILURE;
        }
        Show();
    }
    return EXIT_SUCCESS;
}
