/* AmicOS: a small multitasking shell OS for the amiciSmart Uno RP2040. */
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "board.h"
#include "console.h"
#include "display.h"
#include "kernel.h"
#include "shell.h"
#include "vfs.h"

static void first_boot_files(void) {
    static const char boot[] =
        "# Runs in the background at every power-up.\n"
        "neo 0 16 0\n";
    static const char blink[] =
        "# Try:  run blink.sh &     then  ps  and  kill <id>\n"
        "led on\n"
        "sleep 200\n"
        "led off\n"
        "sleep 800\n"
        "loop\n";
    vfs_write_all("boot.sh", boot, sizeof boot - 1, false);
    vfs_write_all("blink.sh", blink, sizeof blink - 1, false);
}

/* A boot.sh on the SD card takes the place of the one in flash. */
static void startup_task(void *arg) {
    char c;
    const char *script = vfs_read_all("sd:boot.sh", &c, 1) > 0 ? "sd:boot.sh" : "boot.sh";
    if (vfs_read_all(script, &c, 1) > 0) shell_run_script(script);
}

int main(void) {
    stdio_init_all();
    board_init();

    bool formatted, fs_ok = vfs_init(&formatted);
    if (fs_ok && formatted) first_boot_files();
    if (fs_ok) {
        pins_load();
        pins_publish();
    }

    kernel_init();                      /* from here on we are the idle task */
    task_spawn("shell", shell_task, NULL);
    task_spawn("display", display_task, NULL);
    /* After a crash, skip boot.sh so a bad script can't lock you out. */
    if (fs_ok && !board_crashed_last_boot()) task_spawn("boot.sh", startup_task, NULL);

    for (;;) __wfi();
}
