/* Text-mode start screen and menu. Plain ASCII, so any terminal can draw it. */
#include <stdio.h>
#include <string.h>
#include "console.h"
#include "shell.h"

#define CLEAR "\033[2J\033[H"
#define RULE  "+------------------------------------------+\n"

void ui_splash(void) {
    con_oled(CLEAR "AmicOS " AMICOS_VERSION "\n\nType 'menu' or 'help'\n\n");
    con_serial(CLEAR
        RULE
        "|      _              _       ___  ____    |\n"
        "|     / \\   _ __ ___ (_) ___ / _ \\/ ___|   |\n"
        "|    / _ \\ | '_ ` _ \\| |/ __| | | \\___ \\   |\n"
        "|   / ___ \\| | | | | | | (__| |_| |___) |  |\n"
        "|  /_/   \\_\\_| |_| |_|_|\\___|\\___/|____/   |\n"
        "|                                          |\n"
        "|        version " AMICOS_VERSION "  *  RP2040 Uno        |\n"
        RULE
        "  Type 'menu' for the menu, 'help' for commands.\n\n");
}

static const struct { const char *label, *run[2]; } items[] = {
    { "System info",             { "info" } },
    { "Running tasks",           { "ps" } },
    { "Files on board",          { "ls" } },
    { "Files on SD card",        { "ls sd:" } },
    { "Sensors (temp, analog)",  { "temp", "adc" } },
    { "Rainbow light (Ctrl-C)",  { "rainbow" } },
    { "All commands",            { "help" } },
    { "Play Snake",              { "snake" } },
};
#define ITEMS ((int)(sizeof items / sizeof items[0]))

static void draw_menu(void) {
    char line[64];
    con_serial(CLEAR RULE "|                AmicOS MENU               |\n" RULE);
    for (int i = 0; i < ITEMS; i++) {
        snprintf(line, sizeof line, "|   [%d]  %-33s |\n", i + 1, items[i].label);
        con_serial(line);
    }
    con_serial("|   [0]  Exit to prompt                    |\n" RULE);
    con_oled(CLEAR "AmicOS MENU\n"
             "1 Info     5 Sensors\n"
             "2 Tasks    6 Rainbow\n"
             "3 Files    7 Help\n"
             "4 SD card  8 Snake\n"
             "0 Exit\n");
}

void ui_menu(int argc, char **argv) {
    char line[8];
    if (!shell_interactive()) { kprintf("menu: only from the prompt\n"); return; }
    for (;;) {
        draw_menu();
        con_serial("Choose a number and press Enter: ");
        con_oled("Number: ");
        int n = shell_read_line(line, sizeof line, false);
        if (n < 0 || !strcmp(line, "0")) break;
        if (n != 1 || line[0] < '1' || line[0] >= '1' + ITEMS) continue;   /* redraw */
        int i = line[0] - '1';
        con_tty(CLEAR);
        for (int k = 0; k < 2 && items[i].run[k]; k++) shell_command(items[i].run[k]);
        con_tty("\n-- press Enter to return to the menu --");
        if (shell_read_line(line, sizeof line, false) < 0) break;
    }
    con_tty(CLEAR);
}
