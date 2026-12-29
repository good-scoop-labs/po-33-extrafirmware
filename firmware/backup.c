/* See backup.h.
 *
 * The signal: 7812.5 symbols a second, six samples each here, on each side. A symbol is one turn of a sine, in one of four phases;
 * how far the phase has moved on since the last is two bits. Left has the upper two of each four, and the lower half of a
 * byte goes first. From 0.6 to 0.9 of the way through, one phase fades into the next.
 *
 * Then 4096 bytes to find it by, and packets: a tag of two bytes, a length, that many bytes, and a checksum. */
#include "backup.h"
#include "store.h"
#include "voice.h"
#include "sequencer.h"
#include "recorder.h"
#include "settings.h"
#include "hw.h"

void *memcpy(void *to, const void *from, unsigned n);
void *memset(void *to, int v, unsigned n);

__typeof__(backup) backup;

enum { BEGIN = 0x985b, SETTINGS = 0x7d5c, PATTERN = 0xa041, PATTERN_PART = 0xc498, SOUND = 0x68b5, SOUND_PART = 0xef78, END = 0x826f };
/* Ours, in the second part. INDEX: where in the index's block (two bytes), and what's there. NOTES: a pattern, then where in its
 * notes and what's there, two bytes each: drums whose notes are lengths, which stock would take for so many hits */
enum { OUR_INDEX = 0x4f49, OUR_NOTES = 0x4f4e };
#define COUNTER 4092
static const uint8_t sync_word[4] = { 0x4d, 0xb8, 0x16, 0x5d };
#define BLOCK_BYTES 4096
#define MOST_BLOCKS 241        /* of recordings: a stock PO-33 won't take more */
#define RECORD 1032            /* a pattern: 768 of settings, 256 notes, 8 of effects */
#define HEAD 9                 /* a sound's start, its end, and whose recording it is */

#define FIFO 4096              /* bytes: a second's worth */
#define HISTORY 8

/* Borrowed: the voices' memory, and the sequencer's */
typedef struct {
  uint8_t fifo[FIFO];
  uint8_t notes[PATTERNS][256];
  int16_t heard[2][HISTORY + BLOCK];
} big_t;
typedef struct {
  pattern_t pattern;
  uint8_t packet[256], page[PAGE], raw[600];
  uint8_t effects[PATTERNS][8];
  uint8_t settings[255];
  struct { uint32_t start, end; } range[SOUNDS];
  uint8_t source[SOUNDS], first[SOUNDS];
  change_t change;             /* store_save needs it for as long as it takes */
  settings_kept_t kept;
} small_t;
static big_t *big;
static small_t *work;

static volatile uint32_t fifo_in, fifo_out;

/* ---- the checksum, which is also what each byte's hidden with ---- */

static uint16_t mix(uint16_t s, uint8_t raw)
{
  uint32_t x = (raw ^ s >> 8) & 255;

  x ^= x >> 4;
  return (uint16_t)((uint32_t)s << 8 ^ x << 12 ^ x << 5 ^ x);
}

/* ---- the sound of it, going out ---- */

static struct {
  volatile int on, last;       /* last: nothing more is to come */
  volatile uint32_t ran_out;
  int at, half, holding;       /* samples into the symbol; which half of the byte is next; symbols of nothing, at the end */
  uint8_t phase[2], next[2], byte;
} out;

static void next_symbol(void)
{
  unsigned n = 0;

  if (out.half) {
    n = out.byte >> 4;
    out.half = 0;
  } else if (fifo_out != fifo_in) {
    out.byte = big->fifo[fifo_out % FIFO];
    fifo_out++;
    n = out.byte & 15;
    out.half = 1;
  } else if (out.last) {
    out.holding++;
  } else {
    out.ran_out++;
  }
  for (int c = 0; c < 2; c++) {
    out.phase[c] = out.next[c];
    out.next[c] = (uint8_t)((out.phase[c] + (c ? n & 3 : n >> 2)) & 3);
  }
}

void backup_fill(int16_t *frames, int n)
{
  static const int16_t wave[6] = { 0, 17026, 17026, 0, -17026, -17026 }, quarter[6] = { 19660, 9830, -9830, -19660, -9830, 9830 };

  for (int i = 0; i < n; i++) {
    for (int c = 0; c < 2; c++) {
      int v = 0;

      if (out.on) {
        const int now = out.phase[c], then = out.next[c], at = out.at;
        const int a = now & 1 ? quarter[at] : wave[at], b = then & 1 ? quarter[at] : wave[at];

        v = now & 2 ? -a : a;
        if (at >= 4) { /* 2 and 7 ninths of the way from one to the other */
          int w = then & 2 ? -b : b, much = at == 4 ? 2 : 7;

          v = (v * (9 - much) + w * much) / 9;
        }
      }
      frames[2 * i + c] = (int16_t)v;
    }
    if (out.on && ++out.at == 6) {
      out.at = 0;
      next_symbol();
      if (out.holding > 128) {
        out.on = 0;
      }
    }
  }
}

/* ---- and coming in ----
 *
 * The clocks differ, and a recording may have been stretched a little, so it follows: the phase drifts just as the timing
 * does. Angles are 65536 to a turn, so four phases are 16384 apart. */

enum { SEEKING, FOLLOWING };
static struct {
  volatile int state, synced;  /* found the four bytes: what follows goes in the fifo */
  volatile uint32_t lost;      /* times there was no room */
  int swapped;                 /* left and right are the wrong way round */
  /* seeking: for each of six places that a symbol might start */
  int clock, count;
  uint16_t was[6];
  uint32_t error[6];
  /* following */
  int32_t at, period;          /* where the next symbol starts, in `heard`, and how long they are: 1/65536ths of a sample */
  uint16_t rest[2];            /* the angle that phase 0 has, on each side */
  uint8_t phase[2];
  int symbols, wander;
  uint32_t low, high, low_swapped, high_swapped; /* the last 16 fours of bits */
  int half;
  uint8_t byte;
} in;

/* The angle of (x, y), 65536 to a turn */
static uint16_t angle(int32_t x, int32_t y)
{
  static const uint16_t turns[13] = { 8192, 4836, 2555, 1297, 651, 326, 163, 81, 41, 20, 10, 5, 3 };
  uint16_t a = 0;

  if (x < 0) {
    x = -x;
    y = -y;
    a = 32768;
  }
  for (int i = 0; i < 13; i++) {
    int32_t was = x;

    if (y > 0) {
      x += y >> i;
      y -= was >> i;
      a = (uint16_t)(a + turns[i]);
    } else {
      x -= y >> i;
      y += was >> i;
      a = (uint16_t)(a - turns[i]);
    }
  }
  return a;
}

/* What the sine's angle is at this sample, from it and three more. A steady offset would only count in one of the two, and
 * the audio chip takes that out. */
static uint16_t angle_at(const int16_t *x)
{
  int32_t s = (x[1] + x[2]) * 591, c = (2 * (x[0] - x[3]) + x[1] - x[2]) * 205; /* .866 / 1.5 and 1 / 5, x 1024 */

  return angle(s >> 6, c >> 6);
}

/* How far from the nearest of four */
static int stray(uint16_t a)
{
  return (int)((a + 8192) & 16383) - 8192;
}

static int size(int x)
{
  return x < 0 ? -x : x;
}

static void seek(void)
{
  in.state = SEEKING;
  in.synced = 0;
  in.count = in.clock = 0;
  memset(in.error, 0, sizeof in.error);
}

/* 96 symbols of trying each place: at most two of them are clear of where one phase fades into the next */
static void judge(int used)
{
  int best = 0;
  uint32_t most = 0, w[3], sum;
  int32_t centre;

  for (int k = 0; k < 6; k++) {
    best = in.error[k] < in.error[best] ? k : best;
    most = in.error[k] > most ? in.error[k] : most;
  }
  if (in.error[best] > 96 * 1100 || most < in.error[best] + 96 * 700) {
    seek();
    return;
  }
  for (int i = 0; i < 3; i++) {
    uint32_t e = in.error[(best + 5 + i) % 6] / 96;

    w[i] = e < 1800 ? 1800 - e : 0;
  }
  sum = w[0] + w[1] + w[2];
  centre = best * 65536 + ((int32_t)w[2] - (int32_t)w[0]) * 65536 / (int32_t)(sum ? sum : 1) + 6554;
  /* `clock` is for the sample at `used`: the next one that's that far on from a multiple of six */
  in.at = (used - in.clock) * 65536 + centre;
  while (in.at < HISTORY * 65536) {
    in.at += 6 * 65536;
  }
  in.period = 6 * 65536;
  in.symbols = in.half = 0;
  in.wander = 0;
  in.low = in.high = in.low_swapped = in.high_swapped = 0;
  in.state = FOLLOWING;
}

static void got(unsigned left, unsigned right)
{
  unsigned n = left << 2 | right, m = right << 2 | left;

  if (in.synced) {
    n = in.swapped ? m : n;
    if (!in.half) {
      in.byte = (uint8_t)n;
      in.half = 1;
      return;
    }
    in.half = 0;
    if (fifo_in - fifo_out >= FIFO) {
      in.lost++;
      return;
    }
    big->fifo[fifo_in % FIFO] = (uint8_t)(in.byte | n << 4);
    __DMB();
    fifo_in++;
    return;
  }
  in.low = in.low >> 4 | in.high << 28;
  in.high = in.high >> 4 | n << 28;
  in.low_swapped = in.low_swapped >> 4 | in.high_swapped << 28;
  in.high_swapped = in.high_swapped >> 4 | m << 28;
  if ((in.low == 0xfbfaf9f8 && in.high == 0x5d16b84d) || (in.low_swapped == 0xfbfaf9f8 && in.high_swapped == 0x5d16b84d)) {
    in.swapped = in.low != 0xfbfaf9f8;
    in.half = 0;
    in.synced = 1;
  }
}

static void symbol(void)
{
  int k = (in.at - 39322 + 65535) >> 16, e = 0; /* the first sample that's not more than 0.6 before it */
  unsigned moved[2];

  for (int c = 0; c < 2; c++) {
    uint16_t a = (uint16_t)(angle_at(&big->heard[c][k]) - (int32_t)((int64_t)(k * 65536 - in.at) * 10923 >> 16)), from;
    uint8_t phase;
    int s;

    if (!in.symbols) {
      in.rest[c] = a;
      in.phase[c] = 0;
    }
    from = (uint16_t)(a - in.rest[c]);
    s = stray(from);
    phase = (uint8_t)((uint16_t)(from + 8192) >> 14);
    moved[c] = (phase - in.phase[c]) & 3;
    in.phase[c] = phase;
    in.rest[c] = (uint16_t)(in.rest[c] + s / (in.symbols < 64 ? 8 : 4096)); /* then only as the two sides differ */
    e += s;
    in.wander += (size(s) * 16 - in.wander) / 128;
  }
  if (in.symbols > 48) {
    in.at -= 3 * e / 16;       /* half of 6 / 16 */
    in.period -= e / 700;
    in.period = in.period < 6 * 65300 ? 6 * 65300 : in.period > 6 * 65772 ? 6 * 65772 : in.period; /* 0.36% either way */
  }
  if (in.symbols++) {
    got(moved[0], moved[1]);
  }
  in.at += in.period;
  if (!in.synced && (in.symbols > 12000 || (in.symbols > 200 && in.wander > 16 * 3000))) { /* it wasn't one after all */
    seek();
  }
}

void backup_hear(const int16_t *frames, int n)
{
  for (int i = 0; i < n; i++) {
    big->heard[0][HISTORY + i] = frames[2 * i];
    big->heard[1][HISTORY + i] = frames[2 * i + 1];
  }
  if (in.state == SEEKING) {
    for (int i = 0; i < n && in.state == SEEKING; i++) {
      const int16_t *x = &big->heard[0][HISTORY + i - 3];
      uint16_t a = angle_at(x);
      int k = in.clock;

      if (size(x[0]) + size(x[1]) + size(x[2]) < 150) { /* there's nothing there */
        in.count = 0;
        memset(in.error, 0, sizeof in.error);
      } else {
        in.error[k] += (uint32_t)size(stray((uint16_t)(a - in.was[k])));
      }
      in.was[k] = a;
      if (k == 5 && ++in.count == 96) {
        in.clock = 5;
        judge(HISTORY + i - 3);
        in.count = 0;
        memset(in.error, 0, sizeof in.error);
      }
      in.clock = in.clock == 5 ? 0 : in.clock + 1;
    }
  }
  while (in.state == FOLLOWING && in.at < (HISTORY + n - 5) * 65536) {
    symbol();
  }
  in.at -= n * 65536;
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < HISTORY; i++) {
      big->heard[c][i] = big->heard[c][n + i];
    }
  }
}

/* ---- sending ---- */

static struct {
  int part, i, at;             /* which pattern or sound, and how far into it */
  uint32_t blocks;             /* of the recording that's being sent */
  uint8_t block;               /* where it's read from, and the nth, below */
  uint32_t nth;
  int length, sent, tail;      /* of the packet: its bytes, and how many have gone. tail: the second time round */
  uint16_t sum;
  uint32_t counted, total;     /* bytes */
} job;
enum { P_COUNTER, P_BEGIN, P_SETTINGS, P_MORE_SETTINGS, P_PATTERNS, P_SOUNDS, P_END, P_GAP, P_COUNTER_2, P_BEGIN_2, P_INDEX, P_NOTES, P_END_2, P_OVER };

static uint8_t encode(int x)
{
  int m = x < 0 ? -x : x, e;

  m = (m > 32635 ? 32635 : m) + 132;
  e = 24 - __CLZ((uint32_t)m);
  m = e << 4 | (m >> (e + 3) & 15);
  return (uint8_t)(x < 0 ? -m - 1 : m);
}

static int decode(uint8_t c)
{
  int q = (int8_t)c, m = q < 0 ? -q - 1 : q, x = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132;

  return q < 0 ? -x : x;
}

/* The first sound with the same recording: the one it's sent with */
static int owner(int i)
{
  uint32_t a, b;
  uint8_t first = store_raw(i, &a, &b);

  for (int j = 0; j < i; j++) {
    if (store_raw(j, &a, &b) == first) {
      return j;
    }
  }
  return i;
}

static int grade_of(int i)
{
  return backup.mode == BACKUP_SEND_STOCK ? store_grade(i) : STD;
}

/* How long this sound's recording is once it's as it'll be sent */
static uint32_t blocks_of(int i)
{
  uint32_t a, b, n = 0, furthest = 0;
  uint8_t first = store_raw(i, &a, &b);
  int grade = grade_of(i);

  for (uint8_t x = first; x != NO_BLOCK && n < 256; x = store_next(x)) {
    n++;
  }
  if (grade == STD) {
    return n;
  }
  for (int j = i; j < SOUNDS; j++) { /* none of what no sound reaches */
    if (store_raw(j, &a, &b) == first && b > furthest) {
      furthest = b;
    }
  }
  n = n * BLOCK_BYTES;
  furthest = furthest + 64 < n ? furthest + 64 : n;
  return (AT_STD(furthest, grade) + BLOCK_BYTES - 1) / BLOCK_BYTES;
}

/* n bytes of a recording from anywhere in it. Silence before it and after it */
static void recorded(int i, int32_t at, uint8_t *to, int n)
{
  uint32_t a, b;

  while (n > 0) {
    int some = BLOCK_BYTES - (at & (BLOCK_BYTES - 1));
    uint8_t block = NO_BLOCK;

    some = some < n ? some : n;
    if (at >= 0) {
      if (job.nth != (uint32_t)at >> 12) {
        job.block = store_block(store_raw(i, &a, &b), (uint32_t)at >> 12);
        job.nth = (uint32_t)at >> 12;
      }
      block = job.block;
    }
    if (block == NO_BLOCK) {
      memset(to, 0xff, (unsigned)some);
    } else {
      store_read(block, (uint32_t)at & (BLOCK_BYTES - 1), to, (uint32_t)some);
    }
    to += some;
    at += some;
    n -= some;
  }
}

/* What's sent of it: the same, or at stock's rate. The filter's the recorder's: see filter_half.py */
static void as_sent(int i, uint32_t at, uint8_t *to, int n)
{
  static const int16_t weights[8] = { 10292, -3081, 1483, -750, 355, -145, 45, -7 };
  const int grade = grade_of(i);

  if (grade == STD) {
    recorded(i, (int32_t)at, to, n);
  } else if (grade == HI) {
    recorded(i, (int32_t)at * 2 - 16, work->raw, 2 * n + 32);
    for (int k = 0; k < n; k++) {
      const uint8_t *x = &work->raw[16 + 2 * k];
      int sum = decode(x[0]) * 16384 + 16384;

      for (int w = 0; w < 8; w++) {
        sum += (decode(x[2 * w + 1]) + decode(x[-2 * w - 1])) * weights[w];
      }
      to[k] = encode(sum >> 15);
    }
  } else {
    recorded(i, (int32_t)(at / 2) - 8, work->raw, n / 2 + 20);
    for (int k = 0; k < n; k++) {
      const uint8_t *x = &work->raw[8 + (at + (uint32_t)k) / 2 - at / 2];
      int sum = 8192;

      if ((at + (uint32_t)k) & 1) {
        for (int w = 0; w < 8; w++) {
          sum += (decode(x[w + 1]) + decode(x[-w])) * weights[w];
        }
        to[k] = encode(sum >> 14);
      } else {
        to[k] = x[0];
      }
    }
  }
}

static void put32(uint8_t *to, uint32_t v)
{
  for (int i = 0; i < 4; i++) {
    to[i] = (uint8_t)(v >> 8 * i);
  }
}

static int sized(int step, int slot)
{
  return slot >= MELODIC && work->pattern.notes[step][slot] && work->pattern.settings[step][slot][0] & SIZED;
}

static uint8_t template(int i)
{
  return (uint8_t)(147 * i + 42); /* what fills the parts of stock's settings that aren't anything, as a real one had it */
}

/* The next packet. Its tag, 0 if there's nothing in this place after all, or -1 at the end */
static int packet(void)
{
  uint8_t *p = work->packet;
  uint32_t a, b;

  job.length = 0;
  switch (job.part) {
  case P_BEGIN:
  case P_BEGIN_2:
    job.part++;
    job.i = job.at = 0;
    return BEGIN;
  case P_SETTINGS:
    for (int i = 0; i < 255; i++) {
      p[i] = template(i);
    }
    job.length = 255;
    job.part++;
    return SETTINGS;
  case P_MORE_SETTINGS:
    for (int i = 0; i < 255; i++) {
      p[i] = i < 128 ? (i < store.chain_length ? store.chain[i] & 15 : 0) : template(i + 256);
    }
    p[128] = store.chain_length;
    p[129] = store.tempo;
    p[130] = (uint8_t)sequencer.swing;
    store_retained(p + 131);
    for (int i = 131; i < 147; i++) {
      p[i] = p[i] > 15 ? 0 : p[i];
    }
    job.length = 255;
    job.part++;
    return SETTINGS;
  case P_PATTERNS:
    if (job.i == PATTERNS) {
      job.part++;
      job.i = job.at = 0;
      return 0;
    }
    if (job.at == 0) {
      job.at = 1;
      store_pattern_as_is(job.i, &work->pattern);
      for (int s = 0; s < 16; s++) {
        for (int n = MELODIC; n < SLOTS; n++) {
          if (sized(s, n)) { /* one hit, to stock */
            work->pattern.notes[s][n] = (uint8_t)((work->pattern.notes[s][n] & 15) | 0x10);
            work->pattern.settings[s][n][0] &= (uint8_t)~(backup.mode == BACKUP_SEND_STOCK ? SIZED : 0);
          }
        }
      }
      p[0] = (uint8_t)job.i;
      job.length = 1;
      return PATTERN;
    }
    for (int k = job.at - 1; k < RECORD && job.length < 255; k++) {
      p[job.length++] = k < 768 ? work->pattern.settings[0][0][k] : k < 1024 ? work->pattern.notes[0][k - 768] : store.effects[job.i][k - 1024];
    }
    job.at += job.length;
    if (job.at - 1 == RECORD) {
      job.i++;
      job.at = 0;
    }
    return PATTERN_PART;
  case P_SOUNDS:
    if (job.i == SOUNDS) {
      job.part++;
      return 0;
    }
    if (job.at == 0) {
      p[0] = (uint8_t)job.i;
      job.length = 1;
      if (store_raw(job.i, &a, &b) == NO_BLOCK) {
        job.i++;
      } else {
        job.at = 1;
        job.nth = 0xffffffff;
        job.blocks = owner(job.i) == job.i ? blocks_of(job.i) : 0;
      }
      return SOUND;
    } else {
      /* Packets end where blocks do: a stock PO-33 loses some of what's in one that doesn't (libpo's PO33.md) */
      int at = job.at - 1, head = at < HEAD ? HEAD : 0, whole = (int)job.blocks * BLOCK_BYTES;
      int done = head ? 0 : at - HEAD, room = BLOCK_BYTES - done % BLOCK_BYTES, grade = grade_of(job.i);

      if (head) {
        store_raw(job.i, &a, &b);
        put32(p, AT_STD(a, grade));
        put32(p + 4, AT_STD(b, grade));
        p[8] = (uint8_t)owner(job.i);
        job.length = HEAD;
      }
      if (whole) {
        room = room < 255 - head ? room : 255 - head;
        as_sent(job.i, (uint32_t)done, p + head, room);
        job.length += room;
      }
      job.at += job.length;
      if (job.at - 1 - HEAD >= whole) {
        job.i++;
        job.at = 0;
      }
      return SOUND_PART;
    }
  case P_END:
  case P_END_2:
    job.part++;
    return END;
  case P_INDEX: /* half a page at a time, if there's anything in it */
    if (job.at == BLOCK_BYTES - OURS_FROM) {
      job.part++;
      job.i = 0;
      return 0;
    }
    a = OURS_FROM + (uint32_t)job.at;
    store_read((uint8_t)store.block, a, p + 2, 128);
    p[0] = (uint8_t)a;
    p[1] = (uint8_t)(a >> 8);
    job.at += 128;
    for (int k = 0; k < 128; k++) {
      if (p[2 + k] != 0xff) {
        job.length = 130;
        return OUR_INDEX;
      }
    }
    return 0;
  case P_NOTES:
    if (job.i == PATTERNS) {
      job.part++;
      return 0;
    }
    store_pattern_as_is(job.i, &work->pattern);
    p[0] = (uint8_t)job.i++;
    job.length = 1;
    for (int k = 0; k < 256; k++) { /* 128 at most: more than fit in one */
      if (sized(k >> 4, k & 15) && k >= job.at) {
        if (job.length > 253) {
          job.at = k;
          job.i--;
          return OUR_NOTES;
        }
        p[job.length++] = (uint8_t)k;
        p[job.length++] = work->pattern.notes[k >> 4][k & 15];
      }
    }
    job.at = 0;
    return job.length > 1 ? OUR_NOTES : 0;
  }
  return -1;
}

/* Whether the recordings are few enough for stock, and how many bytes it'll all be */
static int measure(void)
{
  uint32_t a, b, blocks = 0;

  job.total = 4096 + 5 + 2 * 260 + PATTERNS * (6 + RECORD + 5 * 5) + SOUNDS * 6 + 5;
  for (int i = 0; i < SOUNDS; i++) {
    if (store_raw(i, &a, &b) != NO_BLOCK) {
      uint32_t n = owner(i) == i ? blocks_of(i) : 0;

      blocks += n;
      job.total += HEAD + n * (BLOCK_BYTES + 17 * 5) + (n ? 0 : 5);
    }
  }
  if (backup.mode == BACKUP_SEND) {
    job.total += 4096 + 2800;
  }
  return blocks <= MOST_BLOCKS;
}

static void push(uint8_t v)
{
  big->fifo[fifo_in % FIFO] = v;
  __DMB();
  fifo_in++;
  job.counted++;
}

static void push_hidden(uint8_t raw)
{
  push((uint8_t)(raw + job.sum));
  job.sum = mix(job.sum, raw);
}

static uint32_t gap_from;

static void send_some(void)
{
  if (job.part == P_COUNTER || job.part == P_COUNTER_2) {
    while (job.at < 4096 && fifo_in - fifo_out < FIFO) {
      push(job.at < COUNTER ? (uint8_t)job.at : sync_word[job.at - COUNTER]);
      job.at++;
    }
    if (job.at == 4096) {
      job.sum = 0x1d0f;
      job.part++;
    }
    if (!out.on && job.at >= 2048) {
      out.at = out.half = out.holding = out.last = 0;
      out.phase[0] = out.phase[1] = out.next[0] = out.next[1] = 0;
      __DMB();
      out.on = 1;
    }
  } else if (job.part == P_GAP) { /* a stock PO-33 has it all now, and says so */
    out.last = 1;
    if (backup.mode == BACKUP_SEND_STOCK) {
      job.part = P_OVER;
    } else if (out.on) {
      gap_from = hw_ms;
    } else if (hw_ms - gap_from > 300) {
      job.part++;
      job.at = 0;
    }
  } else if (job.part == P_OVER) {
    out.last = 1;
    if (!out.on) {
      backup.stage = BACKUP_DONE;
    }
  } else if (FIFO - (fifo_in - fifo_out) >= 260) {
    int tag = packet();
    uint16_t sum;

    if (tag > 0) {
      push_hidden((uint8_t)tag);
      push_hidden((uint8_t)(tag >> 8));
      push_hidden((uint8_t)job.length);
      for (int i = 0; i < job.length; i++) {
        push_hidden(work->packet[i]);
      }
      sum = job.sum;
      push_hidden((uint8_t)sum);
      push_hidden((uint8_t)(sum >> 8));
    }
  }
  if (out.ran_out) {
    backup.stage = BACKUP_CHIP;
  }
  {
    uint32_t gone = job.counted - (fifo_in - fifo_out), all = job.total > gone ? job.total : gone + 1;

    backup.percent = (int)(gone / 1024 * 100 / (all / 1024 + 1));
    backup.left = (all - gone) / 3906;
  }
}

/* ---- receiving ---- */

static struct {
  int step;                    /* below */
  int first_part;              /* it's stock's, not what's ours after it */
  uint16_t sum;
  int have, tag, length;       /* of this packet */
  int used;                    /* bytes of it that have been dealt with */
  int whole;                   /* there were settings, so it's a whole backup: what it doesn't mention isn't there */
  int settings;                /* packets of them */
  int which, at;               /* the pattern or sound that's coming, and how far into it */
  uint8_t is_pattern, is_sound;
  uint32_t patterns;           /* that have come, as bits */
  uint8_t blocks[4];           /* the new patterns' */
  int got_blocks;
  uint8_t block, last;         /* the recording's, and the one before */
  int fill, page;              /* bytes in work->page, and which page of the block it is. fill is -1 while it's going to the chip */
  int flushing;
  uint8_t ours;
  int ours_page;               /* the page of it in work->page, or -1 */
  int dropped, dropping;
  uint32_t since;
  int saving, k;
  int problem;                 /* what to say once it's all put away */
} rx;
enum { R_PACKETS, R_MAYBE_MORE, R_OUR_PAGE, R_FILL_PATTERNS, R_NOTES, R_SAVE };

#define UNSEEN 0xfe            /* in `source`: it hasn't been mentioned */

static void give_up(int why)
{
  if (rx.dropped) { /* what there was has gone, so keep what's come */
    rx.problem = why;
    if (rx.patterns != 0xffff) {
      rx.got_blocks = 0;
    }
    if (rx.is_sound && work->source[rx.which] == rx.which) { /* the rest of this one hasn't */
      work->source[rx.which] = NO_BLOCK;
    }
    rx.ours = NO_BLOCK;
    rx.ours_page = -1;
    rx.step = R_NOTES;
    rx.k = 0;
    rx.fill = 0;
    backup.stage = BACKUP_FINISHING;
  } else {
    store_forget();
    backup.stage = why;
  }
}

/* A blank block, or -1 if it isn't ready yet, or that's the end of it */
static int block(void)
{
  int b;

  if (rx.dropping) {
    int r = store_drop(rx.dropping == 1);

    rx.dropping = 2;
    if (r == SAVE_FAILED) {
      rx.dropped = 0;
      give_up(BACKUP_CHIP);
    } else if (r == SAVE_DONE) {
      rx.dropping = 0;
    }
    return -1;
  }
  b = store_take();
  if (b == -1 && !rx.dropped && rx.whole) {
    rx.dropped = rx.dropping = 1;
  } else if (b == -1) {
    give_up(BACKUP_NO_ROOM);
  } else if (b == -2) {
    give_up(BACKUP_CHIP);
  }
  return b < 0 ? -1 : b;
}

/* Writes work->page there. 1 once it's done */
static int write(int b, int page)
{
  int r = store_page(b, page, work->page);

  if (r < 0) {
    give_up(BACKUP_CHIP);
  }
  return r > 0;
}

/* The page that's been filled, or as much of it as there is. 1 once it's safe */
static int flush(void)
{
  if (rx.is_sound) {
    if (rx.page == 0 && !rx.flushing) {
      int b = block();

      if (b < 0) {
        return 0;
      }
      if (rx.last == NO_BLOCK) {
        work->first[rx.which] = (uint8_t)b;
      } else {
        store_follow(rx.last, b);
      }
      rx.block = rx.last = (uint8_t)b;
    }
    if (!rx.flushing) {
      memset(work->page + rx.fill, 0xff, (unsigned)(PAGE - rx.fill));
      rx.flushing = 1;
    }
    if (!write(rx.block, rx.page)) {
      return 0;
    }
    rx.page = (rx.page + 1) % (BLOCK_BYTES / PAGE);
  } else {
    int page = 3 * rx.which + (rx.at - 1) / PAGE;

    if (!write(rx.blocks[page / 16], page % 16)) {
      return 0;
    }
  }
  rx.fill = rx.flushing = 0;
  return 1;
}

/* What's come of the packet in work->packet. 1 once it's all been dealt with */
static int unpack(void)
{
  const uint8_t *p = work->packet;

  if ((rx.is_sound && (rx.tag != SOUND_PART) && rx.fill) || rx.flushing) { /* the end of a recording */
    if (!flush()) {
      return 0;
    }
  }
  switch (rx.tag) {
  case SETTINGS:
    rx.whole = 1;
    if (rx.settings++ == 1) {
      memcpy(work->settings, p, 255);
    }
    return 1;
  case PATTERN:
    while (rx.got_blocks < 4) {
      int b = block();

      if (b < 0) {
        return 0;
      }
      rx.blocks[rx.got_blocks++] = (uint8_t)b;
    }
    rx.is_pattern = 1;
    rx.is_sound = 0;
    rx.which = p[0] & 15;
    rx.at = rx.fill = 0;
    return 1;
  case PATTERN_PART:
    while (rx.used < rx.length && rx.is_pattern) {
      if (rx.fill == PAGE) {
        if (!flush()) {
          return 0;
        }
        continue;
      }
      if (rx.at < 768) {
        work->page[rx.fill++] = p[rx.used];
      } else if (rx.at < 1024) {
        big->notes[rx.which][rx.at - 768] = p[rx.used];
      } else if (rx.at < RECORD) {
        work->effects[rx.which][rx.at - 1024] = p[rx.used];
        if (rx.at == RECORD - 1) {
          rx.patterns |= 1UL << rx.which;
        }
      }
      rx.used++;
      rx.at++;
    }
    return rx.fill < PAGE || flush();
  case SOUND:
    rx.is_pattern = 0;
    rx.is_sound = p[0] < SOUNDS;
    rx.which = p[0];
    rx.at = rx.fill = rx.page = 0;
    rx.last = NO_BLOCK;
    if (rx.is_sound) {
      work->source[rx.which] = NO_BLOCK;
    }
    return 1;
  case SOUND_PART:
    while (rx.used < rx.length && rx.is_sound) {
      if (rx.at < HEAD) {
        uint8_t v = p[rx.used++];

        if (rx.at < 4) {
          work->range[rx.which].start |= (uint32_t)v << 8 * rx.at;
        } else if (rx.at < 8) {
          work->range[rx.which].end |= (uint32_t)v << 8 * (rx.at - 4);
        } else {
          work->source[rx.which] = v < SOUNDS ? v : NO_BLOCK;
        }
        rx.at++;
        continue;
      }
      if (rx.fill == PAGE) {
        if (!flush()) {
          return 0;
        }
        continue;
      }
      work->page[rx.fill++] = p[rx.used++];
    }
    return rx.fill < PAGE || flush();
  case OUR_INDEX: {
    int at = p[0] | p[1] << 8, page = at / PAGE;

    if (rx.first_part || rx.length != 130 || at < OURS_FROM || at >= BLOCK_BYTES || at % 128) {
      return 1;
    }
    if (rx.ours == NO_BLOCK) {
      int b = block();

      if (b < 0) {
        return 0;
      }
      rx.ours = (uint8_t)b;
    }
    if (rx.ours_page >= 0 && rx.ours_page != page) {
      if (!write(rx.ours, rx.ours_page)) {
        return 0;
      }
      rx.ours_page = -1;
    }
    if (rx.ours_page < 0) {
      memset(work->page, 0xff, PAGE);
      rx.ours_page = page;
    }
    memcpy(work->page + at % PAGE, p + 2, 128);
    return 1;
  }
  case OUR_NOTES:
    for (int i = 1; i + 1 < rx.length && !rx.first_part; i += 2) {
      big->notes[p[0] & 15][p[i]] = p[i + 1];
    }
  }
  return 1;
}

static void await_packet(void)
{
  rx.have = rx.used = 0;
}

static void listen_again(void)
{
  __disable_irq();
  seek();
  fifo_in = fifo_out = 0;
  __enable_irq();
  rx.sum = 0x1d0f;
  await_packet();
}

/* A byte of the packet: 1 once it's a whole one, -1 if its checksum's wrong */
static int take(uint8_t hidden)
{
  uint8_t v = (uint8_t)(hidden - rx.sum);
  uint16_t before = rx.sum;
  int k = rx.have++;

  rx.sum = mix(rx.sum, v);
  if (k == 0) {
    rx.tag = v;
  } else if (k == 1) {
    rx.tag |= v << 8;
  } else if (k == 2) {
    rx.length = v;
  } else if (k < 3 + rx.length) {
    work->packet[k - 3] = v;
  } else if (k == 3 + rx.length) {
    rx.k = before; /* what it should have been, for both */
    return v == (uint8_t)before ? 0 : -1;
  } else {
    return v == (uint8_t)(rx.k >> 8) ? 1 : -1;
  }
  return 0;
}

static void receive_packets(void)
{
  while (backup.stage <= BACKUP_GOING && rx.step == R_PACKETS) {
    if (rx.have == 1000) { /* there's one to deal with */
      if (!unpack()) {
        return;
      }
      if (rx.tag == END) {
        if (rx.first_part) {
          rx.since = hw_ms;
          rx.step = R_MAYBE_MORE;
          rx.first_part = 0;
          rx.is_sound = rx.is_pattern = 0;
          rx.k = 0;
          listen_again();
        } else {
          rx.step = R_OUR_PAGE;
        }
        return;
      }
      await_packet();
    }
    if (in.lost) {
      give_up(BACKUP_CHIP);
      return;
    }
    if (fifo_out == fifo_in) {
      if (backup.stage == BACKUP_GOING && hw_ms - rx.since > 1500 && !in.synced) {
        give_up(BACKUP_BAD_SIGNAL);
      }
      return;
    }
    rx.since = hw_ms;
    switch (take(big->fifo[fifo_out % FIFO])) {
    case 1:
      if (backup.stage == BACKUP_WAITING) {
        if (rx.tag != BEGIN) { /* not a PO-33's */
          listen_again();
          return;
        }
        backup.stage = BACKUP_GOING;
      }
      rx.have = 1000;
      break;
    case -1:
      fifo_out++;
      if (backup.stage == BACKUP_WAITING) {
        listen_again();
      } else if (rx.first_part) {
        give_up(BACKUP_BAD_SIGNAL);
      } else { /* stock's part is all here, so go without ours */
        rx.ours_page = -1;
        rx.ours = NO_BLOCK;
        rx.step = R_FILL_PATTERNS;
        rx.k = 0;
      }
      return;
    }
    fifo_out++;
  }
}

/* Everything's come: the rest of the patterns, then the index that makes it all so */
static void finish(void)
{
  change_t *c = &work->change;
  settings_kept_t *kept = &work->kept;
  int r;

  switch (rx.step) {
  case R_OUR_PAGE:
    if (rx.ours_page >= 0 && !write(rx.ours, rx.ours_page)) {
      return;
    }
    rx.step = R_FILL_PATTERNS;
    rx.k = 0;
    break;
  case R_FILL_PATTERNS: /* those that weren't sent stay as they are */
    if (!rx.got_blocks || rx.patterns == 0xffff) {
      rx.step = R_NOTES;
      rx.k = 0;
      break;
    }
    while (rx.k < 48 && rx.patterns >> rx.k / 3 & 1) {
      rx.k++;
    }
    if (rx.k == 48) {
      rx.step = R_NOTES;
      rx.k = 0;
      break;
    }
    store_pattern_as_is(rx.k / 3, &work->pattern);
    memcpy(work->page, work->pattern.settings[0][0] + PAGE * (rx.k % 3), PAGE);
    memcpy(big->notes[rx.k / 3], work->pattern.notes[0], PAGE);
    memcpy(work->effects[rx.k / 3], store.effects[rx.k / 3], 8);
    rx.k += write(rx.blocks[rx.k / 16], rx.k % 16);
    break;
  case R_NOTES:
    if (rx.got_blocks == 4 && rx.k < PATTERNS) {
      memcpy(work->page, big->notes[rx.k], PAGE);
      rx.k += write(rx.blocks[3], rx.k);
      break;
    }
    for (int i = 0; i < SOUNDS; i++) {
      uint8_t from = work->source[i];

      if (from < SOUNDS && work->source[from] == from && work->first[from] != NO_BLOCK) {
        store_replace(i, work->range[i].start > 0xffffe ? 0xffffe : work->range[i].start, work->range[i].end > 0xffffe ? 0xffffe : work->range[i].end,
                      work->first[from]);
      } else if (from != UNSEEN || rx.whole) {
        store_replace(i, 0xfffff, 0xfffff, NO_BLOCK);
      }
    }
    store_replaced(rx.whole ? rx.ours : STORE_KEEP);
    memset(c, 0, sizeof *c);
    c->tempo = store.tempo;
    c->chain = store.chain;
    c->chain_length = store.chain_length;
    c->effects = store.effects;
    if (rx.got_blocks == 4 || rx.whole) {
      memset(rx.blocks + rx.got_blocks, NO_BLOCK, (unsigned)(4 - rx.got_blocks));
      c->blocks = rx.blocks;
      c->ours = rx.whole ? rx.ours : (uint8_t)store.block;
      c->effects = (const uint8_t (*)[8])work->effects;
    }
    if (rx.settings >= 2) {
      const uint8_t *s = work->settings;

      c->chain = s;
      c->chain_length = s[128] >= 1 && s[128] <= 128 ? s[128] : 1;
      c->tempo = s[129];
      c->retained = s + 131;
      memset(kept, 0xff, sizeof *kept);
      if (rx.ours != NO_BLOCK) {
        store_read(rx.ours, SETTINGS_AT, (uint8_t *)kept, sizeof *kept);
      }
      if (kept->name != SETTINGS_NAME) { /* from a stock PO-33: only the swing */
        memset(kept, 0xff, sizeof *kept);
        kept->name = SETTINGS_NAME;
        kept->swing = s[130];
      }
      c->settings = kept;
    }
    rx.saving = 1;
    rx.step = R_SAVE;
    break;
  case R_SAVE:
    r = store_save(c, rx.saving == 1);
    rx.saving = 2;
    if (r == SAVE_FAILED) {
      backup.stage = BACKUP_CHIP;
    } else if (r == SAVE_DONE) {
      backup.stage = rx.problem ? rx.problem : BACKUP_DONE;
    }
  }
}

static void receive_some(void)
{
  if (rx.step == R_MAYBE_MORE) {
    if (fifo_in != fifo_out) {
      rx.step = R_PACKETS;
    } else if (hw_ms - rx.since > (in.state == FOLLOWING ? 3500 : 1200)) { /* it was a stock PO-33's */
      rx.step = R_FILL_PATTERNS;
      rx.k = 0;
    }
  }
  if (rx.step == R_PACKETS) {
    receive_packets();
  } else if (rx.step != R_MAYBE_MORE) {
    backup.stage = BACKUP_FINISHING;
    finish();
  }
  if (rx.step <= R_MAYBE_MORE && backup.stage == BACKUP_GOING) {
    backup.percent = !rx.first_part ? 99 : rx.is_sound ? 10 + rx.which * 88 / SOUNDS : rx.which * 10 / PATTERNS;
  }
}

/* ---- from the outside ---- */

void backup_start(int mode)
{
  uint32_t n;

  big = (big_t *)voices_lend(&n);
  work = sequencer_lend();
  _Static_assert(sizeof *work <= SEQUENCER_LENDS, "it doesn't fit");
  memset(&out, 0, sizeof out);
  memset(&in, 0, sizeof in);
  memset(&job, 0, sizeof job);
  memset(&rx, 0, sizeof rx);
  fifo_in = fifo_out = 0;
  backup.stage = sizeof *big > n || !store.block ? BACKUP_CHIP : mode == BACKUP_RECEIVE ? BACKUP_WAITING : BACKUP_GOING;
  backup.percent = 0;
  backup.left = 0;
  backup.mode = mode;
  if (mode == BACKUP_RECEIVE) {
    memset(big->notes, 0, sizeof big->notes);
    memset(big->heard, 0, sizeof big->heard);
    memset(work->effects, 0xff, sizeof work->effects);
    memset(work->range, 0, sizeof work->range);
    memset(work->source, UNSEEN, sizeof work->source);
    memset(work->first, NO_BLOCK, sizeof work->first);
    rx.ours = NO_BLOCK;
    rx.ours_page = -1;
    rx.first_part = 1;
    store_receive();
    listen_again();
  } else if (!measure()) {
    backup.stage = BACKUP_TOO_LONG;
  }
}

int backup_poll(void)
{
  if (backup.stage < BACKUP_DONE) {
    if (backup.mode == BACKUP_RECEIVE) {
      receive_some();
    } else {
      send_some();
    }
  }
  return backup.stage;
}

void backup_cancel(void)
{
  out.on = 0;
  if (backup.mode != BACKUP_RECEIVE) {
    backup.stage = BACKUP_CANCELLED;
  } else if (backup.stage <= BACKUP_GOING) {
    give_up(BACKUP_CANCELLED);
  }
}

int backup_end(void)
{
  int fresh = backup.mode == BACKUP_RECEIVE && (backup.stage == BACKUP_DONE || rx.dropped);

  out.on = 0;
  backup.mode = BACKUP_NONE;
  voices_return();
  sequencer_return();
  return fresh;
}
