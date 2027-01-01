cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD amici_uno_rp2040)
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)

include(pico_sdk_import.cmake)
project(amicos C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Used by both programs: pins, SD card and FAT.
set(SHARED src/pins.c src/sdcard.c third_party/fatfs/ff.c third_party/fatfs/ffunicode.c)

# ---- the OS ---------------------------------------------------------------
add_executable(amicos
    src/main.c src/kernel.c src/ctxsw.S src/console.c src/shell.c
    src/cmd_hw.c src/cmd_fs.c src/game.c src/ui.c src/board.c src/vfs.c
    src/display.c src/term.c
    third_party/littlefs/lfs.c third_party/littlefs/lfs_util.c
    ${SHARED})
target_compile_definitions(amicos PRIVATE
    LFS_NO_MALLOC LFS_NO_DEBUG LFS_NO_WARN LFS_NO_ERROR
    USBD_PRODUCT="AmicOS Uno RP2040")
target_link_libraries(amicos pico_stdlib pico_unique_id
    hardware_flash hardware_adc hardware_pwm hardware_i2c hardware_spi
    hardware_pio hardware_clocks hardware_watchdog hardware_exception)
pico_enable_stdio_usb(amicos 1)

# Link the OS 64 KB into flash so the loader can sit below it.
file(READ ${PICO_SDK_PATH}/src/rp2_common/pico_crt0/rp2040/memmap_default.ld LD)
string(REPLACE "INCLUDE \"pico_flash_region.ld\""
               "FLASH(rx) : ORIGIN = 0x10010000, LENGTH = 960k" LD "${LD}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/memmap_os.ld "${LD}")
pico_set_linker_script(amicos ${CMAKE_CURRENT_BINARY_DIR}/memmap_os.ld)

# ---- the SD card loader ---------------------------------------------------
add_executable(loader src/loader.c ${SHARED})
target_link_libraries(loader pico_stdlib hardware_flash hardware_spi hardware_pio
    hardware_clocks hardware_watchdog)
pico_enable_stdio_usb(loader 0)

file(READ ${PICO_SDK_PATH}/src/rp2_common/pico_crt0/rp2040/memmap_default.ld LD)
string(REPLACE "INCLUDE \"pico_flash_region.ld\""
               "FLASH(rx) : ORIGIN = 0x10000000, LENGTH = 60k" LD "${LD}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/memmap_loader.ld "${LD}")
pico_set_linker_script(loader ${CMAKE_CURRENT_BINARY_DIR}/memmap_loader.ld)

# ---- common ---------------------------------------------------------------
foreach(t amicos loader)
    pico_generate_pio_header(${t} ${CMAKE_CURRENT_LIST_DIR}/src/ws2812.pio)
    target_include_directories(${t} PRIVATE src third_party/littlefs third_party/fatfs)
    target_compile_options(${t} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    pico_enable_stdio_uart(${t} 0)
    pico_add_extra_outputs(${t})
endforeach()

add_custom_target(usb_install ALL
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/tools/make_install.py
        loader.bin amicos.bin amicos_usb_install.uf2
    DEPENDS amicos loader
    BYPRODUCTS amicos_usb_install.uf2
    VERBATIM)
