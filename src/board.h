/* Board-level things: pin assignments, flash size, NeoPixel, LED, crash handling. */
#ifndef BOARD_H
#define BOARD_H
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int led, neo, sda, scl, sck, mosi, miso, cs;
} pins_t;

extern pins_t pins;

typedef struct { uint32_t magic; pins_t pins; uint32_t check; } settings_t;
void     pins_record(settings_t *s);
void     pins_load_shared(void);       /* from the loader settings sector */
void     pins_publish(void);           /* to the loader settings sector */

void     board_init(void);             /* crash flag, flash size, default pins */
bool     board_crashed_last_boot(void);
void     board_panic(void) __attribute__((noreturn));
uint32_t board_flash_size(void);
uint32_t board_flash_jedec(void);
float    board_temperature(void);

void     pins_defaults(void);
void     pins_load(void);              /* reads pins.cfg from flash */
bool     pins_save(void);
bool     pins_set(const char *name, int gpio);   /* false: unknown name / bad pin */
bool     pins_i2c_valid(void);
bool     pins_spi_valid(void);

void     neo_set(uint8_t r, uint8_t g, uint8_t b);
void     led_set(bool on);
uint16_t adc_read_channel(unsigned channel);

#endif
