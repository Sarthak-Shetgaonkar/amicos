#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "pico/bootrom.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"
#include "board.h"
#include "console.h"
#include "kernel.h"
#include "layout.h"
#include "shell.h"
#include "vfs.h"

#define MAX_ARGS 12
#define HISTORY  8

static bool in_script[MAX_TASKS];
static bool stop_latch;                        /* Ctrl-C seen by the shell task */
static char scripts[MAX_TASKS][SCRIPT_MAX + 1];
static char jobs[MAX_TASKS][LINE_MAX_LEN];

bool shell_interactive(void) { return task_self() == TASK_SHELL && !in_script[TASK_SHELL]; }

bool shell_stop(void) {
    if (task_self() != TASK_SHELL) return task_killed();
    if (con_interrupted()) stop_latch = true;
    return stop_latch;
}

bool shell_nap(uint32_t ms) {
    uint64_t end = time_us_64() + (uint64_t)ms * 1000;
    while (!shell_stop()) {
        uint64_t now = time_us_64();
        if (now >= end) return true;
        uint32_t left = (uint32_t)((end - now + 999) / 1000);
        task_sleep(left > 20 ? 20 : left);
    }
    return false;
}

int shell_pin(const char *s) {
    char *end;
    int base = 0, max = 29;
    if (*s == 'd' || *s == 'D') { s++; max = 13; }
    else if (*s == 'a' || *s == 'A') { s++; base = 26; max = 3; }
    if (!isdigit((unsigned char)*s)) return -1;
    long v = strtol(s, &end, 10);
    return (*end || v < 0 || v > max) ? -1 : base + (int)v;
}

void shell_error(const char *what, int err) {
    const char *msg = "I/O error";
    if (err == LFS_ERR_NOENT || err == -1000 - FR_NO_FILE || err == -1000 - FR_NO_PATH) msg = "not found";
    else if (err == LFS_ERR_EXIST || err == -1000 - FR_EXIST) msg = "already exists";
    else if (err == LFS_ERR_NOSPC) msg = "no space left";
    else if (err == LFS_ERR_NOTEMPTY || err == -1000 - FR_DENIED) msg = "not empty or not allowed";
    else if (err == LFS_ERR_ISDIR) msg = "is a directory";
    else if (err == -1000 - FR_NOT_READY || err == -1000 - FR_DISK_ERR) msg = "no SD card, or check 'pins'";
    else if (err == -1000 - FR_NO_FILESYSTEM) msg = "card is not FAT16/FAT32";
    else if (err == -1000 - FR_INVALID_NAME || err == LFS_ERR_NAMETOOLONG) msg = "bad file name";
    kprintf("%s: %s\n", what, msg);
}

/* ---- system commands ---------------------------------------------------- */
static void print_commands(const command_t *c) {
    for (; c->name; c++) kprintf("  %-26s %s\n", c->usage, c->help);
}

static const command_t sys_commands[];

static void cmd_help(int argc, char **argv) {
    kprintf("System:\n");   print_commands(sys_commands);
    kprintf("Files (prefix sd: for the microSD card):\n"); print_commands(fs_commands);
    kprintf("Hardware (pins: 0-29, d0-d13, a0-a3):\n"); print_commands(hw_commands);
    kprintf("Add & to run in the background, > or >> to save output. Ctrl-C stops.\n");
}

static const char *loader_report(void) {
    static const char *const text[] = {
        [LOADER_NO_CARD]  = "no SD card read at power-up",
        [LOADER_NO_FILE]  = "card found, no " SD_OS_FILE " on it",
        [LOADER_SAME]     = SD_OS_FILE " on card matches the installed OS",
        [LOADER_UPDATED]  = "OS just installed from the SD card",
        [LOADER_BAD_FILE] = SD_OS_FILE " on card is not a valid OS file (ignored)",
        [LOADER_FAILED]   = "install from card failed",
    };
    uint32_t v = watchdog_hw->scratch[1], code = v & 0xffff;
    if ((v & 0xffff0000u) != LOADER_MAGIC || code < LOADER_NO_CARD || code > LOADER_FAILED)
        return "not present";
    return text[code];
}

static void cmd_info(int argc, char **argv) {
    extern char __bss_end__;
    uint32_t used, total, ram = (uint32_t)&__bss_end__ - SRAM_BASE;
    kprintf("AmicOS %s on RP2040 @ %lu MHz (core 1 idle)\n", AMICOS_VERSION,
            (unsigned long)(clock_get_hz(clk_sys) / 1000000));
    kprintf("Flash : %lu MB detected (JEDEC %06lx)\n",
            (unsigned long)(board_flash_size() >> 20), (unsigned long)board_flash_jedec());
    kprintf("RAM   : %lu KB used by the OS, 264 KB total\n", (unsigned long)(ram / 1024));
    if (!vfs_usage(false, &used, &total))
        kprintf("Files : %lu / %lu KB used\n", (unsigned long)used, (unsigned long)total);
    kprintf("Temp  : %.1f C (on-chip, rough)\n", board_temperature());
    kprintf("Loader: %s\n", loader_report());
    kprintf("Uptime: %llu s\n", time_us_64() / 1000000);
}

static void cmd_ps(int argc, char **argv) {
    kprintf("ID  STATE  CPU(ms)  STACK FREE  NAME\n");
    task_info_t t;
    for (int i = 0; i < MAX_TASKS; i++)
        if (task_info(i, &t))
            kprintf("%-3d %-6s %-8lu %-11lu %s\n", i,
                    i == task_self() ? "run" : t.sleeping ? "sleep" : "ready",
                    (unsigned long)t.cpu_ms, (unsigned long)t.stack_free, t.name);
}

static void cmd_kill(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: kill <id>\n"); return; }
    if (!task_kill(atoi(argv[1]))) kprintf("kill: no such background task\n");
}

static void cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) kprintf("%s%s", i > 1 ? " " : "", argv[i]);
    kprintf("\n");
}

static void cmd_sleep(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: sleep <ms>\n"); return; }
    shell_nap(strtoul(argv[1], NULL, 10));
}

static void cmd_clear(int argc, char **argv) { kprintf("\033[2J\033[H"); }

static void cmd_run(int argc, char **argv) {
    if (argc != 2) { kprintf("usage: run <file>\n"); return; }
    shell_run_script(argv[1]);
}

static void cmd_reboot(int argc, char **argv) {
    if (!shell_interactive()) { kprintf("reboot: only from the prompt\n"); return; }
    kprintf("rebooting...\n");
    task_sleep(100);
    watchdog_reboot(0, 0, 10);
    for (;;) tight_loop_contents();
}

static void cmd_bootsel(int argc, char **argv) {
    if (!shell_interactive()) { kprintf("bootsel: only from the prompt\n"); return; }
    kprintf("entering USB drive mode...\n");
    task_sleep(100);
    reset_usb_boot(0, 0);
}

static const command_t sys_commands[] = {
    { "menu",    ui_menu,     "menu",       "text menu" },
    { "snake",   cmd_snake,   "snake",      "play Snake" },
    { "help",    cmd_help,    "help",       "this list" },
    { "info",    cmd_info,    "info",       "board, memory, temperature" },
    { "ps",      cmd_ps,      "ps",         "list tasks" },
    { "kill",    cmd_kill,    "kill <id>",  "stop a background task" },
    { "run",     cmd_run,     "run <file>", "run a script (end with 'loop' to repeat)" },
    { "echo",    cmd_echo,    "echo <text>","print text" },
    { "sleep",   cmd_sleep,   "sleep <ms>", "wait" },
    { "clear",   cmd_clear,   "clear",      "clear the screen" },
    { "reboot",  cmd_reboot,  "reboot",     "restart" },
    { "bootsel", cmd_bootsel, "bootsel",    "USB drive mode, to flash new firmware" },
    { 0 }
};

/* ---- command execution -------------------------------------------------- */
static const command_t *find(const char *name) {
    const command_t *tables[] = { sys_commands, fs_commands, hw_commands };
    for (int t = 0; t < 3; t++)
        for (const command_t *c = tables[t]; c->name; c++)
            if (!strcmp(name, c->name)) return c;
    return NULL;
}

/* Runs one command line (the buffer is modified). */
static void execute(char *line) {
    char *argv[MAX_ARGS], *out = NULL;
    int argc = 0;
    bool append = false;

    while (isspace((unsigned char)*line)) line++;
    if (!*line || *line == '#') return;

    char *end = line + strlen(line);
    while (end > line && isspace((unsigned char)end[-1])) *--end = 0;
    if (end > line && end[-1] == '&') {
        end[-1] = 0;
        int id = shell_spawn(line);
        if (id < 0) kprintf("no free task slot (see ps)\n");
        else if (shell_interactive()) kprintf("[task %d]\n", id);
        return;
    }

    char *redirect = strchr(line, '>');
    if (redirect) {
        *redirect++ = 0;
        if (*redirect == '>') { append = true; redirect++; }
        out = strtok_r(redirect, " \t", &end);
        if (!out) { kprintf("missing file name after >\n"); return; }
    }

    for (char *tok = strtok_r(line, " \t", &end); tok; tok = strtok_r(NULL, " \t", &end)) {
        if (argc == MAX_ARGS) { kprintf("too many arguments\n"); return; }
        argv[argc++] = tok;
    }
    if (!argc) return;

    const command_t *c = find(argv[0]);
    if (!c) { kprintf("%s: unknown command (try help)\n", argv[0]); return; }
    if (out) {
        int err = con_redirect_begin(out, append);
        if (err) { shell_error(out, err); return; }
    }
    c->fn(argc, argv);
    if (out) con_redirect_end();
}

void shell_command(const char *text) {
    char line[LINE_MAX_LEN] = { 0 };
    strncpy(line, text, sizeof line - 1);
    execute(line);
    stop_latch = false;                        /* Ctrl-C ends the command, not the menu */
}

static void job_task(void *arg) {
    int me = task_self();
    in_script[me] = false;
    char line[LINE_MAX_LEN];
    strcpy(line, jobs[me]);
    execute(line);
}

int shell_spawn(const char *line) {
    static kmutex_t lock;
    char name[16] = { 0 };
    while (isspace((unsigned char)*line)) line++;
    strncpy(name, line, sizeof name - 1);
    kmutex_lock(&lock);
    int id = task_free_slot();
    if (id >= 0) {
        strncpy(jobs[id], line, LINE_MAX_LEN - 1);
        in_script[id] = false;
        id = task_spawn(name, job_task, NULL);
    }
    kmutex_unlock(&lock);
    return id;
}

void shell_run_script(const char *path) {
    int me = task_self();
    if (in_script[me]) { kprintf("run: scripts can't nest (use 'run x &')\n"); return; }
    int n = vfs_read_all(path, scripts[me], SCRIPT_MAX + 1);
    if (n < 0) { shell_error(path, n); return; }
    if (n > SCRIPT_MAX) { kprintf("%s: script is over %d bytes\n", path, SCRIPT_MAX); return; }
    scripts[me][n] = 0;

    in_script[me] = true;
    const char *p = scripts[me];
    while (*p && !shell_stop()) {
        size_t len = strcspn(p, "\r\n");
        char line[LINE_MAX_LEN];
        if (len >= sizeof line) { kprintf("run: line too long\n"); break; }
        memcpy(line, p, len);
        line[len] = 0;
        p += len;
        p += strspn(p, "\r\n");
        if (!strcmp(line, "loop")) {
            p = scripts[me];
            if (!shell_nap(10)) break;       /* never spin flat out */
            continue;
        }
        execute(line);
    }
    in_script[me] = false;
}

/* ---- line editor -------------------------------------------------------- */
int shell_read_line(char *buf, int max, bool use_history) {
    static char hist[HISTORY][LINE_MAX_LEN];
    static int count;
    static bool saw_cr;
    int len = 0, esc = 0, back = 0;
    bool connected = stdio_usb_connected();

    for (;;) {
        int c = con_getc();
        if (c < 0) {
            bool now = stdio_usb_connected();
            if (now && !connected && use_history) {      /* terminal just opened */
                task_sleep(100);
                ui_splash();
                con_tty("> ");
                len = 0;
            }
            connected = now;
            task_sleep(5);
            continue;
        }
        if (c == '\n' && saw_cr) { saw_cr = false; continue; }
        saw_cr = c == '\r';
        if (esc) {
            if (esc == 1) { esc = c == '[' ? 2 : 0; continue; }
            esc = 0;
            if (!use_history || (c != 'A' && c != 'B')) continue;
            if (c == 'A' && back < count && back < HISTORY) back++;
            else if (c == 'B' && back > 0) back--;
            else continue;
            while (len) { con_tty("\b \b"); len--; }
            if (back) {
                strncpy(buf, hist[(count - back) % HISTORY], max - 1);
                buf[max - 1] = 0;
                len = strlen(buf);
                con_tty(buf);
            }
            continue;
        }
        if (c == 27) { esc = 1; continue; }
        if (c == 3) { con_tty("^C\n"); return -1; }
        if (c == '\r' || c == '\n') break;
        if (c == 8 || c == 127) {
            if (len) { len--; con_tty("\b \b"); }
            continue;
        }
        if (c >= 32 && c < 127 && len < max - 1) {
            char echo[2] = { (char)c, 0 };
            buf[len++] = c;
            con_tty(echo);
        }
    }
    buf[len] = 0;
    con_tty("\n");
    if (use_history && len) strncpy(hist[count++ % HISTORY], buf, LINE_MAX_LEN - 1);
    return len;
}

void shell_task(void *arg) {
    static char line[LINE_MAX_LEN];
    for (;;) {
        con_tty("> ");
        int n = shell_read_line(line, sizeof line, true);
        stop_latch = false;
        if (n > 0) execute(line);
        if (stop_latch) { con_tty("^C\n"); stop_latch = false; }
    }
}
