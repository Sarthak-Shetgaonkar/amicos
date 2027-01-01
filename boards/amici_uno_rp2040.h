/* Board definition for the amiciSmart "Uno" RP2040 board.
 * Peripheral pins are NOT fixed here: they are runtime settings (see src/board.c). */
#ifndef _BOARDS_AMICI_UNO_RP2040_H
#define _BOARDS_AMICI_UNO_RP2040_H

pico_board_cmake_set(PICO_PLATFORM, rp2040)

#define AMICI_UNO_RP2040

/* Conservative flash settings so that either a W25Q-type 2 MB or 16 MB chip boots. */
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 4
#endif
/* Upper bound only. The real size is read from the flash chip at boot. */
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (16 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (16 * 1024 * 1024)
#endif
/* Some clone boards have slow-starting crystals. */
#ifndef PICO_XOSC_STARTUP_DELAY_MULTIPLIER
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64
#endif
#ifndef PICO_RP2040_B0_SUPPORTED
#define PICO_RP2040_B0_SUPPORTED 1
#endif

#endif
