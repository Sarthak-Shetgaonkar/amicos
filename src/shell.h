#ifndef SHELL_H
#define SHELL_H
#include <stdbool.h>
#include <stdint.h>

#define LINE_MAX_LEN 128
#define SCRIPT_MAX   4096
#define AMICOS_VERSION "1.2"

typedef struct {
    const char *name;
    void (*fn)(int argc, char **argv);
    const char *usage;
    const char *help;
} command_t;

extern const command_t hw_commands[], fs_commands[];

void shell_task(void *arg);
int  shell_spawn(const char *line);        /* run a command in the background */
void shell_run_script(const char *path);
bool shell_interactive(void);              /* typed at the prompt, not scripted */
bool shell_stop(void);                     /* Ctrl-C (shell) or killed (task) */
bool shell_nap(uint32_t ms);               /* false if it should stop */
int  shell_pin(const char *s);             /* "13", "d13", "a0" -> GPIO, else -1 */
void shell_error(const char *what, int err);
int  shell_read_line(char *buf, int max, bool history);  /* -1 on Ctrl-C */

void shell_command(const char *line);     /* run a command now, from the menu */
void ui_splash(void);                      /* start screen */
void ui_menu(int argc, char **argv);
void cmd_snake(int argc, char **argv);

#endif
