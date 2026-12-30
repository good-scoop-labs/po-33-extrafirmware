#include "store.h"
#include "hw.h"
#include "desk.h"
#include "parcel.h"
#include "settings.h"

void *memcpy(void *to, const void *from, unsigned n);
void *memset(void *to, int v, unsigned n);

#define BLOCK_BYTES 4096
/* The index moves round these blocks, a block each time it's written */
#define RING_FIRST 242
#define RING_LAST 254
/* Block states */
#define FREE 0xff
#define USED 0xfe
#define RING_FREE 0xfd
#define INDEX_NOW 0xfc
#define INDEX_BEFORE 0x7c
/* Where things are in the index */
#define AT_COUNT 0x004
#define AT_STATES 0x008
#define AT_NEXT 0x108
#define AT_SOUNDS 0x208
#define AT_TEMPO 0x539
#define AT_EFFECTS 0x53a
#define AT_PATTERNS 0x5ba
#define AT_CHAIN 0x5be
#define AT_CHAIN_LENGTH 0x63e
#define AT_RETAINED 0x641 /* sixteen bytes that a backup has after the swing. What they mean isn't known */
/* Ours, in the part that stock leaves empty: "SMP1", a bit for each sound that plays backwards, and one for each slot
 * whose keys are gates */
#define AT_OURS 0xf00
/* And from 0.12 on, two bits for each sound: its grade. On its own, so that 0.11 can still read the rest */
#define AT_GRADES 0xf20
#define GRADED 0x32504d53UL
/* And since 0.13, how everything was set when it was last saved: see main.c. All of ours is from AT_TENTHS on, each part with
 * its own name in front, so a version that doesn't know one leaves it as it is */
#define AT_SETTINGS SETTINGS_AT
#define AT_TENTHS 0x700 /* 128 bytes for each pattern, as in pattern_t: also empty in stock's */
#define OURS 0x31504d53UL

store_t store;
static uint8_t next[256];
static uint8_t sounds[SOUNDS][6];
static struct {
  uint32_t magic, back[(SOUNDS + 31) / 32], gates;
} ours;
_Static_assert(AT_OURS + sizeof ours <= AT_GRADES && AT_SETTINGS + SETTINGS_BYTES <= BLOCK_BYTES, "they overlap");
static struct {
  uint32_t magic, of[(SOUNDS + 15) / 16];
} grades;
_Static_assert(sizeof(settings_kept_t) == SETTINGS_BYTES, "settings");
_Static_assert(AT_GRADES + sizeof grades <= AT_SETTINGS, "they overlap");
static uint8_t pattern_blocks[4]; /* three of settings, one of notes */
static uint8_t blocks_before[4];  /* and those of the index before, which are kept until the next save */
static uint8_t states[256];
/* The blocks with recordings in, as bits: for the sounds here, those in the index, and those in the one before */
static uint32_t here[8], on_chip[8], on_chip_before[8];
static uint32_t taken[8];         /* and a new one that isn't any sound's yet */
static int receiving;             /* a backup, which may use every last block */
static int tidying = RING_LAST + 1; /* the next block to look at */
static uint8_t loading;           /* what's in a parcel */
static int writing;               /* the chip may be busy with the last thing it was told to do */
static uint32_t since;            /* and when that was, in ms */

static void command(uint8_t c)
{
  spi_select(1);
  spi_transfer(&c, 0, 1);
  spi_select(0);
}

static int busy(void)
{
  static const uint8_t ask[1] = { 0x05 };
  uint8_t status;

  if (writing) {
    spi_select(1);
    spi_transfer(ask, 0, 1);
    spi_transfer(0, &status, 1);
    spi_select(0);
    writing = status & 1 && hw_ms - since < 200; /* it can't take that long, so it's not coming back */
  }
  return writing;
}

void store_read(uint8_t block, uint32_t offset, uint8_t *to, uint32_t n)
{
  uint32_t at = (uint32_t)block * BLOCK_BYTES + offset;
  const uint8_t command[4] = { 0x03, (uint8_t)(at >> 16), (uint8_t)(at >> 8), (uint8_t)at };

  while (busy()) { /* 25ms at most, for an erase */
  }
  spi_select(1);
  spi_transfer(command, 0, 4);
  spi_transfer(0, to, n);
  spi_select(0);
}

static uint32_t read_id(void)
{
  static const uint8_t wake[5] = { 0xab }, ask[1] = { 0x9f };
  uint8_t id[3];

  spi_select(1);
  spi_transfer(wake, 0, 5);
  spi_select(0);
  wait_us(40);
  spi_select(1);
  spi_transfer(ask, 0, 1);
  spi_transfer(0, id, 3);
  spi_select(0);
  return (uint32_t)id[0] << 16 | (uint32_t)id[1] << 8 | id[2];
}

/* A checksum of what the three index blocks read as, to tell whether a speed is too fast */
static uint32_t sum(void)
{
  uint8_t some[64];
  uint32_t s = 1;

  for (uint32_t at = 0; at < 3 * BLOCK_BYTES; at += sizeof some) {
    store_read((uint8_t)(253 + at / BLOCK_BYTES), at % BLOCK_BYTES, some, sizeof some);
    for (unsigned i = 0; i < sizeof some; i++) {
      s = (s << 5 | s >> 27) ^ some[i];
      s *= 0x01000193;
    }
  }
  return s;
}

/* The count in the index in this block, or 0 if there isn't one */
static uint32_t count_in(int b)
{
  uint8_t head[8];

  store_read((uint8_t)b, 0, head, 8);
  if (head[0] != '!' || head[1] != 'o' || head[2] != 'i' || head[3] != 'M') {
    return 0;
  }
  return head[4] | (uint32_t)head[5] << 8 | (uint32_t)head[6] << 16 | (uint32_t)head[7] << 24;
}

static int bit(const uint32_t *bits, int b)
{
  return bits[b >> 5] >> (b & 31) & 1;
}

static int holds(const uint8_t *four, int b)
{
  return four[0] == b || four[1] == b || four[2] == b || four[3] == b;
}

static void find_recordings(uint32_t *bits, const uint8_t (*of)[6], const uint8_t *after)
{
  for (int i = 0; i < 8; i++) {
    bits[i] = 0;
  }
  for (int i = 0; i < SOUNDS; i++) {
    /* slices share a recording, so once it's been followed that's enough */
    for (uint8_t b = of[i][5]; b != NO_BLOCK && !bit(bits, b); b = after[b]) {
      bits[b >> 5] |= 1UL << (b & 31);
    }
  }
}

/* From this block, or as they are without any if it's NO_BLOCK */
static void read_ours(int b)
{
  memset(&ours, 0, sizeof ours);
  memset(&grades, 0, sizeof grades);
  if (b != NO_BLOCK) {
    store_read((uint8_t)b, AT_OURS, (uint8_t *)&ours, sizeof ours);
    store_read((uint8_t)b, AT_GRADES, (uint8_t *)&grades, sizeof grades);
  }
  if (ours.magic != OURS) {
    memset(&ours, 0, sizeof ours);
    ours.magic = OURS;
  }
  if (grades.magic != GRADED) {
    memset(&grades, 0, sizeof grades);
    grades.magic = GRADED;
  }
}

int store_open(void)
{
  uint32_t right;

  store.speed = SPI_1_5MHZ;
  spi_speed(store.speed);
  store.id = read_id();
  if (store.id != 0xbf2658) {
    return 0;
  }
  right = sum();
  for (int s = SPI_6MHZ; s < SPI_1_5MHZ; s++) {
    spi_speed(s);
    if (read_id() == store.id && sum() == right && sum() == right) {
      store.speed = s;
      break;
    }
  }
  spi_speed(store.speed);

  /* The latest index. One that was cut off as it was written could have any count, so a count is only
   * trusted if it follows on from another. */
  store.block = store.before = 0;
  store.written = 0;
  for (int b = RING_FIRST; b <= RING_LAST; b++) {
    uint32_t count = count_in(b);
    int follows = 0, alone = 1;

    for (int o = RING_FIRST; o <= RING_LAST && count; o++) {
      follows |= count_in(o) == count - 1;
      alone &= o == b || !count_in(o);
    }
    if (count && (follows || alone) && count > store.written) {
      store.block = b;
      store.written = count;
    }
  }
  if (!store.block) {
    return 0;
  }
  for (int b = RING_FIRST; b <= RING_LAST; b++) {
    if (b != store.block && count_in(b) == store.written - 1) {
      store.before = b;
    }
  }
  store_read((uint8_t)store.block, AT_STATES, states, sizeof states);
  store_read((uint8_t)store.block, AT_NEXT, next, sizeof next);
  store_read((uint8_t)store.block, AT_SOUNDS, sounds[0], sizeof sounds);
  store_read((uint8_t)store.block, AT_TEMPO, &store.tempo, 1);
  store_read((uint8_t)store.block, AT_EFFECTS, store.effects[0], sizeof store.effects);
  store_read((uint8_t)store.block, AT_PATTERNS, pattern_blocks, 4);
  store_read((uint8_t)store.block, AT_CHAIN, store.chain, sizeof store.chain);
  store_read((uint8_t)store.block, AT_CHAIN_LENGTH, &store.chain_length, 1);
  read_ours(store.block);
  find_recordings(here, sounds, next);
  memcpy(on_chip, here, sizeof here);
  for (int b = 0; b <= RING_LAST; b++) { /* if the power went during the very last write, these are only half there */
    if (bit(here, b) || holds(pattern_blocks, b)) {
      states[b] = USED;
    }
  }
  if (states[store.block] == 0xff) {
    states[store.block] = INDEX_NOW;
  }
  if (store.before) {
    uint8_t s[SOUNDS][6], n[256];

    store_read((uint8_t)store.before, AT_PATTERNS, blocks_before, 4);
    store_read((uint8_t)store.before, AT_SOUNDS, s[0], sizeof s);
    store_read((uint8_t)store.before, AT_NEXT, n, sizeof n);
    find_recordings(on_chip_before, s, n);
  } else {
    memcpy(blocks_before, pattern_blocks, 4);
    memcpy(on_chip_before, here, sizeof here);
  }
  store.used = 0;
  for (int p = 0; p < PATTERNS && pattern_blocks[3] != NO_BLOCK; p++) {
    uint8_t notes[256];

    store_read(pattern_blocks[3], 256 * (uint32_t)p, notes, sizeof notes);
    for (int i = 0; i < 256; i++) {
      store.used |= notes[i] ? 1UL << p : 0;
    }
  }
  return 1;
}

static int nth(int slot, int slice)
{
  return slot < MELODIC ? slot : MELODIC + (slot - MELODIC) * 16 + slice;
}

sound_t store_sound(int slot, int slice)
{
  const int which = nth(slot, slice);
  const uint8_t *s = sounds[which];
  sound_t r = { s[0] | (uint32_t)s[1] << 8 | (uint32_t)(s[2] & 15) << 16,
                s[2] >> 4 | (uint32_t)s[3] << 4 | (uint32_t)s[4] << 12, s[5],
                (uint8_t)bit(ours.back, which), (uint8_t)(grades.of[which >> 4] >> 2 * (which & 15) & 3) };

  if (!store.block || r.end <= r.start) {
    r.first = NO_BLOCK;
  }
  return r;
}

/* With no notes, any settings it has could be what stock left behind, which it doesn't play. But if we've saved it, they were recorded
 * for something: then `tenths` isn't all as stock leaves it. See sequencer.c's count_notes */
void store_pattern(int p, pattern_t *to)
{
  uint8_t all = 0xff;

  store_pattern_as_is(p, to);
  for (unsigned i = 0; i < sizeof to->tenths; i++) {
    all &= to->tenths[0][i];
  }
  if (!(store.used >> p & 1) && all == 0xff) {
    memset(to, 0, sizeof *to);
  }
}

/* One that isn't there is empty. */
void store_pattern_as_is(int p, pattern_t *to)
{
  uint8_t *settings = to->settings[0][0], *notes = to->notes[0];
  uint32_t at = 768 * (uint32_t)p, done = 0;

  memset(to, 0, sizeof *to);
  if (!store.block || pattern_blocks[3] == NO_BLOCK) {
    return;
  }
  while (done < 768) {
    uint32_t n = 4096 - (at + done) % 4096;

    n = n > 768 - done ? 768 - done : n;
    store_read(pattern_blocks[(at + done) / 4096], (at + done) % 4096, settings + done, n);
    done += n;
  }
  store_read(pattern_blocks[3], 256 * (uint32_t)p, notes, 256);
  store_read((uint8_t)store.block, AT_TENTHS + 128 * (uint32_t)p, to->tenths[0], 128);
}

int store_filled(int slot)
{
  for (int slice = 0; slice < (slot < MELODIC ? 1 : 16); slice++) {
    if (store_sound(slot, slice).first != NO_BLOCK) {
      return 1;
    }
  }
  return 0;
}

uint8_t store_next(uint8_t block)
{
  return block == NO_BLOCK ? NO_BLOCK : next[block];
}

uint8_t store_block(uint8_t first, uint32_t n)
{
  while (n-- && first != NO_BLOCK) {
    first = next[first];
  }
  return first;
}

/* ---- changing sounds ---- */

static void put(int slot, int slice, sound_t s)
{
  const int which = nth(slot, slice);
  uint8_t *to = sounds[which];

  if (s.first == NO_BLOCK) {
    s.start = s.end = 0xfffff;
    s.back = s.grade = 0;
  }
  grades.of[which >> 4] = (grades.of[which >> 4] & ~(3UL << 2 * (which & 15))) | (uint32_t)s.grade << 2 * (which & 15);
  ours.back[which >> 5] = (ours.back[which >> 5] & ~(1UL << (which & 31))) | (uint32_t)(s.back != 0) << (which & 31);
  to[0] = (uint8_t)s.start;
  to[1] = (uint8_t)(s.start >> 8);
  to[2] = (uint8_t)((s.start >> 16 & 15) | (s.end & 15) << 4);
  to[3] = (uint8_t)(s.end >> 4);
  to[4] = (uint8_t)(s.end >> 12);
  to[5] = s.first;
}

static void changed(void)
{
  find_recordings(here, sounds, next);
  store.edits++;
}

/* What's after the end of a recording was never written, so it's FF */
uint32_t store_extent(uint8_t first)
{
  static uint8_t which = NO_BLOCK, some[64];
  static uint32_t extent, as_of;
  uint32_t blocks = 1;
  uint8_t last = first;

  if (first == NO_BLOCK) {
    return 0;
  }
  if (first == which && as_of == store.written) {
    return extent;
  }
  while (next[last] != NO_BLOCK && blocks < 256) {
    last = next[last];
    blocks++;
  }
  extent = blocks * BLOCK_BYTES;
  for (int at = BLOCK_BYTES - (int)sizeof some; at >= 0; at -= (int)sizeof some) {
    store_read(last, (uint32_t)at, some, sizeof some);
    for (int i = sizeof some - 1; i >= 0; i--) {
      if (some[i] != 0xff) {
        which = first;
        as_of = store.written;
        return extent;
      }
      extent--;
    }
  }
  which = first;
  as_of = store.written;
  return extent;
}

void store_trim(int slot, int slice, uint32_t start, uint32_t end)
{
  sound_t s = store_sound(slot, slice);

  if (s.first != NO_BLOCK && start < end && (s.start != start || s.end != end)) {
    s.start = start;
    s.end = end;
    put(slot, slice, s);
    store.edits++;
  }
}

void store_turn(int slot, int slice, int back)
{
  sound_t s = store_sound(slot, slice);

  if (s.first != NO_BLOCK && s.back != back) {
    s.back = (uint8_t)back;
    put(slot, slice, s);
    store.edits++;
  }
}

int store_gate(int slot)
{
  return ours.gates >> slot & 1;
}

void store_set_gate(int slot, int on)
{
  if (store.block && store_gate(slot) != on) {
    ours.gates ^= 1UL << slot;
    store.edits++;
  }
}

int store_copy(int slot, int slice, int to, int to_slice)
{
  sound_t s = store_sound(slot, slice);

  if (to < MELODIC) {
    to_slice = -1;
  }
  if (slot == to && (to_slice < 0 || to_slice == slice)) {
    return 0;
  }
  if (to_slice >= 0 || (slot < MELODIC && to < MELODIC)) {
    if (s.first == NO_BLOCK) {
      return 0;
    }
    put(to, to_slice, s);
  } else if (slot < MELODIC) { /* into sixteen, as evenly as they'll go: stock's rule */
    uint32_t from = s.start, length = s.end - s.start;

    if (s.first == NO_BLOCK || length < 64) {
      return 0;
    }
    for (uint32_t i = 0; i < 16; i++) {
      sound_t part = { from + length * i / 16 + (i > 0), from + length * (i + 1) / 16, s.first, s.back, s.grade };

      put(to, (int)i, part);
    }
  } else if (to < MELODIC) { /* all that the slices of this recording cover */
    if (s.first == NO_BLOCK) {
      return 0;
    }
    for (int i = 0; i < 16; i++) {
      sound_t o = store_sound(slot, i);

      if (o.first == s.first) {
        s.start = o.start < s.start ? o.start : s.start;
        s.end = o.end > s.end ? o.end : s.end;
      }
    }
    put(to, 0, s);
  } else {
    if (!store_filled(slot)) {
      return 0;
    }
    for (int i = 0; i < 16; i++) {
      put(to, i, store_sound(slot, i));
    }
  }
  changed();
  return 1;
}

void store_delete(int slot)
{
  static const sound_t none = { 0, 0, NO_BLOCK, 0, STD };

  if (store_filled(slot)) {
    for (int i = 0; i < (slot < MELODIC ? 1 : 16); i++) {
      put(slot, i, none);
    }
    changed();
  }
}

/* ---- saving ----
 *
 * As stock does it: what's changed goes to free blocks, then a new index that points to them goes to the
 * next block round. Its first page, which makes it an index, is written last. So the power can go at
 * any moment, and what's found next time is either all of the old or all of the new. Blocks are wiped, by
 * store_tidy, only once neither index needs them. */

__typeof__(saving) saving;

static struct {
  int stage, page;
  uint8_t checking, wipe;
  uint8_t to[4];    /* where the four pattern blocks will be */
  int index;
  uint32_t edits;
} job;
enum { PLAN, PATTERNS_FIRST, INDEX = PATTERNS_FIRST + 4 };

/* The one rule that keeps everything safe. Nothing's erased or written without asking it. */
static int may_write(int b)
{
  return b >= 0 && b <= RING_LAST && (loading || !parcel_keeps(b)) && !bit(here, b) && !bit(on_chip, b) && !bit(on_chip_before, b)
         && !holds(pattern_blocks, b) && !holds(blocks_before, b) && b != store.block && b != store.before;
}

static void erase(int b)
{
  uint32_t at = (uint32_t)b * BLOCK_BYTES;
  const uint8_t c[4] = { 0x20, (uint8_t)(at >> 16), (uint8_t)(at >> 8), (uint8_t)at };

  if (!may_write(b)) {
    return;
  }
  command(0x06);
  command(0x98); /* it starts up with everything protected */
  command(0x06);
  spi_select(1);
  spi_transfer(c, 0, 4);
  spi_select(0);
  writing = 1;
  since = hw_ms;
}

static void program(int b, int page, const uint8_t *data)
{
  uint32_t at = (uint32_t)b * BLOCK_BYTES + (uint32_t)page * PAGE;
  const uint8_t c[4] = { 0x02, (uint8_t)(at >> 16), (uint8_t)(at >> 8), 0 };

  if (!may_write(b)) {
    return;
  }
  command(0x06);
  command(0x98);
  command(0x06);
  spi_select(1);
  spi_transfer(c, 0, 4);
  spi_transfer(data, 0, PAGE);
  spi_select(0);
  writing = 1;
  since = hw_ms;
}

static int blank(int b)
{
  uint8_t some[PAGE];

  for (int page = 0; page < BLOCK_BYTES / PAGE; page++) {
    store_read((uint8_t)b, (uint32_t)page * PAGE, some, PAGE);
    for (int i = 0; i < PAGE; i++) {
      if (some[i] != 0xff) {
        return 0;
      }
    }
  }
  return 1;
}

/* Copies what falls in this page of a field that starts at `at`, both counted from the same place */
static void lay(uint8_t *page, uint32_t page_at, uint32_t at, const void *field, uint32_t n)
{
  const uint8_t *f = field;

  for (uint32_t i = at < page_at ? page_at - at : 0; i < n && at + i < page_at + PAGE; i++) {
    page[at + i - page_at] = f[i];
  }
}

/* A page of the new pattern block 0-3, or of the index at 4 */
static void compose(const change_t *c, int which, int page, uint8_t *to)
{
  uint32_t at = (uint32_t)page * PAGE;

  if (which < 4) {
    if (pattern_blocks[which] == NO_BLOCK) {
      for (int i = 0; i < PAGE; i++) {
        to[i] = 0;
      }
    } else {
      store_read(pattern_blocks[which], at, to, PAGE);
    }
    for (uint32_t p = 0; p < PATTERNS; p++) {
      if (c->pattern[p] && which < 3) {
        lay(to, (uint32_t)which * BLOCK_BYTES + at, 768 * p, c->pattern[p]->settings, 768);
      } else if (c->pattern[p]) {
        lay(to, at, 256 * p, c->pattern[p]->notes, 256);
      }
    }
  } else {
    static uint8_t s[256], n[256];
    uint32_t count = store.written + 1;

    memcpy(s, states, sizeof s);
    memcpy(n, next, sizeof n);
    for (int b = 0; b <= RING_LAST; b++) {
      if (bit(here, b)) {
        s[b] = USED;
      } else { /* nothing plays it, or not any more */
        s[b] = bit(on_chip, b) ? FREE : s[b];
        n[b] = NO_BLOCK;
      }
    }
    for (int i = 0; i < 4; i++) {
      if (job.to[i] != pattern_blocks[i] && pattern_blocks[i] != NO_BLOCK) {
        s[pattern_blocks[i]] = FREE;
      }
    }
    for (int i = 0; i < 4; i++) {
      s[job.to[i]] = job.to[i] == NO_BLOCK ? s[NO_BLOCK] : USED;
    }
    for (int b = RING_FIRST; b <= RING_LAST; b++) { /* a backup may have filled some of these */
      s[b] = b == job.index ? INDEX_NOW : b == store.block ? INDEX_BEFORE : bit(here, b) || holds(job.to, b) ? USED : RING_FREE;
    }
    if (c->blocks && at >= AT_TENTHS) { /* what was there belonged to the patterns and sounds that were */
      memset(to, 0xff, PAGE);
      if (c->ours != NO_BLOCK) {
        store_read(c->ours, at, to, PAGE);
      }
    } else {
      store_read((uint8_t)store.block, at, to, PAGE);
    }
    lay(to, at, AT_COUNT, &count, 4);
    lay(to, at, AT_STATES, s, sizeof s);
    lay(to, at, AT_NEXT, n, sizeof n);
    lay(to, at, AT_SOUNDS, sounds, sizeof sounds);
    lay(to, at, AT_TEMPO, &c->tempo, 1);
    lay(to, at, AT_EFFECTS, c->effects, sizeof store.effects);
    lay(to, at, AT_PATTERNS, job.to, 4);
    lay(to, at, AT_CHAIN, c->chain, c->chain_length);
    lay(to, at, AT_CHAIN_LENGTH, &c->chain_length, 1);
    lay(to, at, AT_OURS, &ours, sizeof ours);
    lay(to, at, AT_GRADES, &grades, sizeof grades);
    if (c->settings) {
      lay(to, at, AT_SETTINGS, c->settings, SETTINGS_BYTES);
    }
    if (c->retained) {
      lay(to, at, AT_RETAINED, c->retained, 16);
    }
    for (uint32_t p = 0; p < PATTERNS; p++) {
      if (c->pattern[p]) {
        lay(to, at, AT_TENTHS + 128 * p, c->pattern[p]->tenths, 128);
      }
    }
  }
}

/* Whether this pattern block has any of the changed patterns in it */
static int changes(const change_t *c, uint32_t which)
{
  for (uint32_t p = 0; p < PATTERNS; p++) {
    if (c->pattern[p] && (which == 3 || (768 * p < 4096 * (which + 1) && 768 * (p + 1) > 4096 * which))) {
      return 1;
    }
  }
  return 0;
}

static int failed(int b)
{
  saving.problem = (uint32_t)(job.stage * 1000 + b);
  return SAVE_FAILED;
}

/* How many of the index's blocks don't have anything else in them */
static int ring_left(void)
{
  int n = 0;

  for (int b = RING_FIRST; b <= RING_LAST; b++) {
    n += !bit(here, b) && !bit(taken, b) && !holds(pattern_blocks, b) && !(job.stage == PLAN && holds(job.to, b));
  }
  return n;
}

#define RING_LEAST 4 /* that must be left for the index itself */

static int is_ring(int b)
{
  return b >= RING_FIRST && b <= RING_LAST && may_write(b) && !bit(taken, b);
}

/* A block to save patterns to on a chip that a backup's filled. 0 if there really is none. First of the index's own, and then
 * what's only kept for the index before the one that this follows: if that can't be read, there's still that one. */
static int last_resort(void)
{
  for (int b = RING_FIRST; b <= RING_LAST && ring_left() > RING_LEAST; b++) {
    if (is_ring(b) && !holds(job.to, b)) {
      return b;
    }
  }
  for (int b = 1; b < RING_FIRST; b++) {
    if (states[b] == FREE && !parcel_keeps(b) && !bit(here, b) && !bit(on_chip, b) && !bit(taken, b) && !holds(pattern_blocks, b) && !holds(job.to, b)) {
      on_chip_before[b >> 5] &= ~(1UL << (b & 31));
      for (int i = 0; i < 4; i++) {
        blocks_before[i] = blocks_before[i] == b ? pattern_blocks[i] : blocks_before[i];
      }
      return b;
    }
  }
  return 0;
}

/* Everything that has to be decided first. 0 if there's no room. */
static int plan(const change_t *c)
{
  int b = pattern_blocks[3] == NO_BLOCK ? 0 : pattern_blocks[3]; /* on from the last ones, so they all wear alike */

  if (store.block < RING_FIRST || states[store.block] != INDEX_NOW) {
    return 0; /* not how stock leaves it, so hands off */
  }
  for (int i = 0; i < 4; i++) {
    job.to[i] = c->blocks ? c->blocks[i] : pattern_blocks[i];
    for (int tries = 0; !c->blocks && changes(c, (uint32_t)i) && job.to[i] == pattern_blocks[i]; tries++) {
      b = (b + 1) % RING_FIRST;
      if (states[b] == FREE && may_write(b) && !bit(taken, b) && !holds(job.to, b)) {
        job.to[i] = (uint8_t)b;
      } else if (tries > RING_FIRST && !(job.to[i] = (uint8_t)last_resort())) {
        return 0;
      }
    }
  }
  job.index = store.block;
  do {
    job.index = job.index == RING_LAST ? RING_FIRST : job.index + 1;
  } while (job.index != store.block && (!may_write(job.index) || bit(taken, job.index) || holds(job.to, job.index)));
  return job.index != store.block;
}

static uint8_t check[PAGE];

int store_save_wipes(void)
{
  return job.wipe;
}

int store_save(const change_t *c, int start)
{
  static uint8_t page[PAGE];

  if (start) {
    saving.problem = 0;
    job.stage = PLAN;
    job.wipe = 0;
  }
  if (busy()) {
    return SAVE_WORKING;
  }
  if (job.stage == PLAN) {
    if (!plan(c)) {
      return failed(store.block);
    }
    job.stage++;
    job.page = -1;
    job.edits = store.edits;
  } else {
    int which = job.stage - PATTERNS_FIRST, to = which < 4 ? job.to[which] : job.index;

    if (which < 4 && (c->blocks || to == pattern_blocks[which])) {
      job.stage++;
      job.page = -1;
    } else if (job.page < 0) {
      if (job.wipe) {
        job.wipe = 0;
        erase(to);
        job.page--;
        return SAVE_WORKING;
      }
      if (!blank(to)) {
        if (job.page < -3) {
          return failed(to);
        }
        job.wipe = 1;
        return SAVE_WORKING;
      }
      job.page = BLOCK_BYTES / PAGE - 1;
      job.checking = 0;
    } else {
      compose(c, which, job.page, page);
      if (!job.checking) {
        program(to, job.page, page);
        job.checking = 1;
        return SAVE_WORKING;
      }
      store_read((uint8_t)to, (uint32_t)job.page * PAGE, check, PAGE);
      for (int i = 0; i < PAGE; i++) {
        if (check[i] != page[i]) {
          return failed(to);
        }
      }
      job.checking = 0;
      if (job.page-- == 0) {
        job.stage++;
        job.page = -1;
        if (which == 4) { /* it's saved */
          store.before = store.block;
          store.block = job.index;
          store.written++;
          store_read((uint8_t)store.block, AT_STATES, states, sizeof states);
          for (int b = 0; b <= RING_LAST; b++) { /* as it is on the chip, but for what's still coming in */
            next[b] = bit(here, b) || bit(taken, b) ? next[b] : NO_BLOCK;
          }
          memcpy(on_chip_before, on_chip, sizeof on_chip);
          memcpy(on_chip, here, sizeof here);
          store.saved = job.edits;
          memcpy(blocks_before, pattern_blocks, 4);
          memcpy(pattern_blocks, job.to, 4);
          memcpy(store.effects, c->effects, sizeof store.effects);
          store.tempo = c->tempo;
          store.chain_length = c->chain_length;
          memcpy(store.chain, c->chain, c->chain_length);
          saving.saves++;
          tidying = 0;
          return SAVE_DONE;
        }
      }
    }
  }
  return SAVE_WORKING;
}

int store_tidy(void)
{
  if (busy()) {
    return 1;
  }
  while (tidying <= RING_LAST) {
    int b = tidying++;

    if (may_write(b) && !bit(taken, b) && (b >= RING_FIRST || states[b] == FREE)) {
      if (!blank(b)) {
        erase(b);
      }
      return 1;
    }
  }
  return 0;
}

/* ---- recording ---- */

static struct {
  uint8_t first, last; /* its blocks so far */
  int block;           /* the one that's being filled, or -1 */
  int page, checking;
} fresh;
static struct {
  int block, page;     /* for store_prepare: where it's got to */
  int doing;           /* what it says meanwhile */
} prepared;
static struct {
  int block, page, tries; /* the one after, or -1; and how much of it's been seen to be blank */
  int problem;            /* what store_put should say: 0 if nothing's wrong */
} ahead;
#define PAGES (BLOCK_BYTES / PAGE)

/* Blocks that must be left, so that patterns can always be saved: a save may need four, while the four that it
 * replaces and the four before those are all kept. */
static int spare(void)
{
  int n = 8;

  for (int i = 0; i < 4; i++) {
    n -= blocks_before[i] != NO_BLOCK && !holds(pattern_blocks, blocks_before[i]);
  }
  return n;
}

static int is_free(int b)
{
  return states[b] == FREE && may_write(b) && !bit(taken, b);
}

/* It's only kept for the index before, which is only there in case the last one can't be read. A new recording
 * matters more, or deleting a sound wouldn't make room for one. */
static int is_old(int b)
{
  return states[b] == FREE && (loading || !parcel_keeps(b)) && bit(on_chip_before, b) && !bit(here, b) && !bit(on_chip, b) && !bit(taken, b)
         && !holds(pattern_blocks, b) && !holds(blocks_before, b);
}

static int count(int (*what)(int))
{
  int n = 0;

  for (int b = 0; b < RING_FIRST; b++) {
    n += what(b);
  }
  return n;
}

int store_load(int b, const uint8_t *data)
{
  if (b < 0) {
    job.page = -1;
    job.wipe = 0;
    return SAVE_WORKING;
  }
  loading = 1;
  if (busy()) {
    /* later */
  } else if (job.page < 0) { /* nothing's to be done if it's there already, as when it was broken off */
    int same = 1, clean = 1;

    for (uint32_t page = 0; page < BLOCK_BYTES / PAGE; page++) {
      store_read((uint8_t)b, page * PAGE, check, PAGE);
      for (int i = 0; i < PAGE; i++) {
        same &= check[i] == data[page * PAGE + i];
        clean &= check[i] == 0xff;
      }
    }
    if (is_old(b)) {
      on_chip_before[b >> 5] &= ~(1UL << (b & 31));
    }
    if (same || job.page < -3 || !may_write(b)) {
      loading = 0;
      return same ? SAVE_DONE : SAVE_FAILED;
    }
    if (clean) {
      job.page = BLOCK_BYTES / PAGE - 1;
      job.checking = 0;
    } else {
      erase(b);
      job.page--;
    }
  } else if (!job.checking) {
    program(b, job.page, data + job.page * PAGE);
    job.checking = 1;
  } else {
    store_read((uint8_t)b, (uint32_t)job.page * PAGE, check, PAGE);
    job.checking = 0;
    for (int i = 0; i < PAGE; i++) {
      if (check[i] != data[job.page * PAGE + i]) {
        loading = 0;
        return SAVE_FAILED;
      }
    }
    if (job.page-- == 0) {
      loading = 0;
      return SAVE_DONE;
    }
  }
  loading = 0;
  return SAVE_WORKING;
}

uint32_t store_sum(int b)
{
  uint32_t c = 0;

  for (uint32_t page = 0; page < BLOCK_BYTES / PAGE; page++) {
    store_read((uint8_t)b, page * PAGE, check, PAGE);
    c = desk_sum_on(c, check, PAGE);
  }
  return c;
}

int store_would_do(const uint8_t *x, const uint32_t *also)
{
  const uint8_t *after = x + AT_NEXT;
  uint32_t seen[8];
  int n = 0;
#define THERE(b) ((b) < RING_FIRST && (bit(on_chip, b) || holds(pattern_blocks, b) || bit(also, b)) && x[AT_STATES + (b)] == USED)

  if (x[0] != '!' || x[1] != 'o' || x[2] != 'i' || x[3] != 'M' || (x[4] | (uint32_t)x[5] << 8 | (uint32_t)x[6] << 16 | (uint32_t)x[7] << 24) != store.written + 1) {
    return 0;
  }
  for (int i = 0; i < 4; i++) {
    if (!THERE(x[AT_PATTERNS + i]) && x[AT_PATTERNS + i] != NO_BLOCK) {
      return 0;
    }
  }
  for (int i = 0; i < SOUNDS; i++) { /* every chain has to end, and nothing may be in it that isn't there */
    n = 0;
    for (uint8_t b = x[AT_SOUNDS + 6 * i + 5]; b != NO_BLOCK; b = after[b]) {
      if (!THERE(b) || ++n >= RING_FIRST) {
        return 0;
      }
    }
  }
  find_recordings(seen, (const uint8_t (*)[6])(x + AT_SOUNDS), after);
  for (int i = 0; i < 4; i++) { /* nor may the patterns be in one */
    if (x[AT_PATTERNS + i] != NO_BLOCK && bit(seen, x[AT_PATTERNS + i])) {
      return 0;
    }
  }
  return 1;
}

int store_map(uint32_t *free, uint32_t *old)
{
  for (int i = 0; i < 8; i++) {
    free[i] = old[i] = 0;
  }
  loading = 1;
  for (int b = 0; b <= RING_LAST; b++) {
    if (b >= RING_FIRST ? may_write(b) && !bit(taken, b) : is_free(b)) {
      free[b >> 5] |= 1UL << (b & 31);
    } else if (b < RING_FIRST && is_old(b)) {
      old[b >> 5] |= 1UL << (b & 31);
    }
  }
  loading = 0;
  return spare();
}

uint32_t store_room(void)
{
  int n = count(is_free) - spare();

  return store.block ? (uint32_t)((n > 0 ? n : 0) + count(is_old)) * BLOCK_BYTES : 0;
}

void store_new(void)
{
  store_forget();
  fresh.first = fresh.last = NO_BLOCK;
  fresh.block = ahead.block = -1;
  fresh.page = fresh.checking = ahead.problem = 0;
  prepared.block = prepared.page = 0;
  prepared.doing = 1;
}

int store_prepare(void)
{
  uint8_t some[PAGE];

  if (prepared.block == RING_FIRST) {
    return 0;
  }
  if (busy()) {
    return prepared.doing;
  }
  while (prepared.block < RING_FIRST && !is_free(prepared.block) && !is_old(prepared.block)) {
    prepared.block++;
    prepared.page = 0;
  }
  if (prepared.block == RING_FIRST) {
    return 0;
  }
  store_read((uint8_t)prepared.block, (uint32_t)prepared.page * PAGE, some, PAGE);
  for (int i = 0; i < PAGE; i++) {
    if (some[i] != 0xff) { /* just once. If it doesn't take, store_ahead will find out */
      on_chip_before[prepared.block >> 5] &= ~(1UL << (prepared.block & 31));
      erase(prepared.block);
      prepared.page = PAGES;
      prepared.doing = 2;
      break;
    }
  }
  if (++prepared.page >= PAGES) {
    prepared.block++;
    prepared.page = 0;
  }
  return prepared.doing;
}

void store_ahead(int may_wipe)
{
  static int last;
  uint8_t some[PAGE];

  if (ahead.problem || (ahead.block >= 0 && ahead.page == PAGES) || busy()) {
    return;
  }
  if (ahead.block < 0) {
    int (*what)(int) = count(is_free) > (receiving ? 0 : spare()) ? is_free : is_old;

    if (count(what)) {
      do { /* on from the last one, so they all wear alike */
        last = (last + 1) % RING_FIRST;
      } while (!what(last));
      on_chip_before[last >> 5] &= ~(1UL << (last & 31));
      ahead.block = last;
    } else {
      for (int b = RING_FIRST; receiving && b <= RING_LAST && ring_left() > RING_LEAST; b++) {
        if (is_ring(b)) {
          ahead.block = b;
          break;
        }
      }
      if (ahead.block < 0) {
        ahead.problem = -1;
        return;
      }
    }
    ahead.page = ahead.tries = 0;
  }
  store_read((uint8_t)ahead.block, (uint32_t)ahead.page * PAGE, some, PAGE);
  for (int i = 0; i < PAGE; i++) {
    if (some[i] != 0xff) {
      if (ahead.tries == 3) {
        saving.problem = (uint32_t)(9000 + ahead.block);
        ahead.problem = -2;
      } else if (may_wipe) {
        ahead.tries++;
        ahead.page = 0;
        erase(ahead.block);
      }
      return;
    }
  }
  ahead.page++;
}

int store_put(const uint8_t *page)
{
  static uint8_t check[PAGE];

  if (busy()) {
    return 0;
  }
  if (fresh.page == 0 && !fresh.checking) {
    if (ahead.block < 0 || ahead.page < PAGES) {
      store_ahead(1); /* it can't wait any longer */
      return ahead.problem;
    }
    fresh.block = ahead.block;
    ahead.block = -1;
    taken[fresh.block >> 5] |= 1UL << (fresh.block & 31);
    next[fresh.block] = NO_BLOCK;
    if (fresh.last == NO_BLOCK) {
      fresh.first = (uint8_t)fresh.block;
    } else {
      next[fresh.last] = (uint8_t)fresh.block;
    }
    fresh.last = (uint8_t)fresh.block;
  }
  if (!fresh.checking) {
    program(fresh.block, fresh.page, page);
    fresh.checking = 1;
    return 0;
  }
  store_read((uint8_t)fresh.block, (uint32_t)fresh.page * PAGE, check, PAGE);
  for (int i = 0; i < PAGE; i++) {
    if (check[i] != page[i]) {
      saving.problem = (uint32_t)(8000 + fresh.block);
      return -2;
    }
  }
  fresh.checking = 0;
  if (++fresh.page == PAGES) {
    fresh.page = 0;
    fresh.block = -1;
  }
  return 1;
}

uint8_t store_new_first(void)
{
  return fresh.first;
}

void store_recorded(int slot, const sound_t *s)
{
  for (int i = 0; i < (slot < MELODIC ? 1 : 16); i++) {
    put(slot, i, s[i]);
  }
  changed();
  for (int i = 0; i < 8; i++) {
    taken[i] = 0;
  }
}

void store_cut(int slot, const sound_t *s)
{
  for (int i = 0; i < 16; i++) {
    put(slot, i, s[i]);
  }
  changed();
}

void store_forget(void)
{
  for (int b = 0; b <= RING_LAST; b++) {
    if (bit(taken, b)) {
      next[b] = NO_BLOCK;
    }
  }
  receiving = 0;
  for (int i = 0; i < 8; i++) {
    taken[i] = 0;
  }
  tidying = 0; /* it may have left something behind */
}

/* ---- backups ---- */

uint8_t store_raw(int i, uint32_t *start, uint32_t *end)
{
  const uint8_t *s = sounds[i];

  *start = s[0] | (uint32_t)s[1] << 8 | (uint32_t)(s[2] & 15) << 16;
  *end = s[2] >> 4 | (uint32_t)s[3] << 4 | (uint32_t)s[4] << 12;
  return store.block ? s[5] : NO_BLOCK;
}

int store_grade(int i)
{
  return grades.of[i >> 4] >> 2 * (i & 15) & 3;
}

void store_retained(uint8_t *to)
{
  store_read((uint8_t)store.block, AT_RETAINED, to, 16);
}

int store_settings(void *to)
{
  if (!store.block) {
    return 0;
  }
  store_read((uint8_t)store.block, AT_SETTINGS, to, SETTINGS_BYTES);
  return 1;
}

static int checking; /* store_page has still to see that it's right */

void store_receive(void)
{
  store_new();
  checking = 0;
  receiving = 1;
}

int store_take(void)
{
  int b;

  if (busy()) {
    return STORE_WAIT;
  }
  if (ahead.block < 0 || ahead.page < PAGES) {
    store_ahead(1);
    b = ahead.problem;
    ahead.problem = b == -1 ? 0 : b; /* there may be room later */
    return b ? b : STORE_WAIT;
  }
  b = ahead.block;
  ahead.block = -1;
  taken[b >> 5] |= 1UL << (b & 31);
  next[b] = NO_BLOCK;
  return b;
}

void store_follow(int before, int b)
{
  next[before] = (uint8_t)b;
}

int store_page(int b, int page, const uint8_t *data)
{
  uint8_t some[64];

  if (busy()) {
    return 0;
  }
  if (!checking) {
    program(b, page, data);
    checking = 1;
    return 0;
  }
  checking = 0;
  for (uint32_t at = 0; at < PAGE; at += sizeof some) {
    store_read((uint8_t)b, (uint32_t)page * PAGE + at, some, sizeof some);
    for (unsigned i = 0; i < sizeof some; i++) {
      if (some[i] != data[at + i]) {
        saving.problem = (uint32_t)(7000 + b);
        return -2;
      }
    }
  }
  return 1;
}

void store_replace(int i, uint32_t start, uint32_t end, uint8_t first)
{
  uint8_t *to = sounds[i];

  to[0] = (uint8_t)start;
  to[1] = (uint8_t)(start >> 8);
  to[2] = (uint8_t)((start >> 16 & 15) | (end & 15) << 4);
  to[3] = (uint8_t)(end >> 4);
  to[4] = (uint8_t)(end >> 12);
  to[5] = first;
  ours.back[i >> 5] &= ~(1UL << (i & 31));
  grades.of[i >> 4] &= ~(3UL << 2 * (i & 15));
}

void store_replaced(int b)
{
  for (int i = 0; i < 8; i++) {
    taken[i] = 0;
  }
  receiving = 0;
  if (b != STORE_KEEP) {
    read_ours(b);
  }
  changed();
}

int store_drop(int start)
{
  static const uint8_t none[4] = { NO_BLOCK, NO_BLOCK, NO_BLOCK, NO_BLOCK };
  static int again;
  change_t c;
  int r;

  if (start) {
    again = 1;
    for (int i = 0; i < SOUNDS; i++) {
      store_replace(i, 0xfffff, 0xfffff, NO_BLOCK);
    }
    read_ours(NO_BLOCK);
    memset(store.effects, 0xff, sizeof store.effects);
    store.used = 0;
    changed();
  }
  memset(&c, 0, sizeof c);
  c.blocks = none;
  c.ours = NO_BLOCK;
  c.tempo = store.tempo;
  c.chain = store.chain;
  c.chain_length = store.chain_length;
  c.effects = store.effects;
  r = store_save(&c, start);
  if (r == SAVE_DONE && again) { /* once more, since the index before this one still has them */
    again = 0;
    store_save(&c, 1);
    return SAVE_WORKING;
  }
  return r;
}
