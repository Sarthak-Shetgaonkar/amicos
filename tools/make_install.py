#!/usr/bin/env python3
"""Joins the loader and the OS into one UF2 for the first install over USB.

usage: make_install.py loader.bin amicos.bin out.uf2
"""
import struct
import sys

FLASH = 0x10000000
APP_OFFSET = 0x10000
SECTOR, PAGE = 4096, 256

loader = open(sys.argv[1], "rb").read()
app = open(sys.argv[2], "rb").read()
if len(loader) > APP_OFFSET - SECTOR:
    sys.exit("loader is too big")

# Pad the last page with zeros, as the SD card file does, so the loader sees them as identical.
app = app.ljust((len(app) + PAGE - 1) // PAGE * PAGE, b"\0")

# One unbroken image in whole sectors: the boot ROM handles gaps badly.
image = loader.ljust(APP_OFFSET, b"\xff") + app
image = image.ljust((len(image) + SECTOR - 1) // SECTOR * SECTOR, b"\xff")

total = len(image) // PAGE
with open(sys.argv[3], "wb") as out:
    for n in range(total):
        header = struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, FLASH + n * PAGE,
                             PAGE, n, total, 0xE48BFF56)
        data = image[n * PAGE:(n + 1) * PAGE].ljust(476, b"\0")
        out.write(header + data + struct.pack("<I", 0x0AB16F30))
