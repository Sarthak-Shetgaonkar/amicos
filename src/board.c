#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "ws2812.pio.h"
#include "board.h"
#include "layout.h"
#include "kernel.h"
#include "vfs.h"

#define CRASH_MAGIC 0xDEADB007u

static bool crashed;
static uint32_t flash_size = 2 * 1024 * 1024, jedec;

static const struct { const char *name; size_t off; } fields[] = {
#define F(n) { #n, offsetof(pins_t, n) }
    F(led), F(neo), F(sda), F(scl), F(sck), F(mosi), F(miso), F(cs),
#undef F
};

bool pins_set(const char *name, int gpio) {
    if (gpio < 0 || gpio > 29) return false;
    for (unsigned i = 0; i < count_of(fields); i++)
        if (!strcmp(name, fields[i].name)) {
            *(int *)((char *)&pins + fields[i].off) = gpio;
            return true;
        }
    return false;
}

void pins_load(void) {
    char buf[200];
    int n = vfs_read_all("pins.cfg", buf, sizeof buf - 1);
    if (n <= 0) return;
    buf[n] = 0;
    for (char *line = strtok(buf, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        pins_set(line, atoi(eq + 1));
    }
}

bool pins_save(void) {
    char buf[200];
    int n = 0;
    for (unsigned i = 0; i < count_of(fields); i++)
        n += snprintf(buf + n, sizeof buf - n, "%s=%d\n", fields[i].name,
                      *(int *)((char *)&pins + fields[i].off));
    pins_publish();
    return vfs_write_all("pins.cfg", buf, n, false) == 0;
}

/* Keeps the loader's copy of the pins in step, so it can find the SD card. */
void pins_publish(void) {
    static uint8_t page[FLASH_PAGE_SIZE];
    settings_t s;
    pins_record(&s);
    if (!memcmp((const void *)SETTINGS_ADDR, &s, sizeof s)) return;
    memset(page, 0xff, sizeof page);
    memcpy(page, &s, sizeof s);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(SETTINGS_ADDR - XIP_BASE, FLASH_SECTOR_SIZE);
    flash_range_program(SETTINGS_ADDR - XIP_BASE, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq);
}

/* RP2040 ties each I2C / SPI signal to particular GPIO numbers. */
bool pins_i2c_valid(void) {
    return pins.sda % 2 == 0 && pins.scl % 2 == 1 &&
           (pins.sda / 2) % 2 == (pins.scl / 2) % 2;
}

void board_init(void) {
    crashed = watchdog_hw->scratch[0] == CRASH_MAGIC;
    watchdog_hw->scratch[0] = 0;

    uint8_t tx[4] = { 0x9f, 0, 0, 0 }, rx[4] = { 0 };
    uint32_t s = save_and_disable_interrupts();
    flash_do_cmd(tx, rx, sizeof tx);
    restore_interrupts(s);
    jedec = (rx[1] << 16) | (rx[2] << 8) | rx[3];
    if (rx[3] >= 20 && rx[3] <= 24) flash_size = 1u << rx[3];

    adc_init();
    adc_set_temp_sensor_enabled(true);
    pins_defaults();
}

bool board_crashed_last_boot(void) { return crashed; }
uint32_t board_flash_size(void) { return flash_size; }
uint32_t board_flash_jedec(void) { return jedec; }

void board_panic(void) {
    watchdog_hw->scratch[0] = CRASH_MAGIC;
    watchdog_reboot(0, 0, 10);
    for (;;) tight_loop_contents();
}

void isr_hardfault(void) { board_panic(); }

uint16_t adc_read_channel(unsigned channel) {
    uint32_t s = save_and_disable_interrupts();   /* select + read must not split */
    adc_select_input(channel);
    uint16_t v = adc_read();
    restore_interrupts(s);
    return v;
}

float board_temperature(void) {
    float volts = adc_read_channel(4) * 3.3f / 4096;
    return 27.0f - (volts - 0.706f) / 0.001721f;
}

void led_set(bool on) {
    if (gpio_get_function(pins.led) != GPIO_FUNC_SIO) gpio_init(pins.led);
    gpio_set_dir(pins.led, GPIO_OUT);
    gpio_put(pins.led, on);
}

void neo_set(uint8_t r, uint8_t g, uint8_t b) {
    static kmutex_t lock;
    static int sm = -1, active_pin = -1;
    static uint offset;

    kmutex_lock(&lock);
    if (sm < 0) {
        offset = pio_add_program(pio0, &ws2812_program);
        sm = pio_claim_unused_sm(pio0, true);
    }
    if (active_pin != pins.neo || gpio_get_function(pins.neo) != GPIO_FUNC_PIO0) {
        pio_sm_set_enabled(pio0, sm, false);
        ws2812_program_init(pio0, sm, offset, pins.neo, 800000);
        active_pin = pins.neo;
    }
    pio_sm_put_blocking(pio0, sm, ((uint32_t)g << 24) | ((uint32_t)r << 16) | ((uint32_t)b << 8));
    busy_wait_us(350);                 /* finish shifting + latch time */
    kmutex_unlock(&lock);
}
