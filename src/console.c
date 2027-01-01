#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "console.h"
#include "kernel.h"
#include "term.h"
#include "vfs.h"

static kmutex_t lock;
static struct { bool active, failed; char path[64]; char buf[512]; int len; } redir[MAX_TASKS];
static char pending[64];              /* type-ahead saved while watching for Ctrl-C */
static int pend_head, pend_tail;

static void tty_write(const char *s, int len) {
    kmutex_lock(&lock);
    stdio_put_string(s, len, false, true);
    term_write(s, len);                   /* copy to the OLED */
    kmutex_unlock(&lock);
}

void con_tty(const char *s) { tty_write(s, strlen(s)); }

/* For screens with separate serial and OLED layouts. */
void con_serial(const char *s) {
    kmutex_lock(&lock);
    stdio_put_string(s, strlen(s), false, true);
    kmutex_unlock(&lock);
}

void con_oled(const char *s) {
    kmutex_lock(&lock);
    term_write(s, strlen(s));
    kmutex_unlock(&lock);
}

static void flush_redirect(int me) {
    if (!redir[me].len || redir[me].failed) { redir[me].len = 0; return; }
    if (vfs_write_all(redir[me].path, redir[me].buf, redir[me].len, true)) {
        redir[me].failed = true;
        con_tty("redirect: write failed\n");
    }
    redir[me].len = 0;
}

void con_write(const char *s, int len) {
    int me = task_self();
    if (!redir[me].active) { tty_write(s, len); return; }
    while (len) {
        int room = sizeof redir[me].buf - redir[me].len;
        int n = len < room ? len : room;
        memcpy(redir[me].buf + redir[me].len, s, n);
        redir[me].len += n; s += n; len -= n;
        if (redir[me].len == sizeof redir[me].buf) flush_redirect(me);
    }
}

void kprintf(const char *fmt, ...) {
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 1) n = sizeof line - 1;
    con_write(line, n);
}

int con_redirect_begin(const char *path, bool append) {
    int me = task_self();
    if (strlen(path) >= sizeof redir[me].path) return -1;
    int err = vfs_write_all(path, "", 0, append);   /* create / truncate now */
    if (err) return err;
    strcpy(redir[me].path, path);
    redir[me].len = 0;
    redir[me].failed = false;
    redir[me].active = true;
    return 0;
}

void con_redirect_end(void) {
    int me = task_self();
    flush_redirect(me);
    redir[me].active = false;
}

static int raw_getc(void) {
    kmutex_lock(&lock);
    int c = getchar_timeout_us(0);
    kmutex_unlock(&lock);
    return c < 0 ? -1 : c;
}

int con_getc(void) {
    if (pend_head != pend_tail) {
        int c = (unsigned char)pending[pend_tail];
        pend_tail = (pend_tail + 1) % sizeof pending;
        return c;
    }
    return raw_getc();
}

bool con_interrupted(void) {
    int c;
    while ((c = raw_getc()) >= 0) {
        if (c == 3) { pend_head = pend_tail = 0; return true; }
        int next = (pend_head + 1) % sizeof pending;
        if (next != pend_tail) { pending[pend_head] = c; pend_head = next; }
    }
    return false;
}
