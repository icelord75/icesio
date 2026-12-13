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

struct port_h PORTHbits = {1, 1};
struct pullups_h WPUHbits;
struct lcd_control LCDCONbits = {1};
struct oscillator_enable OSCENbits = {1};
struct rtcc_control RTCCONbits;
uint8_t ANSELH, ANSELC, ANSELF, ANSELG, TRISC, TRISF, TRISG;
uint8_t LATF, LATG, WPUC, LCDSE3, RG1PPS, SECONDS, RTCCAL;
volatile uint8_t sim_lcd[24];

static uint16_t contacts;
static uint8_t eeprom[256];
static bool eeprom_dirty;
static struct tm watch = {.tm_year=2019, .tm_mon=3, .tm_mday=10,
                          .tm_hour=19, .tm_sec=26};
static unsigned phase_ms, beep_ms, clicks, errors;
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

static void SetSeconds(void)
{
    SECONDS = (uint8_t)((watch.tm_sec / 10 << 4) | (watch.tm_sec % 10));
}

bool RTCC_TimeGet(struct tm *time)
{
    watch.tm_sec = (SECONDS >> 4) * 10 + (SECONDS & 15);
    *time = watch;
    return true;
}

void RTCC_TimeSet(struct tm *time)
{
    watch = *time;
    watch.tm_year = 2000 + watch.tm_year % 100;
    phase_ms = 0;
    SetSeconds();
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
    phase_ms += TICK_MS;
    if (phase_ms < 1000) return;
    phase_ms -= 1000;
    RTCC_TimeGet(&watch);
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
    SetSeconds();
}

static void Tick(void)
{
    AdvanceClock();
    uint8_t pressed = Buttons_Poll();
    char key = Keypad_Poll();
    if (Buttons_Pressed() || key) Beep_Click();
    Mode_Tick(pressed, key);
}

static void Show(void)
{
    const unsigned char *segments = (const unsigned char *)&Display;
    RTCC_TimeGet(&watch);
    printf("{\"tickMs\":%u,\"elapsedMs\":%lu,\"rtcc\":"
           "\"%04d-%02d-%02d %02d:%02d:%02d\",\"setting\":%s,"
           "\"beepMs\":%u,\"clicks\":%u,\"errors\":%u,\"segments\":[",
           (unsigned)TICK_MS, elapsed_ms, watch.tm_year, watch.tm_mon, watch.tm_mday,
           watch.tm_hour, watch.tm_min, watch.tm_sec,
           Clock_IsSetting() ? "true" : "false", beep_ms, clicks, errors);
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
    SetSeconds();
    Buttons_Init();
    Keypad_Init();
    Clock_Init();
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
        while (count--) Tick();
        if (!Save(argv[1])) {
            fputs("Could not save simulated EEPROM\n", stderr);
            return EXIT_FAILURE;
        }
        Show();
    }
    return EXIT_SUCCESS;
}
