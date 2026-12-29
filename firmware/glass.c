/* The stock screen's own words and pictures, from its guide and from films of one: see ../chip/SCREEN.md for what
 * was measured. Where this firmware has something stock doesn't, it's said the same way: a word of three letters as it's first
 * touched, then its value, with the bar for how far along it is. There's no point on the glass, so where there are tenths
 * they're the last digit. */
#include "glass.h"
#include "backup.h"
#include "hw.h"

enum {
  ONE = CELL(0, 1), AM = CELL(0, 0), PM = CELL(0, 28),
  HIPHOP = CELL(3, 17), DISCO = CELL(3, 15), TENCHO = CELL(2, 17),
  LETTER_K = CELL(3, 12), LETTER_DOT = CELL(2, 29), LETTER_O = CELL(3, 29), LETTER_BANG = CELL(3, 25),
  RECORDING = CELL(3, 3), PLAYING = CELL(3, 2), IN = CELL(1, 22), OUT = CELL(3, 31),
  NEEDLE_LEFT = CELL(1, 13), NEEDLE_UP = CELL(2, 13), NEEDLE_RIGHT = CELL(3, 13),
  WINNER_LEFT = CELL(0, 12), WINNER_RIGHT = CELL(1, 2), BOXER = CELL(1, 12), KICKER = CELL(1, 25), GLOVE = CELL(2, 25),
  DOWN_LEFT = CELL(0, 22), DOWN_RIGHT = CELL(2, 31),
  CHEER_LEFT = CELL(0, 13), CHEER_RIGHT = CELL(2, 2), CHEER_RIGHT_2 = CELL(2, 3),
  OH_O = CELL(0, 17), OH_H = CELL(0, 15), SPIRAL = CELL(1, 17), GROUND = CELL(0, 29), DUST = CELL(0, 25), SLIDE = CELL(1, 31),
  CROWD = CELL(2, 12), FACE = CELL(1, 29), HAND = CELL(1, 3), FIST = CELL(0, 2), BIRD = CELL(0, 31), FACE_RIGHT = CELL(1, 30),
  QUERY = CELL(3, 30), BUBBLE = CELL(2, 30), ARROW = CELL(0, 30),
};

static const uint8_t digits[3][7] = { /* top, upper right, lower right, bottom, lower left, upper left, middle */
  { CELL(3, 24), CELL(2, 24), CELL(1, 24), CELL(0, 24), CELL(1, 1), CELL(3, 1), CELL(2, 1) },
  { CELL(3, 26), CELL(2, 26), CELL(1, 26), CELL(0, 26), CELL(1, 0), CELL(3, 0), CELL(2, 0) },
  { CELL(3, 27), CELL(2, 27), CELL(1, 27), CELL(0, 27), CELL(1, 28), CELL(3, 28), CELL(2, 28) },
};
#define BARS 37
static const uint8_t bars[BARS] = {
  CELL(2, 22), CELL(3, 22), CELL(3, 23), CELL(2, 23), CELL(1, 23), CELL(0, 23), CELL(1, 34), CELL(2, 34), CELL(3, 34), CELL(3, 35),
  CELL(2, 35), CELL(1, 35), CELL(0, 35), CELL(0, 36), CELL(1, 36), CELL(2, 36), CELL(3, 36), CELL(3, 37), CELL(2, 37), CELL(1, 37),
  CELL(0, 37), CELL(0, 21), CELL(1, 21), CELL(2, 21), CELL(3, 21), CELL(3, 39), CELL(2, 39), CELL(1, 39), CELL(0, 39), CELL(0, 38),
  CELL(1, 38), CELL(2, 38), CELL(3, 38), CELL(3, 32), CELL(2, 32), CELL(1, 32), CELL(0, 32),
};
#define MIDDLE 18

static struct {
  uint32_t turned_at, page_at, tempo_at, record_at, loud_at, scene_at, tempo_first, about_at; /* when each last changed */
  uint32_t hits, seed;
  uint16_t setup, trim_from, trim_to;
  uint8_t turned, page, swing, volume, tempo, input, note, length, tempo_what, record_what, step_what, trim_what;
  uint8_t step, scene, steps;     /* of a knockout */
  uint8_t left, right, bar, begun, about, ways;
} was GAP_1;
enum { NO_SCENE, LEFT_WINS, RIGHT_WINS };

static glass_t *to;

static void light(int cell)
{
  to->on[cell >> 6][(cell & 63) >> 5] |= 1UL << (cell & 31);
}

static uint8_t shape(char c)
{
  static const uint8_t numbers[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
  static const char letters[] = "-AbCcdEFGHhIiJLnOoPrStUuy";
  static const uint8_t shapes[] = { 0x40, 0x77, 0x7c, 0x39, 0x58, 0x5e, 0x79, 0x71, 0x3d, 0x76, 0x74, 0x06, 0x04, 0x1e, 0x38, 0x54, 0x3f, 0x5c, 0x73, 0x50,
                                    0x6d, 0x78, 0x3e, 0x1c, 0x6e };

  _Static_assert(sizeof letters - 1 == sizeof shapes, "one each");
  if (c >= '0' && c <= '9') {
    return numbers[c - '0'];
  }
  for (int i = 0; letters[i]; i++) {
    if (letters[i] == c) {
      return shapes[i];
    }
  }
  return 0;
}

static void put(int digit, int segments)
{
  for (int s = 0; s < 7; s++) {
    if (segments >> s & 1) {
      light(digits[digit][s]);
    }
  }
}

static void word(const char *s) /* three letters */
{
  for (int i = 0; i < 3 && s[i]; i++) {
    put(i, shape(s[i]));
  }
}

/* Up to 1999, in the last places, with this many digits at least */
static void number(uint32_t n, int least)
{
  for (int i = 2; i >= 0 && (n || least > 0); i--, least--, n /= 10) {
    put(i, shape((char)('0' + n % 10)));
  }
  if (n) {
    light(ONE);
  }
}

static void lettered(char c, uint32_t n)
{
  put(0, shape(c));
  number(n, 1);
}

/* Tenths, up to 19.9 either way. Minus 10 and more shares the first digit with its 1 */
static void tenths(int t)
{
  uint32_t n = (uint32_t)(t < 0 ? -t : t);

  number(n, 2);
  if (t < 0) {
    put(0, 0x40);
  }
}

static void bar(int from, int upto) /* from 0 */
{
  for (int i = from < 0 ? 0 : from; i <= upto && i < BARS; i++) {
    light(bars[i]);
  }
}

static void along(int n, int most)
{
  bar(0, n * (BARS - 1) / most);
}

static void either_way(int n, int most) /* from the middle */
{
  int by = n * MIDDLE / most;

  bar(by < 0 ? MIDDLE + by : MIDDLE, by < 0 ? MIDDLE : MIDDLE + by);
}

static void time_of(uint32_t minutes)
{
  const uint32_t hours = minutes / 60, twelve = hours % 12 ? hours % 12 : 12;

  number(twelve * 100 + minutes % 60, 3);
  light(hours < 12 ? AM : PM);
}

static const char effects[16][4] = { "L16", "L12", "L32", "L48", "uni", "uno", "ocu", "ocd", "St8", "St6", "Scr", "ScF", "6-8", "rtr", "rEu", "no " };

/* 1-6: a word first, then what it's being turned to */
static void turned(const view_head_t *h, uint32_t ms)
{
  static const char names[6][4] = { "Ptc", "UoL", "FLt", "rES", "PLy", "dir" };
  const int which = h->turned - 1, value = ms - was.turned_at > 450;

  if (!value && which < 6) {
    word(names[which]);
  }
  switch (which) {
  case 0:
    if (value && h->ways & WAYS_FOLLOWS) {
      word("Snc");
    } else if (value) {
      tenths((h->pitch - 13) * 10 + h->fine);
    }
    either_way((h->pitch - 13) * 10 + h->fine, 120);
    break;
  case 1:
    if (value) {
      number(h->loudness, 1);
    }
    along(h->loudness, 63);
    break;
  case 2: /* low-pass from the left, high-pass from the right */
    if (value) {
      h->filter == 63 ? word("oFF") : lettered(h->filter < 32 ? 'L' : 'H', h->filter < 32 ? 32u - h->filter : h->filter - 31u);
    }
    either_way(h->filter == 63 ? 0 : h->filter < 32 ? h->filter - 32 : h->filter - 31, 31);
    break;
  case 3:
    if (value) {
      number(h->resonance, 1);
    }
    along(h->resonance, 63);
    break;
  case 4:
    if (value) {
      word(h->gate ? "GAt" : "trG");
    }
    break;
  case 5:
    if (value) {
      word(h->back ? "rEu" : "For");
    }
  }
}

/* As long as record's held, or going on */
static void record(const view_head_t *h, uint32_t ms)
{
  static const char grades[4][4] = { "Std", "HI ", "Lo ", "" };
  const int trigger = h->setup & 15;

  light(IN);
  light(bars[0]);
  bar(1, h->level > 84 ? BARS - 1 : h->level * (BARS - 1) / 84);
  if (h->input & INPUT_GOING || ms & 256) {
    light(RECORDING);
  }
  if (h->input & INPUT_CLIPPED) {
    word("CLP");
  } else if (h->input & INPUT_PREPARING) {
    word("---");
  } else if (was.record_what && ms - was.record_at < 1200) { /* what a knob's just changed */
    switch (was.record_what) {
    case 1:
      word(h->input & INPUT_LINE ? "LIn" : h->input & INPUT_INSIDE ? "Int" : "nic");
      break;
    case 2:
      trigger ? tenths(-(57 - 3 * trigger)) : word("oFF");
      break;
    default:
      word(grades[h->setup >> 4 & 3]);
    }
  } else if (h->input & INPUT_WAITING) {
    word("rEc");
  } else { /* seconds there's room for */
    number(h->left / 10u, 1);
  }
}

static void backing_up(const view_head_t *h, uint32_t ms)
{
  light(h->copy_to == BACKUP_RECEIVE ? IN : OUT);
  if (h->copy_slice == BACKUP_WAITING) {
    if (ms & 512) {
      word("rcu");
    }
  } else if (h->copy_slice < BACKUP_DONE) {
    number(h->level, 1);
    along(h->level, 100);
  } else {
    word(h->copy_slice == BACKUP_DONE ? "End" : h->copy_slice == BACKUP_DONE + 5 ? "StP" : "Err");
  }
}

/* What the digits and the bar say. 0 if there's nothing special to, so the bar can be how loud it is */
static int says(const view_head_t *h, const moment_t *m)
{
  static const char messages[][4] = { "", "dEL", "CPy", "no ", "cLr", "Sy0", "Sy1", "Sy2", "Sy3", "Sy4", "Sy5", "nic", "LIn", "ALL", "Aut", "StP", "Cut", "no ", "oFF", "on ", "CPy" };
  static const char pages[4][4] = { "ton", "FLt", "tri", "PLy" };
  const uint32_t ms = m->ms;

  if (h->hold == HOLD_RECORD && !h->message) {
    record(h, ms);
    return 1;
  }
  if (h->trouble && ms & 1024) {
    word("Er ");
    put(2, shape((char)('0' + h->trouble)));
    return 0;
  }
  if (h->message && h->message < sizeof messages / sizeof messages[0]) {
    word(messages[h->message]);
    return 0;
  }
  if (h->hold == HOLD_DESK) { /* reading it to a computer */
    word("CoP");
    return 0;
  }
  if (h->hold == HOLD_COPY) {
    if (h->copy_to >= 16) {
      word("CPy");
    } else if (h->copy_slice < 16) {
      put(0, shape((char)('0' + (h->copy_to + 1) % 10)));
      if (h->copy_to >= 9) {
        light(ONE);
      }
      number(h->copy_slice + 1u, 2);
    } else {
      number(h->copy_to + 1u, 1);
    }
    return 0;
  }
  if (h->turned >= 1 && h->turned <= 6) {
    turned(h, ms);
    return 1;
  }
  if (h->hold == HOLD_INFO && h->turned == VIEW_SCALE) {
    static const char scales[8][4] = { "nin", "nAJ", "ni5", "nA5", "Chr" };

    word(scales[h->scale & 7]);
    return 0;
  }
  if (h->hold == HOLD_INFO && h->turned == VIEW_CHOPS) { /* A for auto or E for even, and how many */
    put(0, shape(h->chops & CHOPS_ARE_EVEN ? 'E' : 'A'));
    number(h->chops & 31u, 1);
    return 0;
  }
  if (h->hold == HOLD_INFO) {
    if (h->info == 1 && h->sample_tempo && h->sample_tempo != 0xffff) {
      uint32_t bpm = (h->sample_tempo + 5u) / 10;

      number(bpm, 1);
      light(bpm < 100 ? HIPHOP : bpm < 130 ? DISCO : TENCHO);
    } else if (h->info == 1) {
      word("---");
    } else {
      static const char names[3][4] = { "bAt", "SEc", "ULt" };
      const int charge = battery(h->volts);

      if (ms - was.about_at < 450) {
        word(names[(h->info - 2) % 3]);
      } else {
        number(h->info == 2 ? (uint32_t)charge : h->info == 3 ? h->left / 10u : h->volts * 2u, 1);
      }
      if (h->info == 2) {
        light(bars[0]);
        light(bars[BARS - 1]);
        along(charge, 100);
        return 1;
      }
    }
    return 0;
  }
  if (h->hold == HOLD_SOUND) { /* its number, then the slice's. The bar has each of the sixteen that can be heard */
    put(0, shape((char)('0' + (h->slot + 1) % 10)));
    if (h->slot >= 9) {
      light(ONE);
    }
    if (h->muted >> h->slot & 1) {
      put(1, 0x40);
      put(2, 0x40);
    } else if (h->slot >= 8) {
      number(h->key + 1u, 2);
    }
    for (int k = 0; k < 16; k++) {
      if (h->filled >> k & 1 && !(h->muted >> k & 1)) {
        light(bars[3 + 2 * k]);
      }
    }
    return 1;
  }
  if (h->hold == HOLD_FX && h->effect < 16) {
    word(effects[h->effect]);
    return 0;
  }
  if (h->hold == HOLD_STEP) { /* its note or slice, until something else about it's changed */
    if (!h->held_note) {
      word("---");
    } else if (was.step_what && h->held_sized) {
      h->held_length ? tenths(h->held_length) : word("ALL");
    } else if (was.step_what) {
      lettered('r', h->held_note >> 4 ? h->held_note >> 4 : 1u);
    } else {
      lettered('n', (h->held_note & 15u) + 1);
    }
    return 0;
  }
  if (h->hold == HOLD_MUTE) { /* what muting does, and in the bar what isn't */
    word(h->muting ? "trG" : "Aud");
    for (int k = 0; k < 16; k++) {
      if (h->filled >> k & 1 && !(h->muted >> k & 1)) {
        light(bars[3 + 2 * k]);
      }
    }
    return 1;
  }
  if (h->hold == HOLD_BPM) {
    static const char what[4][4] = { "SuG", "UoL", "SLi", "nPt" }, cuts[2][4] = { "Aut", "Eun" }, changes[4][4] = { "End", "rSt", "PLc" };

    if (was.tempo_what && ms - was.tempo_at < 1200) {
      if (ms - was.tempo_first < 450) {
        word(what[was.tempo_what - 1]);
      } else if (was.tempo_what >= 3) {
        word(was.tempo_what == 3 ? cuts[h->ways & WAYS_EVEN] : changes[h->ways >> 1 & 3]);
      } else {
        number(was.tempo_what == 1 ? h->swing : h->volume + 1u, 1);
      }
      if (was.tempo_what >= 3) {
        return 0;
      }
      was.tempo_what == 1 ? along(h->swing, 64) : along(h->volume, 15);
      return 1;
    }
    number(h->tempo, 1);
    light(h->tempo < 100 ? HIPHOP : h->tempo < 130 ? DISCO : TENCHO);
    return 0;
  }
  if (h->page != 0xff && was.page_at && ms - was.page_at < 700) {
    word(pages[h->page & 3]);
    return 0;
  }
  if (h->page == 2 && was.trim_what && ms - was.record_at < 1200) { /* hundredths of a second, or tenths from ten on */
    uint32_t at = (h->start + (was.trim_what == 2 ? h->length : 0)) / 235;

    at < 1000 ? number(at, 3) : number(at / 10, 1);
    light(bars[0]);
    light(bars[BARS - 1]);
    bar(h->from * (BARS - 1) / (VIEW_WAVE - 1), h->to * (BARS - 1) / (VIEW_WAVE - 1));
    return 1;
  }
  if (h->playing || h->hold == HOLD_PATTERN) {
    put(0, shape('P'));
    number(h->pattern + 1u, 2);
    return 0;
  }
  if (h->clock != 0xffff && (!m->setting_clock || ms % 1000 < 700)) {
    time_of(h->clock);
  }
  return 0;
}

/* What's been touched since last time, so that its word can come before its value */
static void notice(const view_head_t *h, uint32_t ms)
{
#define SEEN(what, now, then) if (was.what != (now)) { was.what = (now); then; }
  if (!was.begun) {
    was.begun = 1;
    was.page = h->page, was.swing = h->swing, was.volume = h->volume, was.tempo = h->tempo;
    was.seed = 0x1234567;
  }
  SEEN(turned, h->turned, was.turned_at = ms)
  SEEN(about, h->info, was.about_at = ms)
  SEEN(page, h->page, was.page_at = (ms - 1) | 1; was.trim_what = 0)
  if (h->hold == HOLD_BPM) {
#define FIRST(n) was.tempo_first = was.tempo_what == n && ms - was.tempo_at < 1200 ? was.tempo_first : ms; was.tempo_what = n; was.tempo_at = ms
    SEEN(swing, h->swing, FIRST(1))
    SEEN(volume, h->volume, FIRST(2))
#undef FIRST
    SEEN(tempo, h->tempo, was.tempo_what = 0)
    if ((was.ways ^ h->ways) & (WAYS_EVEN | 3 * WAYS_CHANGE)) {
      const uint8_t n = (was.ways ^ h->ways) & WAYS_EVEN ? 3 : 4;

      was.tempo_first = was.tempo_what == n && ms - was.tempo_at < 1200 ? was.tempo_first : ms;
      was.tempo_what = n;
      was.tempo_at = ms;
    }
  } else {
    was.tempo_what = 0;
    was.swing = h->swing, was.volume = h->volume, was.tempo = h->tempo;
  }
  was.ways = h->ways;
  if (h->hold == HOLD_RECORD) {
    const uint8_t input = h->input & (INPUT_LINE | INPUT_INSIDE);

    if (was.record_what == 0xff) { /* only just */
      was.record_what = 0;
      was.input = input;
      was.setup = h->setup;
    }
    if (input != was.input || h->setup != was.setup) {
      const uint8_t differs = (uint8_t)(h->setup ^ was.setup);

      was.record_what = input != was.input ? 1 : differs & 15 ? 2 : 3;
      was.record_at = ms;
      was.input = input;
      was.setup = h->setup;
    }
  } else {
    was.record_what = 0xff;
    if (h->page == 2) {
      const uint16_t from = (uint16_t)(h->start / 235), end = (uint16_t)((h->start + h->length) / 235);

      if (was.setup == 0x100 + h->slot * 16 + h->key) { /* or it's only another sound */
        SEEN(trim_from, from, was.trim_what = 1; was.record_at = ms)
        else SEEN(trim_to, end, was.trim_what = 2; was.record_at = ms)
      } else {
        was.trim_what = 0;
        was.setup = (uint16_t)(0x100 + h->slot * 16 + h->key);
      }
      was.trim_from = from, was.trim_to = end;
    } else {
      was.setup = 0;
    }
  }
  if (h->hold == HOLD_STEP) {
    const uint8_t length = h->held_sized ? h->held_length : h->held_note >> 4;

    if (was.step_what == 0xff) {
      was.step_what = 0;
      was.note = h->held_note & 15;
      was.length = length;
    }
    SEEN(note, h->held_note & 15, was.step_what = 0)
    SEEN(length, length, was.step_what = 1)
  } else {
    was.step_what = 0xff;
  }
#undef SEEN
}

/* The fight, as stock has it */
static void boxers(const view_head_t *h, const moment_t *m)
{
  const uint32_t ms = m->ms;
  const int step = h->step;

  if (!h->playing || step >= 16) { /* it's over: they cheer, in turn, every two seconds */
    const uint32_t t = ms % 2000;

    was.scene = NO_SCENE;
    was.bar = 0;
    light(WINNER_LEFT);
    light(WINNER_RIGHT);
    light(LETTER_K), light(LETTER_DOT), light(LETTER_O), light(LETTER_BANG);
    if (!h->playing && (t < 170 || (t >= 270 && t < 430))) {
      light(CHEER_LEFT);
    } else if (!h->playing && ((t >= 500 && t < 670) || (t >= 740 && t < 900))) {
      light(CHEER_RIGHT);
      light(CHEER_RIGHT_2);
    }
    return;
  }
  if (step != was.step) {
    was.bar = (uint8_t)(was.bar + (step < was.step));
    was.step = (uint8_t)step;
    was.scene_at = ms;
    if (was.scene) {
      was.steps++;
      if (was.steps >= (was.scene == LEFT_WINS ? 10 : 6)) {
        was.scene = NO_SCENE;
        was.steps = 0;
      }
    } else if (m->hits != was.hits) { /* some hits knock one of them out */
      was.seed = was.seed * 1103515245u + 12345u + m->hits;
      was.steps = (uint8_t)(was.steps < 255 ? was.steps + 1 : 255);
      if (was.steps > 12 && (was.seed >> 16 & 15) == 0) {
        was.scene = was.seed >> 20 & 1 ? LEFT_WINS : RIGHT_WINS;
        was.steps = 0;
      }
    }
    was.hits = m->hits;
  }
  /* the word: a letter a step, then all of it, a blink, and on to the end of the bar */
  if (step == 0 || step == 4 || step == 5 || step > 6) light(LETTER_K);
  if (step == 1 || step == 4 || step == 5 || step > 6) light(LETTER_DOT);
  if (step == 2 || step == 4 || step == 5 || step > 6) light(LETTER_O);
  if (step == 3 || step == 4 || step == 5 || step > 6) light(LETTER_BANG);
  /* the metronome's needle */
  light((step & 3) == 3 ? NEEDLE_UP : step & 4 ? NEEDLE_RIGHT : NEEDLE_LEFT);
  if (was.scene == LEFT_WINS) {
    const uint32_t t = ms - was.scene_at;

    light(WINNER_LEFT);
    if (was.steps > 1 || (was.steps == 0 && t > 60)) {
      light(DOWN_LEFT);
    }
    if (was.steps == 0 || was.steps == 4 || was.steps == 5 || was.steps == 9) {
      light(CHEER_LEFT);
    }
    if (was.steps >= 3 && was.steps < 6) {
      light(OH_O);
      light(OH_H);
    }
    if (was.steps == 4 || was.steps == 6 || was.steps == 8 || (was.steps == 5 && t < 60)) {
      light(SPIRAL);
    }
  } else if (was.scene == RIGHT_WINS) {
    light(WINNER_RIGHT);
    if (was.steps) {
      light(DOWN_RIGHT);
    }
    if (was.steps == 1) {
      light(SLIDE);
      light(GROUND);
    }
    if (was.steps == 0 || was.steps == 2 || was.steps == 3) {
      light(CHEER_RIGHT);
      light(CHEER_RIGHT_2);
    }
  } else {
    light(BOXER);
    light(KICKER);
    if (step >= 8 || !(was.bar & 1)) { /* it goes back, now and then, for another */
      light(GLOVE);
    }
  }
}

/* One for each of the voices that's sounding, as long as it does. All of them for unison, which takes all four */
static void crowd(const view_head_t *h)
{
  uint16_t s = h->sounding;

  if (s && h->playing && (h->effect == 4 || h->effect == 5)) {
    s = 0xffff;
    light(CROWD);
  }
  if (s & 0x1111) light(FACE);
  if (s & 0x2222) light(HAND), light(FIST);
  if (s & 0x4444) light(BIRD);
  if (s & 0x8888) light(FACE_RIGHT);
}

/* 0-17 bars for how far from the middle it went: 2dB each */
static int loud(int v)
{
  int n = 0;

  for (int edge = 650; v > edge && n < MIDDLE - 1; edge += edge / 4 + edge / 100) {
    n++;
  }
  return n;
}

static void blank(glass_t *g)
{
  to = g;
  for (int i = 0; i < 8; i++) {
    g->on[i >> 1][i & 1] = 0;
  }
}

void glass_clock(uint32_t seconds, glass_t *g)
{
  blank(g);
  time_of(seconds / 60);
}

void glass_draw(const view_head_t *h, const moment_t *m, glass_t *g)
{
  const uint32_t ms = m->ms;
  int below = loud(m->below), above = loud(m->above);

  blank(g);
  if (h->hold == HOLD_ASLEEP) {
    if (h->clock != 0xffff) {
      time_of(h->clock);
    }
    return;
  }
  was.left = (uint8_t)(below >= was.left ? below : was.left - (was.left > 0));
  was.right = (uint8_t)(above >= was.right ? above : was.right - (was.right > 0));
  if (h->hold == HOLD_BACKUP) {
    backing_up(h, ms);
    light(BOXER);
    light(KICKER);
    return;
  }
  notice(h, ms);
  if (h->playing || h->sounding) {
    was.loud_at = (ms - 1) | 1;
  }
  if (!says(h, m) && was.loud_at && ms - was.loud_at < 1000) {
    light(OUT);
    light(bars[0]);
    light(bars[BARS - 1]);
    bar(MIDDLE - was.left, MIDDLE + was.right);
  }
  if (h->playing) {
    light(PLAYING);
  }
  if (h->hold != HOLD_RECORD && (h->editing || h->hold == HOLD_WRITE)) {
    light(RECORDING);
  }
  if (h->page) {
    light(h->page == 1 ? QUERY : h->page == 2 ? BUBBLE : ARROW);
  }
  boxers(h, m);
  crowd(h);
}
