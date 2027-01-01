#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/i2c.h"
#include "board.h"
#include "display.h"
#include "font5x7.h"
#include "kernel.h"
#include "term.h"

#define TIMEOUT_US 50000

static kmutex_t bus_lock;
static i2c_inst_t *bus;

void i2c_bus_lock(void)   { kmutex_lock(&bus_lock); }
void i2c_bus_unlock(void) { kmutex_unlock(&bus_lock); }

static bool send(uint8_t addr, const uint8_t *d, int n) {
    return i2c_write_timeout_us(bus, addr, d, n, false, TIMEOUT_US) == n;
}

/* ---- OLED, 128x64 ------------------------------------------------------- */
static bool oled_init(void) {
    static const uint8_t cmds[] = {
        0x00,                                   /* command stream */
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0xAD, 0x8B,                             /* SH1106 charge pump */
        0x8D, 0x14,                             /* SSD1306 charge pump */
        0xA1, 0xC8, 0xDA, 0x12, 0x81, 0x7F, 0xD9, 0x22, 0xDB, 0x35,
        0xA4, 0xA6, 0xAF,
    };
    return send(OLED_ADDR, cmds, sizeof cmds);
}

/* Page 0 is the battery; the terminal is on the 7 pages below it. */
static bool oled_draw(const char *status) {
    char top[TERM_COLS + 1];
    snprintf(top, sizeof top, "%-*s", TERM_COLS, status);
    for (int page = 0; page <= TERM_ROWS; page++) {
        uint8_t pos[] = { 0x00, 0xB0 | page, OLED_COL_OFFSET & 0x0F, 0x10 | (OLED_COL_OFFSET >> 4) };
        uint8_t buf[129] = { 0x40 };            /* data stream, rest blank */
        const char *text = page ? term_row(page - 1) : top;
        for (int c = 0; c < TERM_COLS; c++)
            memcpy(&buf[1 + c * 6], font5x7[text[c] - 32], 5);
        if (!send(OLED_ADDR, pos, sizeof pos) || !send(OLED_ADDR, buf, sizeof buf)) return false;
    }
    return true;
}

/* ---- battery ------------------------------------------------------------ */
static int battery_millivolts(void) {
    uint32_t sum = 0;
    adc_gpio_init(BATT_PIN);
    for (int i = 0; i < 32; i++) sum += adc_read_channel(BATT_PIN - 26);
    return (int)(sum / 32.0f * 3300.0f / 4096.0f * BATT_DIVIDER);
}

static void battery_text(char *out, size_t size) {
    int mv = battery_millivolts();
    if (mv < 2500)
        snprintf(out, size, "No battery");
    else
        snprintf(out, size, "Batt %3d%%  %d.%02dV", battery_percent(mv), mv / 1000, mv % 1000 / 10);
}

/* ---- task --------------------------------------------------------------- */
static void bus_start(unsigned hz) {
    bus = ((pins.sda / 2) & 1) ? i2c1 : i2c0;
    i2c_init(bus, hz);
    gpio_set_function(pins.sda, GPIO_FUNC_I2C);
    gpio_set_function(pins.scl, GPIO_FUNC_I2C);
    gpio_pull_up(pins.sda);
    gpio_pull_up(pins.scl);
}

void display_task(void *arg) {
    static char shown[TERM_ROWS * TERM_COLS];
    char status[TERM_COLS + 1] = "";
    bool oled = false;
    uint64_t next_slow = 0;

    for (;;) {
        if (pins_i2c_valid()) {
            bool slow = time_us_64() >= next_slow;     /* once a second */
            if (slow) {
                next_slow = time_us_64() + 1000000;
                battery_text(status, sizeof status);
            }

            i2c_bus_lock();
            bool changed = memcmp(shown, term_row(0), sizeof shown) != 0;
            if (slow || (oled && changed)) {
                bus_start(400 * 1000);
                if (!oled) oled = oled_init();          /* retries if plugged in late */
                if (oled) {
                    memcpy(shown, term_row(0), sizeof shown);
                    oled = oled_draw(status);
                }
            }
            i2c_bus_unlock();
        }
        task_sleep(100);
    }
}
