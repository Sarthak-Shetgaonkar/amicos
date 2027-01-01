/* Tiny 21x8 text terminal plus battery maths. No hardware calls, so it can be tested on a PC. */
#ifndef TERM_H
#define TERM_H

#define TERM_COLS 21
#define TERM_ROWS 7          /* the 8th OLED line shows the battery */

void term_write(const char *s, int len);     /* understands \n \r \b \t and basic ANSI */
const char *term_row(int row);               /* TERM_COLS characters, not 0-terminated */
int  battery_percent(int millivolts);        /* one Li-ion / LiPo cell */

#endif
