/* The sounds and patterns on the memory chip, in the stock PO-33's own layout: see ../chip/LAYOUT.md.
 *
 * Saving can change patterns, effects, tempo, the chain, and which part of which recording each sound is. It can't
 * change a recording: it writes only to blocks that no sound uses, here or in the index on the chip or the one
 * before that. So what's been deleted is still there until the second save after, or until a new recording needs
 * the room. */
#ifndef STORE_H
#define STORE_H
#include <stdint.h>

#define SLOTS 16
#define MELODIC 8     /* slots 0-7; the rest are drums, with sixteen slices each */
#define NO_BLOCK 0xff
#define PATTERNS 16

/* Stock's is STD, 23437.5 a second. HI has twice as many, so it takes twice the room, and LO half */
enum { STD, HI, LO, GRADES };
#define AT_GRADE(n, grade) ((grade) == HI ? (n) * 2 : (grade) == LO ? (n) / 2 : (n)) /* what's n samples at STD */
#define AT_STD(n, grade) ((grade) == HI ? (n) / 2 : (grade) == LO ? (n) * 2 : (n))   /* and back */

typedef struct {
  uint32_t start, end; /* samples from the start of the recording; the end one plays too */
  uint8_t first;       /* its first block, or NO_BLOCK */
  uint8_t back;        /* it plays from its end to its start */
  uint8_t grade;       /* how many samples a second it was recorded at */
} sound_t;

typedef struct {
  uint32_t id;         /* BF2658 */
  int speed;           /* the fastest that reads right, as hw.h's SPI_ */
  int block, before;   /* where the index is, and the one before it. 0 if there isn't one */
  uint32_t written;    /* times the index has been */
  uint8_t tempo;
  uint8_t chain[128], chain_length;
  uint8_t effects[16][8]; /* for each pattern, 4 bits a step, the first in the high half. F is none */
  uint32_t used;       /* the patterns with notes in them, as bits */
  uint32_t edits;      /* goes up with every change to a sound */
  uint32_t saved;      /* what that was when they were last saved */
} store_t;
extern store_t store;

typedef struct {
  uint8_t settings[16][SLOTS][3]; /* for each step and sound: 6 bits each of pitch, volume, filter, resonance */
  uint8_t notes[16][SLOTS];       /* low half the key; high half the length, or for drums how many times... */
#define SIZED 0x20                /* ...unless this is set in the first byte of its settings: then it's a length too. Stock
                                   * has pitch there, which only needs the five bits below it */
  uint8_t tenths[16][SLOTS / 2];  /* ours: 15 less how many tenths of a step to take off that length, 4 bits each, the
                                   * first slot in the high half. Anything that isn't 1-9 to take off is none */
} pattern_t;

int store_open(void);  /* 1 if there's an index */
sound_t store_sound(int slot, int slice); /* the slice is ignored for melodic slots */
int store_filled(int slot);
uint32_t store_extent(uint8_t first);     /* how many samples are in the recording */
void store_turn(int slot, int slice, int back);
int store_gate(int slot);                 /* whether its keys only sound for as long as they're held */
void store_set_gate(int slot, int on);
void store_trim(int slot, int slice, uint32_t start, uint32_t end);
/* The slot, or its slice, over another slot, or if to_slice isn't -1 over a slice of it. Nothing's recorded
 * again: both play the same recording. 0 if there's nothing to copy, or it's already there. */
int store_copy(int slot, int slice, int to, int to_slice);
void store_cut(int slot, const sound_t *s); /* a drum: these are its slices */
void store_delete(int slot);

/* A new recording: store_new, then store_put for each 256 samples, then store_recorded, then save. Until
 * that's done the chip still has what it had. */
#define PAGE 256
uint32_t store_room(void);             /* samples there's room for */
void store_new(void);
/* Gets the next block ready, a little at a time, so that there's no wait for it. A block that isn't blank needs 25ms in
 * which nothing can be read, so nothing can be loaded to play: `may_wipe` is whether that's all right now. */
void store_ahead(int may_wipe);
/* Or all of them, while nothing's playing, so that it needn't wipe any once something is. 0 once
 * it's done, 1 while it's looking, 2 if it's had to wipe any */
int store_prepare(void);
int store_put(const uint8_t *page);    /* 0: not yet, so call again with the same one. 1: done. -1: no room. -2: it failed */
uint8_t store_new_first(void);         /* its first block */
void store_recorded(int slot, const sound_t *s); /* what the slot is now: 1 sound, or 16 slices */
void store_forget(void);               /* or not, after all */
uint8_t store_block(uint8_t first, uint32_t n); /* the recording's nth block */
uint8_t store_next(uint8_t block);
void store_pattern(int p, pattern_t *to);
void store_pattern_as_is(int p, pattern_t *to); /* even if it has no notes */

/* What to save. Patterns that haven't changed are 0. */
typedef struct {
  const pattern_t *pattern[PATTERNS];
  uint8_t tempo, chain_length;
  const uint8_t *chain;
  const uint8_t (*effects)[8];
  const void *settings;       /* SETTINGS_BYTES of the caller's own, or 0 to leave them */
  /* For a backup that's come in, or all 0: */
  const uint8_t *blocks;      /* the four pattern blocks, written already */
  uint8_t ours;               /* a block with ours in from OURS_FROM on, as in an index, or NO_BLOCK */
  const uint8_t *retained;    /* as store_retained */
} change_t;
#define SETTINGS_BYTES 176    /* up to the end of the block */
#define SETTINGS_AT 0xf50     /* in the index's block */
#define OURS_FROM 0x700       /* everything that isn't stock's is from here to the end of the index's block */
enum { SAVE_WORKING, SAVE_DONE, SAVE_FAILED };
/* Call again and again until it isn't SAVE_WORKING. Each call does a little and returns at once; it
 * needn't be called again soon, and until it's done the chip still has what it had. `start` starts again
 * from the beginning, which it must if what's to be saved changes. */
int store_save(const change_t *c, int start);
int store_save_wipes(void); /* whether the next call will: for 25ms nothing can be read then. Other calls are over in 8, busy after or not */
/* For parcel.c. A whole block, a little at a time, as store_save does it; -1 to begin another. It has to be one that nothing needs */
int store_load(int b, const uint8_t *data);
uint32_t store_sum(int b);  /* CRC-32 of what's in a block */
int store_would_do(const uint8_t *index, const uint32_t *also); /* whether this would be a sound index to follow the one there is: all it needs is on the chip, or in `also` */
/* The blocks that can be written to, as bits: those that nothing needs, and those that only the index before does. How many of the first have to be left */
int store_map(uint32_t *free, uint32_t *old);
/* Once it's saved: wipes a block that nothing needs any more, as stock keeps them. Call it when there's nothing
 * else to do, until it's 0. */
int store_tidy(void);
extern struct {
  uint32_t saves, problem;    /* problem: the stage it failed at x 1000 + the block */
} saving;
void store_read(uint8_t block, uint32_t offset, uint8_t *to, uint32_t n);

/* ---- for backup.c. Sounds are counted as stock does: 0-7, then sixteen for each of slots 9-16 ---- */
#define SOUNDS (MELODIC + (SLOTS - MELODIC) * 16)
#define STORE_KEEP (-1)
#define STORE_WAIT (-3)
uint8_t store_raw(int i, uint32_t *start, uint32_t *end); /* exactly as they're stored; and its first block */
int store_grade(int i);
void store_retained(uint8_t *to);  /* 16 bytes */
int store_settings(void *to);      /* what was saved as change_t's settings. 0 if there's nothing at all */
/* What comes in goes to blocks that nothing needs, so until it's all here what was there still is. */
void store_receive(void);          /* to begin, or store_forget not to go on */
int store_take(void);              /* a blank block, or STORE_WAIT, -1 if there's no room, or -2 if it failed */
void store_follow(int before, int b); /* it's the next of the same recording */
int store_page(int b, int page, const uint8_t *data); /* 0: not yet, so call again. 1: done. -2: it failed */
int store_drop(int start);         /* everything that was there, to make room. As store_save */
void store_replace(int i, uint32_t start, uint32_t end, uint8_t first);
void store_replaced(int ours);     /* once they all are. Then store_save, and store_open. `ours` as in change_t, or STORE_KEEP */
#endif
