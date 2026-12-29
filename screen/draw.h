/* Drawing on the clip-on screen's picture, in memory. Nothing here touches hardware, so the screen app on a
 * computer runs this very code. */
#ifndef DRAW_H
#define DRAW_H
#include <stdint.h>

#define SCREEN_W 250
#define SCREEN_H_ 122
#define SCREEN_PAGES 125 /* strips two dots wide, side by side: the least that can be sent */
#define SCREEN_PAGE_BYTES 33

/* Just as the ST7305 wants it: four dots by two in each byte */
extern uint8_t screen_frame[SCREEN_PAGES][SCREEN_PAGE_BYTES];
extern uint32_t screen_changed[4]; /* a bit for each strip */

void screen_flip(int on); /* turned round, if the clip's cable leaves on the other side. Then draw it all again */

/* Ink is 1 for black, 0 for clear. */
void screen_clear(void);
void screen_dot(int x, int y, int ink);
void screen_box(int x, int y, int w, int h, int ink);
void screen_invert(int x, int y, int w, int h);
int screen_text(int x, int y, const char *s, int size, int ink); /* letters 3 x 5 times size; where it ended */
#endif
