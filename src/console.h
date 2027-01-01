/* USB serial console, with per-task output redirection (> and >>). */
#ifndef CONSOLE_H
#define CONSOLE_H
#include <stdbool.h>

void con_write(const char *s, int len);
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void con_tty(const char *s);               /* always the terminal */
void con_serial(const char *s);            /* terminal only, not the OLED */
void con_oled(const char *s);              /* OLED only */
int  con_getc(void);                       /* -1 if nothing waiting */
bool con_interrupted(void);                /* Ctrl-C typed? */
int  con_redirect_begin(const char *path, bool append);
void con_redirect_end(void);

#endif
