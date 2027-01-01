/* Snake, drawn with ANSI codes on the USB terminal. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "board.h"
#include "console.h"
#include "kernel.h"
#include "shell.h"
#include "vfs.h"

#define W 30
#define H 16
#define CELLS (W * H)
#define HI_FILE "snake.hi"

static uint16_t body[CELLS];          /* ring buffer, head is newest */
static uint8_t  used[CELLS];
static uint32_t seed;

static void draw(int cell, const char *s) {       /* a cell is 2 columns wide */
    char out[24];
    snprintf(out, sizeof out, "\033[%d;%dH%s", cell / W + 3, cell % W * 2 + 2, s);
    con_tty(out);
}

static uint32_t rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}

static int place_food(int len) {                  /* a random free cell, -1 if none */
    if (len >= CELLS) return -1;
    int n = rnd() % (CELLS - len);
    for (int i = 0; i < CELLS; i++)
        if (!used[i] && n-- == 0) { draw(i, "()"); return i; }
    return -1;
}

static int load_best(void) {
    char text[12];
    int n = vfs_read_all(HI_FILE, text, sizeof text - 1);
    if (n <= 0 || n > (int)sizeof text - 1) return 0;
    text[n] = 0;
    return atoi(text);
}

static void status(int score, int best, const char *msg) {
    char out[100];
    snprintf(out, sizeof out, "\033[1;1H SNAKE  score %-4d best %-4d %s\033[K", score, best, msg);
    con_tty(out);
}

static void wall(int row) {
    char out[W * 2 + 16];
    int n = snprintf(out, sizeof out, "\033[%d;1H+", row);
    memset(out + n, '-', W * 2);
    strcpy(out + n + W * 2, "+");
    con_tty(out);
}

/* WASD or arrow keys -> 0 up, 1 right, 2 down, 3 left; -2 quit; -3 pause; -1 none */
static int read_key(int *esc) {
    int c = con_getc();
    if (c < 0) return -1;
    if (*esc == 1) { *esc = (c == '[' || c == 'O') ? 2 : 0; return -1; }
    if (*esc == 2) {
        *esc = 0;
        return c == 'A' ? 0 : c == 'C' ? 1 : c == 'B' ? 2 : c == 'D' ? 3 : -1;
    }
    switch (c) {
    case 27: *esc = 1; return -1;
    case 'w': case 'W': return 0;
    case 'd': case 'D': return 1;
    case 's': case 'S': return 2;
    case 'a': case 'A': return 3;
    case 'q': case 'Q': case 3: return -2;
    case 'p': case 'P': return -3;
    default: return -1;
    }
}

/* One round. Returns false if the player quit. */
static bool play(int *best) {
    static const int dx[] = { 0, 1, 0, -1 }, dy[] = { -1, 0, 1, 0 };
    int tail = 0, len = 3, dir = 1, turns[2], queued = 0, esc = 0, score = 0;
    bool paused = false;

    memset(used, 0, sizeof used);
    con_tty("\033[2J");
    wall(2);
    for (int y = 0; y < H; y++) {
        char out[32];
        snprintf(out, sizeof out, "\033[%d;1H|\033[%d;%dH|", y + 3, y + 3, W * 2 + 2);
        con_tty(out);
    }
    wall(H + 3);
    for (int i = 0; i < len; i++) {
        body[i] = (H / 2) * W + 4 + i;
        used[body[i]] = 1;
        draw(body[i], i == len - 1 ? "@@" : "[]");
    }
    int food = place_food(len);
    status(score, *best, "WASD/arrows, P, Q");

    uint64_t next = time_us_64() + 600000;
    for (;;) {
        int k;
        while ((k = read_key(&esc)) != -1 || esc) {
            if (k == -2) return false;
            if (k == -3) {
                paused = !paused;
                status(score, *best, paused ? "PAUSED" : "");
            }
            if (k >= 0 && !paused && queued < 2) {
                int last = queued ? turns[queued - 1] : dir;
                if (k != last && k != (last + 2) % 4) turns[queued++] = k;
            }
            if (k == -1) break;               /* rest of an arrow key not here yet */
        }
        if (!stdio_usb_connected() || task_killed()) return false;
        if (paused || time_us_64() < next) { task_sleep(5); continue; }

        if (queued) { dir = turns[0]; turns[0] = turns[1]; queued--; }
        int head = body[(tail + len - 1) % CELLS];
        int x = head % W + dx[dir], y = head / W + dy[dir];
        if (x < 0 || x >= W || y < 0 || y >= H) break;
        int cell = y * W + x;
        bool eat = cell == food;

        if (!eat) {                           /* tail moves out first */
            used[body[tail]] = 0;
            draw(body[tail], "  ");
            tail = (tail + 1) % CELLS;
            len--;
        }
        if (used[cell]) break;
        draw(head, "[]");
        body[(tail + len) % CELLS] = cell;
        used[cell] = 1;
        len++;
        draw(cell, "@@");
        neo_set(0, eat ? 40 : 0, eat ? 0 : 8);

        if (eat) {
            score++;
            if (score > *best) *best = score;
            food = place_food(len);
            status(score, *best, "");
            if (food < 0) break;              /* board full: you win */
        }
        int ms = 180 - score * 4;
        next = time_us_64() + (uint64_t)(ms < 70 ? 70 : ms) * 1000;
    }

    neo_set(40, 0, 0);
    status(score, *best, len >= CELLS ? "YOU WIN!" : "GAME OVER");
    return true;
}

void cmd_snake(int argc, char **argv) {
    if (!shell_interactive()) { kprintf("snake: only from the prompt\n"); return; }
    seed = time_us_32() | 1;
    int saved = load_best(), best = saved;
    con_tty("\033[?25l");

    for (;;) {
        bool again = play(&best);
        if (best > saved) {
            char text[12];
            int n = snprintf(text, sizeof text, "%d", best);
            if (!vfs_write_all(HI_FILE, text, n, false)) saved = best;
        }
        if (!again) break;

        char out[64];
        snprintf(out, sizeof out, "\033[%d;1HR = play again, Q = quit", H + 4);
        con_tty(out);
        task_sleep(500);                      /* ignore keys still being mashed */
        while (con_getc() >= 0) {}
        int c = -1;
        while (c != 'r' && c != 'R' && c != 'q' && c != 'Q' && c != 3 &&
               stdio_usb_connected()) {
            c = con_getc();
            if (c < 0) task_sleep(10);
        }
        if (c != 'r' && c != 'R') break;
    }

    neo_set(0, 8, 0);
    con_tty("\033[2J\033[H\033[?25h");
    kprintf("snake: best score %d\n", best);
}
