/* The computer's desk: what's on the memory chip, two blocks at a time, for the screen app to read; and changes to settings, from it.
 *
 * The one thing the Integrator can write into the PO is the time (its potime), so that's how it's asked. A time by itself sets the clock.
 * KNOCK and then KNOCK_2, within three seconds, and the times after that are requests: a block's number, in seconds past midnight. Or
 * DESK_LEAVE, once it's done. It leaves by itself if a key's pressed, or if nobody asks for anything for a while.
 *
 * KNOCK and then KNOCK_3 is to change things, and then the PO goes on working as ever. Each time after that is a change, or part of one:
 * - DESK_QUICK + a number: most of them fit in one. `quick` in desk.c says which is which.
 * - DESK_WORD + 15 bits, + 32768 for every second one from the second on: the rest take two or four. The same one twice running counts once, since the
 *   Integrator may say that it failed when it hadn't. The first word is EDIT_ x 1024 + x, and says how many there are. See edit() in main.c.
 * Meanwhile `block` counts those that were made and `blocks` those that weren't, for the reason in `state`, and crc[0] is whether anything's still to be
 * saved. Another KNOCK, DESK_LEAVE, any other time or 15 s with nothing ends it. */
#ifndef DESK_H
#define DESK_H
#include <stdint.h>

#define DESK_MAGIC 0x324b5344UL /* "DSK2", since 0.21. The info block says where it is, in the word at 0x178 */
#define DESK_KNOCK 12813        /* 03:33:33 */
#define DESK_KNOCK_2 22284      /* 06:11:24 */
#define DESK_KNOCK_3 14707      /* 04:05:07. In 0.20 it was a second less, and changes were sent otherwise */
/* Once it's let in, besides the blocks: */
#define DESK_MAP 300            /* which blocks a parcel can go to: at `data`, 32 bytes of bits for those that are free, and 32 for those that only the
                                 * index before needs. `blocks` of the first have to be left, and crc[0] is of all 64 */
#define DESK_TAKE 301           /* unpack the parcel: see parcel.h. If there was an index in it, the PO starts again once they've left */
#define DESK_LEAVE 86399        /* 23:59:59 */
#define DESK_QUICK 256
#define DESK_WORD 14710
#define DESK_WORDS 4
#define DESK_BLOCKS 2           /* read at a time */
enum { DESK_AWAY, DESK_READY, DESK_BUSY, DESK_PLAYING /* or recording: stop it first */, DESK_SAVING /* ask again soon */, DESK_CANNOT_SAVE,
       DESK_KEY /* it left, since one was pressed */, DESK_UNSTEADY /* the chip said two different things */,
       DESK_OPEN /* to changes */, DESK_DONE, DESK_FULL /* too many patterns are waiting to be saved: stop it, and wait till they are */, DESK_WRONG };
enum { EDIT_SOUND, EDIT_TRIM, EDIT_CELL, EDIT_EFFECT, EDIT_CLEAR, EDIT_COPY, EDIT_PO, EDIT_CHAIN, EDIT_PLAY, EDIT_NOTE, EDIT_LOCK, EDIT_DELETE, EDIT_CUT, EDITS };
enum { SOUND_PITCH, SOUND_VOLUME, SOUND_FILTER, SOUND_RESONANCE, SOUND_GATE, SOUND_MUTED, SOUND_SCALE, SOUND_CHOPS };
enum { PO_TEMPO, PO_SWING, PO_VOLUME, PO_MUTING, PO_EVEN, PO_CHANGE };

typedef struct {
  volatile uint32_t magic, state;
  volatile uint32_t sequence;          /* goes up with each request that's been answered */
  volatile uint32_t block, blocks;     /* what's at `data` */
  volatile uint32_t data;              /* where it is, in RAM */
  volatile uint32_t crc[DESK_BLOCKS];  /* CRC-32 of each */
  volatile uint32_t index, written;    /* the block that the index is in, and how many times it's been written */
  volatile uint32_t recordings;        /* goes up when a recording's changed */
  volatile uint32_t ms;                /* since it was turned on */
  volatile uint32_t hands;             /* goes up when something's been changed on the PO itself */
} desk_t;
extern desk_t desk;
extern struct desk_clock { volatile uint32_t request, seconds; } desk_clock; /* what potime writes, as the info block says */

extern uint16_t desk_words[DESK_WORDS]; /* a change; words that weren't sent are 0 */
int desk_poll(void);       /* each ms. 1 if someone's knocked, and wants to be let in to read. 2 if there's a change to make: then desk_made */
void desk_made(int state);  /* DESK_DONE, or why not */
int desk_open(void);        /* to changes */
void desk_answer(int state); /* they can't be, or not yet */
void desk_enter(void);     /* they can: nothing's playing, and everything's saved. It borrows the voices' memory */
int desk_serve(void);      /* as often as possible. 0 once they've left */
void desk_leave(int state);
uint32_t desk_sum(const uint8_t *p, uint32_t n); /* CRC-32 */
uint32_t desk_sum_on(uint32_t so_far, const uint8_t *p, uint32_t n); /* or of what comes after what was */
#endif
