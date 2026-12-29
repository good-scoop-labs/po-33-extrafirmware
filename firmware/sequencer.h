/* Plays and changes patterns, in stock's format. Changed ones are kept here until they're saved. */
#ifndef SEQUENCER_H
#define SEQUENCER_H
#include <stdint.h>
#include "voice.h"
#include "store.h"

#define CHAIN 128

extern struct {
  int playing;
  int tempo;             /* 60-240 */
  int swing;             /* 0-64: how late every second step is, in 1/128ths of a step */
  uint8_t chain[CHAIN];  /* patterns, from 0 */
  int length, at;        /* of the chain, and where in it */
  int step;              /* the next, 0-15 */
  uint8_t effects[PATTERNS][8]; /* as in store_t */
  settings_t sounds[SLOTS]; /* what the knobs are set to for each: for keys and new steps */
  uint32_t edits;        /* goes up with every change that wants saving */
  uint32_t refused;      /* changes there was no room to keep */
  int change;            /* CHANGE_: when a pattern that's chosen as another plays starts */
  int follows;           /* sync pulses, instead of the tempo */
  int heard;             /* their tempo, or 0 if it's not known yet */
  int waiting;           /* for the first of them */
} sequencer;

typedef struct {
  uint8_t note;          /* as in pattern_t; 0 for none */
  settings_t settings;
  uint8_t sized;         /* its high half is a length, as a melodic one's always is, not how many times */
  uint8_t less;          /* and that's this many tenths of a step too long, 0-9 */
} cell_t;
#define LONGEST 140
int cell_length(cell_t c); /* in tenths of a step, 1-LONGEST, or 0 for all of the sound */
void cell_lasts(cell_t *c, int tenths);
enum { PITCH, VOLUME, FILTER, RESONANCE };
/* Once the one that's playing ends, as stock has it; or on the next step, from its own first or from the same place */
enum { CHANGE_AT_END, CHANGE_RESTART, CHANGE_IN_PLACE, CHANGES };
uint8_t *setting(settings_t *s, int which);

void sequencer_init(void);
void sequencer_poll(void);               /* call as often as possible */
void sequencer_play(int on);              /* if it follows, it waits for a pulse */
void sequencer_follow(int on);
void sequencer_pulse(uint32_t when);     /* one's come: the step it starts is to sound then */
void sequencer_choose(int pattern, int add); /* alone, or added to the chain */
int sequencer_chosen(void);              /* the one last chosen, which may be waiting for the end of the bar */
int sequencer_pattern(void);             /* the one playing or, if none is, the one chosen */

/* Steps of the pattern playing */
cell_t sequencer_get(int step, int slot);
void sequencer_set(int step, int slot, cell_t c);
int sequencer_copy(int from, int to);     /* 0 if there's no room to keep it */
int sequencer_clear(int pattern);
/* One of its steps, just as it's stored: see pattern_t. 0 if there's no room to keep it */
int sequencer_write(int pattern, int step, int slot, uint32_t settings, uint8_t note, int less);
const uint8_t *sequencer_raw(int pattern, int step, int slot, int *note, int *less); /* the three bytes of its settings */
void sequencer_put_effect(int pattern, int step, int effect);
int sequencer_record(int slot, int key, int gated); /* on the nearest step to now. Where that was, or -1 */
void sequencer_lasted(int where, int slot, int key, uint32_t samples); /* and how long it was held for */
/* An effect (voice.h's FX_) held now, over any in the pattern, or -1 for none. FX_NONE is to hear it without. It
 * begins and ends with a step. If `lock`, each step from here gets it */
void sequencer_effect(int effect, int lock);
int sequencer_effect_now(void);          /* the one that's on, held or not */
int sequencer_effect_at(int pattern, int step);
/* A setting's been changed: for what's sounding now and, if `lock`, for each step from here until
 * sequencer_unlock */
void sequencer_change(int slot, int which, uint8_t value, int lock);
void sequencer_unlock(void);
void sequencer_fine(int slot, int fine); /* the rest of its pitch: for all it plays */
void sequencer_scale(int slot, int scale); /* what its keys play, in patterns too */
void sequencer_plain(int slot);          /* the knobs are set to nothing in particular */

uint32_t sequencer_quiet(void);          /* output samples until something has to be loaded to play, as far as is known */

int sequencer_unsaved(void);
int sequencer_save(int start, const void *settings); /* as store_save, with those: change_t's */
#define SEQUENCER_LENDS (6 * sizeof(pattern_t))
void *sequencer_lend(void);              /* its patterns' memory, if they're all saved. It mustn't be asked for any until: */
void sequencer_return(void);
#endif
