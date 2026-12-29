/* See draw.h */
#include "draw.h"

uint8_t screen_frame[SCREEN_PAGES][SCREEN_PAGE_BYTES];
uint32_t screen_changed[4];
static int flipped;

void screen_flip(int on)
{
  flipped = on;
}

void screen_clear(void)
{
  for (int p = 0; p < SCREEN_PAGES; p++) {
    for (int i = 0; i < SCREEN_PAGE_BYTES; i++) {
      screen_frame[p][i] = 0;
    }
  }
  for (int i = 0; i < 4; i++) {
    screen_changed[i] = 0xffffffff;
  }
}

/* Changes a dot to 0 or 1, or to the other one if ink is 2. The panel stands on end: 122 across, from the
 * eleventh of its 132, and 250 down */
static void dot(int x, int y, int ink)
{
  int across, down;
  uint8_t *b, bit;

  if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H_) {
    return;
  }
  across = (flipped ? SCREEN_H_ - 1 - y : y) + 10;
  down = flipped ? x : SCREEN_W - 1 - x;
  b = &screen_frame[down >> 1][across >> 2];
  bit = (uint8_t)(0x80 >> ((across & 3) * 2 + (down & 1)));
  if (ink == 2 || !(*b & bit) == !!ink) {
    *b ^= bit;
    screen_changed[down >> 6] |= 1UL << (down >> 1 & 31);
  }
}

void screen_dot(int x, int y, int ink)
{
  dot(x, y, !!ink);
}

void screen_box(int x, int y, int w, int h, int ink)
{
  for (int i = 0; i < w; i++) {
    for (int j = 0; j < h; j++) {
      dot(x + i, y + j, !!ink);
    }
  }
}

void screen_invert(int x, int y, int w, int h)
{
  for (int i = 0; i < w; i++) {
    for (int j = 0; j < h; j++) {
      dot(x + i, y + j, 2);
    }
  }
}

/* Five rows of three dots, an octal digit each */
static const uint16_t letters[] = {
  ['A'] = 025755, ['B'] = 065656, ['C'] = 034443, ['D'] = 065556, ['E'] = 074647, ['F'] = 074644, ['G'] = 034553,
  ['H'] = 055755, ['I'] = 072227, ['J'] = 011152, ['K'] = 055655, ['L'] = 044447, ['M'] = 057755, ['N'] = 065555,
  ['O'] = 025552, ['P'] = 065644, ['Q'] = 025563, ['R'] = 065655, ['S'] = 034216, ['T'] = 072222, ['U'] = 055557,
  ['V'] = 055552, ['W'] = 055775, ['X'] = 055255, ['Y'] = 055222, ['Z'] = 071247, ['%'] = 051245, ['0'] = 075557, ['1'] = 026227,
  ['2'] = 071747, ['3'] = 071717, ['4'] = 055711, ['5'] = 074717, ['6'] = 074757, ['7'] = 071122, ['8'] = 075757,
  ['9'] = 075717, ['-'] = 000700, ['+'] = 002720, ['.'] = 000002, ['/'] = 011244, [':'] = 002020,
};

int screen_text(int x, int y, const char *s, int size, int ink)
{
  for (; *s; s++, x += 4 * size) {
    uint32_t c = (uint8_t)*s, dots = c < sizeof letters / sizeof *letters ? letters[c] : 0;

    for (int i = 0; i < 15; i++) {
      if (dots >> (14 - i) & 1) {
        screen_box(x + i % 3 * size, y + i / 3 * size, size, size, ink);
      }
    }
  }
  return x;
}
