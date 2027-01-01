/* Flash layout and the few things the loader and the OS share.
 *
 *   0x10000000  loader (60 KB)        installed over USB, starts first
 *   0x1000F000  pin settings (4 KB)   written by the OS, read by the loader
 *   0x10010000  AmicOS (960 KB)       replaced from amicos.uf2 on the SD card
 *   0x10100000  your files            to the end of flash
 */
#ifndef LAYOUT_H
#define LAYOUT_H

#define SETTINGS_ADDR 0x1000F000u
#define APP_BASE      0x10010000u
#define APP_END       0x10100000u
#define APP_VECTORS   (APP_BASE + 0x100u)   /* after the (unused) second boot2 */
#define SD_OS_FILE    "amicos.uf2"

/* The loader reports what it did in watchdog scratch register 1. */
#define LOADER_MAGIC  0x10AD0000u
enum { LOADER_NO_CARD = 1, LOADER_NO_FILE, LOADER_SAME, LOADER_UPDATED,
       LOADER_BAD_FILE, LOADER_FAILED };

#endif
