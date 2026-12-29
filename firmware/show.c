#include "show.h"
#include "store.h"
#include "hw.h"

/* At the start of RAM, where the app looks: see link.ld. The app reads it while this runs. */
__attribute__((section(".view"), used)) static volatile view_t view;

static struct {
  uint32_t from, to; /* the samples that the wave covers */
  uint8_t first;     /* and the recording's first block */
  int column;        /* the next to do */
  uint8_t id;
} drawn = { .first = NO_BLOCK, .column = VIEW_WAVE };

static uint8_t column_of(uint32_t at)
{
  return (uint8_t)(at <= drawn.from ? 0 : at >= drawn.to ? VIEW_WAVE - 1
                   : (at - drawn.from) * VIEW_WAVE / (drawn.to - drawn.from + 1));
}

/* A drum's wave is all the slices of the recording, so that it stays put while they play */
static void choose_wave(int slot, sound_t s, int whole)
{
  uint32_t from = s.start, to = s.end;

  if (whole && s.first != NO_BLOCK) { /* while it's trimmed, all of the recording */
    uint32_t extent = store_extent(s.first);

    from = 0;
    to = extent > s.end ? extent - 1 : s.end;
  }
  for (int i = 0; i < 16 && slot >= MELODIC && !whole && s.first != NO_BLOCK; i++) {
    sound_t o = store_sound(slot, i);

    if (o.first == s.first) {
      from = o.start < from ? o.start : from;
      to = o.end > to ? o.end : to;
    }
  }
  if (s.first != drawn.first || (s.first != NO_BLOCK && (from != drawn.from || to != drawn.to))) {
    drawn.first = s.first;
    drawn.from = from;
    drawn.to = to;
    drawn.column = s.first == NO_BLOCK ? VIEW_WAVE : 0;
    drawn.id++;
  }
}

void show(view_head_t *h, int sounding, uint32_t at)
{
  const uint32_t *from = (const uint32_t *)h;
  volatile uint32_t *to = (volatile uint32_t *)&view.head;
  const int words = sizeof *h / 4;
  sound_t s = store_sound(h->slot, h->key);
  uint32_t count = view.head.before;
  int same = 1;

  choose_wave(h->slot, s, h->page >= 2);
  h->magic = VIEW_MAGIC;
  h->length = s.first == NO_BLOCK ? 0 : AT_STD(s.end - s.start + 1, s.grade); /* what it draws is seconds */
  h->start = s.first == NO_BLOCK ? 0 : AT_STD(s.start, s.grade);
  h->back = s.first != NO_BLOCK && s.back;
  if (h->hold != HOLD_RECORD) {
    h->setup = (uint8_t)(s.first == NO_BLOCK ? 0 : s.grade << 4);
  }
  h->from = column_of(s.start);
  h->to = column_of(s.end);
  h->head = sounding && s.first != NO_BLOCK ? column_of(at) : VIEW_NONE;
  h->wave_id = drawn.id;
  h->wave_ready = (uint8_t)drawn.column;
  for (int i = 1; i < words - 1; i++) {
    same &= to[i] == from[i];
  }
  if (same) {
    return;
  }
  to[words - 1] = count + 1;
  __DMB();
  for (int i = 1; i < words - 1; i++) {
    to[i] = from[i];
  }
  __DMB();
  to[0] = count + 1;
}

void show_again(void)
{
  drawn.first = NO_BLOCK;
  drawn.column = VIEW_WAVE;
}

int show_feed(void)
{
  uint32_t length = drawn.to - drawn.from + 1, at, n = 64;
  uint8_t some[64], block;
  int most = 0;

  if (drawn.column >= VIEW_WAVE) {
    return 0;
  }
  at = drawn.from + (uint32_t)((uint64_t)length * (uint32_t)drawn.column / VIEW_WAVE);
  block = store_block(drawn.first, at >> 12);
  n = n > 4096 - (at & 4095) ? 4096 - (at & 4095) : n;
  n = n > drawn.to - at + 1 ? drawn.to - at + 1 : n;
  if (block != NO_BLOCK) {
    store_read(block, at & 4095, some, n);
    for (uint32_t i = 0; i < n; i++) {
      int q = (int8_t)some[i], m = q < 0 ? -q - 1 : q, x = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132;

      most = x > most ? x : most;
    }
  }
  view.wave[drawn.column++] = (uint8_t)(most / 126);
  return 1;
}
