/* Pin assignments, used by both the loader and the OS. */
#include <string.h>
#include "board.h"
#include "layout.h"

#define SETTINGS_MAGIC 0x534E4950u   /* "PINS" */

pins_t pins;

/* Defaults follow the Adafruit Metro RP2040 layout, which matches this board's
 * advertised features. If your board differs, change them with "pins". */
void pins_defaults(void) {
    pins = (pins_t){ .led = 13, .neo = 14, .sda = 16, .scl = 17,
                     .sck = 18, .mosi = 19, .miso = 20, .cs = 23 };
}

bool pins_spi_valid(void) {
    int bus = (pins.sck / 8) & 1;
    return pins.sck % 4 == 2 && pins.mosi % 4 == 3 && pins.miso % 4 == 0 &&
           ((pins.mosi / 8) & 1) == bus && ((pins.miso / 8) & 1) == bus;
}

static uint32_t checksum(const pins_t *p) {
    const uint32_t *w = (const uint32_t *)p;
    uint32_t sum = SETTINGS_MAGIC;
    for (unsigned i = 0; i < sizeof *p / 4; i++) sum = sum * 31 + w[i];
    return sum;
}

void pins_record(settings_t *s) {
    s->magic = SETTINGS_MAGIC;
    s->pins = pins;
    s->check = checksum(&pins);
}

/* Takes the pins the OS last saved for the loader, if there are any. */
void pins_load_shared(void) {
    const settings_t *s = (const settings_t *)SETTINGS_ADDR;
    if (s->magic == SETTINGS_MAGIC && s->check == checksum(&s->pins)) pins = s->pins;
}
