/* Sound comes in at 46875Hz. An interrupt halves the rate (twice for LO, and not at all for HI), turns it into stock's 8
 * bits, puts it in a ring, and notes where the hits are. The main loop takes it from there to the chip. The ring's in the
 * voices' memory, unless it's the voices that are being recorded: then it's a smaller one of our own.
 *
 * The microphone is on the codec's input 4, left side, which is also its microphone input 2, and it needs
 * the codec's microphone power: found by trying each input on a real PO-33. */
#include "recorder.h"
#include "voice.h"
#include "sync.h"
#include "hw.h"

void *memset(void *to, int v, unsigned n);

#define RING 8192            /* 0.35s at STD. The chip takes 65ms at most to get a new block ready and write a page */
#define SMALL 2048           /* 87ms, or 44 at HI. The next block is got ready well before then: see store_ahead */
/* These are at STD, as everything here that isn't AT_GRADE */
#define SETTLE 2800          /* 0.12s after a key's pressed or let go, in which its own click dies away */
#define UNSURE 1100           /* 47ms, for a key to be sure it's been let go */
#define RESETTLE 7000         /* 0.3s, if it was listening to sync pulses until then */
#define CLICK 2400           /* 0.1s: a key that goes down or up this soon after it started is probably what started it */
#define LEAD_IN 240          /* 10ms from before the sound that starts it */
#define TRIM 700             /* 30ms off the end, if it's the microphone: the key that stops it clicks before it's down */
#define DYING 470            /* 20ms, for a sound that's been cut to be gone altogether */
#define SHORTEST 512
#define HIT 400              /* -38dB. Anything quieter isn't a hit */

__typeof__(recorder) recorder;

static uint8_t *ring, small[SMALL];
static uint32_t mask;                    /* its size less 1 */
static volatile int state = REC_IDLE;
static volatile uint32_t in, begin, end; /* samples since it was asked for */
static volatile int ending;              /* `end` is known */
static uint32_t out, room;
static volatile uint32_t settle;         /* it doesn't listen before then */
static volatile int ignoring;            /* what it hears isn't what it's waiting for */
static volatile uint32_t since;          /* and nor was anything before this */
static volatile int watching;
static volatile uint32_t hush;           /* samples at STD that the meter's to take no notice of */
#define LATE 3
static struct {
  int level, peak;
  uint32_t clipped;
} meter[LATE + 1];                       /* now, and each 11ms before. What's shown is the last of them, since a click's heard before the key's known to be down */
static uint8_t page[PAGE];

/* ---- where the hits are, as it goes ----
 *
 * Every 64 samples (128 at HI, 32 at LO): how loud the loudest is, against the quieter half of the 12 before. The strongest rises are
 * the hits. On the one drum recording that we have from a stock PO-33, this finds 12 or 13 of its 15 cuts,
 * depending on where the 64s happen to fall. */

#define HOP 64
#define PAST 12
#define HITS 64
#define NEAR 24              /* hops: 66ms. Nearer than this is the same hit */
#define APART 60             /* 164ms, if there are enough further apart than this */

static struct {
  uint16_t hop;
  uint8_t strength;
} hits[HITS];
static int hit_count, hops, hop_at, hop_loudest, hop_size;
static uint8_t past[PAST];
static sound_t heard;        /* what they're of, once they're all there. Its end is 0 till then */

/* 8 steps for each doubling */
static int loudness(int x)
{
  int e;

  x += 24;
  e = 31 - __CLZ((uint32_t)x);
  return e * 8 + (x << 3 >> e) - 8;
}

static void hop_done(void)
{
  uint8_t sorted[PAST];
  int now = loudness(hop_loudest), base = 0, rise;

  for (int i = 0; i < PAST; i++) {
    int j = i;

    for (; j && sorted[j - 1] > past[i]; j--) {
      sorted[j] = sorted[j - 1];
    }
    sorted[j] = past[i];
  }
  for (int i = 0; i < PAST / 2; i++) {
    base += sorted[i];
  }
  rise = now - base / (PAST / 2);
  rise = rise > 255 ? 255 : rise;
  if (rise >= 8 && now >= loudness(HIT) && hops > 10) {
    if (hit_count && hops - hits[hit_count - 1].hop < NEAR) {
      if (rise > hits[hit_count - 1].strength) {
        hits[hit_count - 1].strength = (uint8_t)rise;
      }
    } else {
      if (hit_count == HITS) { /* the weakest makes way */
        int weakest = 0;

        for (int i = 1; i < HITS; i++) {
          weakest = hits[i].strength < hits[weakest].strength ? i : weakest;
        }
        for (int i = weakest; i < HITS - 1; i++) {
          hits[i] = hits[i + 1];
        }
        hit_count--;
      }
      hits[hit_count].hop = (uint16_t)hops;
      hits[hit_count++].strength = (uint8_t)rise;
    }
  }
  for (int i = 0; i < PAST - 1; i++) {
    past[i] = past[i + 1];
  }
  past[PAST - 1] = (uint8_t)now;
  hops++;
  hop_at = hop_loudest = 0;
}

static void hits_start(int grade)
{
  hop_size = (int)AT_GRADE((uint32_t)HOP, grade);
  hit_count = hops = hop_at = hop_loudest = 0;
  heard.end = 0;
  for (int i = 0; i < PAST; i++) {
    past[i] = 0;
  }
}

static void hits_hear(int size)
{
  hop_loudest = size > hop_loudest ? size : hop_loudest;
  if (++hop_at == hop_size) {
    hop_done();
  }
}

/* ---- in ---- */

static uint8_t encode(int x)
{
  int m = x < 0 ? -x : x, e;

  m = (m > 32635 ? 32635 : m) + 132;
  e = 24 - __CLZ((uint32_t)m);
  m = e << 4 | (m >> (e + 3) & 15);
  return (uint8_t)(x < 0 ? -m - 1 : m);
}

typedef struct {
  int16_t was[64]; /* the last 32, twice over, so that they're always in a row somewhere */
  int at;
} half_t;
static half_t first, second;

/* The next sample at half the rate, from two more: see filter_half.py */
static int halve(half_t *h, int a, int b)
{
  static const int16_t weights[8] = { 10292, -3081, 1483, -750, 355, -145, 45, -7 };
  const int16_t *middle;
  int16_t *was = h->was;
  int at = h->at, sum;

  was[at] = was[at + 32] = (int16_t)a;
  was[at + 1] = was[at + 33] = (int16_t)b;
  at = h->at = (at + 2) & 31;
  middle = &was[at + 16];
  sum = middle[0] * 16384 + 16384;
  for (int i = 0; i < 8; i++) {
    sum += (middle[2 * i + 1] + middle[-2 * i - 1]) * weights[i];
  }
  sum >>= 15;
  return sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
}

#define CLIPS 32000

static void show_meter(void)
{
  recorder.level = meter[LATE].level;
  recorder.peak = meter[LATE].peak;
  recorder.clipped = meter[LATE].clipped;
}

/* One of 23437 a second */
static void measure(int size, int raw)
{
  static uint32_t held, kept;

  if (hush || (ignoring && state == REC_WAITING)) {
    hush -= hush != 0;
    size = raw = 0;
  }
  meter[0].level = size > meter[0].level ? size : meter[0].level - (meter[0].level + 2047) / 2048;
  if (size >= meter[0].peak || ++held > 35000) {
    meter[0].peak = size >= meter[0].peak ? size : meter[0].level;
    held = 0;
  }
  if (raw >= CLIPS || raw <= -CLIPS) {
    meter[0].clipped = hw_ms | 1;
  }
  if (++kept >= 256) {
    kept = 0;
    for (int i = LATE; i; i--) {
      meter[i] = meter[i - 1];
    }
    show_meter();
  }
}

static int louder(int a, int b)
{
  a = a < 0 ? -a : a;
  b = b < 0 ? -b : b;
  return a > b ? a : b;
}

/* For each trigger: 32768 x 10^(dB / 20) */
static const int16_t triggers[TRIGGERS] = { 0, 65, 92, 130, 184, 260, 368, 519, 733, 1036, 1463, 2067, 2920, 4125, 5827, 8231 };

/* One sample, at the rate that it's recorded at */
static void keep(int x)
{
  int size = x < 0 ? -x : x;

  ring[in & mask] = encode(x);
  in++;
  if (state == REC_WAITING && !ignoring && in > settle && size >= triggers[recorder.trigger]) {
    uint32_t most = !recorder.trigger ? 1 : in - 1 < AT_GRADE(LEAD_IN, recorder.grade) ? in - 1 : AT_GRADE(LEAD_IN, recorder.grade);

    begin = in - 1;
    while (in - begin < most && (recorder.source != FROM_INSIDE || (begin > since && ring[(begin - 1) & mask]))) { /* inside, silence is just that */
      begin--;
    }
    hits_start(recorder.grade);
    for (uint32_t j = begin; j < in; j++) { /* the lead-in's quiet, by definition */
      hits_hear(0);
    }
    state = REC_GOING;
  } else if (state == REC_GOING) {
    hits_hear(size);
    recorder.loudest = size > recorder.loudest ? size : recorder.loudest;
    if (in - begin >= room) {
      recorder.full = 1;
      end = begin + room;
      ending = 1;
    } else if (in - out > mask - 63 && in - begin > mask - 63) {
      recorder.lost++;
      end = in;
      ending = 1;
    }
  }
}

static int listening(void)
{
  return state == REC_WAITING || (state == REC_GOING && !ending);
}

/* Two that came in one after the other. `raw` is the loudest there was in them before anything was mixed. */
static void hear_two(int a, int b, int raw)
{
  static int odd, last;
  int x;

  if (!listening()) {
    measure(louder(a, b), raw);
    return;
  }
  if (recorder.grade == HI) {
    measure(louder(a, b), raw);
    keep(a);
    if (listening()) {
      keep(b);
    }
    return;
  }
  x = halve(&first, a, b);
  measure(x < 0 ? -x : x, raw);
  if (recorder.grade == STD) {
    keep(x);
  } else if ((odd ^= 1)) {
    last = x;
  } else {
    keep(halve(&second, last, x));
  }
}

static int wanted(void)
{
  return listening() || (state == REC_IDLE && watching);
}

void recorder_hear(const int16_t *frames, int n)
{
  const int from_line = recorder.source == FROM_LINE, side = from_line && sync_follows();

  if (recorder.source == FROM_INSIDE || (state == REC_IDLE && recorder.line != from_line)) {
    return;
  }
  for (int i = 0; i < n && wanted(); i += 2) {
    const int16_t *f = &frames[2 * i];

    if (from_line && !side) {
      hear_two((f[0] + f[1]) / 2, (f[2] + f[3]) / 2, louder(louder(f[0], f[1]), louder(f[2], f[3])));
    } else {
      hear_two(f[side], f[2 + side], louder(f[side], f[2 + side]));
    }
  }
}

void recorder_inside(const int16_t *mono, int n)
{
  for (int i = 0; i < n && recorder.source == FROM_INSIDE && wanted(); i += 2) {
    hear_two(mono[i], mono[i + 1], louder(mono[i], mono[i + 1]));
  }
}

/* ---- from the main loop ---- */

/* To follow sync pulses it has to listen to line in, whatever's to be recorded, except while it records. The
 * level control is stock's: it holds back what would be too loud, on the sides that have sound. */
void recorder_input(void)
{
  static const uint8_t mic[][2] = {
    { 0x07, 0x03 }, { 0x03, 0x04 },   /* microphone power, and side A's amplifier */
    { 0x10, 0x48 }, { 0x12, 24 },     /* input 2, +24dB; then +12dB */
    { 0x16, 0x00 }, { 0x17, 0x00 }, { 0x08, 0x90 }, { 0x09, 0x90 },
    { 0x2c, 0x3c }, { 0x2a, 0x40 },
  };
  static const uint8_t line[][2] = {
    { 0x12, 0x00 }, { 0x13, 0x00 },
    { 0x16, 0x0c }, { 0x17, 0x0c }, { 0x08, 0x81 }, { 0x09, 0x81 }, /* +12dB, as stock has it */
    { 0x2c, 0x3c },
  };
  /* and with something in the jack, it's heard through line out while the PO's own sound is what's to be recorded */
  int from_line = recorder.source == FROM_LINE || (recorder.source == FROM_INSIDE && (audio.line_in > 0 || sync_follows()))
                  || (state == REC_IDLE && !watching && sync_follows());

  if (audio.codec_id < 0) {
    return;
  }
  if (!from_line) {
    recorder.line = 0;
    for (unsigned i = 0; i < sizeof mic / 2; i++) {
      audio_set(mic[i][0], mic[i][1]);
    }
    return;
  }
  audio_set(0x03, recorder.source == FROM_MIC ? 0x04 : 0x07); /* the microphone's power stays on, so it's ready */
  for (unsigned i = 0; i < sizeof line / 2; i++) {
    audio_set(line[i][0], line[i][1]);
  }
  audio_set(0x2a, sync.mode < 2 ? 0xc0 : sync.mode < 4 ? 0x00 : 0x80);
  recorder.line = 1;
}

void recorder_from(int source)
{
  recorder.source = source;
  recorder_input();
}

void recorder_init(void)
{
  recorder.trigger = 6; /* -39dB. Stock's isn't known */
  recorder_from(FROM_MIC);
}

static void quieten(void)
{
  __disable_irq();
  memset(meter, 0, sizeof meter);
  show_meter();
  __enable_irq();
}

int recorder_start(void)
{
  uint32_t size;
  int line = recorder.source == FROM_LINE;

  room = store_room();
  if (!room || state != REC_IDLE) {
    return 0;
  }
  store_new();
  if (recorder.source == FROM_INSIDE) {
    ring = small;
    size = SMALL;
    mask = SMALL - 1;
  } else {
    ring = voices_lend(&size);
    mask = RING - 1;
  }
  _Static_assert((RING & (RING - 1)) == 0 && (SMALL & (SMALL - 1)) == 0, "powers of two");
  if (size <= mask) {
    voices_return();
    return 0;
  }
  in = begin = end = 1; /* so that `out` can be 0 until it's known */
  out = 0;
  ending = ignoring = 0;
  since = 0;
  recorder.loudest = recorder.full = recorder.preparing = 0;
  quieten();
  settle = recorder.source == FROM_MIC || (line && recorder.trigger) ? AT_GRADE(SETTLE, recorder.grade) : 0;
  hush = recorder.source == FROM_INSIDE ? 0 : SETTLE;
  if (recorder.source != FROM_INSIDE && recorder.line != line) {
    settle = AT_GRADE(RESETTLE, recorder.grade);
    state = REC_CHANGING;
    recorder_input();
  }
  __DMB();
  state = REC_WAITING;
  return 1;
}

void recorder_watch(int on)
{
  if (on == watching) {
    return;
  }
  watching = on;
  quieten();
  if (state == REC_IDLE && recorder.source == FROM_MIC && recorder.line != (sync_follows() && !on)) {
    recorder_input();
  }
}

int recorder_meter(int loud)
{
  int m = loudness(loud) - loudness(0);

  return m > 84 ? 84 : m;
}

uint32_t recorder_so_far(void)
{
  return state == REC_GOING ? in - begin : 0;
}

uint32_t recorder_left(void)
{
  return state == REC_IDLE ? store_room() : room - recorder_so_far();
}

int recorder_going(void)
{
  return state == REC_GOING ? 2 : state == REC_WAITING;
}

/* Line in too: it's a sensitive input, on the same board as the keys and the lights */
void recorder_click(int sure)
{
  if (recorder.source == FROM_INSIDE) {
    return;
  }
  __disable_irq();
  if (state != REC_GOING || in - begin < AT_GRADE(CLICK, recorder.grade)) {
    const uint32_t until = in + AT_GRADE(SETTLE, recorder.grade);

    for (int i = 0; i < LATE && !hush; i++) { /* or it's been put right already */
      meter[i] = meter[LATE];
    }
    hush = hush > (sure ? SETTLE : UNSURE) ? hush : sure ? SETTLE : UNSURE;
    if (sure && recorder.trigger && (state == REC_WAITING || (state == REC_GOING && !ending))) {
      state = REC_WAITING; /* recorder_poll hasn't begun to write it yet */
      settle = (int32_t)(settle - until) > 0 ? settle : until;
      recorder.loudest = 0;
    }
  }
  __enable_irq();
}

void recorder_ignore(int on)
{
  __disable_irq();
  if (ignoring && !on) {
    since = in + AT_GRADE(DYING, recorder.grade);
    settle = since;
    hush = DYING;
  }
  ignoring = on;
  __enable_irq();
}

void recorder_listen(void)
{
  __disable_irq();
  if (state == REC_WAITING && recorder.source == FROM_INSIDE) {
    ignoring = 0;
    settle = in;
    since = since > in ? in : since;
  }
  __enable_irq();
}

void recorder_stop(void)
{
  __disable_irq();
  if (state == REC_WAITING) {
    state = REC_NOTHING;
  } else if (state == REC_GOING && !ending) {
    uint32_t off = recorder.source == FROM_MIC ? AT_GRADE(TRIM, recorder.grade) : 0;

    end = in - begin > off ? in - off : begin;
    ending = 1;
  }
  __enable_irq();
}

int recorder_poll(int may_wipe)
{
  static int waiting; /* there's a page on its way to the chip */
  int was = state, r;

  if (was == REC_WAITING) {
    int still = recorder.source == FROM_INSIDE && may_wipe == 2 ? store_prepare() : 0;

    recorder.preparing = still == 2; /* otherwise there's been nothing to wait for so far */
    if (!still) {
      store_ahead(may_wipe);
    }
  } else if (was == REC_GOING && !ending && recorder.source != FROM_INSIDE && recorder.trigger && in - begin < AT_GRADE(CLICK, recorder.grade)) {
    /* it may turn out to be only a key */
  } else if (was == REC_GOING) {
    uint32_t have, n;

    if (!out) {
      out = begin;
      waiting = 0;
    }
    have = (ending ? end : in) - out;
    n = have > PAGE ? PAGE : have;
    if (ending && end - begin < AT_GRADE(SHORTEST, recorder.grade)) {
      was = REC_NOTHING;
    } else if (ending && (int32_t)have <= 0 && !waiting) {
      recorder.length = end - begin;
      was = REC_DONE;
    } else if (waiting || n == PAGE || ending) {
      if (!waiting) {
        for (uint32_t i = 0; i < PAGE; i++) {
          page[i] = i < n ? ring[(out + i) & mask] : 0xff;
        }
        waiting = 1;
      }
      r = store_put(page);
      if (r > 0) {
        waiting = 0;
        out += PAGE;
      } else if (r < 0) {
        was = REC_FAILED;
      }
    } else {
      store_ahead(may_wipe);
    }
  }
  if (was >= REC_DONE) {
    state = REC_IDLE;
    if (recorder.source != FROM_INSIDE) {
      recorder_input();
      voices_return();
    }
    if (was != REC_DONE) {
      store_forget();
    }
  }
  return was;
}

/* The strongest hits, if they're far enough from the ones there are already */
static int choose(uint32_t *starts, int count, int most, int apart, uint32_t length)
{
  const uint32_t hop = (uint32_t)hop_size;

  for (;;) {
    int best = -1;

    for (int i = 0; i < hit_count && count < most; i++) {
      int near = 0;

      for (int j = 0; j < count; j++) {
        int d = (int)hits[i].hop - (int)(starts[j] / hop);

        near |= d < apart && d > -apart;
      }
      if (!near && hits[i].hop * hop + 4 * hop < length && (best < 0 || hits[i].strength > hits[best].strength)) {
        best = i;
      }
    }
    if (best < 0) {
      return count;
    }
    starts[count++] = hits[best].hop * hop;
  }
}

#define NOTHING ((sound_t){ .first = NO_BLOCK })

/* `all` in `n`, where the strongest hits are. The other slices are empty */
static void cut_up(sound_t all, sound_t *s, int n)
{
  const uint32_t length = all.end - all.start + 1;
  uint32_t starts[17];
  int count = 1;

  starts[0] = 0;
  count = choose(starts, count, n, APART, length);
  count = choose(starts, count, n, NEAR, length);
  for (int i = 1; i < count; i++) { /* in order */
    uint32_t x = starts[i];
    int j = i;

    for (; j && starts[j - 1] > x; j--) {
      starts[j] = starts[j - 1];
    }
    starts[j] = x;
  }
  while (count < n) { /* too few hits: halve the longest, so that every key has something */
    int longest = 0;

    starts[count] = length;
    for (int i = 1; i < count; i++) {
      longest = starts[i + 1] - starts[i] > starts[longest + 1] - starts[longest] ? i : longest;
    }
    for (int i = count; i > longest; i--) {
      starts[i] = starts[i - 1];
    }
    starts[longest + 1] = (starts[longest] + (longest + 2 > count ? length : starts[longest + 2])) / 2;
    count++;
  }
  starts[n] = length;
  for (int i = 0; i < 16; i++) {
    s[i] = i < n ? (sound_t){ all.start + starts[i], all.start + starts[i + 1] - 1, all.first, all.back, all.grade } : NOTHING;
  }
}

/* Into `n`, as evenly as they'll go: stock's rule for a melodic sound that's copied to a drum */
static sound_t even_slice(sound_t all, uint32_t i, uint32_t n)
{
  const uint32_t length = all.end - all.start;

  return i >= n ? NOTHING : (sound_t){ all.start + length * i / n + (i > 0), all.start + length * (i + 1) / n, all.first, all.back, all.grade };
}

int recorder_chops(int slot)
{
  const int own = recorder.chops[slot - MELODIC];

  return own ? own : 16 | (recorder.even ? CHOPS_EVEN : 0);
}

static int same(sound_t a, sound_t b)
{
  return a.first == b.first && (a.first == NO_BLOCK || (a.start == b.start && a.end == b.end && a.grade == b.grade));
}

void recorder_sounds(int slot, sound_t *s)
{
  const sound_t all = { 0, recorder.length - 1, store_new_first(), 0, (uint8_t)recorder.grade };

  s[0] = all;
  if (slot < MELODIC) {
    return;
  }
  heard = all;
  if (recorder_chops(slot) & CHOPS_EVEN) {
    for (uint32_t i = 0; i < 16; i++) {
      s[i] = even_slice(all, i, (uint32_t)recorder_chops(slot) & 31);
    }
  } else {
    cut_up(all, s, recorder_chops(slot) & 31);
  }
}

/* ---- a sound that's on the chip already, cut up in the same way: for when it's copied to a drum, or that's to be cut differently ----
 *
 * It's in even slices from the start, so that it can be played, till it's all been listened to */

int recorder_chop_whole(int slot, sound_t *all)
{
  *all = NOTHING;
  for (int i = 0; i < 16; i++) {
    const sound_t o = store_sound(slot, i);

    if (o.first == NO_BLOCK) {
      continue;
    }
    if (all->first == NO_BLOCK) {
      *all = o;
    } else if (o.first != all->first) {
      return 0; /* they've been put together one at a time, and cutting them would lose that */
    }
    all->start = o.start < all->start ? o.start : all->start;
    all->end = o.end > all->end ? o.end : all->end;
    all->back &= o.back;
  }
  return all->first != NO_BLOCK && all->end - all->start >= SHORTEST;
}

static struct {
  sound_t all;   /* what it's listening to */
  uint32_t at;   /* how far it's got, from all.start. 0 if it hasn't begun */
  uint16_t slots; /* what there is to do, as bits */
  uint8_t slot;
} cutting;

static void put_even(int slot, sound_t all, int n)
{
  sound_t s[16];

  for (uint32_t i = 0; i < 16; i++) {
    s[i] = even_slice(all, i, (uint32_t)n);
  }
  store_cut(slot, s);
}

void recorder_chop(int slot)
{
  const int how = recorder_chops(slot), n = how & 31;
  sound_t all;

  cutting.slots &= (uint16_t)~(1u << slot);
  if (slot == cutting.slot && cutting.at) { /* what it was at, which has the hits half done */
    cutting.at = 0;
  }
  if (!recorder_chop_whole(slot, &all)) {
    return;
  }
  if (!(how & CHOPS_EVEN) && state == REC_IDLE && !cutting.at && heard.end && same(all, heard)) {
    sound_t s[16];

    cut_up(all, s, n);
    store_cut(slot, s);
    return;
  }
  put_even(slot, all, n);
  if (!(how & CHOPS_EVEN)) {
    cutting.slots |= (uint16_t)(1u << slot);
  }
}

void recorder_cut_forget(void)
{
  heard.end = 0;
  cutting.slots = 0;
  cutting.at = 0;
}

/* The slices are as even as they were: nothing's been done to them since */
static int still_even(void)
{
  for (uint32_t i = 0; i < 16; i++) {
    const sound_t a = store_sound(cutting.slot, (int)i), b = even_slice(cutting.all, i, (uint32_t)recorder_chops(cutting.slot) & 31);

    if (!same(a, b) || (a.first != NO_BLOCK && a.back != b.back)) {
      return 0;
    }
  }
  return 1;
}

int recorder_cut_poll(void)
{
  uint8_t some[HOP * 2];
  uint32_t n, most;

  if (!cutting.slots) {
    return 0;
  }
  if (state != REC_IDLE) { /* the hits are its own till that's over, and then it's all to do again */
    cutting.at = 0;
    return 0;
  }
  if (!cutting.at) {
    cutting.slot = (uint8_t)(31 - __CLZ(cutting.slots));
    if (!recorder_chop_whole(cutting.slot, &cutting.all) || !still_even()) {
      cutting.slots &= (uint16_t)~(1u << cutting.slot);
      return 1;
    }
    hits_start(cutting.all.grade);
  }
  n = (uint32_t)hop_size;
  if (cutting.all.end - cutting.all.start + 1 < cutting.at + n) { /* what's left is too short to say anything */
    cutting.slots &= (uint16_t)~(1u << cutting.slot);
    cutting.at = 0;
    heard = cutting.all;
    if (still_even()) {
      sound_t s[16];

      cut_up(cutting.all, s, recorder_chops(cutting.slot) & 31);
      store_cut(cutting.slot, s);
    }
    return 1;
  }
  for (uint32_t i = 0; i < n; i += most) { /* it may be in two blocks */
    const uint32_t from = cutting.all.start + cutting.at + i, left = 4096 - (from & 4095);
    const uint8_t block = store_block(cutting.all.first, from >> 12);

    most = n - i < left ? n - i : left;
    if (block == NO_BLOCK) {
      cutting.slots &= (uint16_t)~(1u << cutting.slot);
      cutting.at = 0;
      return 1;
    }
    store_read(block, from & 4095, some + i, most);
  }
  for (uint32_t i = 0; i < n; i++) {
    int q = (int8_t)some[i], m = q < 0 ? -q - 1 : q;

    hits_hear(((132 + ((m & 15) << 3)) << (m >> 4)) - 132);
  }
  cutting.at += n;
  return 1;
}
