/* What the PO-33's own screen shows: the same state as the screen app draws, in three digits, a bar and the pictures. */
#ifndef GLASS_H
#define GLASS_H
#include "../screen/view.h"
#include "lcd.h"

typedef struct {
  uint32_t ms;         /* now */
  uint32_t hits;       /* goes up with each sound played */
  int below, above;    /* how loud the output's been since last time, either side of the middle: 0-32768 */
  int setting_clock;
} moment_t;
void glass_draw(const view_head_t *h, const moment_t *m, glass_t *g);
void glass_clock(uint32_t seconds, glass_t *g); /* only the time, as it is when it's off */
#endif
