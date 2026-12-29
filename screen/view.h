/* What the sampler shows: a small description of its state, and the one piece of code that draws it.
 *
 * The sampler keeps a view_t at the very start of its RAM. The screen app reads it through the Pocket Integrator
 * and draws it with view.c; the clip-on screen's firmware will call the same view.c on the same view_t. */
#ifndef VIEW_H
#define VIEW_H
#include <stdint.h>

#define VIEW_ADDRESS 0x20000000UL
#define VIEW_MAGIC 0x30315756UL /* "VW10". Change it if anything below does */
#define VIEW_WAVE 120           /* columns */
#define VIEW_NONE 0xff

enum { HOLD_NONE, HOLD_SOUND, HOLD_PATTERN, HOLD_BPM, HOLD_STEP, HOLD_WRITE, HOLD_RECORD, HOLD_COPY, HOLD_FX, HOLD_BACKUP, HOLD_INFO, HOLD_CLOCK, HOLD_ASLEEP, HOLD_SCALE, HOLD_CHOPS /* those two were 0.18's */, HOLD_MUTE, HOLD_DESK };
enum { VIEW_NOTHING, VIEW_DELETED, VIEW_COPIED, VIEW_NOT_COPIED, VIEW_CLEARED,
       VIEW_SYNC /* and the mode, 0-5 */, VIEW_MIC = VIEW_SYNC + 6, VIEW_LINE, VIEW_ANY_INPUT, VIEW_AUTO_INPUT, VIEW_STOP_TO_SAVE, VIEW_CUT_SHORT, VIEW_NO_CABLE, VIEW_MUTED, VIEW_HEARD, VIEW_STEP_COPIED };
enum { VIEW_MODE = 5, VIEW_DIRECTION, VIEW_SWING, VIEW_TEMPO, VIEW_SLICES, VIEW_CHANGE, VIEW_VOLUME, VIEW_SCALE, VIEW_CHOPS }; /* in turned. The last two are with HOLD_INFO, and the five before with HOLD_BPM */
enum { WAYS_EVEN = 1, WAYS_CHANGE = 2 /* times CHANGE_, 0-2 */, WAYS_SECOND = 8, WAYS_FOLLOWS = 16 }; /* in ways: drums are cut evenly, the knobs are for the second two of the BPM menu, and the slot's pitch follows the tempo */
enum { CHOPS_ARE_EVEN = 0x20, CHOPS_MIXED = 0x40 }; /* in chops: not where the hits are; and the slices aren't all of one recording, so it can't be cut again */
enum { INPUT_LINE = 1, INPUT_WAITING = 2, INPUT_GOING = 4, INPUT_CLIPPED = 8, INPUT_INSIDE = 16, INPUT_PREPARING = 32 }; /* in input: from line in, or the PO itself, not the microphone; and so on */
enum { VIEW_WELL, VIEW_NO_SOUNDS, VIEW_NO_AUDIO, VIEW_NOT_SAVED };
enum { VIEW_ALL_SAVED, VIEW_UNSAVED, VIEW_JUST_SAVED };

typedef struct {
  uint32_t before;             /* counts changes. It's written last and `after` first, and read the other way */
  uint32_t magic;              /* round, so if they're the same nothing changed on the way */
  uint8_t slot, key;           /* the one selected, and its last note or slice: all from 0 */
  uint8_t pattern, step;       /* the step playing, or VIEW_NONE */
  uint8_t playing, editing, hold, turned; /* turned: 1-4 while pitch, volume, filter or resonance is, and then VIEW_ */
  uint8_t tempo, swing, volume, trouble;
  uint8_t chain_at, chain_length, page, saved; /* page 0-3: pitch and volume, the filter, trim, mode and direction */
  uint16_t notes, same;        /* steps with a note of this slot; and those with the last note played */
  uint16_t sounding, filled;   /* slots */
  uint16_t used;               /* patterns */
  uint8_t volts;               /* the supply, in fiftieths */
  uint8_t head;                /* the column that's sounding, or VIEW_NONE */
  uint8_t pitch, loudness, filter, resonance; /* as settings_t in voice.h */
  uint32_t length;             /* of the sound or slice, in samples */
  uint8_t held_step, held_note; /* with HOLD_STEP. The note's as in pattern_t */
  uint8_t from, to;            /* the columns that are this sound or slice */
  uint8_t wave_id, wave_ready; /* a new id for each new wave, and how many columns are done */
  uint8_t effect, message;     /* the effect on, 0-15, or VIEW_NONE */
  uint32_t start;              /* of the sound or slice, in samples from the start of the recording */
  uint16_t effects;            /* steps with one in the pattern */
  uint8_t copy_to, copy_slice; /* with HOLD_COPY. VIEW_NONE if not chosen yet. With HOLD_RECORD, where it's being recorded to */
  uint8_t level, peak;         /* with HOLD_RECORD: how loud it is now, and lately, 0-84 with 8 for each 6dB */
  uint8_t input;               /* INPUT_ */
  uint8_t setup;               /* 16 x the quality of the sound that's shown: 0 STD, 1 HI, 2 LO. But with HOLD_RECORD: trigger, 0 for off or 1-15 for -54dB up by 3s; + 16 x quality, 0 STD, 1 HI, 2 LO; + 64
                                * if the knob is for quality */
  uint16_t left, so_far;       /* with HOLD_RECORD: tenths of a second. With HOLD_BACKUP: seconds to go; and in `copy_to`, `copy_slice` and
                                * `level`, its mode and stage (backup.h), and how far it's got in hundredths */
  uint8_t gate, back;          /* how the slot plays, and which way the sound or slice does */
  uint8_t held_sized;          /* held_note has a length, not how many times... */
  uint8_t held_length;         /* ...and it's this many tenths of a step, or 0 for all of the sound */
  uint16_t muted;              /* slots */
  uint16_t sample_tempo;       /* tenths of a BPM, at the pitch the knob's set to. 0 if it has none, 0xffff if that's not known yet */
  uint16_t clock;              /* minutes since midnight, or 0xffff if there isn't one */
  int8_t fine;                 /* tenths of a semitone on from the pitch */
  uint8_t info;                /* with HOLD_INFO, where the scale or chops are too: the page of it on the PO's own screen, 1-4. `left` is the room there is */
  uint8_t scale;               /* what the slot's keys play: SCALE_, in voice.h */
  uint8_t ways;                /* WAYS_ */
  uint8_t chops;               /* how many slices a drum's cut into, 1-16, + CHOPS_. 0 for a melodic one, and before 0.18 */
  uint8_t muting;              /* what that does, MUTE_ in voice.h: 0 for only what's heard, 1 for not starting at all */
  uint32_t after;
} view_head_t;

typedef struct {
  view_head_t head;
  uint8_t wave[VIEW_WAVE];     /* how loud each column is, 0-255 */
} view_t;
_Static_assert(sizeof(view_head_t) == 88, "the app reads this many");

/* How much is left in two AAAs, of 100, from their volts x 50. They fall quickly, then slowly, then quickly. None at all is where
 * it can't save any more. Alkaline: rechargeable ones say less than they have until they're nearly empty */
static inline int battery(int volts)
{
  static const uint8_t at[][2] = { { 105, 0 }, { 110, 9 }, { 115, 20 }, { 120, 33 }, { 125, 47 }, { 130, 60 }, { 140, 80 }, { 150, 95 }, { 155, 100 } };

  if (volts <= at[0][0]) {
    return 0;
  }
  for (unsigned i = 1; i < sizeof at / sizeof at[0]; i++) {
    if (volts < at[i][0]) {
      return at[i - 1][1] + (volts - at[i - 1][0]) * (at[i][1] - at[i - 1][1]) / (at[i][0] - at[i - 1][0]);
    }
  }
  return 100;
}

void view_draw(const view_t *v); /* the whole picture, with draw.h */
#endif
