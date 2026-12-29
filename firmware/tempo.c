/* How it works: once through the recording, for how suddenly it gets louder in each 5.5ms (a "frame"), which is where
 * things are hit. Then how well that matches itself a while later, for every while up to a few beats. A tempo is good
 * if what's one beat on matches, and two, and three, and so on. Half and double are nearly as good as each other, so what
 * people most often mean by a tempo counts too. And a loop that's been cut to length is a whole number of beats, which
 * is more exact than any of that: so if it's nearly one, it is. */
#include "tempo.h"
#include "store.h"
#include "voice.h"
#include "hw.h"

#define FRAMES 4096   /* 22s. If it's longer, that's plenty */
#define FURTHEST 1536 /* frames, for matching: 8.4s */
#define FRAME_RATE 1831055 /* 23437.5 / 128 of them a second, x 10000 */
#define FEWEST 150    /* less than 0.8s hasn't got a tempo */
#define SHORTEST (55 * 16)  /* a beat, in 1/16ths of a frame: 200 BPM */
#define LONGEST_BEAT (183 * 16) /* 60 BPM */

typedef struct {
  uint8_t sudden[FRAMES];
  uint16_t match[FURTHEST];
} work_t;

typedef struct {
  uint32_t from, to;
  uint8_t first, grade;
} which_t;

GAP_0 static struct {
  uint32_t check[SLOTS]; /* what each was worked out for */
  int16_t tempo[SLOTS];
} known;
GAP_0 static struct {
  work_t *w;             /* 0 if it's not at it */
  which_t of;
  uint32_t check, sum, most;
  uint16_t frames, at, end;
  int16_t was[2][2];     /* how loud the last two were: all of it, and what's high in it */
  uint8_t stage, slot;
  int32_t best, total;   /* the best score, and all of them, in 1/16ths */
  uint32_t beat, tried;  /* that beat; and the next to score */
} job;
enum { LISTEN, MATCH, SCORE, CHOOSE };

/* A melodic sound, or all of a drum's slices that are from the same recording */
static which_t find(int slot)
{
  sound_t s = store_sound(slot, 0);
  which_t w = { s.start, s.end, s.first, s.grade };

  for (int i = 1; slot >= MELODIC && i < 16; i++) {
    sound_t o = store_sound(slot, i);

    if (w.first == NO_BLOCK && o.first != NO_BLOCK) {
      w = (which_t){ o.start, o.end, o.first, o.grade };
    } else if (o.first == w.first && o.first != NO_BLOCK) {
      w.from = o.start < w.from ? o.start : w.from;
      w.to = o.end > w.to ? o.end : w.to;
    }
  }
  return w;
}

static uint32_t check_of(which_t w)
{
  return w.first == NO_BLOCK ? 1 : (((w.from * 0x9e3779b1UL) ^ w.to) * 0x85ebca6bUL ^ w.first ^ (uint32_t)w.grade << 8) | 2;
}

int tempo_of(int slot)
{
  return known.check[slot] == check_of(find(slot)) ? known.tempo[slot] : TEMPO_UNKNOWN;
}

void tempo_stop(void)
{
  if (job.w) {
    job.w = 0;
    voices_return();
  }
}

static int loudness(uint32_t v) /* 16 to a doubling, or so */
{
  int top = v < 1 ? 0 : 31 - __builtin_clz(v);

  return top < 4 ? (int)v : top * 16 + (int)(v >> (top - 4) & 15);
}

/* One frame of it */
static void listen(void)
{
  int8_t some[256];
  const uint32_t n = AT_GRADE(128u, job.of.grade), at = job.of.from + job.at * n;
  uint32_t all = 0, high = 0;
  int now[2], up = 0;
  uint8_t block = store_block(job.of.first, at >> 12);
  uint32_t first = 4096 - (at & 4095);

  first = first < n ? first : n;
  if (block != NO_BLOCK) {
    store_read(block, at & 4095, (uint8_t *)some, first);
    if (first < n) {
      block = store_block(job.of.first, (at >> 12) + 1);
      if (block != NO_BLOCK) {
        store_read(block, 0, (uint8_t *)some + first, n - first);
      }
    }
  }
  for (uint32_t i = 0, last = 0; i < n; i++) {
    int q = some[i], m = q < 0 ? -q - 1 : q, x = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132, d;

    all += (uint32_t)x;
    x = q < 0 ? -x : x;
    d = i ? x - (int)last : 0;
    high += (uint32_t)(d < 0 ? -d : d);
    last = (uint32_t)x;
  }
  now[0] = loudness(all / n);
  now[1] = loudness(high / n);
  for (int i = 0; i < 2; i++) {
    const int quietest = 96; /* 48dB down: below that, what changes can't be heard */
    int before;

    now[i] = now[i] < quietest ? quietest : now[i];
    before = job.was[i][0] > job.was[i][1] ? job.was[i][0] : job.was[i][1];
    up += now[i] > before && job.at ? (now[i] - before) * (now[i] - quietest + 16) >> 5 : 0; /* it counts for more if it's loud */
    job.was[i][0] = job.was[i][1];
    job.was[i][1] = (int16_t)now[i];
  }
  up = up > 255 ? 255 : up;
  if (!job.at) {
    up = now[0] > 120 ? 128 : 0; /* it may well begin on a beat */
  }
  job.w->sudden[job.at] = (uint8_t)up;
  job.sum += (uint32_t)up;
}

/* How well it matches itself `lag` frames on, less what it would by chance: 32768 is perfectly */
static void match(uint32_t lag)
{
  const uint8_t *s = job.w->sudden;
  const uint32_t n = job.frames - lag;
  const int32_t mean = (int32_t)(job.sum * 16 / job.frames);
  uint32_t total = 0; /* 4096 x 255 x 4 x 255 at the very most */
  int32_t is, most;

  for (uint32_t i = 0; i < n; i++) {
    /* a hit's a frame early or late as often as not */
    uint32_t b = s[i + lag] * 2u + (i + lag + 1 < job.frames ? s[i + lag + 1] : 0) + (i + lag ? s[i + lag - 1] : 0);

    total += s[i] * b;
  }
  is = (int32_t)(total / n * 16 + total % n * 16 / n) - mean * mean / 4; /* 64ths */
  if (!lag) {
    job.most = is > 0 ? (uint32_t)is : 0;
    is = 32768;
  } else {
    for (most = (int32_t)job.most; most >= 1 << 16 || is >= 1 << 16; most >>= 1) {
      is >>= 1;
    }
    is = is <= 0 || !most ? 0 : (is << 15) / most;
  }
  job.w->match[lag] = (uint16_t)(is > 65535 ? 65535 : is);
}

static int32_t match_at(uint32_t sixteenths)
{
  uint32_t i = sixteenths >> 4, f = sixteenths & 15;

  return i + 1 >= job.end ? 0 : (int32_t)(job.w->match[i] * (16 - f) + job.w->match[i + 1] * f) >> 4;
}

/* In 1/16 frames: how good a beat of this length is, of 32768 */
static int32_t score(uint32_t beat)
{
  /* Of each half beat on. Bars and half bars say more than the odd beats; and halves of a beat say whether it's a beat, and
   * not three of something's halves */
  static const uint8_t worth[16] = { 6, 7, 3, 10, 3, 6, 2, 13, 2, 4, 2, 6, 2, 4, 2, 10 };
  const uint32_t bpm = FRAME_RATE / 10000 * 60 * 16 / beat;
  int32_t total = 0, of = 0, near;

  for (uint32_t k = 1; k <= 16 && beat * k / 2 < (uint32_t)(job.end - 1) * 16; k++) {
    total += match_at(beat * k / 2) / 16 * worth[k - 1];
    of += worth[k - 1];
  }
  total += match_at(beat / 4) / 16 * 3 + match_at(beat * 3 / 4) / 16 * 3; /* quarters */
  of += 6;
  total -= match_at(beat / 3) / 16 * 4; /* thirds: it's more likely to be two thirds of a beat, or a shuffle */
  /* what people call it: mostly 80 to 150 or so */
  near = bpm < 75 ? 55 + (int32_t)(bpm - 60) * 2 : bpm < 90 ? 85 + (int32_t)(bpm - 75) : bpm < 150 ? 100
         : bpm < 180 ? 100 - (int32_t)(bpm - 150) * 3 / 2 : 55;
  return total < 0 ? 0 : total / of * 16 / 100 * near;
}

static void choose(void)
{
  const uint32_t whole = (job.of.to - job.of.from + 1) * 16 / AT_GRADE(128u, job.of.grade); /* its length, in 1/16 frames */
  const int32_t best = job.best, usual = job.total / (int32_t)((LONGEST_BEAT - SHORTEST) / 2 + 1) * 16;
  const uint32_t beat = job.beat;
  uint32_t exact = 0;

  if (beat) { /* a loop, cut to length? */
    int32_t best_loop = 0;

    for (uint32_t beats = 2; beats <= 64 && job.frames < FRAMES; beats += beats < 4 ? 1 : beats < 16 ? 4 : 8) {
      uint32_t b = whole / beats;
      int32_t s;

      if (beats == 3 || b < SHORTEST || b > LONGEST_BEAT) {
        continue;
      }
      s = 0;
      for (int off = -10; off <= 10; off += 2) { /* the hits are never quite where they should be */
        int32_t t = score(b + (uint32_t)off);

        s = t > s ? t : s;
      }
      s = beats & (beats - 1) ? s / 100 * 92 : s; /* 4, 8, 16 or 32 is likelier than 12 */
      if (s > best_loop) {
        best_loop = s;
        exact = whole * 64 / beats;
      }
    }
    exact = best_loop > best / 100 * 82 ? exact : 0;
  }
  known.tempo[job.slot] = 0;
  if (best > 7000 && /* 98 in 100 loops are; most of what has no beat isn't */
      best > usual / 2 * 3 && job.most > job.sum / job.frames * 64 * 29 / 2) { /* and things are hit, rather than wavering */
    uint32_t b = exact ? exact : beat * 64; /* in 1/1024 frames */

    known.tempo[job.slot] = (int16_t)(((uint32_t)((uint64_t)FRAME_RATE * 60 * 1024 / 1000) + b / 2) / b);
  }
}

int tempo_poll(int slot)
{
  if (!job.w) {
    which_t w = find(slot);
    uint32_t check = check_of(w), size, n;

    if (known.check[slot] == check) {
      return 0;
    }
    n = w.first == NO_BLOCK ? 0 : (w.to - w.from + 1) / AT_GRADE(128u, w.grade);
    if (n < FEWEST) {
      known.check[slot] = check;
      known.tempo[slot] = 0;
      return 0;
    }
    job.of = w;
    job.check = check;
    job.slot = (uint8_t)slot;
    job.frames = (uint16_t)(n > FRAMES ? FRAMES : n);
    job.end = (uint16_t)(job.frames * 15u / 16 > FURTHEST ? FURTHEST : job.frames * 15u / 16);
    job.at = 0;
    job.sum = 0;
    job.stage = LISTEN;
    job.was[0][0] = job.was[0][1] = job.was[1][0] = job.was[1][1] = 0;
    job.w = (work_t *)(void *)voices_lend(&size);
    if (size < sizeof *job.w) {
      tempo_stop();
      known.check[slot] = check;
      known.tempo[slot] = 0;
      return 0;
    }
    return 1;
  }
  if (job.stage == LISTEN) {
    listen();
    if (++job.at == job.frames) {
      job.at = 0;
      job.stage = MATCH;
    }
  } else if (job.stage == MATCH) {
    match(job.at);
    if (++job.at == job.end) {
      job.stage = SCORE;
      job.best = job.total = 0;
      job.beat = 0;
      job.tried = SHORTEST;
    }
  } else if (job.stage == SCORE) { /* some of them, so that the keys needn't wait */
    for (int i = 0; i < 50 && job.tried <= LONGEST_BEAT; i++, job.tried += 2) {
      int32_t s = score(job.tried);

      job.total += s >> 4;
      if (s > job.best) {
        job.best = s;
        job.beat = job.tried;
      }
    }
    if (job.tried > LONGEST_BEAT) {
      job.stage = CHOOSE;
    }
  } else {
    choose();
    known.check[job.slot] = job.check;
    tempo_stop();
    return 0;
  }
  return 1;
}
