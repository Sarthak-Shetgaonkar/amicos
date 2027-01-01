/* AmicOS loader. The RP2040 cannot boot from an SD card, so this sits at the
 * start of flash and does the next best thing: at every power-up it looks for
 * amicos.uf2 on the card, installs it if it differs from what is in flash, and
 * starts the OS. It never writes outside the OS area, so it cannot erase
 * itself or your files.
 *
 * NeoPixel: blue = installing, red flashes = bad file / failed,
 *           slow red blink = no OS yet, insert a card. */
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "hardware/structs/nvic.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/systick.h"
#include "ws2812.pio.h"
#include "board.h"
#include "layout.h"
#include "sdcard.h"
#include "ff.h"

#define RAM_TOP 0x20042000u

typedef struct {
    uint32_t magic0, magic1, flags, addr, size, block_no, num_blocks, family;
    uint8_t data[476];
    uint32_t magic2;
} uf2_block_t;

static FATFS fs;
static FIL file;
static uf2_block_t blk;
static uint8_t sector[FLASH_SECTOR_SIZE], first_sector[FLASH_SECTOR_SIZE];
static uint neo_offset;

static void neo(uint8_t r, uint8_t g, uint8_t b) {
    pio_sm_put_blocking(pio0, 0, ((uint32_t)g << 24) | ((uint32_t)r << 16) | ((uint32_t)b << 8));
    busy_wait_us(350);
}

static void signal(uint8_t r, uint8_t g, uint8_t b) {
    gpio_put(pins.led, r || g || b);
    neo(r, g, b);
}

static void blink_error(void) {
    for (int i = 0; i < 3; i++) {
        signal(40, 0, 0);
        busy_wait_ms(150);
        signal(0, 0, 0);
        busy_wait_ms(150);
    }
}

static bool vectors_ok(const uint32_t *v) {
    uint32_t sp = v[0], reset = v[1];
    return sp > SRAM_BASE && sp <= RAM_TOP && (reset & 1) &&
           reset > APP_BASE && reset < APP_END;
}

/* Reads block n of the file into blk. Rejects anything that is not part of an
 * OS image: wrong chip, wrong address, out of order. */
static bool read_uf2_block(uint32_t n, uint32_t total, uint32_t min_addr) {
    UINT got = 0;
    if (f_read(&file, &blk, sizeof blk, &got) != FR_OK || got != sizeof blk) return false;
    return blk.magic0 == 0x0A324655u && blk.magic1 == 0x9E5D5157u && blk.magic2 == 0x0AB16F30u &&
           blk.flags == 0x2000u && blk.family == 0xE48BFF56u && blk.size == FLASH_PAGE_SIZE &&
           blk.block_no == n && (n == 0 || blk.num_blocks == total) &&
           blk.addr >= min_addr && blk.addr % FLASH_PAGE_SIZE == 0 &&
           blk.addr <= APP_END - FLASH_PAGE_SIZE;
}

/* Checks the whole file. Returns -1 if unusable, 0 if flash already holds it,
 * 1 if it differs. */
static int check_image(void) {
    uint32_t n = 0, total = 1, next = APP_BASE;
    bool differs = false, has_vectors = false;
    if (f_lseek(&file, 0) != FR_OK) return -1;
    do {
        if (!read_uf2_block(n, total, next)) return -1;
        if (n == 0) {
            total = blk.num_blocks;
            if (blk.addr != APP_BASE || !total) return -1;
        }
        if (blk.addr == APP_VECTORS) {
            if (!vectors_ok((const uint32_t *)blk.data)) return -1;
            has_vectors = true;
        }
        if (memcmp(blk.data, (const void *)blk.addr, FLASH_PAGE_SIZE)) differs = true;
        next = blk.addr + FLASH_PAGE_SIZE;
    } while (++n < total);
    return has_vectors ? differs : -1;
}

static void erase_sector(uint32_t addr) {
    uint32_t s = save_and_disable_interrupts();
    flash_range_erase(addr - XIP_BASE, FLASH_SECTOR_SIZE);
    restore_interrupts(s);
}

static void program(uint32_t addr, const uint8_t *data, uint32_t len) {
    uint32_t s = save_and_disable_interrupts();
    flash_range_program(addr - XIP_BASE, data, len);
    restore_interrupts(s);
}

static bool write_sector(uint32_t addr, const uint8_t *data) {
    if (!memcmp((const void *)addr, data, FLASH_SECTOR_SIZE)) return true;
    erase_sector(addr);
    program(addr, data, FLASH_SECTOR_SIZE);
    return !memcmp((const void *)addr, data, FLASH_SECTOR_SIZE);
}

/* The first sector is erased before anything else changes and written after
 * everything else, its vector table page last of all. So an interrupted install
 * never leaves something that looks bootable. */
static bool install(void) {
    uint32_t n = 0, total = 1, next = APP_BASE, current = APP_BASE;
    if (f_lseek(&file, 0) != FR_OK) return false;
    erase_sector(APP_BASE);
    memset(sector, 0xff, sizeof sector);
    do {
        if (!read_uf2_block(n, total, next)) return false;
        if (n == 0) total = blk.num_blocks;
        uint32_t base = blk.addr & ~(FLASH_SECTOR_SIZE - 1);
        if (base != current) {
            if (current == APP_BASE) memcpy(first_sector, sector, sizeof sector);
            else if (!write_sector(current, sector)) return false;
            memset(sector, 0xff, sizeof sector);
            current = base;
        }
        memcpy(sector + (blk.addr - base), blk.data, FLASH_PAGE_SIZE);
        next = blk.addr + FLASH_PAGE_SIZE;
    } while (++n < total);
    if (current == APP_BASE) memcpy(first_sector, sector, sizeof sector);
    else if (!write_sector(current, sector)) return false;
    const uint32_t vec = APP_VECTORS - APP_BASE, rest = vec + FLASH_PAGE_SIZE;
    program(APP_BASE, first_sector, vec);
    program(APP_BASE + rest, first_sector + rest, FLASH_SECTOR_SIZE - rest);
    program(APP_VECTORS, first_sector + vec, FLASH_PAGE_SIZE);
    return !memcmp((const void *)APP_BASE, first_sector, FLASH_SECTOR_SIZE);
}

static bool mount_card(void) {
    if (!pins_spi_valid()) return false;
    for (int attempt = 0; attempt < 3; attempt++) {   /* cards can be slow at power-on */
        sd_invalidate();
        if (f_mount(&fs, "", 1) == FR_OK) return true;
        busy_wait_ms(100);
    }
    return false;
}

static uint32_t update_from_card(void) {
    if (!mount_card()) return LOADER_NO_CARD;
    uint32_t result = LOADER_NO_FILE;
    if (f_open(&file, SD_OS_FILE, FA_READ) == FR_OK) {
        int state = check_image();
        if (state < 0) {
            result = LOADER_BAD_FILE;
        } else if (state == 0) {
            result = LOADER_SAME;
        } else {
            signal(0, 0, 40);
            if (install() && check_image() == 0) {
                result = LOADER_UPDATED;
            } else {
                erase_sector(APP_BASE);      /* don't start a damaged OS */
                result = LOADER_FAILED;
            }
            signal(0, 0, 0);
        }
        f_close(&file);
    }
    f_unmount("");
    return result;
}

static void __attribute__((noreturn)) start_os(void) {
    const uint32_t *vectors = (const uint32_t *)APP_VECTORS;
    pio_sm_set_enabled(pio0, 0, false);
    __asm volatile("cpsid i");
    systick_hw->csr = 0;
    nvic_hw->icer = 0xffffffffu;
    nvic_hw->icpr = 0xffffffffu;
    scb_hw->vtor = APP_VECTORS;
    __asm volatile(
        "msr msp, %0 \n"
        "cpsie i     \n"
        "bx %1       \n"
        : : "r"(vectors[0]), "r"(vectors[1]));
    __builtin_unreachable();
}

int main(void) {
    pins_defaults();
    pins_load_shared();
    gpio_init(pins.led);
    gpio_set_dir(pins.led, GPIO_OUT);
    neo_offset = pio_add_program(pio0, &ws2812_program);
    pio_sm_claim(pio0, 0);
    ws2812_program_init(pio0, 0, neo_offset, pins.neo, 800000);

    for (;;) {
        uint32_t result = update_from_card();
        watchdog_hw->scratch[1] = LOADER_MAGIC | result;
        if (result == LOADER_BAD_FILE || result == LOADER_FAILED) blink_error();
        if (vectors_ok((const uint32_t *)APP_VECTORS)) start_os();

        signal(40, 0, 0);            /* nothing to run: wait for a card */
        busy_wait_ms(500);
        signal(0, 0, 0);
        busy_wait_ms(500);
    }
}
