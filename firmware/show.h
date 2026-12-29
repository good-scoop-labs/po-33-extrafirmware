/* Keeps the view_t that the screen app reads, and the clip-on screen will draw. See ../screen/view.h. */
#ifndef SHOW_H
#define SHOW_H
#include "../screen/view.h"

/* Puts the head where it can be read, if it's changed. The wave's part of it is filled in here, for h's slot and key:
 * `at` is the sample that's sounding, if `sounding`. */
void show(view_head_t *h, int sounding, uint32_t at);
void show_again(void); /* the sounds have all changed */
int show_feed(void); /* a column more of the wave, if there are any left to do: 0.1ms. Call when there's time */
#endif
