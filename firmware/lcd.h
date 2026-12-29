/* The PO-33's own screen, and the clock crystal that drives it. */
#ifndef LCD_H
#define LCD_H
#include <stdint.h>

/* Every picture, letter and bar on the glass is a point where one of 4 common lines crosses one of its segment lines.
 * Which is which: facts from po-firmware's docs/po33_lcd_map.md, traced from photos of a real one. */
#define CELL(com, seg) ((com) << 6 | (seg))
typedef struct {
  uint32_t on[4][2]; /* for each common line, segments 0-31 and 32-39, as bits */
} glass_t;

void lcd_poll(void);              /* call every few ms. It starts it the first time, and that never holds anything up */
int lcd_show(const glass_t *g);   /* once it's going. 0 if it couldn't just now */
extern struct {
  int going;                      /* 0: not yet, or it can't be */
  uint32_t seconds;               /* since midnight, by the crystal. It begins at midnight, unless it's told: */
} lcd;
void lcd_clock(uint32_t seconds);
#endif
