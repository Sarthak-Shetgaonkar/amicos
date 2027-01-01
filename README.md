# AmicOS 1.2

A small multitasking shell OS for the amiciSmart Uno RP2040 board.

**The RP2040 cannot boot from an SD card.** It only runs programs from its onboard flash.
So you install a small loader once over USB, and from then on it picks up the OS from your
card.

| File | Where it goes |
|---|---|
| `amicos_usb_install.uf2` | onto the board over USB, once (loader + OS) |
| `amicos.uf2` | top level of the SD card (the OS) |

## Step 1: install over USB (once)

**This erases what is on the board** (MicroPython, CircuitPython or Arduino files included),
so back up first.

1. Plug the board into your computer with a USB-C data cable.
2. Hold **BOOT**, tap **RESET**, release **BOOT**. A drive called `RPI-RP2` appears.
3. Drag `amicos_usb_install.uf2` onto it. The board restarts and the NeoPixel turns green.

## Step 2: the SD card

1. Use a **FAT32** card. 32 GB cards normally come that way. If yours was used in a
   Raspberry Pi or shows as exFAT, reformat it (this erases the card), for example with the
   SD Association's "SD Memory Card Formatter".
2. Copy `amicos.uf2` to the top level of the card. Eject it properly.
3. Put the card in the board and press **RESET**.
4. Open the board's serial port in PuTTY or Tera Term (Windows), or
   `screen /dev/ttyACM0 115200` (Linux; on macOS the port is `/dev/cu.usbmodem...`).
   Press Enter and type `info`. The `Loader:` line should say
   `amicos.uf2 on card matches the installed OS`.

To update the OS later, replace `amicos.uf2` on the card and press RESET. The loader copies
it into flash only when it differs. Your files and pin settings are kept. Once installed,
the OS also runs without the card. While the card is in, **its `amicos.uf2` always wins**
over one installed by USB.

The Arduino Serial Monitor mostly works if line ending is "Newline", but it can't send
Ctrl-C or arrow keys.

## NeoPixel signals

| Light | Meaning |
|---|---|
| Blue | installing from the card |
| Green | OS running |
| 3 red flashes | `amicos.uf2` on the card is damaged or wrong, or the install failed |
| Slow red blink | no working OS in flash and no usable card |

## Check the pins (do this once)

The seller does not publish a pinout. The defaults are copied from the Adafruit Metro
RP2040, whose features match this board's listing. Test them with no shields attached:

| Test | Uses | Default GPIO |
|---|---|---|
| `ls sd:` with a card inserted | microSD | SCK 18, MOSI 19, MISO 20, CS 23 |
| `neo blue` | NeoPixel | 14 |
| `blink` (Ctrl-C to stop) | built-in LED | 13 |
| `i2c scan` with a sensor plugged in | I2C connector | SDA 16, SCL 17 |

If one does nothing, change it, for example `pins cs 17` or `pins neo 16`. The setting is
saved and the loader uses it too. `pins reset` restores the defaults.

## Start screen and menu

A text start screen appears when you open the terminal. Type `menu` for a numbered menu.
Use PuTTY or Tera Term: the Arduino Serial Monitor shows the clear-screen code as stray characters.

| Key | Menu item |
|---|---|
| 1 | system info |
| 2 | running tasks |
| 3 | files on the board |
| 4 | files on the SD card |
| 5 | temperature and analog readings |
| 6 | rainbow light (Ctrl-C stops it) |
| 7 | all commands |
| 8 | play Snake |
| 0 | back to the prompt |

To update a board that already has AmicOS, replace `amicos.uf2` on the SD card and press
RESET. An older `amicos.uf2` left on the card replaces a newer one installed over USB.

## Snake

Type `snake` (or pick 8 in the menu). Steer with WASD or the arrow keys, P pauses, Q quits.
The best score is saved on the board. Use PuTTY or Tera Term, at least 62 x 20 characters.

## Commands

| | |
|---|---|
| `help` `info` `ps` `kill <id>` | system and tasks |
| `ls` `cat` `write` `cp` `rm` `mkdir` `df` `format` | files; prefix `sd:` for the card |
| `run <file>` `sleep <ms>` `echo` `clear` | scripting |
| `gpio` `adc` `pwm` `led` `blink` `temp` | pins and sensors |
| `neo` `rainbow` `i2c` `pins` | NeoPixel, I2C, board setup |
| `reboot` `bootsel` | restart, or return to the `RPI-RP2` drive |

* `&` runs a command in the background (up to 4 at once).
* `>` and `>>` save output to a file.
* Pins can be written `13`, `d13` or `a0`. Only a0-a3 (GPIO26-29) are analog.

## Scripts

A script is a text file of commands. `#` starts a comment line and `loop` jumps back to
the top. `boot.sh` runs in the background at every power-up.

You can write scripts on your computer and drop them on the card. If the card has a
`boot.sh`, it runs **instead of** the one in flash. Inside scripts, card files still need
the `sd:` prefix.

A data logger, typed at the prompt:

    > write sd:log.sh
    adc a0 >> sd:log.txt
    sleep 1000
    loop
    .
    > run sd:log.sh &

To start it at power-up, put the line `run sd:log.sh &` in a `boot.sh` on the card.

## Limits

* Command lines: 127 characters. Scripts: 4096 bytes. No variables or `if`.
* SD cards must be FAT16 or FAT32 (not exFAT).
* No UART or SPI shell commands yet. Core 1 is unused.
* The GPIOs are 3.3 V. A 5 V shield signal can damage them.

## If something goes wrong

* A crash reboots the board and skips `boot.sh` once, so a bad script can't lock you out.
* Losing power during an install is safe: leave the card in and it installs again.
* BOOT + RESET always brings back the `RPI-RP2` drive, whatever the software is doing.
* `info` shows the flash size the chip reports. The listing's "2 MB plus 16 MB" is very
  likely a mistake: the RP2040 can use at most 16 MB of this kind of flash.

## Build from source

Needs `arm-none-eabi-gcc`, CMake, Python 3 and Pico SDK 2.2.0 (with its TinyUSB submodule).

    export PICO_SDK_PATH=/path/to/pico-sdk
    cmake -S . -B build
    cmake --build build

This makes `build/amicos_usb_install.uf2` and `build/amicos.uf2`.

To add a command, write a function in `src/cmd_hw.c` and add a row to `hw_commands`.

Source layout: `src/loader.c` (SD card loader), `src/layout.h` (flash map),
`src/kernel.c` and `src/ctxsw.S` (scheduler), `src/shell.c`, `src/vfs.c` (flash and SD
files), `src/board.c` and `src/pins.c` (pins). `third_party/` holds littlefs and FatFs
under their own licences.

## OLED with battery level

The 1.3 inch I2C OLED shows the battery on its top line and mirrors the terminal on the 7
lines below (21 characters wide). You still type over USB.

| Part | Connect to |
|---|---|
| OLED VCC / GND | 3V3 / GND |
| OLED SDA / SCL | GPIO16 / GPIO17 |
| Battery + | 100k resistor to a0; second 100k from a0 to GND |
| Battery - | GND |

The divider is for ONE Li-ion/LiPo cell (4.2 V max). It does not power the board, and it
draws about 21 uA from the battery all the time. Settings are at the top of `src/display.h`.
Snake and other wide output are cut off or wrapped on the OLED.
