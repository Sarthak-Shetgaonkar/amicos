/* microSD in SPI mode, exposed as the block device FatFs expects. */
#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "board.h"
#include "sdcard.h"
#include "ff.h"
#include "diskio.h"

static spi_inst_t *spi;
static int cs_pin;
static bool ready, block_addressed;

void sd_invalidate(void) { ready = false; }

static uint8_t xfer(uint8_t out) {
    uint8_t in;
    spi_write_read_blocking(spi, &out, &in, 1);
    return in;
}

static bool wait_byte_ff(uint32_t ms) {
    absolute_time_t end = make_timeout_time_ms(ms);
    do {
        if (xfer(0xff) == 0xff) return true;
    } while (!time_reached(end));
    return false;
}

static void release(void) {
    gpio_put(cs_pin, 1);
    xfer(0xff);
}

/* Sends a command and returns the R1 byte. Leaves the card selected. */
static uint8_t command(uint8_t cmd, uint32_t arg) {
    release();
    gpio_put(cs_pin, 0);
    if (cmd != 0 && !wait_byte_ff(500)) return 0xff;
    uint8_t packet[6] = { 0x40 | cmd, arg >> 24, arg >> 16, arg >> 8, arg,
                          cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01 };
    spi_write_blocking(spi, packet, sizeof packet);
    uint8_t r = 0xff;
    for (int i = 0; i < 10 && (r & 0x80); i++) r = xfer(0xff);
    return r;
}

static bool card_init(void) {
    if (!pins_spi_valid()) return false;
    spi = ((pins.sck / 8) & 1) ? spi1 : spi0;
    cs_pin = pins.cs;

    spi_init(spi, 400 * 1000);
    gpio_set_function(pins.sck, GPIO_FUNC_SPI);
    gpio_set_function(pins.mosi, GPIO_FUNC_SPI);
    gpio_set_function(pins.miso, GPIO_FUNC_SPI);
    gpio_pull_up(pins.miso);
    gpio_init(cs_pin);
    gpio_put(cs_pin, 1);
    gpio_set_dir(cs_pin, GPIO_OUT);
    for (int i = 0; i < 10; i++) xfer(0xff);      /* wake-up clocks */

    uint8_t r = 0xff;
    for (int i = 0; i < 10 && r != 1; i++) r = command(0, 0);
    if (r != 1) goto fail;

    bool v2 = command(8, 0x1aa) == 1;
    if (v2) for (int i = 0; i < 4; i++) xfer(0xff);

    absolute_time_t end = make_timeout_time_ms(1500);
    do {
        command(55, 0);
        r = command(41, v2 ? 0x40000000 : 0);
    } while (r != 0 && !time_reached(end));
    if (r != 0) goto fail;

    block_addressed = false;
    if (v2 && command(58, 0) == 0) {
        block_addressed = xfer(0xff) & 0x40;
        for (int i = 0; i < 3; i++) xfer(0xff);
    }
    if (!block_addressed && command(16, 512) != 0) goto fail;

    release();
    spi_set_baudrate(spi, 10 * 1000 * 1000);
    return true;
fail:
    release();
    return false;
}

static bool read_block(uint8_t *buf, uint32_t lba) {
    bool ok = false;
    if (command(17, block_addressed ? lba : lba * 512) == 0) {
        absolute_time_t end = make_timeout_time_ms(300);
        uint8_t token;
        do token = xfer(0xff); while (token == 0xff && !time_reached(end));
        if (token == 0xfe) {
            spi_read_blocking(spi, 0xff, buf, 512);
            xfer(0xff); xfer(0xff);                 /* CRC */
            ok = true;
        }
    }
    release();
    return ok;
}

static bool write_block(const uint8_t *buf, uint32_t lba) {
    bool ok = false;
    if (command(24, block_addressed ? lba : lba * 512) == 0) {
        xfer(0xff);
        xfer(0xfe);                                 /* start token */
        spi_write_blocking(spi, buf, 512);
        xfer(0xff); xfer(0xff);                     /* CRC */
        if ((xfer(0xff) & 0x1f) == 0x05) ok = wait_byte_ff(600);
    }
    release();
    return ok;
}

DSTATUS disk_status(BYTE pdrv) { return ready ? 0 : STA_NOINIT; }

DSTATUS disk_initialize(BYTE pdrv) {
    ready = card_init();
    return disk_status(pdrv);
}

DRESULT disk_read(BYTE pdrv, BYTE *buf, LBA_t sector, UINT count) {
    if (!ready) return RES_NOTRDY;
    for (; count; count--, sector++, buf += 512)
        if (!read_block(buf, sector)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buf, LBA_t sector, UINT count) {
    if (!ready) return RES_NOTRDY;
    for (; count; count--, sector++, buf += 512)
        if (!write_block(buf, sector)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buf) {
    return cmd == CTRL_SYNC ? RES_OK : RES_PARERR;  /* writes are synchronous */
}
