/* 1.3" I2C OLED (mirrors the terminal) with a battery line. */
#ifndef DISPLAY_H
#define DISPLAY_H

/* ---- change these to match your parts ---------------------------------- */
#define OLED_ADDR        0x3C   /* some modules: 0x3D */
#define OLED_COL_OFFSET  2      /* 2 = SH1106 (most 1.3"), 0 = SSD1306 */
#define BATT_PIN         26     /* a0 */
#define BATT_DIVIDER     2.0f   /* two equal resistors */

void i2c_bus_lock(void);        /* shared with the 'i2c' command */
void i2c_bus_unlock(void);
void display_task(void *arg);

#endif
