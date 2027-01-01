#include <string.h>
#include "term.h"

static char grid[TERM_ROWS][TERM_COLS];
static int col, row, ready;
static int esc, arg[2], nargs;

static void clear_all(void) { memset(grid, ' ', sizeof grid); ready = 1; }

static void newline(void) {
    col = 0;
    if (row < TERM_ROWS - 1) { row++; return; }
    memmove(grid[0], grid[1], sizeof grid - sizeof grid[0]);
    memset(grid[TERM_ROWS - 1], ' ', TERM_COLS);
}

/* Positions off the small screen are kept, and text written there is dropped. */
static void escape_end(char c) {
    if (c == 'H') {
        row = arg[0] ? arg[0] - 1 : 0;
        col = arg[1] ? arg[1] - 1 : 0;
    } else if (c == 'J') {
        clear_all();
    } else if (c == 'K' && row < TERM_ROWS && col < TERM_COLS) {
        memset(&grid[row][col], ' ', TERM_COLS - col);
    }
}

static void put(char c) {
    if (esc == 1) {
        esc = c == '[' ? 2 : 0;
        arg[0] = arg[1] = nargs = 0;
        return;
    }
    if (esc == 2) {
        if (c >= '0' && c <= '9') { if (nargs < 2 && arg[nargs] < 1000) arg[nargs] = arg[nargs] * 10 + c - '0'; }
        else if (c == ';') nargs++;
        else if (c >= '@') { escape_end(c); esc = 0; }
        return;
    }
    if (c == 27) { esc = 1; return; }
    if (c == '\n') {
        if (row >= TERM_ROWS) row = TERM_ROWS - 1;
        newline();
    } else if (c == '\r') {
        col = 0;
    } else if (c == '\b') {
        if (col > 0) col--;
    } else if (c == '\t') {
        do put(' '); while (col % 4);
    } else if (c >= 32 && c < 127) {
        if (row >= TERM_ROWS) return;
        if (col >= TERM_COLS) {
            if (row >= TERM_ROWS) return;
            newline();                       /* wrap long lines */
        }
        grid[row][col++] = c;
    }
}

void term_write(const char *s, int len) {
    if (!ready) clear_all();
    while (len-- > 0) put(*s++);
}

const char *term_row(int r) {
    if (!ready) clear_all();
    return grid[r];
}

int battery_percent(int mv) {
    static const struct { int mv, pct; } curve[] = {
        { 3300, 0 }, { 3600, 10 }, { 3700, 25 }, { 3750, 40 },
        { 3850, 60 }, { 3950, 75 }, { 4050, 90 }, { 4180, 100 },
    };
    if (mv <= curve[0].mv) return 0;
    for (int i = 1; i < 8; i++)
        if (mv < curve[i].mv)
            return curve[i - 1].pct + (mv - curve[i - 1].mv) * (curve[i].pct - curve[i - 1].pct)
                   / (curve[i].mv - curve[i - 1].mv);
    return 100;
}
