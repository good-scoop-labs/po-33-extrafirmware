/* Stock's rules, as far as they're known: four sounds at once, one for each slot at most, and melodic
 * slots win over drums. A sound plays to its end once started, unless it's cut.
 *
 * Samples are 8-bit mu-law at 23437.5Hz. Each voice has a ring of 1024 of them: voices_feed (the main
 * loop) reads them off the chip, and render (an interrupt) plays them at 46875Hz.
 *
 * There are twice as many voices as sounds allowed at once, so that notes to come can be loaded while
 * the ones they'll replace are still sounding, and the change made on exactly the right sample.
 *
 * The ring holds samples `lo` up to `hi`, some behind the one playing as well as ahead for the effects that go
 * backwards or play copies a little apart. */
#include "voice.h"
#include "store.h"
#include "hw.h"
#include "filter_table.h"

#define POOL (2 * VOICES)
#define RING 1024
#define PIECE 128 /* read this many at a time, so all of them get their turn soon */
#define LAYERS 4
#define GATE 64   /* open. It takes as many samples to shut */
#define SPAN 320  /* a layer gets this far from the rest at most, then starts again from the other side */

typedef struct {
  volatile int on;          /* sounding, or about to be */
  volatile uint32_t start;  /* when */
  volatile int stops;       /* whether it's to be cut */
  volatile uint32_t stop;   /* and when */
  int slot, key, grade;
  volatile uint32_t step;   /* samples per output sample, 16.16 */
  volatile int32_t at;      /* the sample playing, counted from the start of the recording */
  int32_t part;             /* and how far on from it, of 65536 */
  int32_t from, end;        /* the sound's first and last */
  volatile int32_t lo, hi;  /* samples from lo to before hi are in the ring */
  uint8_t first, block;     /* the recording's first block, and its nth, below */
  int32_t nth;
  volatile int32_t speed;   /* what it's going at, as `speed` below, but for `back` */
  settings_t s;
  int back;                 /* it plays from `end` to `from`: everything about it is the other way round */
  int held;                 /* it ends when a key's let go */
  int quiet;                /* it's muted, but runs on */
  int homed;                /* each time a scratch turns forwards, it goes on from here: */
  int32_t home, home_part;
  int layered;              /* `apart` is under way */
  int32_t apart[LAYERS];    /* how far each layer is from `at`, in 1/65536ths of a sample */
  int32_t gain;             /* of 4096 */
  int filter, resonance;
  int32_t a1, a2, a3;       /* the filter: in 1/2^31ths */
  int32_t damping;          /* in 1/2^16ths */
  int32_t s1, s2;           /* what it remembers, in 1/256ths of a sample's level */
  int32_t last;             /* what it last put out */
  uint8_t ring[RING];
} voice_t;

static voice_t v[POOL];
static volatile int pool = POOL; /* 0 while they're lent to the recorder */
static int16_t decode[256];
static int32_t tail; /* what cut voices left, dying away over a couple of ms so there's no click */
volatile uint32_t voices_now;
volatile uint32_t voices_muted;
volatile int voices_muting;
static int32_t aside[BLOCK]; /* what nobody's to hear goes here, and layers on their way to the mix */
static volatile int lowest, highest;

typedef struct {
  int e;
  uint32_t when, origin, beat;
} effect_t;
static volatile effect_t fx = { .e = FX_NONE, .beat = 1 }, coming = { .e = FX_NONE, .beat = 1 };
static volatile int waiting;       /* `coming` hasn't come */
static int turned;                 /* a scratch is on its way back */
/* What the loops go back to */
typedef struct {
  int slot, key, held;             /* slot is -1 if there's none here */
  settings_t s;
  int32_t at, part, from, end;
} mark_t;
static mark_t marks[VOICES] = { { .slot = -1 }, { .slot = -1 }, { .slot = -1 }, { .slot = -1 } };
static volatile int marking;       /* they're to be made */
static volatile uint32_t mark_when;
static int32_t bend = 65536;       /* how fast everything goes, of 65536: it glides for the octaves */
static int32_t speed = 65536;      /* that, or whatever a scratch or reverse makes of it. Below 0 is backwards */
static int gate = GATE;
__typeof__(voices) voices;

/* Keys 1-16 of a melodic slot, in semitones. The first is stock's, from a measured PO-33. In the others key 5 is as
 * it was recorded too, and they go up in the same order: 13-16, 9-12, 5-8, 1-4. They've nothing that isn't in the scale, though stock's
 * has: it's a natural minor with a major seventh as well, which makes an octave eight keys */
uint8_t voices_scale[MELODIC];
static const int8_t scales[SCALES][16] = {
  { 7, 8, 10, 11, 0, 2, 3, 5, -5, -4, -2, -1, -12, -10, -9, -7 },
  { 7, 9, 11, 12, 0, 2, 4, 5, -7, -5, -3, -1, -13, -12, -10, -8 },
  { 10, 12, 15, 17, 0, 3, 5, 7, -9, -7, -5, -2, -19, -17, -14, -12 },
  { 9, 12, 14, 16, 0, 2, 4, 7, -10, -8, -5, -3, -20, -17, -15, -12 },
  { 4, 5, 6, 7, 0, 1, 2, 3, -4, -3, -2, -1, -8, -7, -6, -5 },
};

/* 2^(n/120) x 65536, less 65536 */
static const uint16_t tenth[10] = { 0, 380, 761, 1146, 1532, 1920, 2311, 2704, 3099, 3497 };

/* 2^(n/12) x 32768: half a sample's step, since the output runs twice as fast */
static const uint32_t semitone[12] = { 32768, 34716, 36781, 38968, 41285, 43740, 46341, 49097, 52016, 55109, 58386, 61858 };

static int before(uint32_t a, uint32_t b)
{
  return (int32_t)(a - b) < 0;
}

void voices_init(void)
{
  for (int c = 0; c < 256; c++) {
    int q = (int8_t)c, m = q < 0 ? -q - 1 : q;
    int x = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132;

    decode[c] = (int16_t)(q < 0 ? -x : x);
  }
}

static uint32_t step_for(int tenths, int grade)
{
  uint32_t up = (uint32_t)(tenths + 480 + (grade == HI ? 120 : grade == LO ? -120 : 0)); /* twice the samples a second is just like an octave up */
  uint32_t step = semitone[up / 10 % 12] << (up / 120) >> 4;

  return step + (uint32_t)((uint64_t)step * tenth[up % 10] >> 16);
}

uint32_t voice_ratio(int tenths)
{
  return step_for(tenths, HI);
}

static uint32_t paces[16]; /* see voices_pace */

static uint32_t step_of(int slot, int key, settings_t s, int grade)
{
  const int up = slot < MELODIC ? scales[voices_scale[slot]][key] * 10 : 0;

  return paces[slot] ? (uint32_t)((uint64_t)step_for(up, grade) * paces[slot] >> 16) : step_for(up + (s.pitch - 13) * 10 + s.fine, grade);
}

/* a x b + c x d, where b and d are in 1/2^31ths. Rounded: always rounding down adds up to an audible
 * error in a filter set this low. */
static inline int32_t sum_of(int32_t a, int32_t b, int32_t c, int32_t d)
{
  return (int32_t)(((int64_t)a * b + (int64_t)c * d + (1L << 30)) >> 31);
}

static void apply(voice_t *x, settings_t s)
{
  uint32_t step = step_of(x->slot, x->key, s, x->grade);
  int32_t gain = (s.volume * s.volume + 240) * 4096 / (32 * 32 + 240); /* measured, within 0.1dB */
  uint32_t a1 = 0, a2 = 0, a3 = 0, damping = 0;

  if (s.filter != 63) { /* a state-variable filter, solved so that it's stable at any setting */
    uint32_t g = filter_g[s.filter], whole;

    damping = filter_damping[s.resonance];
    whole = (1UL << 28) + (uint32_t)((uint64_t)g * (g + (damping << 12)) >> 28);
    a1 = (0x80000000UL / (whole >> 14)) << 14;
    a1 = a1 > 0x7fffffffUL ? 0x7fffffffUL : a1;
    /* that's good to 17 bits; once more for all of them, since a low filter's resonance is in the last few */
    a1 += (uint32_t)((int64_t)a1 * (int32_t)(((1LL << 59) - (int64_t)((uint64_t)whole * a1)) >> 28) >> 31);
    a2 = (uint32_t)((uint64_t)a1 * g >> 28);
    a3 = (uint32_t)((uint64_t)a2 * g >> 28);
  }
  x->s = s;
  __disable_irq();
  if (x->filter == 63) {
    x->s1 = x->s2 = 0;
  }
  x->step = step;
  x->gain = gain;
  x->filter = s.filter;
  x->a1 = (int32_t)a1;
  x->a2 = (int32_t)a2;
  x->a3 = (int32_t)a3;
  x->damping = (int32_t)damping;
  __enable_irq();
}

/* What `when` will be under */
static int effect_at(uint32_t when)
{
  return waiting && !before(when, coming.when) ? coming.e : fx.e;
}

/* Near enough. Strokes and steps are rounded apart, so what should be exact can be a few samples out. */
#define NEAR 64

static int unison(int e)
{
  return e == FX_UNISON || e == FX_UNISON_LOW;
}

static int scratch(int e)
{
  return e == FX_SCRATCH || e == FX_SCRATCH_FAST;
}

/* How much of the ring should be behind the sample that's playing */
static int32_t behind(const voice_t *x)
{
  int now = fx.e, then = waiting ? coming.e : now;

  if (scratch(now) || scratch(then)) {
    return x->speed < 0 ? 850 : 130; /* it jumps on as it turns back, and back by that as it turns on */
  }
  if (now == FX_REVERSE && then == FX_REVERSE) {
    return x->back ? 0 : RING - 128;
  }
  if (now == FX_REVERSE || then == FX_REVERSE || unison(now) || unison(then)) {
    return x->back ? RING - 448 : 448;
  }
  return x->back ? RING - 128 : 0;
}

/* The block with this sample in */
static uint8_t block_of(voice_t *x, int32_t sample)
{
  int32_t n = sample >> 12;

  if (n == x->nth + 1) {
    x->block = store_next(x->block);
  } else if (n != x->nth) {
    x->block = store_block(x->first, (uint32_t)n);
  }
  x->nth = n;
  return x->block;
}

static int32_t least(int32_t a, int32_t b)
{
  return a < b ? a : b;
}

/* A piece more of its recording, if there's room. 1 if it read any. */
static int feed(voice_t *x)
{
  int32_t bottom = x->at - behind(x), lo = x->lo, hi = x->hi, n;
  uint8_t block;

  for (int turn = 0; turn < 2; turn++) {
    if ((x->speed < 0) == turn) { /* on from what's there */
      if (hi > x->end || hi + PIECE > bottom + RING) {
        continue;
      }
      n = least(least(PIECE, 4096 - (hi & 4095)), RING - (hi & (RING - 1)));
      block = block_of(x, hi);
      if (block == NO_BLOCK) { /* the recording ends before the sound says it does */
        x->end = hi - 1;
        return 0;
      }
      x->lo = lo > hi + n - RING ? lo : hi + n - RING;
      __DMB();
      store_read(block, (uint32_t)hi & 4095, &x->ring[hi & (RING - 1)], (uint32_t)n);
      __DMB();
      x->hi = hi + n;
      return 1;
    }
    if (lo <= x->from || lo - PIECE < bottom) { /* or back from it */
      continue;
    }
    n = least(least(PIECE, ((lo - 1) & 4095) + 1), least(((lo - 1) & (RING - 1)) + 1, lo - x->from));
    block = block_of(x, lo - n);
    x->hi = least(hi, lo - n + RING);
    __DMB();
    store_read(block, (uint32_t)(lo - n) & 4095, &x->ring[(lo - n) & (RING - 1)], (uint32_t)n);
    __DMB();
    x->lo = lo - n;
    return 1;
  }
  return 0;
}

/* Whether it'll be sounding then, as far as is known */
static int sounding(const voice_t *x, uint32_t when)
{
  return x->on && !(x->stops && !before(when, x->stop));
}

static void stop_at(voice_t *x, uint32_t when)
{
  __disable_irq();
  if (!x->stops || before(when, x->stop)) {
    x->stop = when;
    x->stops = 1;
  }
  __enable_irq();
}

static int muted(int slot)
{
  return voices_muted >> slot & 1;
}

/* Makes room for a note then: the voice it should replace, or 0 if none need be. `ok` is cleared if
 * it can't be played. */
static voice_t *replaces(int slot, uint32_t when, int *ok)
{
  voice_t *drum = 0, *melodic = 0, *silent = 0;
  int count = 0;

  for (int i = 0; i < pool; i++) {
    voice_t *x = &v[i];

    if (!sounding(x, when)) {
      continue;
    }
    if (x->slot == slot) {
      return x;
    }
    count++;
    if (muted(x->slot)) {
      silent = !silent || before(x->start, silent->start) ? x : silent;
    } else if (x->slot >= MELODIC) {
      drum = !drum || before(x->start, drum->start) ? x : drum;
    } else {
      melodic = !melodic || before(x->start, melodic->start) ? x : melodic;
    }
  }
  if (count < VOICES) {
    return 0;
  }
  if (silent) {
    return silent;
  }
  if (muted(slot) || (!drum && slot >= MELODIC)) {
    *ok = 0;
  }
  return drum ? drum : melodic;
}

static int start(int slot, int key, settings_t s, int timed, uint32_t when, uint32_t most, const mark_t *mark)
{
  sound_t sound = store_sound(slot, key);
  voice_t *x = 0, *old;
  int ok = 1, alone, backwards;

  if (sound.first == NO_BLOCK || (muted(slot) && voices_muting == MUTE_TRIGGER)) {
    return 0;
  }
  if (!timed) {
    when = voices_now;
  }
  alone = unison(effect_at(when)); /* it takes all four voices, as stock's does */
  if (alone && muted(slot)) { /* it'd silence what can be heard */
    return 0;
  }
  backwards = (effect_at(when) == FX_REVERSE) != sound.back;
  old = replaces(slot, when, &ok);
  if (!ok && !alone) {
    voices.refused++;
    return 0;
  }
  for (int i = 0; i < pool && !x; i++) {
    x = v[i].on ? 0 : &v[i];
  }
  if (!x) { /* only if notes come faster than one a few ms */
    voices.refused++;
    return 0;
  }
  x->slot = slot;
  x->key = key;
  x->grade = sound.grade;
  x->from = (int32_t)sound.start;
  x->end = (int32_t)sound.end;
  x->first = sound.first;
  x->nth = -2;
  x->last = x->s1 = x->s2 = 0;
  x->stops = x->layered = x->held = 0;
  x->quiet = muted(slot);
  x->back = sound.back;
  x->speed = x->back ? -speed : speed;
  apply(x, s);
  if (most < 0x7fffffff) {
    int32_t some = (int32_t)((uint64_t)most * x->step >> 16);

    some = some < 1 ? 1 : some > x->end - x->from ? x->end - x->from : some;
    if (x->back) {
      x->from = x->end - some + 1;
    } else {
      x->end = x->from + some - 1;
    }
  }
  x->at = backwards ? x->end : x->from;
  x->part = 0;
  if (mark) {
    x->from = mark->from;
    x->end = mark->end;
    x->at = mark->at;
    x->part = mark->part;
    x->held = mark->held;
  }
  x->home = x->at;
  x->home_part = x->part;
  x->homed = 1;
  x->lo = x->hi = backwards ? least(x->at + 2, x->end + 1) : x->at;
  while (x->hi - x->lo < 2 * PIECE && feed(x)) { /* the first is short if it starts just before the end of a block */
  }
  if (x->hi == x->lo) {
    return 0;
  }
  voices.played++;
  __disable_irq(); /* so the old one goes on the same sample as the new one starts */
  if (!timed || before(when, voices_now)) {
    voices.tardy += timed;
    when = voices_now;
  }
  x->start = when;
  for (int i = 0; i < pool; i++) {
    if ((&v[i] == old || (alone && v[i].on)) && (!v[i].stops || before(when, v[i].stop))) {
      v[i].stop = when;
      v[i].stops = 1;
    }
  }
  x->on = 1;
  __enable_irq();
  return 1;
}

int voice_play(int slot, int key, settings_t s, int timed, uint32_t when)
{
  return start(slot, key, s, timed, when, 0x7fffffff, 0);
}

int voice_play_some(int slot, int key, settings_t s, uint32_t when, uint32_t most)
{
  return start(slot, key, s, 1, when, most, 0);
}

void voices_mark(uint32_t when)
{
  __disable_irq();
  mark_when = before(when, voices_now) ? voices_now : when;
  marking = 1;
  __enable_irq();
}

void voices_repeat(uint32_t when)
{
  uint32_t early = when - 64; /* steps and repeats are worked out apart, so what begins with this one could be a little before */
  uint32_t slots = 0;

  for (int i = 0; i < pool; i++) {
    if (sounding(&v[i], early) && before(v[i].start, early)) {
      slots |= 1UL << v[i].slot;
    }
  }
  for (int m = 0; m < VOICES; m++) {
    if (marks[m].slot >= 0 && slots >> marks[m].slot & 1) {
      slots &= ~(1UL << marks[m].slot);
      start(marks[m].slot, marks[m].key, marks[m].s, 1, when, 0x7fffffff, &marks[m]);
    }
  }
  for (int i = 0; i < pool; i++) {
    if (slots >> v[i].slot & 1 && sounding(&v[i], early) && before(v[i].start, early)) {
      stop_at(&v[i], when);
    }
  }
}

uint32_t voice_lasts(int slot, int key, settings_t s)
{
  sound_t sound = store_sound(slot, key);
  uint32_t step = step_of(slot, key, s, sound.grade), n = sound.end - sound.start + 1;

  return sound.first == NO_BLOCK ? 0 : (n / step << 16) + ((n % step) << 12) / (step >> 4 ? step >> 4 : 1);
}

void voices_effect(int effect, uint32_t when, uint32_t origin, uint32_t beat)
{
  effect = effect < FX_UNISON || effect == FX_SIX_EIGHT || effect == FX_RETRIGGER ? FX_NONE : effect;
  __disable_irq();
  coming.e = effect;
  coming.when = before(when, voices_now) ? voices_now : when;
  coming.origin = origin;
  coming.beat = beat;
  waiting = 1;
  __enable_irq();
}

uint32_t voices_busy(uint32_t when)
{
  uint32_t slots = 0;

  for (int i = 0; i < pool; i++) {
    const voice_t *x = &v[i];
    int32_t left = (x->back ? x->end - x->at : x->at - x->from) - (int32_t)((uint64_t)x->step * (when - voices_now) >> 16);

    if (sounding(x, when) && !before(when, x->start) && !(scratch(fx.e) && turned && !x->homed && left < NEAR)) { /* it'll be over */
      slots |= 1UL << x->slot;
    }
  }
  return slots;
}

void voice_change(int slot, settings_t s)
{
  for (int i = 0; i < pool; i++) {
    if (v[i].on && v[i].slot == slot) {
      apply(&v[i], s);
    }
  }
}

void voices_pace(int slot, uint32_t ratio)
{
  paces[slot] = ratio;
  for (int i = 0; i < pool; i++) {
    if (v[i].on && v[i].slot == slot) {
      apply(&v[i], v[i].s);
    }
  }
}

void voices_mute(uint32_t slots, int way)
{
  voices_muted = slots;
  voices_muting = way;
  for (int i = 0; i < pool; i++) {
    if (way == MUTE_TRIGGER && v[i].on && slots >> v[i].slot & 1) {
      stop_at(&v[i], voices_now);
    }
  }
}

void voice_hold(int slot)
{
  for (int i = 0; i < pool; i++) {
    v[i].held |= v[i].on && v[i].slot == slot && !v[i].stops;
  }
}

void voice_let_go(int slot, int key)
{
  for (int i = 0; i < pool; i++) {
    if (v[i].on && v[i].held && v[i].slot == slot && v[i].key == key) {
      stop_at(&v[i], voices_now);
    }
  }
}

void voices_stop(void)
{
  for (int i = 0; i < pool; i++) {
    if (v[i].on) {
      stop_at(&v[i], voices_now);
    }
  }
}

uint8_t *voices_lend(uint32_t *size)
{
  __disable_irq();
  pool = 0;
  tail = 0;
  __enable_irq();
  *size = sizeof v;
  return (uint8_t *)v;
}

void voices_return(void)
{
  for (int i = 0; i < POOL; i++) {
    v[i].on = 0;
  }
  __DMB();
  pool = POOL;
}

uint32_t voices_spare(void)
{
  uint32_t least_left = 0x7fffffff;

  for (int i = 0; i < pool; i++) {
    const voice_t *x = &v[i];

    if (x->on) {
      int32_t have = x->speed < 0 ? x->at - x->lo : x->hi - x->at - 1;
      uint32_t pace = x->step >> 4 ? (uint32_t)((uint64_t)x->step * (uint32_t)(x->speed < 0 ? -x->speed : x->speed) >> 20) : 1;
      uint32_t left = have <= 0 ? 0 : ((uint32_t)have << 12) / (pace ? pace : 1);

      if (x->speed < 0 ? x->lo > x->from : x->hi <= x->end) {
        least_left = left < least_left ? left : least_left;
      }
    }
  }
  return least_left;
}

int voices_feed(void)
{
  int fed = 0;

  for (int i = 0; i < pool; i++) {
    if (v[i].on) {
      fed |= feed(&v[i]);
    }
  }
  return fed;
}

void audio_between(void)
{
  voices_feed();
}

uint32_t voices_keys(int slot)
{
  uint32_t keys = 0;

  for (int i = 0; i < pool; i++) {
    if (v[i].on && v[i].slot == slot && !before(voices_now, v[i].start)) {
      keys |= 1UL << v[i].key;
    }
  }
  return keys;
}

uint32_t voices_slots(void)
{
  uint32_t slots = 0;

  for (int i = 0; i < pool; i++) {
    if (v[i].on && !before(voices_now, v[i].start)) {
      slots |= 1UL << v[i].slot;
    }
  }
  return slots;
}

int voice_at(int slot, uint32_t *at)
{
  const voice_t *x = 0;

  for (int i = 0; i < pool; i++) {
    if (v[i].on && v[i].slot == slot && !before(voices_now, v[i].start) && (!x || before(x->start, v[i].start))) {
      x = &v[i];
    }
  }
  *at = x ? (uint32_t)x->at : 0;
  return x ? x->key : -1;
}

/* The next of what a cut voice left */
static int32_t fade(int32_t t)
{
  t -= t / 64;
  return t > -64 && t < 64 ? t - (t > 0) + (t < 0) : t;
}

static inline int32_t clip(int32_t x)
{
  return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
}

/* Four copies of a voice, from places in the recording that drift apart, so that each is at its own pitch. One
 * that's drifted as far as it can fades out and starts again from the other side. */
static void render_layers(voice_t *x, int32_t step, int32_t *to, int n)
{
  /* cents below or above, as a part of 65536: -28 -10 +8 +25, or an octave down twice, -10 and +8 */
  static const int32_t detune[2][LAYERS] = { { -1051, -377, 304, 953 }, { -32768, -32768, -377, 304 } };
  const int low = fx.e == FX_UNISON_LOW;
  const int32_t bottom = x->lo > x->from ? x->lo : x->from, top = least(x->hi, x->end + 1);
  const int points = (n + 1) / 2 + 1; /* every second sample, since that's all there is in the recording */
  static int32_t sum[BLOCK / 2 + 2];

  if (!x->layered) {
    x->layered = 1;
    for (int l = 0; l < LAYERS; l++) {
      x->apart[l] = low && l == 1 ? SPAN * 65536 : 0;
    }
  }
  for (int i = 0; i < points; i++) {
    sum[i] = 0;
  }
  for (int l = 0; l < LAYERS; l++) {
    const int32_t drift = (int32_t)((int64_t)step * detune[low][l] >> 16), by = 2 * (step + drift);
    int32_t loud[2], apart = x->apart[l], part, first, last;
    uint32_t at; /* in the ring, in 1/65536ths */

    for (int i = 0; i < 2; i++, apart += i == 1 ? drift * n : 0) { /* how loud, of 256, at each end of this block */
      int32_t left = SPAN - ((apart < 0 ? -apart : apart) >> 16);

      left = left < 0 ? 0 : low && l < 2 ? left * 256 / SPAN : left > SPAN / 4 ? 256 : left * 256 / (SPAN / 4);
      loud[i] = left * 128 >> 4; /* they start together, twice as loud as one, as stock's do */
    }
    part = x->part + (x->apart[l] & 0xffff);
    first = x->at + (x->apart[l] >> 16) + (part >> 16);
    part &= 0xffff;
    last = first + ((by >> 8) * points >> 8) + 2; /* or, backwards, the lowest it gets to is 4 below that at most */
    x->apart[l] = apart < -SPAN * 65536 ? apart + 2 * SPAN * 65536 : apart > SPAN * 65536 ? apart - 2 * SPAN * 65536 : apart;
    loud[1] = (loud[1] - loud[0]) / points;
    at = (uint32_t)first << 16 | (uint32_t)part;
    if (by < 0 ? last - 4 >= bottom && first + 1 < top : first >= bottom && last < top) {
      for (int32_t *p = sum; p < sum + points; p++) {
        int32_t a = decode[x->ring[at >> 16 & (RING - 1)]], b = decode[x->ring[(at >> 16) + 1 & (RING - 1)]];

        a += (b - a) * (int32_t)(at >> 1 & 32767) >> 15;
        *p += a * loud[0] >> 12;
        loud[0] += loud[1];
        at += (uint32_t)by;
      }
    } else { /* some of it's before the start, after the end, or not here yet: silent there */
      for (int32_t *p = sum; p < sum + points; p++) {
        if (first >= bottom && first + 1 < top) {
          int32_t a = decode[x->ring[first & (RING - 1)]], b = decode[x->ring[(first + 1) & (RING - 1)]];

          a += (b - a) * (part >> 1) >> 15;
          *p += a * loud[0] >> 12;
        }
        loud[0] += loud[1];
        part += by;
        first += part >> 16;
        part &= 0xffff;
      }
    }
  }
  for (int i = 0; i < n; i++) {
    to[i] = i & 1 ? (sum[i >> 1] + sum[(i >> 1) + 1]) >> 1 : sum[i >> 1];
  }
}

/* What's nearly always wanted, on its own so that it's quick: forwards, one layer, and only as far as the samples
 * that are here for certain. render_voice does the rest, to the same rules. How far it got. */
static int render_plain(voice_t *x, int32_t step, int32_t *mix, int i, int to, int32_t *last)
{
  const int32_t top = least(x->hi - 1, x->end), gain = x->gain;
  const int32_t a1 = x->a1, a2 = x->a2, a3 = x->a3, damping = x->damping;
  const int filter = x->filter;
  const uint8_t *ring = x->ring;
  int32_t at = x->at, part = x->part, s1 = x->s1, s2 = x->s2, out = *last;

  for (; i < to && at < top; i++) {
    int32_t a = decode[ring[at & (RING - 1)]], b = decode[ring[(at + 1) & (RING - 1)]];

    out = a + ((b - a) * (part >> 1) >> 15);
    part += step;
    at += part >> 16;
    part &= 0xffff;
    if (filter != 63) {
      int32_t in = out * 256, v3 = in - s2;
      int32_t band = sum_of(s1, a1, v3, a2);
      int32_t low = s2 + sum_of(s1, a2, v3, a3);

      s1 = 2 * band - s1;
      s2 = 2 * low - s2;
      out = filter < 32 ? low : in - low - (int32_t)((int64_t)band * damping >> 16);
      out = clip(out >> 8);
    }
    out = clip(out * gain >> 12);
    mix[i] += out;
  }
  x->at = at;
  x->part = part;
  x->s1 = s1;
  x->s2 = s2;
  *last = out;
  return i;
}

/* ---- scratches ----
 *
 * Measured from two recordings of stock PO-33s (EFFECTS_MEASURED.md): forwards at its own speed, then back at its own speed,
 * for a step each, or half a step each if it's fast. Which way goes by the song, not by the sound: forwards on steps
 * 1, 3, 5... So one that's caught ringing on an even step goes back first, and if it gets to its start it's over. Each time
 * it turns forwards it's from the same place. As it turns back it jumps on by about
 * 26.5ms. That's sure for the fast one, and fits most of what was measured of the slow. JUMP's in samples. */
#define JUMP 620

static int32_t stroke(void)
{
  return (int32_t)(fx.beat / (fx.e == FX_SCRATCH ? 4 : 8)) + (fx.beat < 8);
}

static int is_on(const voice_t *x)
{
  return x->on && !before(voices_now, x->start) && !(x->stops && !before(voices_now, x->stop));
}

static int at_start(const voice_t *x, int32_t at)
{
  return x->back ? x->end - at < NEAR : at - x->from < NEAR;
}

/* Which way it's going now. `fresh` if the scratch has only just begun. */
static void turn(int fresh)
{
  int back = (voices_now - fx.origin) % (uint32_t)(2 * stroke()) >= (uint32_t)stroke();

  if (back == turned && !fresh) {
    return;
  }
  turned = back;
  for (int i = 0; i < pool; i++) {
    voice_t *x = &v[i];

    if (!is_on(x)) {
      continue;
    }
    if (!fresh && !back && !x->homed && at_start(x, x->at)) { /* it went back first, and got there */
      x->stop = voices_now;
      x->stops = 1;
    } else if (fresh || (!back && !x->homed)) { /* going back first, there's nowhere to go on from yet */
      x->homed = !back;
      x->home = x->at;
      x->home_part = x->part;
    } else if (!back) {
      x->at = x->home;
      x->part = x->home_part;
    } else {
      int32_t jump = x->grade == LO ? JUMP / 2 : JUMP; /* half as long if it's HI: any more wouldn't be in the ring yet */
      int32_t at = x->at + (x->back ? -jump : jump);

      x->at = at > x->end ? x->end : at < x->from ? x->from : at;
    }
  }
}

/* It's over. What's just come back to its beginning is too; the rest go on from where they are. */
static void scratched(void)
{
  const uint32_t both = 2 * (uint32_t)stroke(), on = (voices_now - fx.origin) % both;
  const int returned = on < NEAR || on >= both - NEAR;

  for (int i = 0; i < pool; i++) {
    voice_t *x = &v[i];

    if (is_on(x) && returned && x->homed && voices_now - x->start > NEAR && at_start(x, x->home)) {
      x->stop = voices_now;
      x->stops = 1;
    }
  }
}

/* Adds a voice to the mix, for the part of this block that it's sounding in. */
static void render_voice(voice_t *x, int32_t *mix, int n)
{
  int32_t *const layers = aside;
  const int scratching = scratch(fx.e);
  const int32_t pace = x->back ? -speed : speed;
  const int32_t step = pace == 65536 ? (int32_t)x->step : (int32_t)((int64_t)x->step * pace >> 16);
  const int32_t end = x->end, lo = x->lo, hi = x->hi, from = x->from;
  const int layered = unison(fx.e);
  int32_t at, part, out = x->last, s1, s2;
  int i = 0, to = n, over = 0;

  x->speed = pace;
  if (x->quiet) { /* each of `aside` is read before it's written, if it's layers too */
    mix = aside;
    for (int k = 0; k < n; k++) {
      mix[k] = 0;
    }
  }
  if (before(voices_now, x->start)) {
    if (x->start - voices_now >= (uint32_t)n) {
      return;
    }
    i = (int)(x->start - voices_now);
  }
  if (x->stops && before(x->stop, voices_now + (uint32_t)n)) {
    to = before(x->stop, voices_now) ? 0 : (int)(x->stop - voices_now);
    to = to < i ? i : to;
    over = 1;
  }
  if (!layered) {
    x->layered = 0;
  } else if (to > i) {
    render_layers(x, step, layers + i, to - i);
  }
  if (!layered && step > 0 && x->at >= lo && x->at >= from) {
    i = render_plain(x, step, mix, i, to, &out);
  }
  at = x->at;
  part = x->part;
  s1 = x->s1;
  s2 = x->s2;
  for (; i < to; i++) {
    if (at > end || at < from) {
      if (scratching && (x->homed || (at > end) != x->back)) { /* it waits there till it turns */
        at = at > end ? end + (step > 0) : from - (step < 0);
        part = 0;
        out = fade(out);
        mix[i] += out;
        continue;
      }
      if ((at > end) != x->back || fx.e == FX_REVERSE || scratching) { /* that's the end of it */
        over = 1;
        break;
      }
      at = x->back ? end : from;
      part = 0;
    }
    if (at < lo || (at + 1 >= hi && hi <= end)) { /* the chip's behind: hold still */
      voices.ran_out++;
    } else {
      if (layered) {
        out = layers[i];
      } else {
        int32_t a = decode[x->ring[at & (RING - 1)]];
        int32_t b = at < end && at + 1 < hi ? decode[x->ring[(at + 1) & (RING - 1)]] : a;

        out = a + ((b - a) * (part >> 1) >> 15);
      }
      part += step;
      at += part >> 16;
      part &= 0xffff;
      if (x->filter != 63) {
        int32_t in = out * 256, v3 = in - s2;
        int32_t band = sum_of(s1, x->a1, v3, x->a2);
        int32_t low = s2 + sum_of(s1, x->a2, v3, x->a3);

        s1 = 2 * band - s1;
        s2 = 2 * low - s2;
        out = x->filter < 32 ? low : in - low - (int32_t)((int64_t)band * x->damping >> 16);
        out = clip(out >> 8);
      }
      out = clip(out * x->gain >> 12);
    }
    mix[i] += out;
  }
  if (over) {
    x->on = 0;
    for (; i < n; i++) {
      mix[i] += out;
      out = fade(out);
    }
    tail += x->quiet ? 0 : out;
    return;
  }
  x->last = out;
  x->part = part;
  x->at = at;
  x->s1 = s1;
  x->s2 = s2;
}

/* How fast it all goes for the next n samples, and whether the gate's open */
static int go(int n)
{
  const int32_t aim = fx.e == FX_OCTAVE_UP ? 131072 : fx.e == FX_OCTAVE_DOWN ? 32768 : 65536;
  const uint32_t since = voices_now - fx.origin;
  /* evenly in semitones: an octave in 256ms, or back in 16. 2^22 x ln 2 / 12000 is 242.3 */
  const int32_t by = (int32_t)((int64_t)bend * n * (aim == 65536 ? 243 * 16 : 243) >> 22) + 1;

  bend = bend < aim ? (bend + by > aim ? aim : bend + by) : (bend - by < aim ? aim : bend - by);
  speed = fx.e == FX_REVERSE || (scratch(fx.e) && turned) ? -bend : bend;
  if (fx.e == FX_STUTTER_4 || fx.e == FX_STUTTER_3) {
    uint32_t period = fx.beat / (fx.e == FX_STUTTER_4 ? 4 : 3);

    return since % period < period / 2;
  }
  return 1;
}

static void render_some(int16_t *out, int n)
{
  static int32_t mix[BLOCK];
  int open = go(n);

  for (int i = 0; i < pool; i++) { /* muted or not any more since the last: the difference dies away, so there's no click */
    voice_t *x = &v[i];

    if (x->on && x->quiet != muted(x->slot)) {
      x->quiet = !x->quiet;
      tail += x->quiet ? x->last : -x->last;
    }
  }
  for (int i = 0; i < n; i++) {
    mix[i] = tail;
    tail = fade(tail);
  }
  for (int i = 0; i < pool; i++) {
    if (v[i].on) {
      render_voice(&v[i], mix, n);
    }
  }
  for (int i = 0; i < n; i++) {
    gate = open ? (gate < GATE ? gate + 1 : GATE) : gate > 0 ? gate - 1 : 0;
    out[i] = (int16_t)(gate == GATE ? clip(mix[i]) : clip(mix[i]) * gate / GATE);
  }
  voices_now += (uint32_t)n;
}

void voices_swing(int *below, int *above)
{
  __disable_irq();
  *below = -lowest;
  *above = highest;
  lowest = highest = 0;
  __enable_irq();
}

/* `coming` has */
static void begin(void)
{
  int was = fx.e;

  if ((was == FX_OCTAVE_UP && coming.e == FX_OCTAVE_DOWN) || (was == FX_OCTAVE_DOWN && coming.e == FX_OCTAVE_UP)) {
    bend = 65536; /* it glides from its own pitch, not from the other octave */
  }
  if (scratch(was) && coming.e != was) {
    scratched();
  }
  fx = coming;
  waiting = 0;
  if (scratch(fx.e) && fx.e != was) {
    turn(1);
  }
}

static void make_marks(void)
{
  int m = 0;

  for (int i = 0; i < pool && m < VOICES; i++) {
    if (is_on(&v[i])) {
      marks[m++] = (mark_t){ v[i].slot, v[i].key, v[i].held, v[i].s, v[i].at, v[i].part, v[i].from, v[i].end };
    }
  }
  while (m < VOICES) {
    marks[m++].slot = -1;
  }
  marking = 0;
}

/* Everything that changes does it on exactly the right sample, so it goes from one change to the next */
void render(int16_t *out, int n)
{
  const int16_t *all = out, *end = out + n;
  int low = lowest, high = highest;

  while (n) {
    int some = n;

    if (waiting && !before(voices_now, coming.when)) {
      begin();
    }
    if (marking && !before(voices_now, mark_when)) {
      make_marks();
    }
    if (scratch(fx.e)) {
      int left;

      turn(0);
      left = stroke() - (int)((voices_now - fx.origin) % (uint32_t)stroke());
      some = left < some ? left : some;
    }
    if (waiting && before(coming.when, voices_now + (uint32_t)some)) {
      some = (int)(coming.when - voices_now);
    }
    if (marking && before(mark_when, voices_now + (uint32_t)some)) {
      some = (int)(mark_when - voices_now);
    }
    render_some(out, some);
    out += some;
    n -= some;
  }
  for (; all < end; all += 2) {
    int x = *all;

    low = x < low ? x : low;
    high = x > high ? x : high;
  }
  lowest = low;
  highest = high;
}
