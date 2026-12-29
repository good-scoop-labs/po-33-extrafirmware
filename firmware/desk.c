#include "desk.h"
#include "hw.h"
#include "lcd.h"
#include "parcel.h"
#include "store.h"
#include "voice.h"

#define ASKED 0x54455321UL    /* "!SET", which the Integrator writes after the time */
#define TAKEN 0x454e4f44UL    /* "DONE", which it waits for */
#define PATIENCE 15000        /* ms with nothing asked for */
#define BLOCK_BYTES 4096

desk_t desk;
struct desk_clock desk_clock;
static uint8_t *room;
static uint32_t since;        /* ms: the last request, or the first knock */
static uint8_t knocked, open, words, turn, unpacking;
uint16_t desk_words[DESK_WORDS];

static int asked(uint32_t *what)
{
  if (desk_clock.request != ASKED) {
    return 0;
  }
  *what = desk_clock.seconds;
  return 1;
}

static void taken(void)
{
  __DMB();
  desk_clock.request = TAKEN;
}

uint32_t desk_sum_on(uint32_t so_far, const uint8_t *p, uint32_t n)
{
  static const uint32_t halves[16] = { 0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                       0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c };
  uint32_t c = ~so_far;

  while (n--) {
    c ^= *p++;
    c = c >> 4 ^ halves[c & 15];
    c = c >> 4 ^ halves[c & 15];
  }
  return ~c;
}

uint32_t desk_sum(const uint8_t *p, uint32_t n)
{
  return desk_sum_on(0, p, n);
}

/* What fits in one: for each of n x's, `most` values from `least` on. x is shifted, and has `and` with it */
static const struct {
  uint8_t what, shift, n;
  uint16_t and, least, most;
} quick[] = {
  { EDIT_SOUND, 4, 16, SOUND_VOLUME, 0, 64 }, { EDIT_SOUND, 4, 16, SOUND_FILTER, 0, 64 }, { EDIT_SOUND, 4, 16, SOUND_RESONANCE, 0, 64 },
  { EDIT_SOUND, 4, 16, SOUND_PITCH, 0, 241 }, { EDIT_SOUND, 4, 16, SOUND_PITCH, 1000, 1 }, { EDIT_SOUND, 4, 16, SOUND_GATE, 0, 2 },
  { EDIT_SOUND, 4, 16, SOUND_MUTED, 0, 2 }, { EDIT_SOUND, 4, 8, SOUND_SCALE, 0, 5 }, { EDIT_SOUND, 4, 8, 8 << 4 | SOUND_CHOPS, 0, 64 },
  { EDIT_EFFECT, 0, 128, 0, 0, 16 }, { EDIT_EFFECT, 0, 128, 128, 0, 16 }, { EDIT_CLEAR, 0, 16, 0, 0, 1 }, { EDIT_COPY, 0, 128, 0, 0, 1 }, { EDIT_COPY, 0, 128, 128, 0, 1 },
  { EDIT_PO, 0, 1, PO_TEMPO, 60, 181 }, { EDIT_PO, 0, 1, PO_SWING, 0, 65 }, { EDIT_PO, 0, 1, PO_VOLUME, 0, 16 }, { EDIT_PO, 0, 1, PO_MUTING, 0, 2 },
  { EDIT_PO, 0, 1, PO_EVEN, 0, 2 }, { EDIT_PO, 0, 1, PO_CHANGE, 0, 3 }, { EDIT_CHAIN, 0, 1, 1, 0x1000, 16 }, { EDIT_PLAY, 0, 128, 0, 0, 1 }, { EDIT_PLAY, 0, 128, 128, 0, 1 },
  { EDIT_DELETE, 0, 16, 0, 0, 1 }, { EDIT_CUT, 0, 16, 0, 0, 1 },
}; /* 12501 in all, and there's room for 12556 before DESK_KNOCK */

/* One of the times that make up a change. 2 once it's whole */
static int word(uint32_t what)
{
  static const uint8_t lengths[EDITS] = { 2, 4, 4, 2, 1, 1, 2, 2, 1, 2, 2, 1, 1 };

  if (what < DESK_KNOCK) {
    words = 0;
    what -= DESK_QUICK;
    for (unsigned i = 0; i < sizeof quick / sizeof quick[0]; i++) {
      const uint32_t all = (uint32_t)quick[i].n * quick[i].most;

      if (what < all) {
        desk_words[0] = (uint16_t)(quick[i].what << 10 | what / quick[i].most << quick[i].shift | quick[i].and);
        desk_words[1] = (uint16_t)(quick[i].least + what % quick[i].most);
        return 2;
      }
      what -= all;
    }
    return 0;
  }
  what -= DESK_WORD;
  if (what >> 15 == turn) {
    return 0; /* again */
  }
  turn ^= 1;
  desk_words[words++] = what & 0x7fff;
  if (desk_words[0] >> 10 >= EDITS) {
    words = 0;
    desk_made(DESK_WRONG);
  } else if (words == lengths[desk_words[0] >> 10]) {
    words = 0;
    return 2;
  }
  return 0;
}

void desk_made(int state)
{
  desk.block += state == DESK_DONE;
  desk.blocks += state != DESK_DONE;
  desk.state = state == DESK_DONE ? DESK_OPEN : (uint32_t)state;
  desk.sequence++;
  taken();
}

int desk_open(void)
{
  return open;
}

int desk_poll(void)
{
  uint32_t what;

  desk.magic = DESK_MAGIC;
  desk.index = (uint32_t)store.block;
  desk.written = store.written;
  desk.ms = hw_ms;
  if (knocked && hw_ms - since > 3000) { /* it was only the time after all */
    knocked = 0;
    lcd_clock(DESK_KNOCK + 3);
  }
  if (open && hw_ms - since > PATIENCE) {
    open = 0;
    desk_answer(DESK_AWAY);
  }
  if (!asked(&what)) {
    return 0;
  }
  if (open && ((what >= DESK_QUICK && what < DESK_KNOCK) || (what >= DESK_WORD && what < DESK_WORD + 0x10000))) {
    const int whole = word(what);

    since = hw_ms;
    if (!whole) {
      taken(); /* or desk_made will, so that by the time the Integrator says so it's been done */
    }
    return whole;
  }
  if (open) {
    open = 0;
    desk.state = DESK_AWAY;
    if (what == DESK_LEAVE) {
      taken();
      return 0;
    }
  }
  if (knocked && what == DESK_KNOCK_3) {
    knocked = 0;
    open = turn = 1;
    words = 0;
    desk.block = desk.blocks = 0;
    since = hw_ms;
    desk_answer(DESK_OPEN);
    taken();
    return 0;
  }
  if (knocked && what == DESK_KNOCK_2) {
    knocked = 0;
    desk.state = DESK_BUSY;
    taken();
    return 1;
  }
  knocked = what == DESK_KNOCK;
  since = hw_ms;
  if (!knocked && what < 86400) {
    lcd_clock(what);
  }
  taken();
  return 0;
}

void desk_answer(int state)
{
  desk.state = (uint32_t)state;
  desk.sequence++;
}

void desk_enter(void)
{
  uint32_t size;

  room = voices_lend(&size);
  _Static_assert(DESK_BLOCKS == 2, "the voices have just over 8KB");
  desk.data = (uint32_t)(uintptr_t)room;
  desk.blocks = 0;
  since = hw_ms;
  desk_answer(size >= DESK_BLOCKS * BLOCK_BYTES ? DESK_READY : DESK_UNSTEADY);
}

void desk_leave(int state)
{
  unpacking = 0;
  voices_return();
  desk.blocks = 0;
  desk_answer(state);
}

int desk_serve(void)
{
  uint32_t what, n, first[DESK_BLOCKS];
  int steady = 1;

  desk.ms = hw_ms;
  if (unpacking) { /* and it says it's busy till it's done */
    const int r = parcel_poll();

    desk.block = parcel.at;
    if (r != SAVE_WORKING) {
      unpacking = 0;
      since = hw_ms;
      desk_answer(r == SAVE_DONE ? DESK_READY : DESK_WRONG);
    }
    return 1;
  }
  if (!asked(&what)) {
    if (hw_ms - since > PATIENCE) {
      desk_leave(DESK_AWAY);
      return 0;
    }
    return 1;
  }
  since = hw_ms;
  if (what == DESK_TAKE) {
    desk.state = DESK_BUSY;
    unpacking = 1;
    parcel_start();
    taken();
    return 1;
  }
  if (what == DESK_MAP) {
    desk.blocks = (uint32_t)store_map((uint32_t *)(void *)room, (uint32_t *)(void *)(room + 32));
    desk.block = what;
    desk.crc[0] = desk_sum(room, 64);
    desk_answer(DESK_READY);
    taken();
    return 1;
  }
  if (what > 255) { /* it's finished, or something else is setting the clock */
    knocked = what == DESK_KNOCK; /* whoever's there now is starting again */
    if (!knocked && what != DESK_LEAVE && what < 86400) {
      lcd_clock(what);
    }
    desk_leave(DESK_AWAY);
    taken();
    return 0;
  }
  desk.state = DESK_BUSY; /* before the Integrator hears that it's been taken */
  taken();
  n = what + DESK_BLOCKS > 256 ? 256 - what : DESK_BLOCKS;
  desk.blocks = 0;
  for (int time = 0; time < 2; time++) { /* twice, in case a bit was misread */
    store_read((uint8_t)what, 0, room, n * BLOCK_BYTES);
    for (uint32_t i = 0; i < n; i++) {
      uint32_t c = desk_sum(room + i * BLOCK_BYTES, BLOCK_BYTES);

      steady &= !time || c == first[i];
      first[i] = desk.crc[i] = c;
    }
  }
  desk.block = what;
  desk.blocks = n;
  __DMB();
  desk_answer(steady ? DESK_READY : DESK_UNSTEADY);
  since = hw_ms;
  return 1;
}
