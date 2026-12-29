/* See view.h */
#include "view.h"
#include "draw.h"

/* ---- words and numbers ---- */

static char *copy(char *to, const char *s)
{
  while (*s) {
    *to++ = *s++;
  }
  *to = 0;
  return to;
}

static char *number(char *to, uint32_t n, int digits) /* at least this many */
{
  if (n > 9 || digits > 1) {
    to = number(to, n / 10, digits - 1);
  }
  *to++ = (char)('0' + n % 10);
  *to = 0;
  return to;
}

static int width(const char *s, int size)
{
  int n = 0;

  while (s[n]) {
    n++;
  }
  return n ? (4 * n - 1) * size : 0;
}

static void right(int x, int y, const char *s, int size, int ink) /* ends just before x */
{
  screen_text(x - width(s, size), y, s, size, ink);
}

static void centred(int x, int y, const char *s, int size, int ink)
{
  screen_text(x - width(s, size) / 2, y, s, size, ink);
}

static void outline(int x, int y, int w, int h)
{
  screen_box(x, y, w, 1, 1);
  screen_box(x, y + h - 1, w, 1, 1);
  screen_box(x, y, 1, h, 1);
  screen_box(x + w - 1, y, 1, h, 1);
}

static void shade(int x, int y, int w, int h)
{
  for (int i = x; i < x + w; i++) {
    for (int j = y; j < y + h; j++) {
      if (!((i + j) & 1)) {
        screen_dot(i, j, 1);
      }
    }
  }
}

static const char *const names[6] = { "PITCH", "VOLUME", "FILTER", "RESO", "MODE", "DIR" };

static const char *const effects[16] = { "LOOP 16", "LOOP 12", "LOOP SHORT", "LOOP SHORTER", "UNISON", "UNISON LOW",
  "OCTAVE UP", "OCTAVE DOWN", "STUTTER 4", "STUTTER 3", "SCRATCH", "SCRATCH FAST", "6/8", "RETRIGGER", "REVERSE", "NO EFFECT" };

static void seconds(char *to, uint32_t samples)
{
  copy(number(copy(number(to, samples / 23437, 1), "."), samples % 23437 * 100 / 23437, 2), " S");
}

/* The sample's own tempo, as it plays */
static char *beats(char *to, const view_head_t *h)
{
  if (!h->sample_tempo || h->sample_tempo == 0xffff) {
    return copy(to, h->sample_tempo ? "..." : "NO BEAT");
  }
  return copy(number(copy(number(to, h->sample_tempo / 10u, 1), "."), h->sample_tempo % 10u, 1), " BPM");
}

static uint8_t value_of(const view_head_t *h, int which)
{
  return which == 0 ? h->pitch : which == 1 ? h->loudness : which == 2 ? h->filter : h->resonance;
}

static void value_text(const view_head_t *h, int which, char *to)
{
  int v = value_of(h, which);

  if (which >= 4) {
    copy(to, which == 4 ? (h->gate ? "GATE" : "TRIG") : h->back ? "REV" : "FWD");
  } else if (which == 0 && h->ways & WAYS_FOLLOWS) {
    copy(to, "SYNC");
  } else if (which == 0) {
    v = (v - 13) * 10 + h->fine; /* tenths of a semitone */
    to = copy(to, v > 0 ? "+" : v < 0 ? "-" : "");
    v = v < 0 ? -v : v;
    number(copy(number(to, (uint32_t)v / 10, 1), "."), (uint32_t)v % 10, 1);
  } else if (which == 2) { /* low-pass one way, high-pass the other, 1-31 of each */
    if (v == 63) {
      copy(to, "OFF");
    } else {
      number(copy(to, v < 32 ? "LO" : "HI"), (uint32_t)(v < 32 ? 32 - v : v - 31), 1);
    }
  } else {
    number(to, (uint32_t)v, 1);
  }
}

/* ---- the parts ---- */

#define TOP 17     /* the bar's height */
#define MIDDLE 48  /* of the wave */
#define TALL 27

static void bar(const view_head_t *h)
{
  char s[16], *to;

  screen_box(0, 0, SCREEN_W, TOP, 1);
  to = number(copy(s, "SOUND "), h->slot + 1u, 2);
  if (h->slot >= 8) {
    number(copy(to, "-"), h->key + 1u, 2);
  }
  screen_text(5, 4, s, 2, 0);
  if (h->playing) {
    for (int i = 0; i < 10; i++) { /* a triangle */
      screen_box(108 + i, 4 + i / 2, 1, 10 - i / 2 * 2, 0);
    }
  } else {
    screen_box(109, 5, 8, 8, 0);
  }
  number(copy(s, "P"), h->pattern + 1u, 2);
  screen_text(124, 4, s, 2, 0);
  if (h->chain_length > 1) {
    number(copy(number(s, h->chain_at + 1u, 1), "/"), h->chain_length, 1);
    screen_text(151, 9, s, 1, 0);
  }
  copy(number(s, h->tempo, 1), " BPM");
  right(246, 4, s, 2, 0);
}

static void wave(const view_t *v)
{
  const view_head_t *h = &v->head;
  int most = 1;
  char s[32];

  if (!h->length) {
    centred(125, MIDDLE - 5, "EMPTY", 3, 1);
    return;
  }
  for (int c = 0; c < h->wave_ready && c < VIEW_WAVE; c++) {
    most = v->wave[c] > most ? v->wave[c] : most;
  }
  for (int c = 0; c < h->wave_ready && c < VIEW_WAVE; c++) {
    int tall = 1 + v->wave[c] * TALL / most, x = 5 + 2 * c;

    if (c >= h->from && c <= h->to) {
      screen_box(x, MIDDLE - tall, 2, 2 * tall, 1);
    } else {
      shade(x, MIDDLE - tall, 2, 2 * tall); /* the drum's other slices */
    }
  }
  if (h->head < VIEW_WAVE) {
    int x = 5 + 2 * h->head;

    screen_box(x - 1, MIDDLE - TALL - 2, 4, 2 * TALL + 4, 0);
    screen_box(x, MIDDLE - TALL - 2, 2, 2 * TALL + 4, 1);
  }
  if (h->page >= 2) {
    return; /* it's below, larger */
  }
  if (h->sample_tempo && h->sample_tempo != 0xffff) {
    seconds(copy(beats(s, h), "  "), h->length);
  } else {
    seconds(s, h->length);
  }
  if (h->setup >> 4 & 3) {
    int n = 0;

    while (s[n]) {
      n++;
    }
    copy(s + n, (h->setup >> 4 & 3) == 1 ? "  HI" : "  LO");
  }
  screen_box(244 - width(s, 1), 19, width(s, 1) + 3, 8, 0);
  right(245, 20, s, 1, 1);
}

static void tenths(char *to, uint32_t n)
{
  copy(number(copy(number(to, n / 10, 1), "."), n % 10, 1), " S");
}

/* What's coming in, while record's held */
static void input(const view_head_t *h)
{
  static const uint8_t marks[] = { 12, 24, 36, 48 }; /* dB below the most */
  char s[24];
  int most = 84, level = h->level > most ? most : h->level, peak = h->peak > most ? most : h->peak;

  screen_text(5, 21, h->input & INPUT_LINE ? "LINE IN" : h->input & INPUT_INSIDE ? "INTERNAL" : "MIC", 2, 1);
  tenths(s, h->left);
  copy(s + (h->left > 99 ? 6 : 5), " LEFT");
  right(245, 21, s, 2, 1);
  outline(5, 36, 240, 15);
  screen_box(7, 38, level * 236 / most, 11, 1);
  if (peak) {
    screen_box(5 + peak * 236 / most, 38, 2, 11, 1);
  }
  for (unsigned i = 0; i < sizeof marks; i++) {
    int x = 7 + (most - marks[i] * 8 / 6) * 236 / most;

    screen_box(x, 51, 1, 3, 1);
    number(copy(s, "-"), marks[i], 1);
    centred(x, 56, s, 1, 1);
  }
  if (h->setup & 15) { /* where it starts by itself */
    int x = 7 + (most + (3 * (h->setup & 15) - 57) * 8 / 6) * 236 / most;

    for (int i = 0; i < 4; i++) {
      screen_box(x - i, 32 + 3 - i, 2 * i + 1, 1, 1);
    }
    screen_invert(x, 38, 1, 11);
  }
  if (h->input & INPUT_CLIPPED) {
    screen_box(170, 63, 75, 14, 1);
    centred(207, 65, "TOO LOUD", 2, 0);
  }
  if (h->input & INPUT_GOING) {
    tenths(copy(number(copy(s, "REC "), h->copy_to + 1u, 2), "  "), h->so_far);
    screen_text(5, 65, s, 2, 1);
  } else if (h->input & INPUT_WAITING) {
    number(copy(s, "READY FOR "), h->copy_to + 1u, 2);
    screen_text(5, 65, h->input & INPUT_PREPARING ? "GETTING READY" : s, 2, 1);
  }
}

static void tag(const view_head_t *h)
{
  const char *s = h->hold == HOLD_WRITE ? "WRITE" : h->editing ? "STEP EDIT"
                  : h->saved == VIEW_JUST_SAVED ? "SAVED" : 0;
  int x = 4;

  if (s) {
    screen_box(x, 18, width(s, 1) + 6, 9, 1);
    screen_text(x + 3, 20, s, 1, 0);
    x += width(s, 1) + 9;
  }
  if (h->muted >> h->slot & 1) {
    screen_box(x, 18, width("MUTED", 1) + 6, 9, 1);
    screen_text(x + 3, 20, "MUTED", 1, 0);
    x += width("MUTED", 1) + 9;
  }
  if (h->effect < 16) {
    screen_box(x, 18, width(effects[h->effect], 1) + 6, 9, 1);
    screen_text(x + 3, 20, effects[h->effect], 1, 0);
  }
}

/* What the knobs change while record's held: these two, or with FX the other */
static void record_settings(const view_head_t *h)
{
  static const char *const grades[4] = { "STD", "HI", "LO", "" };
  const int trigger = h->setup & 15, quality = h->setup >> 6 & 1;
  char s[8];

  screen_box(5 + quality * 122, 79, quality ? 56 : 117, 1, 1);
  screen_text(5, 82, "INPUT", 1, 1);
  screen_text(5, 89, h->input & INPUT_LINE ? "LINE" : h->input & INPUT_INSIDE ? "INT" : "MIC", 2, 1);
  screen_text(66, 82, "TRIGGER", 1, 1);
  if (trigger) {
    number(copy(s, "-"), (uint32_t)(57 - 3 * trigger), 1);
  } else {
    copy(s, "OFF");
  }
  screen_text(66, 89, s, 2, 1);
  screen_text(127, 82, "QUALITY", 1, 1);
  screen_text(127, 89, grades[h->setup >> 4 & 3], 2, 1);
}

static void settings(const view_head_t *h)
{
  const int second = h->page >= 2; /* the second four */

  for (int i = 0; i < 4; i++) {
    int x = 5 + i * 61;
    char s[16];

    if (i / 2 == (h->page & 1)) { /* the pair that the knobs change */
      screen_box(x, 79, 56, 1, 1);
    }
    screen_text(x, 82, !second ? names[i] : i == 0 ? "START" : i == 1 ? "END" : names[i + 2], 1, 1);
    if (second && i < 2) {
      seconds(s, h->start + (i ? h->length : 0));
    } else {
      value_text(h, second ? i + 2 : i, s);
    }
    screen_text(x, 89, s, 2, 1);
  }
}

static void steps(const view_head_t *h)
{
  for (int i = 0; i < 16; i++) {
    int x = 5 + i * 15 + i / 4, on = h->notes >> i & 1;

    outline(x, 104, 13, 16);
    if (on && h->same >> i & 1) {
      screen_box(x, 104, 13, 16, 1);
    } else if (on) {
      shade(x, 104, 13, 16);
    } else if (i % 4 == 0) {
      screen_box(x + 6, 111, 1, 2, 1); /* where the beats are */
    }
    if (h->effects >> i & 1) {
      screen_box(x + 1, 121, 11, 1, 1);
    }
    if (h->step == i) {
      screen_box(x, 100, 13, 3, 1);
      screen_invert(x + 3, 107, 7, 10);
    }
    if (h->hold == HOLD_STEP && h->held_step == i) {
      outline(x - 1, 103, 15, 18);
    }
  }
}

/* ---- what's shown over it all while a key's held, or a knob's turned ---- */

/* A large X, two dots thick */
static void cross(int x, int y, int ink)
{
  for (int i = 0; i < 17; i++) {
    screen_box(x + i * 3 / 2, y + i, 3, 1, ink);
    screen_box(x + 24 - i * 3 / 2, y + i, 3, 1, ink);
  }
}

static void sixteen(uint16_t full, uint16_t sounding, uint16_t muted, int chosen)
{
  for (int i = 0; i < 16; i++) {
    int x = 5 + i % 4 * 61, y = 20 + i / 4 * 26, on = full >> i & 1;
    char s[4];

    number(s, i + 1u, 2);
    if (i == chosen) {
      screen_box(x, y, 57, 23, 1);
    } else if (on) {
      outline(x, y, 57, 23);
    } else {
      screen_box(x, y + 22, 57, 1, 1);
    }
    screen_text(x + 6, y + 6, s, on || i == chosen ? 2 : 1, i != chosen);
    if (muted >> i & 1) {
      cross(x + 25, y + 3, i != chosen);
    } else if (sounding >> i & 1) {
      screen_box(x + 40, y + 6, 10, 10, i != chosen);
    }
  }
}

static void copy_where(const view_head_t *h)
{
  char s[16];

  if (h->copy_to >= 8 && h->copy_to < 16) { /* a slice can be chosen too */
    number(copy(s, "COPY TO "), h->copy_to + 1u, 1);
    screen_text(5, 26, s, 4, 1);
    if (h->copy_slice < 16) {
      number(copy(s, "SLICE "), h->copy_slice + 1u, 1);
      screen_text(5, 60, s, 4, 1);
    } else {
      screen_text(5, 60, "ALL OF IT", 4, 1);
      screen_text(5, 96, "OR PRESS A SLICE", 2, 1);
    }
  } else {
    sixteen(h->filled, 0, 0, h->copy_to < 8 ? h->copy_to : -1);
  }
}

static void which_effect(const view_head_t *h)
{
  for (int i = 0; i < 16; i++) {
    int x = 5 + i % 4 * 61, y = 20 + i / 4 * 26;
    char s[4];

    if (i == h->effect) {
      screen_box(x, y, 57, 23, 1);
    } else {
      outline(x, y, 57, 23);
    }
    number(s, i + 1u, 1);
    screen_text(x + 4, y + 4, s, 1, i != h->effect);
    screen_text(x + 4, y + 13, effects[i], 1, i != h->effect);
  }
}

static const char *const cuts[2] = { "AUTO", "EVEN" };
static const char *const changes[4] = { "AT END", "RESTART", "IN PLACE", "" };

/* With bpm held. On the left what's just been changed, or the tempo. On the right what the knobs change, two at a time, with a line beside them.
 * At the bottom the volume, one for each number, since those set it */
static void tempo(const view_head_t *h)
{
  static const char *const why[4] = { "PLAYS TO THE END FIRST", "THE NEW ONE FROM STEP 1", "THE NEW ONE FROM THE SAME STEP", "" };
  const char *const cut = cuts[h->ways & WAYS_EVEN], *const change = changes[h->ways >> 1 & 3];
  const int second = (h->ways & WAYS_SECOND) != 0;
  char s[12];

  switch (h->turned) {
  case VIEW_SLICES:
    screen_text(5, 28, cut, 8, 1);
    screen_text(5, 76, "SLICES", 2, 1);
    screen_text(5, 89, h->ways & WAYS_EVEN ? "DRUMS CUT INTO EQUAL PARTS" : "DRUMS CUT WHERE THE HITS ARE", 1, 1);
    break;
  case VIEW_CHANGE:
    screen_text(5, 34, change, width(change, 5) > 132 ? 4 : 5, 1);
    screen_text(5, 76, "NEXT PATTERN", 2, 1);
    screen_text(5, 89, why[h->ways >> 1 & 3], 1, 1);
    break;
  default:
    number(s, h->turned == VIEW_SWING ? h->swing : h->turned == VIEW_VOLUME ? h->volume + 1u : h->tempo, 1);
    screen_text(5, 22, s, 11, 1);
    screen_text(5, 81, h->turned == VIEW_SWING ? "SWING" : h->turned == VIEW_VOLUME ? "VOLUME" : "BPM", 2, 1);
  }
  screen_box(146, second ? 63 : 20, 3, second ? 30 : 39, 1);
  number(s, h->swing, 1);
  screen_text(153, 25, "SWING", 1, 1);
  right(245, 20, s, 2, 1);
  outline(153, 32, 92, 6);
  screen_box(155, 34, h->swing * 88 / 64, 2, 1);
  number(s, h->tempo, 1);
  screen_text(153, 46, "BPM", 1, 1);
  right(245, 41, s, 2, 1);
  outline(153, 53, 92, 6);
  screen_box(155, 55, h->tempo < 60 ? 0 : h->tempo > 240 ? 88 : (h->tempo - 60) * 88 / 180, 2, 1);
  screen_text(153, 68, "SLICES", 1, 1);
  right(245, 65, cut, 2, 1);
  screen_text(153, 84, "NEXT", 1, 1);
  right(245, 81, change, 2, 1);
  screen_text(5, 99, "VOLUME", 1, 1);
  number(s, h->volume + 1u, 1);
  right(245, 99, s, 1, 1);
  for (int i = 0; i < 16; i++) {
    const int x = 5 + i * 15 + i / 4;

    outline(x, 107, 13, 13);
    if (i <= h->volume) {
      screen_box(x, 107, 13, 13, 1);
    }
  }
}

/* For a drum: how it's cut on top, and into how many underneath */
static void chops(const view_head_t *h)
{
  const int n = h->chops & 31, even = (h->chops & CHOPS_ARE_EVEN) != 0;
  char s[24];

  number(copy(s, "CHOPS OF SOUND "), h->slot + 1u, 1);
  screen_text(5, 21, s, 1, 1);
  for (int i = 0; i < 2; i++) {
    const int x = 2 + i * 68, on = i == even;

    if (on) {
      screen_box(x, 29, 66, 18, 1);
    } else {
      outline(x, 29, 66, 18);
    }
    centred(x + 33, 33, cuts[i], 2, !on);
  }
  number(s, (uint32_t)n, 1);
  screen_text(5, 55, s, 9, 1);
  screen_text(84, 90, n == 1 ? "CHOP" : "CHOPS", 2, 1);
  for (int i = 0; i < 16; i++) { /* the keys that have one */
    if (i < n) {
      screen_box(2 + i * 134 / 16, 105, 7, 5, 1);
    } else {
      screen_box(2 + i * 134 / 16, 109, 7, 1, 1);
    }
  }
  screen_text(5, 114, h->chops & CHOPS_MIXED ? "SEPARATE SOUNDS: LEFT AS IS" : !(h->filled >> h->slot & 1) ? "FOR WHAT IS PUT HERE NEXT" : even ? "EQUAL PARTS" : "WHERE THE HITS ARE", 1, 1);
}

static void scales_of(const view_head_t *h)
{
  static const char *const scales[] = { "NATURAL MINOR", "MAJOR", "MINOR PENTATONIC", "MAJOR PENTATONIC", "CHROMATIC" };
  char s[24];

  number(copy(s, "SCALE OF SOUND "), h->slot + 1u, 1);
  screen_text(5, 21, s, 1, 1);
  for (int i = 0; i < 5; i++) {
    const int y = 29 + i * 18, on = i == h->scale;

    if (on) {
      screen_box(2, y, 134, 16, 1);
    }
    screen_text(5, y + 3, scales[i], 2, !on);
  }
}

/* With sound and bpm held, or bpm pressed with sound held: what the knobs set on the left, and all about it on the right */
static void about(const view_head_t *h)
{
  char s[20];

  h->slot < 8 ? scales_of(h) : chops(h);
  screen_box(141, 21, 1, 98, 1);
  screen_text(147, 21, "ITS BPM", 1, 1);
  if (h->sample_tempo && h->sample_tempo != 0xffff) {
    number(copy(number(s, h->sample_tempo / 10u, 1), "."), h->sample_tempo % 10u, 1);
    screen_text(147, 29, s, 5, 1);
  } else {
    screen_text(147, 33, h->sample_tempo ? "LISTENING" : "NO BEAT", 2, 1);
  }
  screen_text(147, 60, "LENGTH", 1, 1);
  seconds(s, h->length);
  screen_text(147, 68, s, 2, 1);
  screen_text(200, 60, "ROOM LEFT", 1, 1);
  tenths(s, h->left);
  screen_text(200, 68, s, 2, 1);
  screen_text(147, 86, "BATTERY", 1, 1);
  copy(number(s, (uint32_t)battery(h->volts), 1), "%");
  screen_text(147, 94, s, 3, 1);
  copy(number(copy(number(s, h->volts / 50, 1), "."), h->volts % 50 * 2, 2), "V");
  screen_text(200, 99, s, 2, 1);
}

/* With sound and FX held: which are muted, and in the corner what that does, for the left knob */
static void mutes(const view_head_t *h)
{
  static const char *const ways[] = { "AUDIO", "TRIGGER" };
  char s[4];

  for (int i = 0; i < 16; i++) {
    const int x = 2 + i % 4 * 62, y = 20 + i / 4 * 21, on = i == h->slot, full = h->filled >> i & 1;

    number(s, i + 1u, 1);
    if (on) {
      screen_box(x, y, 60, 19, 1);
    } else if (full) {
      outline(x, y, 60, 19);
    } else {
      screen_box(x, y + 18, 60, 1, 1);
    }
    if (h->muted >> i & 1) {
      screen_text(x + 5, y + 5, s, 2, !on);
      screen_text(x + 27, y + 7, "MUTED", 1, !on);
      for (int k = 0; k < 9; k++) {
        screen_box(x + 48 + k, y + 5 + k, 2, 1, !on);
        screen_box(x + 56 - k, y + 5 + k, 2, 1, !on);
      }
    } else {
      centred(x + 30, y + (full ? 5 : 7), s, full ? 2 : 1, !on);
    }
    if (h->sounding >> i & 1 && !(h->muted >> i & 1)) {
      screen_box(x + 48, y + 5, 9, 9, !on);
    }
  }
  for (int i = 0; i < 2; i++) {
    const int x = 2 + i * 62, on = i == h->muting;

    if (on) {
      screen_box(x, 106, 60, 15, 1);
    } else {
      outline(x, 106, 60, 15);
    }
    centred(x + 30, 109, ways[i], 2, !on);
  }
  screen_text(130, 111, h->muting ? "MUTED SOUNDS STOP AND WAIT" : "MUTED SOUNDS RUN ON UNHEARD", 1, 1);
}

static void knob_turned(const view_head_t *h)
{
  int which = h->turned - 1, v = value_of(h, which), most = which == 0 ? 240 : 63;
  char s[8], said[24];

  if (which == 0) {
    v = (v - 13) * 10 + h->fine + 120;
    if (h->ways & WAYS_FOLLOWS && (!h->sample_tempo || h->sample_tempo == 0xffff)) {
      screen_text(5, 45, !h->sample_tempo ? "NO BEAT FOUND" : h->playing ? "STOP TO FIND ITS BPM" : "FINDING ITS BPM", 2, 1);
    } else if (h->sample_tempo) { /* what this makes of it */
      beats(said, h);
      screen_text(5, 45, said, 2, 1);
    }
  }

  screen_text(5, 24, names[which], 3, 1);
  value_text(h, which, s);
  right(245, 22, s, 7, 1);
  if (which >= 4) { /* what it's for, since a drum's mode is for all its slices, and its direction for one */
    if (h->slot >= 8) {
      number(copy(said, which == 4 ? "ALL SLICES OF SOUND " : "SLICE "), which == 4 ? h->slot + 1u : h->key + 1u, 1);
      screen_text(5, 65, said, 2, 1);
    }
    return;
  }
  outline(5, 62, 240, 12);
  if (which == 0 || (which == 2 && v != 63)) { /* from the middle, either way */
    int middle = which == 0 ? 120 : 32, x = 7 + (v > most ? most : v) * 236 / most, m = 7 + middle * 236 / most;

    screen_box(x < m ? x : m, 64, (x < m ? m - x : x - m) + 2, 8, 1);
  } else if (which != 2) {
    screen_box(7, 64, v * 236 / most, 8, 1);
  }
}

static void step_held(const view_head_t *h)
{
  char s[12];
  int note = h->held_note, times = note >> 4;

  number(copy(s, "STEP "), h->held_step + 1u, 1);
  screen_text(5, 24, s, 3, 1);
  if (!note) {
    screen_text(5, 50, "EMPTY", 3, 1);
    return;
  }
  screen_text(100, 24, h->slot < 8 ? "NOTE" : "SLICE", 1, 1);
  number(s, (note & 15) + 1u, 1);
  screen_text(100, 34, s, 7, 1);
  screen_text(172, 24, h->held_sized ? "LENGTH" : "TIMES", 1, 1);
  if (!h->held_sized) {
    number(s, (uint32_t)(times ? times : 1), 1);
    screen_text(172, 34, s, 7, 1);
  } else if (!h->held_length) {
    screen_text(172, 34, "ALL", 6, 1);
  } else {
    number(copy(number(s, h->held_length / 10u, 1), "."), h->held_length % 10u, 1);
    screen_text(172, 34, s, h->held_length < 100 ? 6 : 4, 1);
  }
}

static void set_clock(const view_head_t *h)
{
  char s[20];
  uint32_t hours = h->clock / 60u;

  if (h->clock == 0xffff) {
    screen_text(5, 40, "THE CLOCK IS NOT GOING", 2, 1);
    return;
  }
  number(copy(number(s, hours % 12 ? hours % 12 : 12, 1), ":"), h->clock % 60u, 2);
  screen_text(5, 34, s, 9, 1);
  screen_text(200, 66, hours < 12 ? "AM" : "PM", 3, 1);
  screen_text(5, 96, "TURN THE KNOBS TO SET THE CLOCK", 1, 1);
  screen_text(5, 106, "THEN PRESS ANY KEY", 1, 1);
}

/* As in backup.h */
static void sending(const view_head_t *h)
{
  static const char *const modes[] = { "", "SEND BACKUP", "SEND TO STOCK", "LOAD BACKUP" };
  static const char *const ends[] = { "DONE", "BAD SIGNAL", "NO ROOM", "CHIP TROUBLE", "TOO LONG", "STOPPED" };
  static const char *const why[] = { "PRESS ANY KEY", "NOT ALL OF IT CAME - TRY IT LOUDER OR SOFTER", "THERE ARE MORE SOUNDS THAN WILL FIT", "IT COULD NOT BE READ OR WRITTEN",
                                     "STOCK HAS NO ROOM FOR SOUNDS THIS LONG", "PRESS ANY KEY" };
  char s[12];

  screen_text(5, 22, modes[h->copy_to & 3], 3, 1);
  if (h->copy_slice >= 3 && h->copy_slice < 9) {
    screen_text(5, 52, ends[h->copy_slice - 3], 5, 1);
    screen_text(5, 92, why[h->copy_slice - 3], 1, 1);
    return;
  }
  if (h->copy_slice == 0) {
    screen_text(5, 52, "WAITING", 5, 1);
    screen_text(5, 92, "PLAY THE BACKUP INTO LINE IN NOW", 1, 1);
  } else if (h->copy_to == 3) {
    number(s, h->level, 1);
    screen_text(screen_text(5, 48, s, 7, 1), 76, "PERCENT", 1, 1);
  } else {
    number(copy(number(s, h->left / 60u, 1), ":"), h->left % 60u, 2);
    screen_text(5, 48, s, 7, 1);
    screen_text(150, 76, "LEFT", 1, 1);
  }
  outline(5, 100, 240, 12);
  screen_box(7, 102, h->level * 236 / 100, 8, 1);
  screen_text(5, 116, "ANY KEY STOPS IT", 1, 1);
}

void view_draw(const view_t *v)
{
  static const char *const troubles[] = { "", "NO SOUNDS FOUND", "NO AUDIO CHIP", "COULD NOT SAVE" };
  static const char *const messages[] = { "", "DELETED", "COPIED", "NOTHING COPIED", "CLEARED",
    "SY0 NO SYNC", "SY1 SEND", "SY2 FOLLOW", "SY3 FOLLOW SEND", "SY4 FOLLOW", "SY5 FOLLOW SEND", "MIC", "LINE IN", "ANY INPUT", "INPUT AUTO", "STOP TO SAVE", "CUT SHORT", "NOTHING IN LINE OUT", "MUTED", "NOT MUTED", "STEP COPIED" };
  const view_head_t *h = &v->head;

  screen_clear();
  bar(h);
  if (h->hold == HOLD_BACKUP) {
    sending(h);
    return;
  }
  if (h->hold == HOLD_DESK) {
    screen_text(5, 30, "COMPUTER", 7, 1);
    screen_text(5, 76, "READING THE SOUNDS AND PATTERNS", 2, 1);
    screen_text(5, 94, "PRESS ANY KEY TO STOP IT", 2, 1);
    return;
  }
  if (h->hold == HOLD_COPY) {
    copy_where(h);
    return;
  }
  if (h->hold == HOLD_FX) {
    which_effect(h);
    return;
  }
  if (h->hold == HOLD_INFO) {
    about(h);
    return;
  }
  if (h->hold == HOLD_ASLEEP) {
    screen_text(5, 34, "ASLEEP", 9, 1);
    screen_text(5, 92, "PRESS ANY KEY ON THE PO", 2, 1);
    return;
  }
  if (h->hold == HOLD_CLOCK) {
    set_clock(h);
    return;
  }
  if (h->hold == HOLD_MUTE) {
    mutes(h);
    return;
  }
  if (h->hold == HOLD_SOUND && !h->turned && (!h->message || h->message >= VIEW_MUTED)) {
    sixteen(h->filled, h->sounding, h->muted, h->slot);
    return;
  }
  if (h->hold == HOLD_PATTERN && !h->message) {
    sixteen(h->used, 0, 0, h->pattern);
    return;
  }
  if (h->hold == HOLD_BPM) {
    tempo(h);
    return;
  }
  if (h->hold == HOLD_RECORD) {
    input(h);
  } else if (h->hold == HOLD_STEP) {
    if (!h->message) { /* which goes there */
      step_held(h);
    }
  } else if (h->turned >= 1 && h->turned <= 6) {
    knob_turned(h);
  } else {
    wave(v);
    tag(h);
  }
  if (h->trouble && h->trouble < 4) {
    screen_box(20, 34, 210, 28, 1);
    centred(125, 41, troubles[h->trouble], 3, 0);
  } else if (h->message && h->message < sizeof messages / sizeof *messages) {
    screen_box(20, 34, 210, 28, 1);
    centred(125, 41, messages[h->message], 3, 0);
  }
  if (h->hold == HOLD_RECORD) {
    record_settings(h);
  } else {
    settings(h);
  }
  steps(h);
}
