/* A step's notes are handed to the voices AHEAD of time, so they can be loaded and still start on
 * exactly the right sample. That only shows as a wait of 7ms after pressing play. */
#include "sequencer.h"
#include "hw.h"
#include "sync.h"

#define AHEAD 320
#define STEPS 16
#define KEPT 6 /* patterns in RAM, 1KB each. All but one may be waiting to be saved */

__typeof__(sequencer) sequencer;

static struct {
  int which;                    /* the pattern, or -1 */
  int changed;
  uint32_t used;                /* when it was last wanted */
  pattern_t p;
} kept[KEPT];
static uint32_t wants;

static settings_t live[SLOTS];  /* each sound's settings, as last changed by a step */
static uint32_t next, fraction; /* when the next step is: samples, and 1/256ths */
static int fresh;               /* the chain's been changed: start it from the top */
static int jump;                /* it's to start on the next step that it can */
static int current;             /* the pattern playing, which may not be in the chain any more */
static struct {
  int pattern, step;
  uint32_t when;
} latest;                       /* the last step handed over */
static uint16_t skip;           /* slots not to play next step, since they've just been played by hand */
static struct {
  int on, slot, which;
  uint8_t value[4], locked[4];
} lock;
static struct {
  int left;
  uint32_t when, gap;
  uint8_t key;
} again[SLOTS];                 /* drum hits still to come from a retriggered step */

static int held = -1, held_lock;  /* the effect held, and whether it's to be kept in the pattern */
static int tapped = -1;           /* one that was held, but not for long enough to have reached a step */
static int went_back;             /* the step a retrigger began on */
static int effect = FX_NONE;      /* the one that's on */
static struct {
  int on;
  uint32_t from, period;          /* the piece that repeats starts here, and lasts this many samples */
  int at, times;                  /* the next repeat. At the last, it moves on: there's a new piece, from where that left off */
} loop;
static struct {
  uint32_t last, gap;             /* when the last pulse was; and samples between them, or 0 if that's not known */
  int any, odd;                   /* there's been one; the step between it and the next is still to come */
} pulse;

uint8_t *setting(settings_t *s, int which)
{
  return which == PITCH ? &s->pitch : which == VOLUME ? &s->volume : which == FILTER ? &s->filter : &s->resonance;
}

/* ---- patterns in RAM ---- */

static int slot_of(int pattern)
{
  int oldest = -1;

  for (int i = 0; i < KEPT; i++) {
    if (kept[i].which == pattern) {
      kept[i].used = ++wants;
      return i;
    }
    if (!kept[i].changed && (oldest < 0 || kept[i].used < kept[oldest].used)) {
      oldest = i;
    }
  }
  /* there's always one that isn't changed: see to_change */
  store_pattern(pattern, &kept[oldest].p);
  kept[oldest].which = pattern;
  kept[oldest].used = ++wants;
  return oldest;
}

static const pattern_t *look(int pattern)
{
  return &kept[slot_of(pattern)].p;
}

/* The pattern, to be changed, or 0 if there are too many waiting to be saved already */
static pattern_t *to_change(int pattern)
{
  int i = slot_of(pattern), waiting = 0;

  for (int j = 0; j < KEPT; j++) {
    waiting += j != i && kept[j].changed;
  }
  if (waiting >= KEPT - 1) {
    sequencer.refused++;
    return 0;
  }
  kept[i].changed = 1;
  sequencer.edits++;
  return &kept[i].p;
}

/* Call it once it's been changed. If there are none left, its settings are marked as ours: that takes nothing off a length, but it's not how
 * stock leaves it, so store_pattern knows to keep them */
static void count_notes(int pattern)
{
  pattern_t *p = &kept[slot_of(pattern)].p;
  const uint8_t *notes = p->notes[0];
  int any = 0;

  for (int i = 0; i < STEPS * SLOTS; i++) {
    any |= notes[i];
  }
  store.used = any ? store.used | 1UL << pattern : store.used & ~(1UL << pattern);
  p->tenths[0][0] = any ? p->tenths[0][0] : 0;
}

/* Settings as three bytes. In a step, 0 leaves pitch, volume or filter as it was; for resonance it's a
 * setting, unless they're all 0. */
static void unpack(const uint8_t *w, settings_t *s)
{
  uint32_t word = w[0] | (uint32_t)w[1] << 8 | (uint32_t)w[2] << 16;

  if (word) {
    s->pitch = word & 31 ? word & 31 : s->pitch;
    s->volume = word >> 6 & 63 ? word >> 6 & 63 : s->volume;
    s->filter = word >> 12 & 63 ? word >> 12 & 63 : s->filter;
    s->resonance = word >> 18 & 63;
  }
}

static void pack(settings_t s, uint8_t *w)
{
  uint32_t word = s.pitch | (uint32_t)s.volume << 6 | (uint32_t)s.filter << 12 | (uint32_t)s.resonance << 18;

  w[0] = (uint8_t)word;
  w[1] = (uint8_t)(word >> 8);
  w[2] = (uint8_t)(word >> 16);
}

int cell_length(cell_t c)
{
  return c.note >> 4 == 15 ? 0 : (c.note >> 4) * 10 - c.less;
}

void cell_lasts(cell_t *c, int tenths)
{
  int steps = tenths < 1 || tenths > LONGEST ? 15 : (tenths + 9) / 10;

  c->note = (uint8_t)((c->note & 15) | steps << 4);
  c->less = (uint8_t)(steps == 15 ? 0 : steps * 10 - tenths);
  c->sized = 1;
}

static uint8_t less_of(const pattern_t *p, int step, int slot)
{
  uint8_t two = p->tenths[step][slot >> 1], less = 15 - (slot & 1 ? two & 15 : two >> 4);

  return less > 9 || p->notes[step][slot] >> 4 == 15 ? 0 : less;
}

static void put(int pattern, int step, int slot, cell_t c)
{
  pattern_t *p = to_change(pattern);

  if (p) {
    uint8_t *two = &p->tenths[step][slot >> 1], part = c.note && c.sized ? 15 - c.less : 15;

    *two = (uint8_t)(slot & 1 ? (*two & 0xf0) | part : (*two & 15) | part << 4);
    p->notes[step][slot] = c.note;
    if (c.note) {
      pack(c.settings, p->settings[step][slot]);
      p->settings[step][slot][0] |= slot >= MELODIC && c.sized ? SIZED : 0;
    } else {
      p->settings[step][slot][0] = p->settings[step][slot][1] = p->settings[step][slot][2] = 0;
    }
    count_notes(pattern);
  }
}

cell_t sequencer_get(int step, int slot)
{
  const pattern_t *p = look(sequencer_pattern());
  cell_t c = { p->notes[step][slot], sequencer.sounds[slot],
               slot < MELODIC || (p->notes[step][slot] && p->settings[step][slot][0] & SIZED), less_of(p, step, slot) };

  unpack(p->settings[step][slot], &c.settings);
  return c;
}

void sequencer_set(int step, int slot, cell_t c)
{
  put(sequencer_pattern(), step, slot, c);
}

int sequencer_write(int pattern, int step, int slot, uint32_t settings, uint8_t note, int less)
{
  pattern_t *p = to_change(pattern);

  if (p) {
    uint8_t *w = p->settings[step][slot], *two = &p->tenths[step][slot >> 1];

    *two = (uint8_t)(slot & 1 ? (*two & 0xf0) | (15 - less) : (*two & 15) | (15 - less) << 4);
    p->notes[step][slot] = note;
    w[0] = (uint8_t)settings;
    w[1] = (uint8_t)(settings >> 8);
    w[2] = (uint8_t)(settings >> 16);
    count_notes(pattern);
  }
  return p != 0;
}

const uint8_t *sequencer_raw(int pattern, int step, int slot, int *note, int *less)
{
  const pattern_t *p = look(pattern);
  const int two = p->tenths[step][slot >> 1], l = 15 - (slot & 1 ? two & 15 : two >> 4);

  *note = p->notes[step][slot];
  *less = *note && *note >> 4 != 15 && l >= 1 && l <= 9 ? l : 0;
  return p->settings[step][slot];
}

int sequencer_copy(int from, int to)
{
  pattern_t *p = from == to ? 0 : to_change(to);

  if (p) {
    for (int i = 0; i < 8; i++) {
      sequencer.effects[to][i] = sequencer.effects[from][i];
    }
    *p = *look(from); /* `to` is marked as changed by now, so this can't push it out */
    count_notes(to);
  }
  return p != 0;
}

/* Its notes, their settings and its effects */
int sequencer_clear(int pattern)
{
  pattern_t *p = to_change(pattern);

  if (p) {
    for (unsigned i = 0; i < sizeof *p; i++) {
      p->settings[0][0][i] = 0;
    }
    for (int i = 0; i < 8; i++) {
      sequencer.effects[pattern][i] = 0xff;
    }
    for (int s = 0; s < SLOTS && pattern == sequencer_chosen(); s++) { /* nor does what it changed go on */
      live[s] = sequencer.sounds[s];
      again[s].left = 0;
    }
    sequencer_unlock();
    count_notes(pattern);
  }
  return p != 0;
}

/* ---- playing ---- */

static int due(uint32_t when)
{
  return (int32_t)(when - (voices_now + AHEAD)) <= 0;
}

/* A step's length, in 1/256ths of a sample */
static uint32_t length(void)
{
  return sequencer.follows && pulse.gap ? pulse.gap * 128 : OUT_RATE * 15UL * 256 / (uint32_t)sequencer.tempo;
}

static uint32_t lateness(int step)
{
  return step & 1 ? (length() >> 8) * (uint32_t)sequencer.swing / 128 : 0;
}

void sequencer_init(void)
{
  sequencer.tempo = store.tempo >= 60 && store.tempo <= 240 ? store.tempo : 120;
  sequencer.at = fresh = sequencer.swing = 0;
  sequencer.length = store.chain_length >= 1 && store.chain_length <= CHAIN ? store.chain_length : 1;
  for (int i = 0; i < sequencer.length; i++) {
    sequencer.chain[i] = store.chain[i] & 15;
  }
  for (int s = 0; s < SLOTS; s++) {
    sequencer.sounds[s] = PLAIN;
  }
  for (int i = 0; i < PATTERNS * 8; i++) {
    sequencer.effects[0][i] = store.effects[0][i];
  }
  for (int i = 0; i < KEPT; i++) {
    kept[i].which = -1;
  }
}

int sequencer_chosen(void)
{
  return sequencer.chain[fresh ? 0 : sequencer.at];
}

int sequencer_pattern(void)
{
  return sequencer.playing ? current : sequencer_chosen();
}

/* The one chosen, from the next step on, which hasn't been handed over yet. Pulses are for even steps, so if there are any it can only
 * start again on one of those */
static void change_now(void)
{
  if (!jump || (sequencer.change == CHANGE_RESTART && sequencer.step & 1 && (sequencer.follows || sync_sends()))) {
    return;
  }
  jump = fresh = sequencer.at = 0;
  current = sequencer.chain[0];
  look(current);
  if (sequencer.change == CHANGE_RESTART) {
    sequencer.step = 0;
  }
}

void sequencer_choose(int p, int add)
{
  if (!add) {
    sequencer.length = 0;
    fresh = 1;
  }
  if (sequencer.length < CHAIN) {
    sequencer.chain[sequencer.length++] = (uint8_t)p;
  }
  if (!sequencer.playing) {
    sequencer.at = 0;
    fresh = 0;
  } else if (!add && sequencer.change != CHANGE_AT_END) { /* any more that are chosen with it follow on as they end */
    jump = 1;
    change_now();
  }
}

void sequencer_play(int on)
{
  sequencer.playing = on;
  jump = 0;
  voices_stop();
  if (on) {
    sequencer.at = sequencer.step = fresh = 0;
    skip = 0;
    for (int s = 0; s < SLOTS; s++) {
      live[s] = sequencer.sounds[s];
      again[s].left = 0;
    }
    current = sequencer.chain[0];
    look(current);
    next = voices_now + AHEAD;
    fraction = 0;
    latest.pattern = -1;
  }
  pulse.odd = 0;
  sequencer.waiting = on && sequencer.follows;
  loop.on = 0;
  tapped = -1;
  effect = FX_NONE;
  voices_effect(FX_NONE, voices_now, voices_now, 1);
}

/* ---- effects: the ones that change what's played when. voice.c does the others ---- */

/* All as measured from recordings of stock PO-33s: see EFFECTS_MEASURED.md. They start and stop with a step. */

#define NEAR 64 /* samples. Steps and repeats are worked out apart, so if they're this close they're together */

/* The loops repeat what's sounding, not what's in the pattern. Each repeat sends every slot that's still sounding back
 * to where it was when the piece began. After so many, the piece moves on from wherever they've got to. */
static void loop_from(uint32_t from)
{
  static const uint8_t pieces[4][2] = { { 12, 4 }, { 16, 3 }, { 6, 4 }, { 4, 8 } }; /* twelfths of a step, and how many */

  loop.on = 1;
  loop.from = from;
  loop.period = length() / 12 * pieces[effect][0] >> 8;
  loop.times = pieces[effect][1];
  loop.at = 1;
  voices_mark(from);
}

/* The next repeat, or the next piece, at `when`. 1 if it's a new piece. */
static int loop_on(uint32_t when)
{
  if (loop.at == loop.times) {
    loop_from(when);
    return 1;
  }
  voices_repeat(when);
  loop.at++;
  return 0;
}

static uint32_t loop_next(void)
{
  return loop.from + (uint32_t)loop.at * loop.period;
}

int sequencer_effect_now(void)
{
  return effect;
}

int sequencer_effect_at(int pattern, int step)
{
  uint8_t two = sequencer.effects[pattern][step >> 1];

  return step & 1 ? two & 15 : two >> 4;
}

static void keep_effect(int pattern, int step, int e)
{
  uint8_t *two = &sequencer.effects[pattern][step >> 1];

  if (sequencer_effect_at(pattern, step) != e) {
    *two = (uint8_t)(step & 1 ? (*two & 0xf0) | e : (*two & 15) | e << 4);
    sequencer.edits++;
  }
}

void sequencer_put_effect(int pattern, int step, int e)
{
  keep_effect(pattern, step, e);
}

void sequencer_effect(int e, int locked)
{
  if (e >= 0) {
    held_lock = locked;
    tapped = e != held ? e : tapped;
  }
  held = e;
}

/* The slots that play nothing new. Under a scratch that's all of them, while there's anything left to scratch. Under a
 * loop, it's those that haven't finished. */
static uint32_t gripped(uint32_t when)
{
  if (effect == FX_SCRATCH || effect == FX_SCRATCH_FAST) {
    return voices_busy(when) ? ~0UL : 0;
  }
  return effect <= FX_LOOP_SHORTER ? voices_busy(when) : 0;
}

/* `when` is without swing, and `length` a step's */
static void play_step(uint32_t when, uint32_t length)
{
  const int number = current, was = effect;
  const pattern_t *p = look(number);
  const uint32_t beat = when - (uint32_t)(sequencer.step & 3) * length, pair = when - (uint32_t)(sequencer.step & 1) * length;
  int step = sequencer.step, silent = 0, notes = 0, open = 1; /* everything's heard */
  uint32_t playing = 0, busy;

  if (lock.on) {
    pattern_t *change = to_change(number);

    if (change) {
      uint8_t *w = change->settings[step][lock.slot];
      settings_t s = live[lock.slot];
      uint8_t sized = w[0] & SIZED;

      unpack(w, &s);
      for (int i = 0; i < 4; i++) {
        *setting(&s, i) = lock.locked[i] ? lock.value[i] : *setting(&s, i);
      }
      pack(s, w);
      w[0] |= sized;
    }
  }
  tapped = held >= 0 ? held : tapped;
  if (tapped >= 0 && held_lock) {
    keep_effect(number, step, tapped);
  }
  effect = tapped >= 0 ? tapped : sequencer_effect_at(number, step);
  tapped = -1;
  if (effect == FX_SIX_EIGHT) { /* three to a beat, and the fourth isn't played */
    when += (uint32_t)(step & 3) * length / 3;
    silent = (step & 3) == 3;
  } else {
    when += lateness(step);
  }
  if (effect == FX_RETRIGGER) { /* back to step 1, and round as many steps as it was into the bar. 10 is what stock does */
    went_back = effect != was ? step : went_back;
    step = !went_back ? 0 : step >= went_back ? step % went_back : (step + 10) % went_back;
  }
  for (int s = 0; s < SLOTS; s++) {
    unpack(p->settings[step][s], &live[s]);
    playing |= (uint32_t)(p->notes[step][s] && !silent && !((skip | (voices_muting == MUTE_TRIGGER || effect == FX_UNISON || effect == FX_UNISON_LOW ? voices_muted : 0)) >> s & 1)) << s;
  }
  voices_effect(effect, when, effect == FX_SCRATCH ? pair : beat, length * 4);
  if (effect > FX_LOOP_SHORTER) {
    loop.on = 0;
    open = effect != was || (effect != FX_SCRATCH && effect != FX_SCRATCH_FAST);
  } else if (effect != was || !loop.on) {
    loop_from(when);
  } else {
    int32_t off = (int32_t)(loop_next() - when);

    open = off <= NEAR && loop_on(when);
  }
  busy = open ? 0 : gripped(when);
  if (effect == FX_UNISON || effect == FX_UNISON_LOW) { /* one at a time: the last wins */
    for (int s = 0; s < SLOTS; s++) {
      playing &= playing >> s >> 1 ? ~(1UL << s) : ~0UL;
    }
  }
  for (int o = 0; o < 2 * SLOTS; o++) { /* melodic first, since they win, but all that can be heard before what's muted */
    const int s = o % SLOTS;
    const uint8_t *w = p->settings[step][s];
    int key = p->notes[step][s] & 15, times = p->notes[step][s] >> 4;
    int lasts = s < MELODIC || w[0] & SIZED;
    uint32_t most = lasts && times >= 1 && times < 15 ? ((uint32_t)times * 10 - less_of(p, step, s)) * length / 10 : 0x7fffffff;

    if ((o >= SLOTS) != (int)(voices_muted >> s & 1)) {
      continue;
    }
    if (!(playing >> s & 1)) {
      if (w[0] | w[1] | w[2]) {
        voice_change(s, live[s]);
      }
      continue;
    }
    again[s].left = 0;
    if (notes == VOICES || busy >> s & 1 || !voice_play_some(s, key, live[s], when, most)) {
      continue;
    }
    notes++;
    if (!lasts && times > 1) {
      again[s].left = times - 1;
      again[s].gap = length / (uint32_t)times;
      again[s].when = when + again[s].gap;
      again[s].key = (uint8_t)key;
    }
  }
  skip = 0;
  latest.pattern = number;
  latest.step = sequencer.step;
  latest.when = when;
}

static void step_on(void)
{
  if (++sequencer.step == STEPS) {
    sequencer.step = 0;
    sequencer.at = fresh || sequencer.at + 1 >= sequencer.length ? 0 : sequencer.at + 1;
    fresh = jump = 0;
    current = sequencer.chain[sequencer.at];
    look(current); /* so that it's here in time */
  } else {
    change_now();
  }
}

void sequencer_follow(int on)
{
  if (sequencer.playing && on != sequencer.follows) {
    sequencer_play(0);
  }
  sequencer.follows = on;
  sequencer.heard = pulse.any = pulse.odd = 0;
  pulse.gap = 0;
}

/* Each starts an even step. The odd one after goes half way to where the next should be. */
void sequencer_pulse(uint32_t when)
{
  uint32_t gap = when - pulse.last;

  if (pulse.any && gap < OUT_RATE) { /* 30 BPM. Any slower and it's stopped, and started again */
    uint32_t off = gap > pulse.gap ? gap - pulse.gap : pulse.gap - gap;

    pulse.gap = off < pulse.gap / 16 ? (3 * pulse.gap + gap + 2) / 4 : gap; /* evens out what wavers a little */
    sequencer.heard = (int)((OUT_RATE * 30 + pulse.gap / 2) / pulse.gap);
  }
  pulse.any = 1;
  pulse.last = when;
  if (!sequencer.playing) {
    return;
  }
  sequencer.waiting = 0;
  if (sequencer.step & 1) { /* it came sooner than expected */
    step_on();
  }
  play_step(when, length() >> 8);
  step_on();
  next = when + (length() >> 8);
  pulse.odd = 1;
}

void sequencer_poll(void)
{
  if (!sequencer.playing) {
    return;
  }
  for (int s = MELODIC; s < SLOTS; s++) {
    if (again[s].left && due(again[s].when)) {
      if (!(gripped(again[s].when) >> s & 1)) {
        voice_play(s, again[s].key, live[s], 1, again[s].when);
      }
      again[s].when += again[s].gap;
      again[s].left--;
    }
  }
  if (loop.on && due(loop_next()) && (int32_t)(next + lateness(sequencer.step) - loop_next()) > NEAR) { /* or it goes with the step */
    loop_on(loop_next());
  }
  if (sequencer.follows) {
    if (pulse.odd && due(next)) {
      pulse.odd = 0;
      play_step(next, length() >> 8);
      step_on();
      next += length() >> 8; /* or so: that's for the next pulse to say */
    }
  } else if (due(next)) {
    uint32_t l = length();

    if (sync_sends() && !(sequencer.step & 1)) {
      sync_pulse(next);
    }
    play_step(next, l >> 8);
    fraction += l & 255;
    next += (l >> 8) + (fraction >> 8);
    fraction &= 255;
    step_on();
  }
}

uint32_t sequencer_quiet(void)
{
  uint32_t first = 0x7fffffff;
  int32_t left;

  if (!sequencer.playing || (sequencer.follows && !pulse.gap)) {
    return first;
  }
#define SOONER(when) left = (int32_t)((when) - AHEAD - voices_now); first = left < 0 ? 0 : (uint32_t)left < first ? (uint32_t)left : first
  SOONER(next);
  for (int s = MELODIC; s < SLOTS; s++) {
    if (again[s].left) {
      SOONER(again[s].when);
    }
  }
  if (loop.on) {
    SOONER(loop_next());
  }
  return first;
}

/* ---- changing it as it plays ---- */

int sequencer_record(int slot, int key, int gated)
{
  cell_t c = { (uint8_t)((slot < MELODIC || gated ? 0xf0 : 0x10) | key), sequencer.sounds[slot],
               slot < MELODIC || gated, 0 };
  uint32_t coming = next + lateness(sequencer.step);

  if (!sequencer.playing) {
    return -1;
  }
  if (latest.pattern >= 0 && (int32_t)(voices_now - latest.when) <= (int32_t)(coming - voices_now)) {
    put(latest.pattern, latest.step, slot, c);
    return latest.pattern * STEPS + latest.step;
  }
  put(current, sequencer.step, slot, c);
  skip |= (uint16_t)(1u << slot); /* it's been heard already */
  return current * STEPS + sequencer.step;
}

/* To the nearest tenth of a step. Longer than there's room for, or if it had finished by itself, is all of it. */
void sequencer_lasted(int where, int slot, int key, uint32_t samples)
{
  const int pattern = where / STEPS, step = where % STEPS;
  cell_t c;
  uint32_t step_long = length() >> 8, n = (samples + step_long / 20) / (step_long / 10);

  if (where < 0) {
    return;
  }
  c.note = look(pattern)->notes[step][slot];
  c.settings = sequencer.sounds[slot];
  c.sized = 1;
  unpack(look(pattern)->settings[step][slot], &c.settings);
  if (c.note != (0xf0 | key)) {
    return; /* it's been changed since */
  }
  if (n <= LONGEST && samples < voice_lasts(slot, key, c.settings)) {
    cell_lasts(&c, n ? (int)n : 1);
    put(pattern, step, slot, c);
  }
}

void sequencer_change(int slot, int which, uint8_t value, int locked)
{
  *setting(&sequencer.sounds[slot], which) = value;
  if (!sequencer.playing) {
    voice_change(slot, sequencer.sounds[slot]);
    return;
  }
  *setting(&live[slot], which) = value;
  voice_change(slot, live[slot]);
  if (locked) {
    if (!lock.on || lock.slot != slot) {
      sequencer_unlock();
    }
    lock.on = 1;
    lock.slot = slot;
    lock.value[which] = value;
    lock.locked[which] = 1;
  }
}

void sequencer_fine(int slot, int fine)
{
  sequencer.sounds[slot].fine = live[slot].fine = (int8_t)fine;
  voice_change(slot, sequencer.playing ? live[slot] : sequencer.sounds[slot]);
}

void sequencer_scale(int slot, int scale)
{
  voices_scale[slot] = (uint8_t)scale;
  voice_change(slot, sequencer.playing ? live[slot] : sequencer.sounds[slot]);
}

void sequencer_plain(int slot)
{
  sequencer.sounds[slot] = live[slot] = PLAIN;
}

void sequencer_unlock(void)
{
  lock.on = 0;
  for (int i = 0; i < 4; i++) {
    lock.locked[i] = 0;
  }
}

/* ---- saving ---- */

int sequencer_unsaved(void)
{
  int unsaved = sequencer.tempo != store.tempo || sequencer.length != store.chain_length || store.edits != store.saved;

  for (int i = 0; i < KEPT; i++) {
    unsaved |= kept[i].changed;
  }
  for (int i = 0; i < sequencer.length && !unsaved; i++) {
    unsaved = sequencer.chain[i] != store.chain[i];
  }
  for (int i = 0; i < PATTERNS * 8 && !unsaved; i++) {
    unsaved = sequencer.effects[0][i] != store.effects[0][i];
  }
  return unsaved;
}

void *sequencer_lend(void)
{
  _Static_assert(sizeof kept >= SEQUENCER_LENDS, "not that much");
  return kept;
}

void sequencer_return(void)
{
  for (int i = 0; i < KEPT; i++) {
    kept[i].which = -1;
    kept[i].changed = 0;
  }
}

int sequencer_save(int start, const void *settings)
{
  static change_t c;
  int r;

  if (start) {
    for (int p = 0; p < PATTERNS; p++) {
      c.pattern[p] = 0;
    }
    for (int i = 0; i < KEPT; i++) {
      if (kept[i].changed) {
        c.pattern[kept[i].which] = &kept[i].p;
      }
    }
    c.settings = settings;
    c.tempo = (uint8_t)sequencer.tempo;
    c.chain = sequencer.chain;
    c.effects = sequencer.effects;
    c.chain_length = (uint8_t)sequencer.length;
  }
  r = store_save(&c, start);
  if (r == SAVE_DONE) {
    for (int i = 0; i < KEPT; i++) {
      kept[i].changed = 0;
    }
  }
  return r;
}
