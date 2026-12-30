/* PO-33 EXTRAfirmware: a PO-33 K.O. firmware written from scratch. This one plays the sounds
 * and patterns on the memory chip, changes both, and records new sounds. See README.md. */
#include "hw.h"
#include "store.h"
#include "voice.h"
#include "sequencer.h"
#include "show.h"
#include "recorder.h"
#include "sync.h"
#include "backup.h"
#include "desk.h"
#include "parcel.h"
#include "settings.h"
#include "tempo.h"
#include "lcd.h"
#include "glass.h"
#include "sleep.h"

void *memset(void *to, int v, unsigned n);
void *memcpy(void *to, const void *from, unsigned n);

#define VERSION "po-33-extrafirmware-1.00" /* 39 letters at most: see info */

static int slot; /* the one the keys play */

/* ---- the report: sixteen lines of text, as the names in a sample kit ----
 *
 * The Pocket Integrator's dashboard reads a kit from wherever our info block says (here, RAM) and
 * shows the names in its Samples section. Its layout is a header, sixteen names, then sound, which
 * here is one silent frame. */

#define LINES 16
#define LINE 24 /* with its NUL */
#define FRAME_BYTES 26
#define REPORT_BYTES (656 + FRAME_BYTES)

typedef struct {
  uint32_t magic, bytes, crc;
  uint16_t id, count;
  uint32_t starts[LINES], ends[LINES], lo[LINES], hi[LINES];
  char names[LINES][LINE];
  uint8_t frame[FRAME_BYTES];
} report_t;
_Static_assert(__builtin_offsetof(report_t, names) == 272, "names");
_Static_assert(__builtin_offsetof(report_t, frame) == 656, "frame");

static report_t report;
static char (*lines)[LINE];
static int at;

static void line(int n)
{
  at = n * LINE;
}

static void letter(char c)
{
  if (at % LINE < LINE - 1) {
    lines[at / LINE][at % LINE] = c;
    at++;
  }
}

static void text(const char *s)
{
  while (*s) {
    letter(*s++);
  }
}

static void hex(uint32_t v, int digits)
{
  while (digits--) {
    letter("0123456789ABCDEF"[v >> (4 * digits) & 15]);
  }
}

static void number(uint32_t v)
{
  if (v >= 10) {
    number(v / 10);
  }
  letter((char)('0' + v % 10));
}

static void labelled(const char *what, uint32_t v)
{
  text(what);
  number(v);
}

/* Of a second, that there's room to record at this quality */
static uint32_t left_tenths(void)
{
  return AT_STD(recorder_left(), recorder.grade) * 10 / 23438;
}

static void write_report(const char *trouble, uint32_t volts)
{
  static const char *const speeds[SPI_SPEEDS] = { " AT 6MHZ", " AT 3MHZ", " AT 1.5MHZ" };

  line(0);
  text(trouble ? trouble : "ALL WELL");
  line(1);
  if (audio.codec_id < 0) {
    text("AUDIO CHIP SILENT");
  } else {
    text("AUDIO CHIP ");
    hex((uint32_t)audio.codec_id, 2);
    labelled(" ERRORS ", (uint32_t)audio.errors);
  }
  line(2);
  text("MEMORY ");
  hex(store.id, 6);
  text(speeds[store.speed]);
  line(3);
  text("SOUNDS ");
  for (int s = 0; s < SLOTS; s++) {
    letter(store_filled(s) ? "123456789ABCDEFG"[s] : '-');
  }
  line(4);
  labelled("SLOT ", (uint32_t)slot + 1);
  labelled(" VOLUME ", (uint32_t)audio.volume + 1);
  line(5);
  text(audio.plugged ? "LINE OUT" : "SPEAKER");
  text(recorder.source == FROM_MIC ? " MIC " : recorder.source == FROM_LINE ? " LINE " : " INT ");
  number(left_tenths() / 10);
  text(".");
  number(left_tenths() % 10);
  text("S");
  if (sync.mode) {
    labelled(" SY", (uint32_t)sync.mode);
  }
  line(6);
  labelled("PLAYED ", voices.played);
  labelled(" REFUSED ", voices.refused);
  line(7);
  labelled("LATE ", audio.late);
  labelled(" RESTARTS ", audio.restarts);
  line(8);
  labelled("GAPS ", voices.ran_out);
  labelled(" TARDY ", voices.tardy);
  line(9);
  labelled("BUSIEST ", audio.busiest * 100 / 65536);
  labelled("% PEAK ", (uint32_t)recorder.loudest * 100 / 32768);
  text(recorder.lost ? "% CUT" : "%");
  line(10);
  labelled("SUPPLY ", volts / 100);
  text(".");
  hex(volts / 10 % 10, 1);
  hex(volts % 10, 1);
  text("V");
  line(11);
  labelled(sequencer.follows ? "HEARD " : "TEMPO ", (uint32_t)(sequencer.follows ? sequencer.heard : sequencer.tempo));
  labelled(" SWING ", (uint32_t)sequencer.swing);
  line(12);
  labelled("PATTERN ", (uint32_t)sequencer_chosen() + 1);
  labelled(" CHAIN OF ", (uint32_t)sequencer.length);
  line(13);
  text("USED ");
  for (int p = 0; p < PATTERNS; p++) {
    letter(store.used >> p & 1 ? "123456789ABCDEFG"[p] : '-');
  }
  line(14);
  labelled("SAVES ", saving.saves);
  text(sequencer_unsaved() ? " UNSAVED" : " ALL SAVED");
  line(15);
  labelled("INDEX ", store.written);
  labelled(" AT ", (uint32_t)store.block);
  if (saving.problem) {
    labelled(" X", saving.problem);
  }
}

/* Changes the report, if what it says has changed. While it does, the report fails its check, and
 * the dashboard says so. */
static void publish(const char *trouble, uint32_t volts)
{
  char now[LINES][LINE]; /* there's nothing else on the stack when it's called */
  const uint8_t *p = (const uint8_t *)&report;
  uint32_t crc = 0xffffffff;
  int same = 1;

  for (int i = 0; i < LINES * LINE; i++) {
    now[i / LINE][i % LINE] = 0;
  }
  lines = now;
  write_report(trouble, volts);
  for (int i = 0; i < LINES; i++) {
    if (!now[i][0]) {
      now[i][0] = '-';
    }
    for (int j = 0; j < LINE; j++) {
      same &= report.names[i][j] == now[i][j];
      report.names[i][j] = now[i][j];
    }
    report.ends[i] = report.hi[i] = 160;
  }
  if (same) {
    return;
  }
  report.magic = 0x314b4f50; /* "POK1" */
  report.bytes = REPORT_BYTES;
  report.id++;
  report.count = 1;
  for (int i = 12; i < REPORT_BYTES; i++) {
    crc ^= p[i];
    for (int b = 0; b < 8; b++) {
      crc = crc & 1 ? crc >> 1 ^ 0xedb88320 : crc >> 1;
    }
  }
  report.crc = ~crc;
}

/* ---- the controls ---- */

static int editing;               /* step edit is on */
static int step_held = -1;        /* in step edit, and whether pressing it is all that's been done */
static int step_new, step_used, step_pattern;
static uint32_t step_at;          /* when it was pressed, in ms */
static uint8_t last_key[SLOTS];   /* the note or slice that new steps get */
static int chaining;              /* patterns chosen since pattern was pressed */
static int bpm_used, write_used, fx_used, page;
static uint32_t tweaks;           /* changes from the app */
static uint32_t looked;           /* what known() was */
#define WIPE 1500 /* output samples: 32ms, for the chip to wipe a block without anything that plays missing it */
#define STEP 480  /* 10ms, for it to be written to, or for a whole block to be looked through */
static uint32_t write_at, page_shown, saved_shown, warning_shown; /* in ms */
static int warning;               /* the light that warning_shown is for */
static int shown;                 /* the light that page_shown is for */
static int recording = -1;        /* the slot that's being recorded into */
static int record_page;           /* what the knobs do while record's held: 0 for the input and its trigger, 1 for quality */
static int tempo_page;            /* and while bpm is: 0 for swing and tempo, 1 for how drums are cut and when patterns change */
static int any_input;             /* all three inputs are offered, whatever the jack says */
static int fx_menu;               /* an effect's been held since FX was pressed, and no knob turned */
static struct {
  int on, slot, key;
  int where;                      /* in the pattern, if it's been recorded, or -1 */
  uint32_t since;                 /* in samples */
} holding[16];                    /* for each number: what it's playing for as long as it's held */
static int previewing = -1;       /* the number held to hear a sound as it's chosen, while it waits to record the PO itself */
static int deleted;               /* a sound has been: that's to be saved as soon as it can be, or its room can't be used */
static int storing;               /* what's been recorded is being saved: 1 to begin, then 2 */
static int effect_key = -1;       /* the effect held, as a key */
static int backing_up;            /* BACKUP_: it's been asked for */
static int copying, copy_to, copy_slice;     /* write and sound are held; and where to, or -1 */
static int message;               /* for the screen: see view.h */
static uint32_t message_shown;    /* until when, in ms */
static uint32_t trim_end;         /* where the end is when the start isn't pushing it, or 0 */
static int setting_turned;        /* the last one a knob changed, from 1 */
static uint32_t turned_shown;     /* until when to show it large, in ms */
static int about;                 /* with sound held: the page of what bpm shows, 1-4, or 0 */
#define FREE 0xffff
static uint16_t follows[SLOTS];   /* a slot's own tempo in tenths of a BPM, or 0 if that's not known, if its pitch follows the pattern's. FREE if not */
static int setting_clock;         /* from when it's turned on until a key's pressed, as stock has it. 2 once a knob's been turned */

/* ---- remembering it all: see settings.h ---- */

static settings_kept_t kept; /* as it was last saved, or is being */

static void settings_now(settings_kept_t *s)
{
  memset(s, 0xff, sizeof *s);
  s->name = SETTINGS_NAME;
  s->swing = (uint8_t)sequencer.swing;
  s->volume = (uint8_t)audio.volume;
  s->slot = (uint8_t)slot;
  s->page = (uint8_t)page;
  s->sync = (uint8_t)sync.mode;
  s->source = (uint8_t)recorder.source;
  s->trigger = (uint8_t)recorder.trigger;
  s->grade = (uint8_t)recorder.grade;
  s->even = (uint8_t)recorder.even;
  s->any_input = (uint8_t)any_input;
  for (int i = 0; i < SLOTS; i++) {
    s->last_key[i] = last_key[i];
    s->sounds[i][0] = sequencer.sounds[i].pitch;
    s->sounds[i][1] = sequencer.sounds[i].volume;
    s->sounds[i][2] = sequencer.sounds[i].filter;
    s->sounds[i][3] = sequencer.sounds[i].resonance;
    s->fine[i] = sequencer.sounds[i].fine;
  }
  s->name_2 = SETTINGS_NAME_2;
  s->muted = (uint16_t)voices_muted;
  s->name_3 = SETTINGS_NAME_3;
  s->muting = (uint8_t)voices_muting;
  for (int i = 0; i < MELODIC; i++) {
    s->scale[i] = voices_scale[i];
  }
  s->change = (uint8_t)sequencer.change;
  for (int i = 0; i < SLOTS; i++) {
    s->follows[i] = follows[i];
  }
  for (int i = 0; i < SLOTS - MELODIC; i++) {
    s->chops[i] = recorder.chops[i] ? recorder.chops[i] : 0xff;
  }
}

/* Something that's different once anything that the app shows is, but for what's only been worked out, or played, or chosen */
static uint32_t known(void)
{
  settings_kept_t now;
  uint32_t sum = sequencer.edits + store.edits + ((uint32_t)sequencer.length << 20) + ((uint32_t)sequencer.tempo << 12);

  settings_now(&now);
  now.slot = now.page = now.sync = now.source = now.trigger = now.grade = now.any_input = 0;
  memset(now.last_key, 0, sizeof now.last_key);
  for (int i = 0; i < SLOTS; i++) {
    now.follows[i] = now.follows[i] == FREE;
  }
  for (unsigned i = 0; i < sizeof now; i++) {
    sum = (sum ^ ((const uint8_t *)&now)[i]) * 16777619;
  }
  for (int i = 0; i < sequencer.length; i++) {
    sum = (sum ^ sequencer.chain[i]) * 16777619;
  }
  return sum;
}

/* What the knobs and keys have changed since it last looked, for the app: what it shows isn't so any more */
static void by_hand(void)
{
  const uint32_t now = known();

  desk.hands += now != looked;
  looked = now;
}

static int settings_differ(void)
{
  settings_kept_t now;
  const uint8_t *a = (const uint8_t *)&now, *b = (const uint8_t *)&kept;

  settings_now(&now);
  for (unsigned i = 0; i < sizeof now; i++) {
    if (a[i] != b[i] && &a[i] != &now.last_key[slot]) { /* a note played isn't worth writing for, though it goes with the rest */
      return 1;
    }
  }
  return 0;
}

static uint8_t saving_now, broken_off; /* the last save was, so `kept` isn't on the chip */

/* Until it's really on the chip: `kept` is what's to be, from when it begins */
static int unsaved_yet(void)
{
  return saving_now || broken_off || sequencer_unsaved() || settings_differ();
}

static void settings_restore(void)
{
  settings_kept_t s;

  voices_mute(0, MUTE_AUDIO);
  memset(voices_scale, SCALE_MINOR, sizeof voices_scale);
  sequencer.change = CHANGE_AT_END;
  memset(follows, 0xff, sizeof follows);
  memset(recorder.chops, 0, sizeof recorder.chops);
  if (!store_settings(&s) || s.name != SETTINGS_NAME) {
    settings_now(&kept); /* what it is to begin with needn't be saved */
    return;
  }
  sequencer.swing = s.swing <= 64 ? s.swing : sequencer.swing;
  slot = s.slot < SLOTS ? s.slot : slot;
  page = s.page < 4 ? s.page : page;
  recorder.trigger = s.trigger < TRIGGERS ? s.trigger : recorder.trigger;
  recorder.grade = s.grade < GRADES ? s.grade : recorder.grade;
  recorder.even = s.even == 1;
  any_input = s.any_input == 1;
  for (int i = 0; i < SLOTS; i++) {
    settings_t *to = &sequencer.sounds[i];

    last_key[i] = s.last_key[i] < 16 ? s.last_key[i] : last_key[i];
    if (s.sounds[i][0] >= 1 && s.sounds[i][0] < 32 && s.sounds[i][1] < 64 && s.sounds[i][2] < 64 && s.sounds[i][3] < 64) {
      to->pitch = s.sounds[i][0];
      to->volume = s.sounds[i][1];
      to->filter = s.sounds[i][2];
      to->resonance = s.sounds[i][3];
    }
  }
  if (s.name_2 == SETTINGS_NAME_2) {
    for (int i = 0; i < SLOTS; i++) {
      sequencer.sounds[i].fine = s.fine[i] >= -5 && s.fine[i] <= 4 ? s.fine[i] : 0;
    }
    voices_mute(s.muted, s.name_3 == SETTINGS_NAME_3 && s.muting < MUTES ? s.muting : MUTE_AUDIO);
  }
  if (s.name_3 == SETTINGS_NAME_3) {
    for (int i = 0; i < MELODIC; i++) {
      voices_scale[i] = s.scale[i] < SCALES ? s.scale[i] : SCALE_MINOR;
    }
    sequencer.change = s.change < CHANGES ? s.change : CHANGE_AT_END;
    for (int i = 0; i < SLOTS; i++) {
      follows[i] = s.follows[i] <= 2400 ? s.follows[i] : FREE;
    }
    for (int i = 0; i < SLOTS - MELODIC; i++) {
      const int n = s.chops[i] & 31;

      recorder.chops[i] = s.chops[i] < 0x40 && n >= 1 && n <= 16 ? s.chops[i] : 0;
    }
  }
  if (audio.codec_id >= 0) {
    if (s.volume < 16) {
      audio_volume(s.volume);
    }
    if (s.source < SOURCES) {
      recorder_from(s.source); /* input_check changes it if it doesn't fit what's in the jack */
    }
    if (s.sync < SYNC_MODES && s.sync != sync.mode) {
      sync_mode(s.sync);
      sequencer_follow(sync_follows());
    }
  }
  settings_now(&kept);
}

/* As sequencer_save, with the settings */
static int save(int start)
{
  if (start) {
    settings_now(&kept);
  }
  return sequencer_save(start, &kept);
}

/* ---- the knobs: nothing happens until one's turned, and then its value is where it is ---- */

static struct {
  int rest, now, turned, first, last[3];
  uint32_t moved; /* when, in ms */
} knobs[2];

/* The middle of the last three readings, since the odd one is wild */
static int steady(int which)
{
  int *r = knobs[which].last, a, b, c;

  r[0] = r[1];
  r[1] = r[2];
  r[2] = knob(which);
  a = r[0], b = r[1], c = r[2];
  return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
}

/* What the knobs do is about to change: they've not been turned since */
static void knobs_rest(void)
{
  for (int k = 0; k < 2; k++) {
    knobs[k].rest = knobs[k].now;
    knobs[k].turned = 0;
  }
}

static int away(int a, int b, int by)
{
  return a - b > by || b - a > by;
}

/* One of `n`, for where the knob is. Near where two meet it stays as it was, so that it doesn't flicker */
static int one_of(int now, int n, int was)
{
  const int in = now * n % 4096, i = now * n / 4096;

  return (in < 200 && i == was + 1) || (in > 3896 && i == was - 1) ? was : i;
}

/* The same, for what a bump mustn't change: it takes a proper turn before it does anything, and then it goes on from what it is, not from where the
 * knob is. What's left of the knob each way covers what's left to choose from, so it can always get to both ends. If it's nearly at one of them it only
 * goes four times as fast as usual, and has to be turned back and round again */
static int from_here(int which, int now, int n, int was)
{
  static struct {
    int going, last, at;
  } dials[2];
  __typeof__(dials[0]) *d = &dials[which];
  int by, room, left;

  if (knobs[which].first) {
    d->going = 0;
  }
  if (!d->going) {
    if (away(now, knobs[which].rest, 240)) {
      d->going = 1;
      d->last = now;
      d->at = (was * 2 + 1) * 4096 / (2 * n);
    }
    return was;
  }
  by = now - d->last;
  room = by > 0 ? 4095 - d->last : d->last;
  left = by > 0 ? 4095 - d->at : d->at;
  d->at += left > 4 * room ? 4 * by : room ? by * left / room : 0;
  d->at = d->at < 0 ? 0 : d->at > 4095 ? 4095 : d->at;
  d->last = now;
  return one_of(d->at, n, was);
}

static void turning(int what)
{
  setting_turned = what;
  turned_shown = hw_ms + 900;
}

static void say(int what)
{
  message = what;
  message_shown = hw_ms + 900;
}

/* The trim page, for the slot, or a drum's last slice: one knob for the start and one for the end, each over the whole
 * recording. The start pushes the end along if it gets there, and lets it back; the end stops at the start. FX held
 * puts back whichever the knob moves. */
#define SHORTEST 64

static void trim(int which, int now, int reset)
{
  sound_t s = store_sound(slot, last_key[slot]);
  uint32_t whole = store_extent(s.first), start = s.start, end = s.end + 1, turn = (uint32_t)(now > 4070 ? 4095 : now);

  if (s.first == NO_BLOCK || (reset && slot >= MELODIC)) {
    return; /* a slice hasn't one place that it belongs */
  }
  whole = whole > s.end ? whole : s.end + 1;
  if (whole <= SHORTEST || whole > 1UL << 20) {
    return;
  }
  if (which == KNOB_A) {
    trim_end = trim_end ? trim_end : end;
    start = reset ? 0 : (whole - SHORTEST) * turn / 4095;
    end = trim_end > start + SHORTEST ? trim_end : start + SHORTEST;
  } else {
    end = reset ? whole : SHORTEST + (whole - SHORTEST) * turn / 4095;
    end = end > start + SHORTEST ? end : start + SHORTEST;
    trim_end = end;
  }
  end = end > whole ? whole : end;
  store_trim(slot, last_key[slot], start, end - 1);
}

/* The page after that: how the slot's keys play, and which way the sound, or a drum's last slice, does. Left for one,
 * right for the other. */
static void play_mode(int which, int now, int reset)
{
  int was = which == KNOB_A ? store_gate(slot) : store_sound(slot, last_key[slot]).back;
  int on = reset ? 0 : now > 2048 + 100 ? 1 : now < 2048 - 100 ? 0 : was;

  if (which == KNOB_A) {
    store_set_gate(slot, on);
  } else {
    store_turn(slot, last_key[slot], on);
  }
  turning(VIEW_MODE + which);
}

static void turn_to(int p)
{
  page = p;
  trim_end = 0;
  knobs_rest();
}

/* What the pitch knob's set to, in tenths of a semitone up from how it was recorded */
static int pitch_set(void)
{
  return (sequencer.sounds[slot].pitch - 13) * 10 + sequencer.sounds[slot].fine;
}

/* ---- a pitch that follows the tempo: as fast as makes the sound's own beat the pattern's, as a record's sped up ---- */

static uint32_t leading; /* the tempo that they follow */

/* How much faster that is, of 65536 */
static uint32_t pace_of(int s)
{
  const uint32_t own = follows[s], r = own ? (leading * 655360 + own / 2) / own : 65536; /* it's as it was recorded if it has no beat */

  return r > 4 * 65536 ? 4 * 65536 : r < 65536 / 4 ? 65536 / 4 : r;
}

/* Every ms */
static void follow_tempo(void)
{
  static uint32_t since;
  static uint32_t paces[SLOTS];
  static int next;
  const int pulsed = sequencer.follows && sequencer.heard, now = pulsed ? sequencer.heard : sequencer.tempo;
  int found;

  if (now == (int)leading) {
    since = hw_ms;
  } else if (!pulsed || away(now, (int)leading, 1) || hw_ms - since > 1000) { /* pulses that come a little unevenly mustn't make it warble */
    leading = (uint32_t)now;
  }
  next = (next + 1) % SLOTS;
  if (follows[next] != FREE && (found = tempo_of(next)) != TEMPO_UNKNOWN) {
    follows[next] = (uint16_t)found;
  }
  for (int s = 0; s < SLOTS; s++) {
    const uint32_t pace = follows[s] == FREE ? 0 : pace_of(s);

    if (pace != paces[s]) {
      paces[s] = pace;
      voices_pace(s, pace);
    }
  }
}

/* What that is in tenths of a semitone, or what the knob's set to */
static int pitch_now(void)
{
  int low = -240, high = 240;

  if (follows[slot] == FREE) {
    return pitch_set();
  }
  for (const uint32_t r = pace_of(slot); low < high; ) {
    const int middle = (low + high + 480) / 2 - 240;

    if (voice_ratio(middle) + 189 < r) { /* half a tenth */
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return low;
}

/* What's here is new, so nothing's known of its tempo */
static void follow_afresh(int s)
{
  follows[s] = follows[s] == FREE ? FREE : 0;
}

/* An octave either way. Each semitone has some room, so that it can be found, and the tenths between are what's left. After the last
 * there's a place for it to follow the tempo: FOLLOWING, or once it does, not before STILL. With sound held it's slower, from where it
 * was: 40 for each tenth. */
#define FOLLOWING 4010
#define STILL 3985
static int pitch_at(int now, int slowly)
{
  static int from, at;
  int n = now < 32 ? 0 : now > 32 + 3888 ? 3888 : now - 32, part = n % 162, t;

  if (!slowly) {
    return n / 162 * 10 + (part < 30 ? 0 : part >= 132 ? 10 : 1 + (part - 30) * 9 / 102) - 120;
  }
  if (knobs[KNOB_A].first) {
    from = pitch_now();
    at = now;
  }
  t = from + (now - at) / 40;
  return t < -120 ? -120 : t > 120 ? 120 : t;
}

/* The semitone goes in the steps, as stock's does; the tenths are the sound's own, wherever it's played. So a lock, which
 * is for some of the steps, is only to a semitone */
static void change_pitch(int tenths, int lock)
{
  const int nearest = (tenths + 5 + 1000) / 10 - 100, fine = tenths - nearest * 10;

  if (!lock && sequencer.sounds[slot].fine != fine) {
    sequencer_fine(slot, fine);
  }
  if (sequencer.sounds[slot].pitch != 13 + nearest || lock) {
    sequencer_change(slot, PITCH, (uint8_t)(13 + nearest), lock);
  }
}

static void change(int which, int value, int lock)
{
  if (*setting(&sequencer.sounds[slot], which) != value || lock) {
    sequencer_change(slot, which, (uint8_t)value, lock);
  }
}

/* What's just been played by number k is to stop when that's let go */
static void hold(int k, int key, int where)
{
  voice_hold(slot);
  holding[k].on = 1;
  holding[k].slot = slot;
  holding[k].key = key;
  holding[k].where = where;
  holding[k].since = voices_now;
}

static void let_go_of(int k)
{
  if (holding[k].on) {
    holding[k].on = 0;
    voice_let_go(holding[k].slot, holding[k].key);
    sequencer_lasted(holding[k].where, holding[k].slot, holding[k].key, voices_now - holding[k].since);
  }
}

/* Tenths up to four steps, then halves up to 14, then all of it: 64 for each, so that they aren't hard to find */
static int length_at(int now)
{
  int n = now / 64;

  return n < 40 ? n + 1 : n < 60 ? 40 + (n - 39) * 5 : 0;
}

/* What can be recorded: line in only if there's something in it, and the microphone only if there isn't, as stock has it */
static int offered(int source)
{
  return source == FROM_INSIDE || any_input || source == (audio.line_in > 0 ? FROM_LINE : FROM_MIC);
}

static void input_check(void)
{
  static int was = -1;

  if (recording >= 0 || audio.codec_id < 0 || (offered(recorder.source) && audio.line_in == was)) {
    return;
  }
  if (!offered(recorder.source)) {
    recorder_from(audio.line_in > 0 ? FROM_LINE : FROM_MIC);
    say(recorder.source == FROM_MIC ? VIEW_MIC : VIEW_LINE);
  } else {
    recorder_input();
  }
  was = audio.line_in;
}

/* The modes that follow need something in line in, so they're only offered with something there, as stock has it, or if all the
 * inputs are offered whatever the jack says */
static void sync_to(int mode)
{
  sync_mode(mode);
  sequencer_follow(sync_follows()); /* which stops it, if that's changed */
  say(VIEW_SYNC + mode);
}

static int followable(void)
{
  return audio.line_in > 0 || any_input;
}

static void sync_check(void)
{
  if (sync.mode >= 2 && audio.line_in == 0 && !any_input && recording < 0) { /* it's been pulled out: still sending, if it was */
    sync_to(sync.mode & 1);
  }
}

/* record's held: what to record, how loud it must be to start, and how good it's to be */
static void record_turned(int which, int now)
{
  if (recording >= 0) {
    return; /* they can't change now */
  }
  if (record_page) { /* LO, STD, HI */
    static const uint8_t grades[3] = { LO, STD, HI };

    if (which == KNOB_A) {
      recorder.grade = grades[one_of(now, 3, recorder.grade == LO ? 0 : recorder.grade == STD ? 1 : 2)];
    }
  } else if (which == KNOB_A) {
    int n = 0, choice = 0;

    for (int s = 0; s < SOURCES; s++) {
      choice = s == recorder.source ? n : choice;
      n += offered(s);
    }
    choice = one_of(now, n, choice);
    for (int s = 0; s < SOURCES; s++) {
      if (offered(s) && !choice-- && s != recorder.source) {
        recorder_from(s);
      }
    }
  } else {
    recorder.trigger = now * TRIGGERS / 4096;
  }
}

/* The knob's been turned to `now`, 0-4095 */
static void turned(int which, int now, uint32_t keys)
{
  int locking = keys & KEY(K_WRITE) && sequencer.playing;
  const int back = keys & KEY(K_FX) && effect_key < 0; /* FX by itself puts back what's turned. Under an effect they're for playing with, as ever */

  if (setting_clock) {
    const uint32_t minutes = lcd.seconds / 60;

    setting_clock = 2;
    lcd_clock((which == KNOB_A ? (uint32_t)(now * 24 / 4096) * 60 + minutes % 60 : minutes / 60 * 60 + (uint32_t)(now * 60 / 4096)) * 60);
    return;
  }
  if (keys & KEY(K_FX)) {
    fx_used = 1;
    fx_menu = 0;
  }

  if (keys & KEY(K_SOUND) && keys & KEY(K_FX)) { /* what muting does */
    if (which == KNOB_A) {
      const int way = from_here(which, now, MUTES, voices_muting);

      if (way != voices_muting) {
        voices_mute(voices_muted, way);
      }
    }
  } else if (about) { /* the scale its keys play; or how a drum's cut, and into how many */
    if (slot >= MELODIC) {
      const int was = recorder_chops(slot);
      const int is = which == KNOB_A ? (was & 31) | (from_here(which, now, 2, was >> 5) ? CHOPS_EVEN : 0) : (from_here(which, now, 16, (was & 31) - 1) + 1) | (was & CHOPS_EVEN);

      turning(VIEW_CHOPS);
      if (is != was) {
        recorder.chops[slot - MELODIC] = (uint8_t)is;
        recorder_chop(slot);
        last_key[slot] = last_key[slot] < (is & 31) ? last_key[slot] : (uint8_t)((is & 31) - 1);
      }
    } else if (which == KNOB_A) {
      turning(VIEW_SCALE);
      sequencer_scale(slot, from_here(which, now, SCALES, voices_scale[slot]));
    }
  } else if (step_held >= 0) { /* A: its note or slice. B: its length, but for drums that aren't gates */
    cell_t c = sequencer_get(step_held, slot);
    cell_t was = c;

    if (which == KNOB_A) {
      c.note = (uint8_t)((c.note & 0xf0) | now >> 8);
    } else if (c.sized || store_gate(slot)) {
      cell_lasts(&c, length_at(now));
    }
    step_used = 1;
    if (c.note != was.note || c.sized != was.sized || c.less != was.less) {
      sequencer_set(step_held, slot, c);
      if (which == KNOB_A) {
        last_key[slot] = c.note & 15;
        if (!sequencer.playing) {
          if (voice_play(slot, c.note & 15, c.settings, NOW) && store_gate(slot)) {
            hold(step_held, c.note & 15, -1);
          }
        }
      }
    }
  } else if (keys & KEY(K_BPM)) {
    bpm_used = 1;
    turning((tempo_page ? VIEW_SLICES : VIEW_SWING) + which);
    if (tempo_page && which == KNOB_A) {
      recorder.even = one_of(now, 2, recorder.even);
    } else if (tempo_page) {
      sequencer.change = one_of(now, CHANGES, sequencer.change);
    } else if (which == KNOB_A) {
      sequencer.swing = now * 65 / 4096;
    } else {
      sequencer.tempo = 60 + now * 181 / 4096;
    }
  } else if (keys & KEY(K_RECORD)) {
    record_turned(which, now);
  } else if (page == 2) {
    trim(which, now, back);
  } else if (page == 3) {
    play_mode(which, now, back);
  } else {
    int what = page * 2 + which, value;
    settings_t plain = PLAIN;

    if (back) { /* to how it was recorded */
      value = *setting(&plain, what);
      if (what == PITCH) {
        follows[slot] = FREE;
        sequencer_fine(slot, 0);
      }
    } else if (what == PITCH) {
      const int slowly = (keys & KEY(K_SOUND)) != 0, follow = follows[slot] != FREE;

      write_used |= locking;
      turning(PITCH + 1);
      if (follow && (locking || (!slowly && now >= STILL))) { /* all of it does, whatever's in the steps */
        return;
      }
      if (!slowly && !locking && now >= FOLLOWING) {
        change_pitch(0, 0); /* for new steps, and for when it doesn't any more */
        follows[slot] = 0;
        return;
      }
      value = pitch_at(now, slowly);
      follows[slot] = FREE;
      change_pitch(value, locking);
      value = sequencer.sounds[slot].pitch;
    } else if (what == VOLUME) {
      value = 1 + now * 63 / 4096;
    } else if (what == FILTER) { /* low-pass to the left, high-pass to the right, none in the middle */
      value = now < 1948 ? 1 + now * 31 / 1948 : now > 2147 ? 32 + (now - 2148) * 31 / 1948 : 63;
    } else {
      value = now * 64 / 4096;
    }
    write_used |= locking;
    change(what, value, locking);
    turning(what + 1);
  }
}

/* One of them, each time. Call every few ms. */
static void knobs_poll(uint32_t keys)
{
  static int which;
  int now = steady(which);

  if (!knobs[which].turned && away(now, knobs[which].rest, 100)) {
    knobs[which].turned = knobs[which].first = 1;
    knobs[which].now = -100;
  }
  if (away(now, knobs[which].now, which == KNOB_A && page == 0 && !(keys & ~(KEY(K_WRITE) | 0xffffUL)) ? 11 : 24)) { /* the pitch has the most places */
    knobs[which].moved = hw_ms;
    knobs[which].now = now;
    if (knobs[which].turned) {
      turned(which, now, keys);
      knobs[which].first = 0;
    }
  } else if (knobs[which].turned && hw_ms - knobs[which].moved > 1000) {
    knobs[which].rest = knobs[which].now;
    knobs[which].turned = 0;
  }
  which ^= 1;
}

/* ---- the keys ---- */

static void step_pressed(int k)
{
  cell_t c = sequencer_get(k, slot);

  step_held = k;
  step_pattern = sequencer_pattern();
  step_used = 0;
  step_at = hw_ms;
  step_new = !c.note;
  knobs_rest();
  if (step_new) {
    c.sized = slot < MELODIC || store_gate(slot);
    c.less = 0;
    c.note = (uint8_t)((c.sized ? 0xf0 : 0x10) | last_key[slot]);
    c.settings = sequencer.sounds[slot];
    sequencer_set(k, slot, c);
    if (!sequencer.playing) {
      if (voice_play(slot, last_key[slot], c.settings, NOW) && store_gate(slot)) {
        hold(k, last_key[slot], -1);
      }
    }
  }
}

static void step_let_go(void)
{
  if (!step_new && !step_used) {
    cell_t none = { 0, PLAIN, 0, 0 };

    sequencer_set(step_held, slot, none);
  }
  step_held = -1;
  knobs_rest();
}

/* Held for a second with nothing else done, a step that was there already is copied, as stock does: its note, and its pitch, volume,
 * filter and resonance, are what new steps and the keys get. Then it's not taken away as it's let go. It isn't done for a
 * step that's only just been put there, which has them already. Its length stays its own, since nothing would show that new
 * ones were getting it. */
#define COPY_AFTER 1000

static void step_waited(uint32_t keys)
{
  const cell_t c = sequencer_get(step_held, slot);

  if (step_used || step_new || !c.note || hw_ms - step_at < COPY_AFTER || keys != KEY(step_held) || knobs[0].turned || knobs[1].turned) {
    return;
  }
  step_used = 1;
  last_key[slot] = c.note & 15;
  sequencer.sounds[slot] = c.settings;
  say(VIEW_STEP_COPIED);
}

/* A drum step plays once, or more: round and round */
static void repeats(void)
{
  static const uint8_t after[16] = { 1, 2, 3, 4, 6, 6, 8, 8, 1, 1, 1, 1, 1, 1, 1, 1 };
  cell_t c = sequencer_get(step_held, slot);

  if (slot >= MELODIC && c.note) {
    c.note = (uint8_t)((c.note & 15) | (c.sized ? 1 : after[c.note >> 4]) << 4);
    c.sized = c.less = 0;
    sequencer_set(step_held, slot, c);
  }
  step_used = 1;
}

#define HOUR (60UL * 60000)
#define LOWEST 210 /* hundredths of a volt: below this nothing's written to the chip */

/* Flashes a light for a moment: 3 if it couldn't save, 4 if the memory's full */
static void warn(int light)
{
  warning = light - 1;
  warning_shown = hw_ms + 1500;
}

static void record(int k, uint32_t volts)
{
  if (!store.block || audio.codec_id < 0) {
    return; /* there's a light flashing for that already */
  }
  if (volts < LOWEST) {
    warn(3);
    return;
  }
  if (sequencer.playing && recorder.source != FROM_INSIDE) {
    sequencer_play(0);
  }
  if (recorder_start()) {
    recording = k;
    previewing = -1;
    if (recorder.source != FROM_INSIDE) { /* or it's another that's to be played, into this one */
      slot = k;
      step_held = -1;
      turn_to(0);
    }
  } else {
    warn(4);
  }
}

static void number_pressed(int k, uint32_t keys, uint32_t volts)
{
  if (keys & KEY(K_SOUND) && keys & KEY(K_WRITE)) {
    if (copy_to >= MELODIC) { /* a second number is a slice, for the last one played to go to */
      copy_slice = k;
    } else {
      copy_to = k;
    }
  } else if (keys & KEY(K_SOUND) && keys & KEY(K_FX)) {
    voices_mute(voices_muted ^ 1UL << k, voices_muting);
    say(voices_muted >> k & 1 ? VIEW_MUTED : VIEW_HEARD);
  } else if (keys & KEY(K_SOUND)) {
    int inside = recording >= 0 ? recorder_going() : 0;

    if (inside == 2) { /* only choosing: it'd be in the recording */
      slot = k;
      turn_to(0);
      return;
    }
    /* It's heard for as long as the key's held. Each press of a drum that's chosen already goes on to its next slice,
     * as stock does. */
    for (int i = 0; slot == k && k >= MELODIC && i < 16; i++) {
      last_key[k] = (last_key[k] + 1) & 15;
      if (store_sound(k, last_key[k]).first != NO_BLOCK) {
        break;
      }
    }
    slot = k;
    turn_to(0);
    if (inside) {
      recorder_ignore(1); /* before it can be heard */
    }
    if (voice_play(slot, last_key[slot], sequencer.sounds[slot], NOW)) {
      hold(k, last_key[slot], -1);
      previewing = inside ? k : -1;
    } else if (inside && previewing < 0) {
      recorder_ignore(0);
    }
  } else if (keys & KEY(K_RECORD) && !(keys & KEY(K_PATTERN))) {
    if (recording < 0) {
      record(k, volts);
    }
  } else if (keys & KEY(K_FX) && !(keys & KEY(K_BPM))) {
    effect_key = k;
    fx_used = fx_menu = 1;
  } else if (keys & KEY(K_PATTERN)) {
    if (keys & KEY(K_WRITE)) {
      sequencer_copy(sequencer_chosen(), k);
      write_used = 1;
    } else {
      sequencer_choose(k, chaining++);
    }
  } else if (keys & KEY(K_BPM)) {
    audio_volume(k);
    turning(VIEW_VOLUME);
    bpm_used = 1;
  } else if (keys & KEY(K_WRITE) || !editing) {
    if (last_key[slot] != k) { /* the knobs were for the last slice */
      last_key[slot] = (uint8_t)k;
      if (page >= 2) {
        turn_to(page);
      }
    }
    if (recording >= 0) {
      previewing = -1;
      recorder_listen();
    }
    int played = voice_play(slot, k, sequencer.sounds[slot], NOW), gate = store_gate(slot), where = -1;

    if (voices_muted >> slot & 1) {
      say(VIEW_MUTED); /* or it'd seem to be broken */
    }
    if (keys & KEY(K_WRITE)) {
      write_used = 1;
      where = sequencer_record(slot, k, gate);
    }
    if (played && gate) {
      hold(k, k, where);
    }
  } else {
    step_pressed(k);
  }
}

/* And everything that was set for it goes back: whatever's put there next starts afresh */
static void remove_sound(int s)
{
  store_delete(s);
  store_set_gate(s, 0);
  sequencer_plain(s);
  voices_mute(voices_muted & ~(1UL << s), voices_muting);
  follows[s] = FREE;
  if (s < MELODIC) {
    voices_scale[s] = SCALE_MINOR;
  } else {
    recorder.chops[s - MELODIC] = 0;
  }
  last_key[s] = s < MELODIC ? 4 : 0;
}

static void controls(uint32_t keys, uint32_t pressed, uint32_t let_go, uint32_t volts)
{
  if ((pressed | let_go) & ~0xffffUL) {
    knobs_rest();
  }
  for (int k = 0; k < 16; k++) {
    if (!(keys & KEY(k)) || pressed & KEY(K_PLAY)) {
      let_go_of(k);
    }
  }
  if (previewing >= 0 && !holding[previewing].on) {
    previewing = -1;
    recorder_ignore(0);
  }
  recorder_watch(keys & KEY(K_RECORD) && !(keys & ~(KEY(K_RECORD) | KEY(K_FX) | KEY(K_WRITE)))
                 && (recorder.source == FROM_INSIDE || !sequencer.playing || !sync_follows()));
  if (step_held >= 0) {
    if (pressed & (KEY(K_SOUND) | KEY(K_PATTERN) | KEY(K_WRITE)) || sequencer_pattern() != step_pattern) {
      step_held = -1; /* it's not about that step any more */
    } else if (!(keys & KEY(step_held))) {
      step_let_go();
    } else {
      step_waited(keys);
    }
  }
  if (pressed & KEY(K_WRITE)) {
    write_used = 0;
    write_at = hw_ms;
  }
  if (pressed & KEY(K_FX)) {
    fx_used = fx_menu = 0;
  }
  if (keys & KEY(K_SOUND) && keys & KEY(K_FX)) { /* for muting */
    fx_used = 1;
    about = 0;
  }
  if (!(keys & KEY(K_SOUND))) {
    about = 0;
  }
  if (pressed & KEY(K_PATTERN)) {
    chaining = 0;
  }
  if (pressed & (KEY(K_PATTERN) | KEY(K_RECORD)) && keys & KEY(K_PATTERN) && keys & KEY(K_RECORD)) {
    sequencer_clear(sequencer_chosen());
    say(VIEW_CLEARED);
  }
  if (pressed & (KEY(K_SOUND) | KEY(K_RECORD)) && keys & KEY(K_SOUND) && keys & KEY(K_RECORD) && !(keys & KEY(K_WRITE))
      && store_filled(slot)) {
    remove_sound(slot);
    deleted = 1;
    say(VIEW_DELETED);
  }
  if (!copying && keys & KEY(K_SOUND) && keys & KEY(K_WRITE)) {
    copying = 1;
    copy_to = copy_slice = -1;
    write_used = 1;
  } else if (copying && !(keys & KEY(K_SOUND) && keys & KEY(K_WRITE))) { /* it happens as either's let go */
    copying = 0;
    write_used = 1;
    if (copy_to >= 0) {
      const int copied = store_copy(slot, last_key[slot], copy_to, copy_slice);

      say(copied ? VIEW_COPIED : VIEW_NOT_COPIED);
      if (copied) {
        follow_afresh(copy_to);
      }
      if (copied && copy_slice < 0 && copy_to >= MELODIC) {
        if (slot < MELODIC) {
          recorder_chop(copy_to);
        } else { /* it's cut already */
          recorder.chops[copy_to - MELODIC] = recorder.chops[slot - MELODIC];
        }
      }
    }
  }
  if (copying && pressed & (KEY(K_PLAY) | KEY(K_RECORD) | KEY(K_FX)) && recording < 0 && copy_to < 0) { /* stock's keys, and one more */
    backing_up = pressed & KEY(K_PLAY) ? BACKUP_SEND : pressed & KEY(K_RECORD) ? BACKUP_RECEIVE : BACKUP_SEND_STOCK;
    copying = 0;
    step_held = -1;
    sequencer_play(0); /* and whatever else is sounding: nothing would be read for it from here on, so it'd never end */
    return;
  }
  if (pressed & KEY(K_BPM)) {
    bpm_used = step_held >= 0;
    if (step_held >= 0) {
      repeats();
    }
  }
  if (pressed & (KEY(K_BPM) | KEY(K_SOUND)) && keys & KEY(K_BPM) && keys & KEY(K_SOUND) && !(keys & KEY(K_FX)) && step_held < 0) { /* about the sound, and the PO */
    bpm_used = 1;
    about = about % 4 + 1;
  }
  if (pressed & (KEY(K_BPM) | KEY(K_RECORD)) && keys & KEY(K_BPM) && keys & KEY(K_RECORD)) { /* the next sync mode */
    bpm_used = 1;
    sync_to((sync.mode + 1) % (followable() ? SYNC_MODES : 2));
    shown = sync.mode;
    page_shown = hw_ms + 600;
  }
  if (pressed & (KEY(K_FX) | KEY(K_BPM)) && keys & KEY(K_FX) && keys & KEY(K_BPM) && effect_key < 0 && step_held < 0 && !(keys & (KEY(K_SOUND) | KEY(K_RECORD)))) { /* the other two of its settings */
    tempo_page ^= 1;
    turned_shown = hw_ms;
    fx_used = bpm_used = 1;
  }
  if (!(keys & KEY(K_BPM))) {
    tempo_page = 0;
  }
  if (let_go & KEY(K_BPM) && !bpm_used) { /* one of three tempos, in turn */
    sequencer.tempo = sequencer.tempo == 80 ? 120 : sequencer.tempo == 120 ? 140 : 80;
  }
  if (let_go & KEY(K_WRITE)) {
    sequencer_unlock();
    if (!write_used && hw_ms - write_at < 600) {
      editing = !editing;
    }
  }
  if (let_go & KEY(K_FX) && !fx_used) {
    turn_to((page + 1) % 4);
    shown = page;
    page_shown = hw_ms + 600;
  }
  if (pressed & (KEY(K_FX) | KEY(K_RECORD)) && keys & KEY(K_FX) && keys & KEY(K_RECORD) && effect_key < 0) {
    record_page ^= 1; /* light 1 or 2 */
    shown = record_page;
    page_shown = hw_ms + 600;
    fx_used = 1;
  }
  if (pressed & (KEY(K_WRITE) | KEY(K_RECORD)) && keys & KEY(K_WRITE) && keys & KEY(K_RECORD) && !(keys & (KEY(K_SOUND) | KEY(K_PATTERN)))) {
    any_input ^= 1; /* in case the jack's switch can't be read */
    write_used = 1;
    say(any_input ? VIEW_ANY_INPUT : VIEW_AUTO_INPUT);
  }
  for (int k = 0; k < 16; k++) {
    if (pressed & KEY(k)) {
      number_pressed(k, keys, volts);
    }
  }
  if (effect_key >= 0 && !(keys & KEY(K_FX) && keys & KEY(effect_key))) {
    effect_key = -1;
    for (int k = 0; k < 16 && keys & KEY(K_FX); k++) { /* another may still be held */
      effect_key = keys & KEY(k) ? k : effect_key;
    }
  }
  write_used |= effect_key >= 0 && keys & KEY(K_WRITE);
  sequencer_effect(effect_key, editing || keys & KEY(K_WRITE));
  if (pressed & KEY(K_PLAY)) {
    if (!sequencer.playing) {
      turn_to(0);
    }
    if (recording >= 0) {
      previewing = -1;
      recorder_listen();
    }
    sequencer_play(!sequencer.playing); /* either way, whatever was sounding stops */
  }
  if ((hw_ms & 3) == 0) {
    knobs_poll(keys);
  }
}

static uint32_t cut;              /* recorder.lost, when it last looked */
static uint32_t record_keys;      /* what was held when it last looked */

/* While it records, and until what it's recorded is safe. Call as often as possible. `keys` is all of them, as they are now */
static void record_on(uint32_t keys)
{
  sound_t s[16];

  if (recording >= 0) {
    if (keys & ~record_keys & KEY(K_RECORD)) {
      recorder_stop();
    }
    record_keys = keys;
    switch (recorder_poll(!sequencer.playing && !voices_slots() ? 2 : recorder.source != FROM_INSIDE || (sequencer_quiet() > WIPE && voices_spare() > WIPE))) {
    case REC_DONE:
      recorder_sounds(recording, s);
      store_recorded(recording, s);
      desk.recordings++;
      follow_afresh(recording);
      last_key[recording] = recording < MELODIC ? 4 : 0;
      if (slot != recording) {
        slot = recording;
        step_held = -1;
        turn_to(0);
      }
      if (recorder.full) {
        warn(4);
      }
      storing = !sequencer.playing && !voices_slots(); /* or autosave will, in between what's to be loaded to play */
      if (recorder.lost != cut) {
        cut = recorder.lost;
        say(VIEW_CUT_SHORT);
      }
      recording = -1;
      break;
    case REC_FAILED:
      warn(3);
      recording = -1;
      break;
    case REC_NOTHING:
      recording = -1;
    }
    if (recording < 0) {
      knobs_rest();
    }
  } else if (storing) {
    int r = save(storing == 1);

    storing = 2;
    if (r != SAVE_WORKING) {
      storing = 0;
      if (r == SAVE_DONE) {
        saved_shown = hw_ms + 150;
      } else { /* it's still here, and autosave will try again */
        warn(3);
      }
    }
  }
}

/* ---- the lights ---- */

static int step_light(int k)
{
  cell_t c = sequencer_get(k, slot);

  if (sequencer.playing && k == ((sequencer.step + 15) & 15)) {
    return c.note ? LED_OFF : LED_BRIGHT; /* the step that's playing stands out either way */
  }
  return !c.note ? LED_OFF : (c.note & 15) == last_key[slot] ? LED_BRIGHT : LED_DIM;
}

/* These show something of their own while it's the PO that's recorded */
static int own_view(uint32_t keys)
{
  return (keys & (KEY(K_SOUND) | KEY(K_PATTERN) | KEY(K_BPM))) || (keys & KEY(K_FX) && fx_menu);
}

/* As stock has them: dim for what there is, and the one that's chosen flashes. Brightly, so it can be told from the rest */
static int choice_light(int there, int chosen)
{
  return chosen && hw_ms % 320 < 160 ? LED_BRIGHT : there ? LED_DIM : LED_OFF;
}

static void lights(uint32_t keys, int trouble)
{
  static const uint16_t loud[16] = { 23, 32, 45, 64, 91, 128, 181, 256, 362, 512, 724, 1024, 1448, 2048, 2896, 3800 };
  uint32_t sounding = sequencer.playing ? voices_slots() & ~voices_muted : voices_keys(slot);
  int clipped = recorder.clipped && hw_ms - recorder.clipped < 600;

  for (int k = 0; k < 16; k++) {
    int level = LED_OFF;

    if (recording >= 0 && !own_view(keys)) { /* how loud it is, in 3dB steps: dim until there's something to record */
      int going = recorder_going() == 2;

      level = recorder.level >> 3 > loud[k] ? (going ? LED_BRIGHT : LED_DIM) : LED_OFF;
      level = !going && k == recording && hw_ms & 128 ? LED_BRIGHT : level;
      level = clipped && k >= 12 ? (hw_ms & 64 ? LED_BRIGHT : LED_OFF) : level;
    } else if ((int32_t)(warning_shown - hw_ms) > 0) {
      level = k == warning && hw_ms & 128 ? LED_BRIGHT : LED_OFF;
    } else if (copying) {
      level = copy_to >= MELODIC && copy_slice >= 0 ? (k == copy_slice ? LED_BRIGHT : LED_OFF)
              : k == copy_to ? LED_BRIGHT : store_filled(k) ? LED_DIM : LED_OFF;
    } else if (keys & KEY(K_FX) && keys & KEY(K_SOUND)) { /* what's muted flashes */
      level = voices_muted >> k & 1 ? (hw_ms & 128 ? LED_BRIGHT : LED_OFF) : store_filled(k) ? LED_DIM : LED_OFF;
    } else if (keys & KEY(K_FX)) {
      level = sequencer.playing && k == sequencer_effect_now() ? LED_BRIGHT : LED_OFF;
    } else if (keys & KEY(K_SOUND)) {
      level = choice_light(store_filled(k) && (!(voices_muted >> k & 1) || (hw_ms & 511) < 64), k == slot); /* what's muted only blinks */
    } else if (keys & KEY(K_PATTERN)) {
      level = choice_light(store.used >> k & 1, k == sequencer_chosen());
    } else if (keys & KEY(K_BPM) && step_held < 0) {
      level = k == audio.volume ? LED_BRIGHT : k < audio.volume ? LED_DIM : LED_OFF;
    } else if ((int32_t)(saved_shown - hw_ms) > 0 && !sequencer.playing) {
      level = LED_DIM;
    } else if ((int32_t)(page_shown - hw_ms) > 0) {
      level = k == shown ? LED_BRIGHT : LED_OFF;
    } else if (keys == KEY(K_RECORD)) { /* how loud it is, with the loudest lately bright. The top four flash if it's too loud */
      int peak = recorder.peak >> 3;

      level = peak > loud[k] && (k == 15 || peak <= loud[k + 1]) ? LED_BRIGHT : recorder.level >> 3 > loud[k] ? LED_DIM : LED_OFF;
      level = clipped && k >= 12 ? (hw_ms & 64 ? LED_BRIGHT : LED_OFF) : level;
    } else if (trouble && k == trouble - 1) { /* flash 1 for the memory chip, 2 for the audio chip, 3 for saving */
      level = hw_ms & 256 ? LED_BRIGHT : LED_OFF;
    } else if (sequencer.waiting) { /* for a sync pulse */
      level = k == slot && hw_ms & 256 ? LED_BRIGHT : LED_OFF;
    } else if (editing) {
      level = step_light(k);
    } else if (sequencer.playing) { /* the steps go by, as stock has it, over the sounds that can be heard */
      level = k == ((sequencer.step + 15) & 15) ? LED_BRIGHT : sounding >> k & 1 ? LED_DIM : LED_OFF;
    } else {
      level = sounding >> k & 1 ? LED_BRIGHT : k == slot ? LED_DIM : LED_OFF;
    }
    led[k] = (uint8_t)level;
  }
}

/* ---- the screens: all of what they show, for ../screen/view.c to draw, and glass.c on the PO's own ---- */

static void both(view_head_t *h, int sounding, uint32_t at)
{
  moment_t now = { .ms = hw_ms, .hits = voices.played, .setting_clock = setting_clock };
  glass_t g;

  h->muted = (uint16_t)voices_muted;
  h->clock = lcd.going ? (uint16_t)(lcd.seconds / 60) : 0xffff;
  show(h, sounding, at);
  if (lcd.going) {
    voices_swing(&now.below, &now.above);
    glass_draw(h, &now, &g);
    lcd_show(&g);
  }
}

/* The sample's, at the pitch the knob's set to */
static uint16_t sample_tempo(void)
{
  int t = tempo_of(slot);

  if (follows[slot] != FREE) {
    t = follows[slot] ? follows[slot] : t;
    return (uint16_t)(t == TEMPO_UNKNOWN ? 0xffff : ((uint64_t)(uint32_t)t * pace_of(slot) + 32768) >> 16);
  }
  return (uint16_t)(t == TEMPO_UNKNOWN ? 0xffff : ((uint64_t)(uint32_t)t * voice_ratio(pitch_set()) + 32768) >> 16);
}

static void view(uint32_t keys, int trouble, uint32_t volts)
{
  static uint16_t filled;
  static uint32_t filled_at = 1;
  view_head_t h = { .slot = (uint8_t)slot, .key = last_key[slot] };
  settings_t s = sequencer.sounds[slot];
  uint32_t at = 0;
  int sounding = voice_at(slot, &at), tempo;

  if (filled_at != store.edits + 2) {
    filled_at = store.edits + 2;
    filled = 0;
    for (int k = 0; k < SLOTS; k++) {
      filled |= (uint16_t)(store_filled(k) << k);
    }
  }
  if (slot >= MELODIC && sounding >= 0) { /* the slice that's playing, whoever's playing it */
    h.key = (uint8_t)sounding;
  }
  h.pattern = (uint8_t)(keys & KEY(K_PATTERN) ? sequencer_chosen() : sequencer_pattern());
  h.step = (uint8_t)(sequencer.playing && !sequencer.waiting ? (sequencer.step + 15) & 15 : VIEW_NONE);
  h.playing = (uint8_t)sequencer.playing;
  h.editing = (uint8_t)editing;
  h.hold = recording >= 0 && !own_view(keys) ? HOLD_RECORD : copying ? HOLD_COPY : keys & KEY(K_FX) && fx_menu && !(keys & (KEY(K_RECORD) | KEY(K_SOUND))) ? HOLD_FX : about ? HOLD_INFO : setting_clock == 2 ? HOLD_CLOCK : keys & KEY(K_SOUND) && keys & KEY(K_FX) ? HOLD_MUTE : keys & KEY(K_SOUND) ? HOLD_SOUND : keys & KEY(K_PATTERN) ? HOLD_PATTERN : step_held >= 0 ? HOLD_STEP
           : keys & KEY(K_BPM) && !(keys & KEY(K_RECORD)) ? HOLD_BPM : keys & KEY(K_WRITE) ? HOLD_WRITE : keys & KEY(K_RECORD) ? HOLD_RECORD
           : HOLD_NONE;
  h.turned = (uint8_t)((int32_t)(turned_shown - hw_ms) > 0 && (setting_turned < VIEW_SCALE || about) ? setting_turned : 0);
  h.muting = (uint8_t)voices_muting;
  tempo = sequencer.follows && sequencer.heard ? sequencer.heard : sequencer.tempo;

  h.tempo = (uint8_t)(tempo > 255 ? 255 : tempo);
  h.swing = (uint8_t)sequencer.swing;
  h.volume = (uint8_t)audio.volume;
  h.trouble = (uint8_t)trouble;
  h.chain_at = (uint8_t)sequencer.at;
  h.chain_length = (uint8_t)sequencer.length;
  h.page = (uint8_t)page;
  h.saved = (int32_t)(saved_shown - hw_ms) > -850 && saved_shown ? VIEW_JUST_SAVED : sequencer_unsaved() ? VIEW_UNSAVED : VIEW_ALL_SAVED;
  for (int k = 0; k < 16; k++) {
    cell_t c = sequencer_get(k, slot);

    h.notes |= (uint16_t)((c.note != 0) << k);
    h.same |= (uint16_t)((c.note && (c.note & 15) == last_key[slot]) << k);
    if (k == step_held) {
      h.held_step = (uint8_t)k;
      h.held_note = c.note;
      h.held_sized = c.sized;
      h.held_length = (uint8_t)(c.sized ? cell_length(c) : 0);
      s = c.settings;
    }
  }
  for (int k = 0; k < 16; k++) {
    h.effects |= (uint16_t)((sequencer_effect_at(sequencer_pattern(), k) != FX_NONE) << k);
  }
  h.effect = (uint8_t)(!sequencer.playing || sequencer_effect_now() == FX_NONE ? (effect_key >= 0 ? effect_key : VIEW_NONE)
                       : sequencer_effect_now());
  h.message = (uint8_t)((int32_t)(message_shown - hw_ms) > 0 ? message : VIEW_NOTHING);
  h.copy_to = (uint8_t)(copying && copy_to >= 0 ? copy_to : VIEW_NONE);
  h.copy_slice = (uint8_t)(copying && copy_slice >= 0 ? copy_slice : VIEW_NONE);
  h.gate = (uint8_t)store_gate(slot);
  if (h.hold == HOLD_RECORD) {
    h.level = (uint8_t)recorder_meter(recorder.level);
    h.peak = (uint8_t)recorder_meter(recorder.peak);
    h.copy_to = (uint8_t)(recording >= 0 ? recording : VIEW_NONE);
    h.setup = (uint8_t)(recorder.trigger | recorder.grade << 4 | record_page << 6);
    h.input = (uint8_t)((recorder.source == FROM_LINE ? INPUT_LINE : recorder.source == FROM_INSIDE ? INPUT_INSIDE : 0) | (recording < 0 ? 0 : recorder_going() == 2 ? INPUT_GOING : INPUT_WAITING)
                        | (recording >= 0 && recorder.preparing ? INPUT_PREPARING : 0)
                        | (recorder.clipped && hw_ms - recorder.clipped < 600 ? INPUT_CLIPPED : 0));
    h.left = (uint16_t)left_tenths();
    h.so_far = (uint16_t)(AT_STD(recorder_so_far(), recorder.grade) * 10 / 23438);
  }
  h.sounding = (uint16_t)voices_slots();
  h.filled = filled;
  h.used = (uint16_t)store.used;
  h.volts = (uint8_t)(volts / 2);
  h.pitch = s.pitch;
  h.loudness = s.volume;
  h.filter = s.filter;
  h.resonance = s.resonance;
  h.fine = s.fine;
  if (follows[slot] != FREE) {
    const int t = pitch_now(), nearest = (t + 5 + 1000) / 10 - 100;

    h.pitch = (uint8_t)(nearest < -12 ? 1 : 13 + nearest);
    h.fine = (int8_t)(t - nearest * 10);
  }
  h.sample_tempo = sample_tempo();
  h.info = (uint8_t)about;
  h.scale = slot < MELODIC ? voices_scale[slot] : 0;
  h.ways = (uint8_t)((recorder.even ? WAYS_EVEN : 0) | sequencer.change * WAYS_CHANGE | (tempo_page ? WAYS_SECOND : 0) | (follows[slot] != FREE ? WAYS_FOLLOWS : 0));
  if (slot >= MELODIC) {
    sound_t all;

    h.chops = (uint8_t)(recorder_chops(slot) | (store_filled(slot) && !recorder_chop_whole(slot, &all) ? CHOPS_MIXED : 0));
  }
  if (h.hold == HOLD_INFO) {
    h.left = (uint16_t)left_tenths();
  }
  both(&h, sounding >= 0, at);
}

/* ---- saving: once nothing's been touched for a moment, playing or not ---- */

/* Call once a ms. 1 if it couldn't be saved. */
static int autosave(uint32_t keys, uint32_t volts)
{
  static uint32_t quiet, edits, stepped;
  static uint32_t tweaked;
  static uint8_t given_up, soon, silent; /* silent: only settings, so the lights needn't say */
  const int sounding = sequencer.playing || voices_slots();
  uint32_t wait;
  int start, r;

  if (keys) {
    quiet = 0;
    return given_up;
  }
  if (edits != sequencer.edits + store.edits + tweaks) { /* trimming needs no key held, so it starts the wait again */
    edits = sequencer.edits + store.edits + tweaks;
    broken_off |= saving_now;
    given_up = saving_now = 0;
    quiet = 0;
    soon = tweaked != tweaks; /* from the app, there's no more to come but another of those */
    tweaked = tweaks;
  }
  wait = soon ? 400 : 1500;
  if (++quiet < wait || given_up || (!saving_now && volts < LOWEST)) {
    return given_up;
  }
  /* While anything plays, each step of it has to fit in before anything has to be loaded again. If it doesn't, it's put off */
  if (sounding && saving_now && quiet != wait) {
    const uint32_t needs = store_save_wipes() ? WIPE : STEP;

    if (hw_ms - stepped < 3 || sequencer_quiet() <= needs || voices_spare() <= needs) {
      quiet--;
      return given_up;
    }
  }
  if (saving_now && silent && hw_ms - stepped < 6) {
    return given_up; /* there's no hurry, and each step of it holds up the keys */
  }
  start = !saving_now || quiet == wait;
  if (start) {
    silent = !sequencer_unsaved();
    if (silent && hw_ms - stepped < 12) {
      return given_up;
    }
    if (silent) {
      stepped = hw_ms;
      if (!(broken_off || settings_differ()) || hw_ms - knobs[0].moved < 2000 || hw_ms - knobs[1].moved < 2000) {
        if (!sounding) {
          store_tidy();
        }
        return given_up;
      }
    }
  }
  saving_now = 1;
  r = save(start);
  stepped = hw_ms;
  switch (r) {
  case SAVE_DONE:
    saving_now = broken_off = 0;
    deleted = 0; /* that's been seen to, if one was deleted as a pattern played */
    if (!silent) {
      saved_shown = hw_ms + 150;
    }
    desk.written = store.written;
    break;
  case SAVE_FAILED:
    saving_now = 0;
    broken_off = 1;
    given_up = 1;
  }
  return given_up;
}

/* ---- turning itself off, once nothing's been touched for long enough: 5 minutes, or 60 with something in line in, as stock ---- */

#define OFF_AFTER (audio.line_in > 0 ? HOUR : 5UL * 60000)

/* Call once a ms, with all the keys that are held. It may not come back */
static void off_poll(uint32_t held, int trouble, uint32_t volts)
{
  static uint32_t touched, pulses, answers;
  const int armed = recording >= 0 && recorder_going() == 1, following = sequencer.playing && sequencer.follows && sync.pulses == pulses;

  pulses = sync.pulses;
  if (armed || following) { /* it's only waiting: for something to record, or for pulses that have stopped or never came. Not for ever, or the batteries go */
    if (hw_ms - touched >= HOUR && !held) {
      armed ? recorder_stop() : sequencer_play(0);
      touched = hw_ms;
    }
  }
  if (held || desk.sequence != answers || (sequencer.playing && !following) || (voices_slots() && !armed && !following) || (recording >= 0 && !armed) || storing || deleted || (hw_ms - knobs[0].moved < 100) || (hw_ms - knobs[1].moved < 100)) {
    touched = hw_ms;
  }
  answers = desk.sequence; /* a computer reading it counts as well */
  if (hw_ms - touched < OFF_AFTER || armed || following || !sleep_can()) {
    return;
  }
  if (trouble != 1 && (unsaved_yet())) { /* it hasn't been able to save, so it'd be lost */
    touched += 10000;
    return;
  }
  view_head_t h = { .hold = HOLD_ASLEEP, .step = VIEW_NONE, .slot = (uint8_t)slot, .key = last_key[slot], .held_step = VIEW_NONE, .effect = VIEW_NONE,
                    .tempo = (uint8_t)sequencer.tempo, .pattern = (uint8_t)sequencer_chosen(), .volts = (uint8_t)(volts / 2) };

  tempo_stop();
  both(&h, 0, 0);
  for (uint32_t from = hw_ms; hw_ms - from < 600; ) { /* for the screen app to see: it can't be reached after this */
  }
  sleep_now();
}

/* ---- backups: see backup.h. Everything else waits ---- */

static void backing_up_lights(void)
{
  for (int k = 0; k < 16; k++) {
    int on = backup.stage == BACKUP_WAITING ? k == 0 && hw_ms & 256
             : backup.stage < BACKUP_DONE ? k * 100 / 16 <= backup.percent
             : backup.stage == BACKUP_DONE ? 1 : (k == 0 || k == 3 || k == 12 || k == 15) && hw_ms & 256;

    led[k] = (uint8_t)(on ? LED_BRIGHT : LED_OFF);
  }
}

static void backing_up_view(uint32_t volts)
{
  view_head_t h = { .hold = HOLD_BACKUP, .copy_to = (uint8_t)backup.mode, .copy_slice = (uint8_t)backup.stage, .step = VIEW_NONE,
                    .slot = (uint8_t)slot, .key = last_key[slot], .held_step = VIEW_NONE, .effect = VIEW_NONE };

  h.level = (uint8_t)(backup.stage == BACKUP_DONE ? 100 : backup.percent > 99 ? 99 : backup.percent);
  h.left = (uint16_t)backup.left;
  h.tempo = (uint8_t)sequencer.tempo;
  h.pattern = (uint8_t)sequencer_chosen();
  h.volts = (uint8_t)(volts / 2);
  both(&h, 0, 0);
}

/* There's another index on the chip since a parcel came, so nothing here is right any more */
static void renewed(void)
{
  if (parcel.renewed) {
    wait_us(200000); /* for the Integrator to see that it's been heard */
    NVIC_SystemReset();
  }
}

static void visiting_lights(void)
{
  for (int k = 0; k < 16; k++) {
    led[k] = (uint8_t)(desk.block >= (uint32_t)k * 16 ? LED_DIM : LED_OFF);
  }
}

static void visiting_view(uint32_t volts)
{
  view_head_t h = { .hold = HOLD_DESK, .step = VIEW_NONE, .slot = (uint8_t)slot, .key = last_key[slot], .held_step = VIEW_NONE, .effect = VIEW_NONE };

  h.level = (uint8_t)(desk.block * 100 / 256);
  h.tempo = (uint8_t)sequencer.tempo;
  h.pattern = (uint8_t)sequencer_chosen();
  h.volts = (uint8_t)(volts / 2);
  both(&h, 0, 0);
}

/* Call instead of everything else, as often as possible, while backing_up. `keys` are all that are held. 1 once it's over: 2 if
 * what's on the chip is new */
static int back_up(uint32_t keys, uint32_t volts)
{
  static int tried, source;
  static uint32_t before, still;
  static int was;
  int fresh, stage;

  if (!backup.mode) {
    int unsaved = unsaved_yet();

    if (voices_slots()) {
      return 0;
    }
    if (unsaved && !tried && volts >= LOWEST) {
      tried = 1;
      storing = 1;
      return 0;
    }
    tried = 0;
    if (unsaved || (backing_up == BACKUP_RECEIVE && volts < LOWEST)) {
      warn(3);
      return 1;
    }
    if (backing_up != BACKUP_RECEIVE && !audio.plugged) {
      say(VIEW_NO_CABLE);
      return 1;
    }
    source = recorder.source;
    before = 0xffffffff;
    backup_start(backing_up);
    if (backing_up == BACKUP_RECEIVE) {
      recorder_from(FROM_LINE);
      audio_set(0x2a, 0xc0); /* it holds back what's too loud */
    } else {
      audio_set(0x20, 0x00); /* the same whatever the volume */
      audio_set(0x21, 0x00);
    }
  }
  stage = backup_poll();
  if (keys || (stage != BACKUP_WAITING && stage < BACKUP_DONE) || stage != was) {
    still = hw_ms;
    was = stage;
  }
  if (keys & ~before || hw_ms - still > HOUR / 12) { /* or it's been waiting for one, or for someone to see how it went, for five minutes */
    still = hw_ms;
    if (stage >= BACKUP_DONE) {
      fresh = backup_end();
      if (backing_up == BACKUP_RECEIVE) {
        recorder_from(source);
      } else {
        audio_volume(audio.volume);
      }
      return 1 + fresh;
    }
    backup_cancel();
  }
  before = keys;
  return 0;
}

/* A change from a computer: desk_words, as the screen app's edits.js makes them. It does what the knobs and keys would. What it was, as desk.h's DESK_ */
static int edit(void)
{
  const int what = desk_words[0] >> 10, x = desk_words[0] & 1023, a = x >> 4 & 15, b = x & 15, v = desk_words[1], was = slot;
  const uint32_t more = desk_words[2] | (uint32_t)desk_words[3] << 15;

  if (recording >= 0 || storing || deleted) {
    return DESK_SAVING;
  }
  tweaks++;
  switch (what) {
  case EDIT_SOUND: /* x: the slot, 4 bits, and which setting, 4 bits */
    switch (b) {
    case SOUND_PITCH: /* tenths of a semitone, from -120, or 1000 to follow the tempo */
      if (v > 300 && v != 1000) {
        return DESK_WRONG;
      }
      slot = a;
      change_pitch(v == 1000 ? 0 : v - 120, 0);
      slot = was;
      follows[a] = v != 1000 ? FREE : follows[a] == FREE ? 0 : follows[a];
      return DESK_DONE;
    case SOUND_VOLUME:
    case SOUND_FILTER:
    case SOUND_RESONANCE:
      if (v > 63 || (!v && b != SOUND_RESONANCE)) {
        return DESK_WRONG;
      }
      sequencer_change(a, VOLUME + b - SOUND_VOLUME, (uint8_t)v, 0);
      return DESK_DONE;
    case SOUND_GATE:
      store_set_gate(a, v != 0);
      return DESK_DONE;
    case SOUND_MUTED:
      voices_mute(v ? voices_muted | 1UL << a : voices_muted & ~(1UL << a), voices_muting);
      return DESK_DONE;
    case SOUND_SCALE:
      if (a >= MELODIC || v >= SCALES) {
        return DESK_WRONG;
      }
      sequencer_scale(a, v);
      return DESK_DONE;
    case SOUND_CHOPS: /* how many, + CHOPS_EVEN */
      if (a < MELODIC || v >= 2 * CHOPS_EVEN || !(v & 31) || (v & 31) > 16) {
        return DESK_WRONG;
      }
      recorder.chops[a - MELODIC] = (uint8_t)v;
      recorder_chop(a);
      last_key[a] = last_key[a] < (v & 31) ? last_key[a] : (uint8_t)((v & 31) - 1);
      return DESK_DONE;
    }
    return DESK_WRONG;
  case EDIT_TRIM: { /* x: the slot, and the slice; v: 15 bits of its start; then 15 of its end; then the rest of both, 5 each, and which way it plays */
    uint32_t start = (uint32_t)v | (uint32_t)(desk_words[3] & 31) << 15, end = desk_words[2] | (uint32_t)(desk_words[3] >> 5 & 31) << 15;
    const sound_t s = store_sound(a, b);
    uint32_t whole = store_extent(s.first);

    whole = whole > s.end ? whole : s.end + 1;
    if (s.first == NO_BLOCK || whole < SHORTEST || end < start + SHORTEST - 1) {
      return DESK_WRONG;
    }
    end = end < whole ? end : whole - 1; /* the app doesn't know where it ends till it's read all of it */
    start = start <= end + 1 - SHORTEST ? start : end + 1 - SHORTEST;
    store_trim(a, b, start, end);
    store_turn(a, b, desk_words[3] >> 10 & 1);
    trim_end = a == slot ? 0 : trim_end;
    return DESK_DONE;
  }
  case EDIT_CELL: /* x: the step, and the slot; v: the pattern, 4 bits, and the note, 8 bits; then 24 bits of settings, and 4 of tenths to take off its length */
    if (v >> 12 || (more >> 24 & 15) > 9 || more >> 28 || (!(v & 255) && more >> 24)) {
      return DESK_WRONG;
    }
    if (step_held == a && slot == b) {
      step_held = -1; /* letting it go isn't to take it out */
    }
    return sequencer_write(v >> 8, a, b, more & 0xffffff, (uint8_t)v, (int)(more >> 24)) ? DESK_DONE : DESK_FULL;
  case EDIT_NOTE: /* x: the step, the slot, SIZED at 8 and the top bit of the pattern; v: the rest of it, 3 bits, then 4 of tenths, and the note */
  case EDIT_LOCK: { /* x: the step, the slot, and at 8 which: volume, filter or resonance, or 0 for pitch; v: the pattern, 4 bits, and what it is, 6 bits */
    const int p = what == EDIT_NOTE ? (x >> 9) << 3 | v >> 12 : v >> 8;
    const uint8_t *raw;
    settings_t s = sequencer.sounds[b];
    uint32_t w;
    int note, less;

    if (p >= PATTERNS || (what == EDIT_NOTE && ((v >> 8 & 15) > 9 || (!(v & 255) && v >> 8 & 15))) || (what == EDIT_LOCK && ((v & 255) > 63 || (!(v & 255) && x >> 8 != 3) || (x < 256 && (v & 255) > 31)))) {
      return DESK_WRONG;
    }
    raw = sequencer_raw(p, a, b, &note, &less);
    w = raw[0] | (uint32_t)raw[1] << 8 | (uint32_t)raw[2] << 16;
    if (note || what == EDIT_NOTE) { /* a note has all four */
      w = note && w ? w : 0;
      s.pitch = w & 31 ? w & 31 : s.pitch;
      s.volume = w >> 6 & 63 ? w >> 6 & 63 : s.volume;
      s.filter = w >> 12 & 63 ? w >> 12 & 63 : s.filter;
      s.resonance = w ? w >> 18 & 63 : s.resonance;
      w = s.pitch | (w & SIZED) | (uint32_t)s.volume << 6 | (uint32_t)s.filter << 12 | (uint32_t)s.resonance << 18;
    } else if (!w) {
      w = (uint32_t)s.resonance << 18;
    }
    if (what == EDIT_NOTE) {
      note = v & 255;
      less = v >> 8 & 15;
      w = note ? (w & ~(uint32_t)SIZED) | (x & 256 ? SIZED : 0) : 0;
    } else {
      const int at = 6 * (x >> 8);

      w = (w & ~((x < 256 ? 31UL : 63UL) << at)) | (uint32_t)(v & 63) << at;
    }
    if (step_held == a && slot == b) {
      step_held = -1;
    }
    return sequencer_write(p, a, b, w, (uint8_t)note, less) ? DESK_DONE : DESK_FULL;
  }
  case EDIT_EFFECT: /* x: the pattern, and the step */
    if (v > FX_NONE) {
      return DESK_WRONG;
    }
    sequencer_put_effect(a, b, v);
    return DESK_DONE;
  case EDIT_CLEAR:
    return x >= PATTERNS ? DESK_WRONG : sequencer_clear(x) ? DESK_DONE : DESK_FULL;
  case EDIT_COPY: /* x: from, and to */
    return a == b ? DESK_WRONG : sequencer_copy(a, b) ? DESK_DONE : DESK_FULL;
  case EDIT_PO:
    if (x == PO_TEMPO && v >= 60 && v <= 240) {
      sequencer.tempo = v;
    } else if (x == PO_SWING && v <= 64) {
      sequencer.swing = v;
    } else if (x == PO_VOLUME && v < 16) {
      audio_volume(v);
    } else if (x == PO_MUTING && v < MUTES) {
      voices_mute(voices_muted, v);
    } else if (x == PO_EVEN && v < 2) {
      recorder.even = v;
    } else if (x == PO_CHANGE && v < CHANGES) {
      sequencer.change = v;
    } else {
      return DESK_WRONG;
    }
    return DESK_DONE;
  case EDIT_CHAIN: /* x: 1 if these are the first; v: up to three patterns, 4 bits each, the first lowest, and how many */
    if (x > 1 || !(v >> 12) || v >> 12 > 3) {
      return DESK_WRONG;
    }
    for (int i = 0; i < v >> 12; i++) {
      sequencer_choose(v >> 4 * i & 15, !x || i);
    }
    return DESK_DONE;
  case EDIT_DELETE: /* x: the slot */
    if (x >= SLOTS) {
      return DESK_WRONG;
    }
    if (store_filled(x)) {
      remove_sound(x);
      desk.recordings++;
    }
    return DESK_DONE;
  case EDIT_CUT: /* x: a drum, to be cut again as it's set to be */
    if (x < MELODIC || x >= SLOTS) {
      return DESK_WRONG;
    }
    recorder_chop(x);
    return DESK_DONE;
  case EDIT_PLAY: /* x: the slot, and its key: to hear it. Not held, so it plays to its end */
    tempo_stop(); /* it has the voices' memory while it's finding one, and starts again once they've finished */
    voice_play(a, b, sequencer.sounds[a], NOW);
    return DESK_DONE;
  }
  return DESK_WRONG;
}

/* A computer wants to read what's on the chip, so it all has to be there, and nothing else can be using it. 1 once it's been let in, and 0 if it can't be */
static int let_in(uint32_t held, uint32_t volts)
{
  static int tried;

  if (sequencer.playing || recording >= 0 || held) {
    desk_answer(held && !sequencer.playing ? DESK_KEY : DESK_PLAYING);
    return 0;
  }
  if (unsaved_yet() || deleted) {
    if (!tried && !storing && volts >= LOWEST) {
      tried = 1;
      storing = 1;
      deleted = 0;
    }
    desk_answer(storing ? DESK_SAVING : DESK_CANNOT_SAVE); /* it asks again */
    return 0;
  }
  tried = 0;
  if (storing || voices_slots()) { /* one that rings on: that'd be silent if it were cut off, and it's soon over */
    desk_answer(DESK_SAVING);
    return 0;
  }
  while (recorder_cut_poll()) { /* it uses what the voices do */
  }
  tempo_stop();
  desk_enter();
  return 1;
}

static void hear(const int16_t *frames, int n)
{
  if (backup.mode) {
    if (backup.mode == BACKUP_RECEIVE) {
      backup_hear(frames, n);
    }
    return;
  }
  sync_hear(frames, n);
  recorder_hear(frames, n);
}

int main(void)
{
  static const char *const troubles[] = { 0, "NO SOUNDS ON THE CHIP", "NO AUDIO CHIP", "COULD NOT SAVE" };
  uint32_t before = 0, held = 0, spent = 0, pulses = 0, then, reported, measured, volts;
  int trouble = 0; /* as in troubles, and view.h */
  int draws = 0;   /* columns of the wave there's time for */
  int visiting = 0;
  uint32_t time;
  int woken = sleep_woken(&time);

  if (!hw_init()) {
    publish("NO CRYSTAL", 0);
    for (;;) {
    }
  }
  volts = supply();
  voices_init();
  audio_start(hear); /* its supply was on when the memory chip answered before, so it goes first */
  if (!store_open()) {
    trouble = 1;
  } else if (audio.codec_id < 0) {
    trouble = 2;
  }
  if (audio.codec_id >= 0) {
    recorder_init();
  }
  while (slot < SLOTS - 1 && !store_filled(slot)) {
    slot++;
  }
  if (!store_filled(slot)) {
    slot = 0;
  }
  sequencer_init();
  for (int s = 0; s < MELODIC; s++) {
    last_key[s] = 4; /* its own pitch */
  }
  settings_restore();
  setting_clock = !woken;
  if (woken) {
    lcd_clock(time);
    for (int ms = 0; ms < 12; ms++) { /* what woke it does nothing else */
      wait_us(1000);
      held = spent = before = keys_read();
    }
  }
  for (int k = 0; k < 6; k++) { /* three readings of each */
    knobs[k & 1].now = knobs[k & 1].rest = steady(k & 1);
  }
  publish(troubles[trouble], volts);
  then = reported = measured = hw_ms;
  for (;;) {
    if (visiting) { /* a computer's reading the chip: nothing else goes on till it's done, or a key's pressed */
      if (hw_ms != then) {
        then = hw_ms;
        held = keys_read();
        audio_poll();
        lcd_poll();
        visiting_lights();
        if ((then & 15) == 0) {
          visiting_view(volts);
        }
        if (held) {
          desk_leave(DESK_KEY);
          visiting = 0;
          renewed();
          before = spent = 0; /* and then it does what it always does */
          continue;
        }
      }
      visiting = desk_serve();
      if (!visiting) {
        renewed();
      }
      continue;
    }
    if (backing_up) {
      if (hw_ms != then) {
        then = hw_ms;
        held = keys_read();
        audio_poll();
        lcd_poll();
        if (backup.mode) {
          backing_up_lights();
          if ((then & 15) == 0) {
            backing_up_view(volts);
          }
        } else {
          lights(0, trouble);
        }
      }
      if (storing) {
        record_on(held);
      } else {
        int over = back_up(held, volts);

        if (over) {
          backing_up = 0;
          spent = before = held;
          if (over == 2) { /* start again, from what's there now */
            store_open();
            sequencer_init();
            settings_restore();
            recorder_cut_forget();
            desk.recordings++;
            show_again();
            step_held = -1;
            trouble = 0;
          }
        }
      }
      continue;
    }
    if (hw_ms != then) {
      uint32_t keys = keys_read();

      then = hw_ms;
      if (keys != held || keys_moving) {
        recorder_click(keys != held);
      }
      held = keys;
      spent = recording >= 0 ? KEY(K_RECORD) : spent & keys; /* once it's recording, record only stops it, until it's let go after that */
      keys &= ~spent;
      if (keys & ~before) {
        setting_clock = 0;
      }
      if (keys || recording >= 0 || storing || deleted) {
        tempo_stop();
      }
      if (recording >= 0 && recorder.source != FROM_INSIDE) {
        before = keys; /* the others do nothing */
      } else if (!storing) { /* until then, what's pressed waits */
        int was = recording;

        controls(keys, keys & ~before, before & ~keys, volts);
        before = keys;
        if (recording >= 0 && was < 0) {
          record_keys = held;
        }
      }
      if (deleted && !trouble && !storing && recording < 0 && !sequencer.playing && !voices_slots()) {
        deleted = 0;
        storing = volts >= LOWEST;
      }
      switch (desk_poll()) {
      case 1:
        visiting = let_in(held, volts);
        break;
      case 2:
        by_hand();
        desk_made(edit());
        looked = known();
      }
      if (visiting) {
        continue;
      }
      follow_tempo();
      lights(keys, trouble);
      audio_poll();
      lcd_poll();
      input_check();
      sync_check();
      if ((!trouble || trouble == 3) && recording < 0 && !storing) {
        trouble = autosave(keys, volts) ? 3 : 0;
      }
      if (then - measured > 1000 && recording < 0) { /* while it plays too, or it'd go on saving as the batteries run out */
        measured = then;
        volts = supply();
      }
      if (then - reported > 1000 && !sequencer.playing && !voices_slots() && recording < 0) {
        reported = then;
        volts = supply();
        publish(troubles[trouble], volts);
      }
      if ((then & 127) == 5) {
        by_hand();
      }
      if ((then & 15) == 0) {
        if (desk_open()) {
          desk.crc[0] = unsaved_yet();
          desk.written = store.written;
        }
        view(keys, trouble, volts);
      }
      off_poll(held, trouble, volts);
      draws = 1;
    }
    if (sync.pulses != pulses) {
      pulses = sync.pulses;
      if (sequencer.follows) {
        sequencer_pulse(sync.at + SYNC_LATE);
      }
    }
    sequencer_poll();
    if (recording >= 0 || storing) {
      record_on(held);
    }
    if (!voices_feed()) {
      if (draws && !storing) { /* only when every voice has all it can hold */
        int more = 1;

        draws = 0;
        /* A copy's hits come first. As much as there's time for, but never into the next ms, since the knobs are only looked at in some of them */
        for (int i = sequencer.playing || voices_slots() ? 2 : 20; i && more && hw_ms == then; i--) {
          more = recorder_cut_poll();
        }
        if (!more && !show_feed() && !trouble && !held && recording < 0 && !sequencer.playing && !voices_slots()) {
          int whose = slot;

          for (int s = 0; s < SLOTS; s++) { /* what follows the tempo has to know its own, whether or not it's chosen */
            whose = follows[s] == 0 && tempo_of(slot) != TEMPO_UNKNOWN && tempo_of(s) == TEMPO_UNKNOWN ? s : whose;
          }
          tempo_poll(whose);
        }
      } else if (recording < 0 && !storing) {
        __WFI(); /* the lights' timer wakes it, at least four times a ms */
      }
    }
  }
}

/* ---- starting up ---- */

extern uint32_t __stack_top[], __bss_start[], __bss_end[], __data_start[], __data_end[], __data_from[], __image_end[];
extern uint32_t __view_start[], __view_end[];

void *memset(void *to, int v, unsigned n)
{
  for (volatile uint8_t *p = to; n--; ) {
    *p++ = (uint8_t)v;
  }
  return to;
}

void *memcpy(void *to, const void *from, unsigned n)
{
  const uint8_t *q = from;

  for (volatile uint8_t *p = to; n--; ) {
    *p++ = *q++;
  }
  return to;
}

void __aeabi_memcpy(void *to, const void *from, unsigned n)
{
  memcpy(to, from, n);
}

void __aeabi_memclr4(void *to, unsigned n)
{
  memset(to, 0, n);
}

__attribute__((noreturn)) void reset_handler(void)
{
  uint32_t *from = __data_from;

  for (volatile uint32_t *p = __view_start; p < __view_end; p++) {
    *p = 0;
  }
  for (volatile uint32_t *p = __data_start; p < __data_end; p++) {
    *p = *from++;
  }
  for (volatile uint32_t *p = __bss_start; p < __bss_end; p++) {
    *p = 0;
  }
  main();
  for (;;) {
  }
}

/* It can't go on, but it can say so, and not leave a light burning. */
static void fault_handler(void)
{
  leds_dark();
  publish("CRASHED", 0);
  for (;;) {
  }
}

void DMA_IRQHandler(void);
void TIMER1_IRQHandler(void);
void PendSV_Handler(void);

#define F fault_handler
__attribute__((section(".vectors"), used)) static void (*const vectors[16 + 40])(void) = {
  (void (*)(void))__stack_top, reset_handler, F, F, F, F, F, 0, 0, 0, 0, F, F, 0, PendSV_Handler, F,
  [16 + DMA_IRQn] = DMA_IRQHandler,
  [16 + TIMER1_IRQn] = TIMER1_IRQHandler,
};

/* What the Pocket Integrator and its dashboard read first, in po-firmware's layout.
 *
 * The dashboard only looks for a kit on firmware it knows. "groove" is futel's old name, so using
 * it gets our report read. It also means that installing futel afterwards leaves its patterns
 * alone, and that they can be backed up meanwhile: they're in the top 52KB, untouched. */
__attribute__((section(".fwinfo"), used)) static const struct {
  uint32_t magic;
  uint16_t layout, size;
  char app[16], model[8], version[40], built[24];
  uint32_t *image_bytes;
  uint32_t data_top_bytes;
  struct desk_clock *clock;
  report_t *kit;
  uint32_t kit_bytes, tone;
  desk_t *desk; /* ours, in the first of two words that are to be 0 */
  uint32_t reserved;
} info = { 0x57464F50UL, 4, 128, "groove", "PO33", VERSION, __DATE__ " " __TIME__, __image_end,
           52 * 1024, &desk_clock, &report, REPORT_BYTES, 0, &desk, 0 };
