/* Up to four sounds at once, each played straight off the memory chip. */
#ifndef VOICE_H
#define VOICE_H
#include <stdint.h>

#define VOICES 4

/* How a sound's played, as stock stores it in each step of a pattern */
typedef struct {
  uint8_t pitch;     /* 1-31: semitones, 13 is as recorded */
  uint8_t volume;    /* 1-63, 32 is as recorded */
  uint8_t filter;    /* 1-31 low-pass, 32-62 high-pass, 63 off */
  uint8_t resonance; /* 0-63 */
  int8_t fine;       /* ours, and not in the steps: tenths of a semitone on from the pitch, -5 to 4 */
} settings_t;
#define PLAIN ((settings_t){ 13, 32, 63, 32, 0 })

/* Times are in output samples (46875 a second), against voices_now. They can be wrapped. */
extern volatile uint32_t voices_now;     /* the start of the next block to be rendered */
#define NOW 0, 0
void voices_init(void);
/* `key` 0-15 is a pitch or slice. Starts at `when` if `timed`, or else as soon as it can. 1 if it will. */
int voice_play(int slot, int key, settings_t s, int timed, uint32_t when);
/* The same at a set time, but only as much of it as takes this long at its own speed. It's a length of sound, not of
 * time, which is what fits stock's loops and scratches: they aren't cut short by it. So an octave up it's over in half as
 * long, and backwards it's that much from its beginning, reversed */
int voice_play_some(int slot, int key, settings_t s, uint32_t when, uint32_t most);
uint32_t voice_lasts(int slot, int key, settings_t s); /* to its end, in output samples. 0 if it's empty */
uint32_t voices_busy(uint32_t when); /* the slots that'll be sounding then, as bits, those that start just then too */
/* For the loops. Mark notes where every voice has got to at `when`. Repeat, later, sends each slot that's still sounding
 * back to its mark. What's finished stays so, and what's begun since in a slot with no mark is cut. */
void voices_mark(uint32_t when);
void voices_repeat(uint32_t when);
void voice_change(int slot, settings_t s);      /* the note sounding now */
/* What muting does. MUTE_AUDIO: they run on, and new notes of theirs do too, but none of it's heard, so they're where they would have been
 * once they are. What can't be heard gives up its place to what can. MUTE_TRIGGER: they stop, and nothing of theirs starts */
enum { MUTE_AUDIO, MUTE_TRIGGER, MUTES };
void voices_mute(uint32_t slots, int way); /* as bits, and one of those */
extern volatile uint32_t voices_muted;
extern volatile int voices_muting;
enum { SCALE_MINOR, SCALE_MAJOR, SCALE_MINOR_5, SCALE_MAJOR_5, SCALE_CHROMATIC, SCALES };
extern uint8_t voices_scale[8];    /* which each melodic slot's keys play: see sequencer_scale */
void voices_pace(int slot, uint32_t ratio); /* it goes this much faster than it was recorded, 65536 for the same, whatever its pitch is set to; its keys
                                    * go up and down from there. 0 for its pitch to count again */
uint32_t voice_ratio(int tenths);  /* how much faster it goes that many tenths of a semitone up: 65536 is as it was */
/* The furthest the output's been from the middle since this was last asked, each way */
void voices_swing(int *below, int *above);
void voices_stop(void);
void voice_hold(int slot);         /* the slot's note is to end at voice_let_go */
void voice_let_go(int slot, int key);
uint8_t *voices_lend(uint32_t *size); /* their memory, for something else. They stop dead, and none play until voices_return */
void voices_return(void);
/* Effects, numbered as stock's keys are, from 0. The voices do these; the rest are the sequencer's. */
enum { FX_LOOP_16, FX_LOOP_12, FX_LOOP_SHORT, FX_LOOP_SHORTER, FX_UNISON, FX_UNISON_LOW, FX_OCTAVE_UP, FX_OCTAVE_DOWN,
       FX_STUTTER_4, FX_STUTTER_3, FX_SCRATCH, FX_SCRATCH_FAST, FX_SIX_EIGHT, FX_RETRIGGER, FX_REVERSE, FX_NONE };
/* From `when`, for all of them. What goes in time with the beat (its length in samples) counts from `origin`. Tell it again
 * at each step, so that it stays in time. */
void voices_effect(int effect, uint32_t when, uint32_t origin, uint32_t beat);
uint32_t voices_spare(void);       /* output samples until the first of them needs more off the chip */
int voices_feed(void);             /* keeps their buffers full; call as often as possible. 0 if they are */
uint32_t voices_keys(int slot);    /* the keys of this slot that are sounding, as bits */
uint32_t voices_slots(void);       /* the slots that are sounding, as bits */
int voice_at(int slot, uint32_t *at); /* the key of the note sounding, and the sample it's reached; -1 if none is */
extern struct {
  uint32_t played, refused;        /* a drum is refused when all four voices are melodic */
  volatile uint32_t ran_out;       /* samples that weren't there in time */
  volatile uint32_t tardy;         /* timed notes that weren't ready in time */
} voices;
#endif
