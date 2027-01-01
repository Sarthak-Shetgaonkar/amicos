#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/clocks.h"
#include "hardware/i2c.h"
#include "display.h"
#include "hardware/pwm.h"
#include "board.h"
#include "console.h"
#include "kernel.h"
#include "shell.h"

static int need_pin(const char *s) {
    int p = shell_pin(s);
    if (p < 0) kprintf("bad pin '%s' (0-29, d0-d13, a0-a3)\n", s);
    return p;
}

static void cmd_gpio(int argc, char **argv) {
    if (argc < 3) goto usage;
    int p = need_pin(argv[2]);
    if (p < 0) return;
    if (gpio_get_function(p) != GPIO_FUNC_SIO) gpio_init(p);
    if (!strcmp(argv[1], "read")) {
        if (argc > 3) {
            gpio_set_dir(p, GPIO_IN);
            gpio_set_pulls(p, !strcmp(argv[3], "up"), !strcmp(argv[3], "down"));
            busy_wait_us(10);
        }
        kprintf("%d\n", gpio_get(p));
    } else if (!strcmp(argv[1], "write") && argc == 4) {
        gpio_put(p, atoi(argv[3]) != 0);
        gpio_set_dir(p, GPIO_OUT);
    } else if (!strcmp(argv[1], "toggle")) {
        gpio_set_dir(p, GPIO_OUT);
        gpio_xor_mask(1u << p);
    } else goto usage;
    return;
usage:
    kprintf("usage: gpio read <pin> [up|down] | write <pin> 0|1 | toggle <pin>\n");
}

static void cmd_led(int argc, char **argv) {
    if (argc != 2 || (strcmp(argv[1], "on") && strcmp(argv[1], "off"))) {
        kprintf("usage: led on|off\n");
        return;
    }
    led_set(!strcmp(argv[1], "on"));
}

static void cmd_blink(int argc, char **argv) {
    uint32_t ms = argc > 1 ? strtoul(argv[1], NULL, 10) : 500;
    int p = argc > 2 ? need_pin(argv[2]) : pins.led;
    if (p < 0) return;
    if (ms < 10) ms = 10;
    gpio_init(p);
    gpio_set_dir(p, GPIO_OUT);
    bool on = false;
    do gpio_put(p, on = !on); while (shell_nap(ms));
    gpio_put(p, 0);
}

static void cmd_adc(int argc, char **argv) {
    int first = 26, last = 29;
    if (argc > 1) {
        int p = shell_pin(argv[1]);
        if (p < 26) { kprintf("adc: only a0-a3 (GPIO26-29)\n"); return; }
        first = last = p;
    }
    for (int p = first; p <= last; p++) {
        adc_gpio_init(p);
        uint16_t raw = adc_read_channel(p - 26);
        kprintf("a%d %4u %.3f V\n", p - 26, raw, raw * 3.3 / 4095);
    }
}

static void cmd_temp(int argc, char **argv) { kprintf("%.1f C\n", board_temperature()); }

static void cmd_pwm(int argc, char **argv) {
    if (argc < 3) goto usage;
    int p = need_pin(argv[1]);
    if (p < 0) return;
    if (!strcmp(argv[2], "off")) {
        gpio_init(p);
        return;
    }
    if (argc != 4) goto usage;
    float freq = strtof(argv[2], NULL), duty = strtof(argv[3], NULL);
    if (freq < 8 || freq > 1000000 || duty < 0 || duty > 100) goto usage;
    float sys = clock_get_hz(clk_sys);
    float div = sys / (freq * 65536.0f);
    div = div < 1 ? 1 : ((int)(div * 16) + 1) / 16.0f;     /* round up to 1/16 */
    uint32_t wrap = (uint32_t)(sys / (div * freq)) - 1;
    uint slice = pwm_gpio_to_slice_num(p);
    pwm_set_clkdiv(slice, div);
    pwm_set_wrap(slice, wrap);
    pwm_set_gpio_level(p, (uint16_t)((wrap + 1) * duty / 100));
    gpio_set_function(p, GPIO_FUNC_PWM);
    pwm_set_enabled(slice, true);
    return;
usage:
    kprintf("usage: pwm <pin> <8..1000000 Hz> <0..100 %%>  |  pwm <pin> off\n");
}

static void cmd_neo(int argc, char **argv) {
    static const struct { const char *name; uint8_t r, g, b; } colors[] = {
        { "off", 0, 0, 0 },    { "red", 32, 0, 0 },   { "green", 0, 32, 0 },
        { "blue", 0, 0, 32 },  { "white", 24, 24, 24 },
    };
    if (argc == 2) {
        for (unsigned i = 0; i < count_of(colors); i++)
            if (!strcmp(argv[1], colors[i].name)) {
                neo_set(colors[i].r, colors[i].g, colors[i].b);
                return;
            }
    } else if (argc == 4) {
        neo_set(atoi(argv[1]), atoi(argv[2]), atoi(argv[3]));
        return;
    }
    kprintf("usage: neo <r> <g> <b> | off|red|green|blue|white\n");
}

static void cmd_rainbow(int argc, char **argv) {
    uint8_t hue = 0;
    do {
        uint8_t h = hue % 85, up = h * 3 / 4, down = (84 - h) * 3 / 4;
        if (hue < 85) neo_set(down, up, 0);
        else if (hue < 170) neo_set(0, down, up);
        else neo_set(up, 0, down);
        hue++;                               /* uint8_t wraps at 256 */
    } while (shell_nap(20));
    neo_set(0, 0, 0);
}

static void cmd_i2c(int argc, char **argv) {
    if (argc < 2) goto usage;
    if (!pins_i2c_valid()) { kprintf("i2c: sda/scl pins can't form a bus (see pins)\n"); return; }
    i2c_inst_t *bus = ((pins.sda / 2) & 1) ? i2c1 : i2c0;
    bool scan = !strcmp(argv[1], "scan");
    bool rd = !strcmp(argv[1], "read") && argc == 4;
    bool wr = !strcmp(argv[1], "write") && argc >= 4;
    if (!scan && !rd && !wr) goto usage;

    i2c_bus_lock();
    i2c_init(bus, 100 * 1000);
    gpio_set_function(pins.sda, GPIO_FUNC_I2C);
    gpio_set_function(pins.scl, GPIO_FUNC_I2C);
    gpio_pull_up(pins.sda);
    gpio_pull_up(pins.scl);

    uint8_t data[16];
    if (scan) {
        int found = 0;
        for (int a = 8; a < 0x78 && !shell_stop(); a++) {
            int r = i2c_read_timeout_us(bus, a, data, 1, false, 3000);
            if (r == PICO_ERROR_TIMEOUT) { kprintf("bus stuck: check wiring\n"); break; }
            if (r >= 0) { kprintf("device at 0x%02x\n", a); found++; }
        }
        kprintf("%d device(s)\n", found);
    } else {
        int addr = strtol(argv[2], NULL, 0) & 0x7f;
        int n = 0, r;
        if (rd) {
            n = atoi(argv[3]);
            if (n < 1 || n > (int)sizeof data) n = 1;
            r = i2c_read_timeout_us(bus, addr, data, n, false, 20000);
            if (r >= 0) {
                for (int i = 0; i < r; i++) kprintf("%02x ", data[i]);
                kprintf("\n");
            }
        } else {
            for (int i = 3; i < argc; i++) data[n++] = strtol(argv[i], NULL, 0);
            r = i2c_write_timeout_us(bus, addr, data, n, false, 20000);
        }
        if (r < 0) kprintf("i2c: no answer from 0x%02x\n", addr);
    }
    i2c_bus_unlock();
    return;
usage:
    kprintf("usage: i2c scan | read <addr> <n> | write <addr> <byte>...\n");
}

static void cmd_pins(int argc, char **argv) {
    if (argc == 1) {
        kprintf("led=%d neo=%d sda=%d scl=%d\n", pins.led, pins.neo, pins.sda, pins.scl);
        kprintf("sd: sck=%d mosi=%d miso=%d cs=%d\n", pins.sck, pins.mosi, pins.miso, pins.cs);
        return;
    }
    if (argc == 2 && !strcmp(argv[1], "reset")) {
        pins_defaults();
    } else if (argc != 3 || !pins_set(argv[1], shell_pin(argv[2]))) {
        kprintf("usage: pins | pins <led|neo|sda|scl|sck|mosi|miso|cs> <pin> | pins reset\n");
        return;
    }
    if (!pins_save()) kprintf("pins: could not save\n");
}

const command_t hw_commands[] = {
    { "gpio",    cmd_gpio,    "gpio read|write|toggle",   "digital pins" },
    { "adc",     cmd_adc,     "adc [a0-a3]",              "analog read" },
    { "pwm",     cmd_pwm,     "pwm <pin> <hz> <duty%>",   "PWM / servo (50 Hz)" },
    { "led",     cmd_led,     "led on|off",               "built-in LED" },
    { "blink",   cmd_blink,   "blink [ms] [pin]",         "blink until stopped" },
    { "neo",     cmd_neo,     "neo <r> <g> <b>|colour",   "RGB NeoPixel" },
    { "rainbow", cmd_rainbow, "rainbow",                  "cycle the NeoPixel" },
    { "i2c",     cmd_i2c,     "i2c scan|read|write",      "sensor connector" },
    { "temp",    cmd_temp,    "temp",                     "chip temperature" },
    { "pins",    cmd_pins,    "pins [name pin|reset]",    "show/change board pins" },
    { 0 }
};
