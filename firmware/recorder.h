/* Records a sound onto the memory chip: from the microphone, line in, or the PO's own sound, while that goes on playing. */
#ifndef RECORDER_H
#define RECORDER_H
#include <stdint.h>
#include "store.h"

enum { FROM_MIC, FROM_LINE, FROM_INSIDE, SOURCES };
#define TRIGGERS 16                /* how loud it has to be to start by itself: 0 is off, so it starts at once; then -54dB to -12, 3 apart */
#define TRIGGER_DB(t) (-57 + 3 * (t))
void recorder_init(void);          /* after audio_start(recorder_hear) */
void recorder_from(int source);
void recorder_input(void);         /* sees to it that the codec's listening to what it should be: call when sync.mode or the jack changes */
void recorder_hear(const int16_t *frames, int n);
void recorder_inside(const int16_t *mono, int n); /* what the voices have just made */

int recorder_start(void);          /* 0 if there's no room. Every sound stops, unless that's what's to be recorded */
/* A key's gone down or up, which the microphone hears: that's not what it's waiting for, nor for the meter. If it isn't `sure` yet, it's
 * only not for the meter */
void recorder_click(int sure);
void recorder_ignore(int on);      /* what's heard until it's called again with 0 isn't what it's waiting for, nor for the meter */
void recorder_listen(void);        /* but this is, whatever it was told to ignore */
void recorder_stop(void);
void recorder_watch(int on);       /* measures what comes in, recording or not */
int recorder_meter(int loud);      /* 0-32767 on a scale of 0-84, 8 for each 6dB */
uint32_t recorder_left(void);      /* samples there's room for, at this grade */
uint32_t recorder_so_far(void);
int recorder_going(void);          /* 0, or 1 while it waits for something to hear, or 2 */
enum { REC_IDLE, REC_WAITING, REC_GOING, REC_DONE, REC_NOTHING, REC_FAILED, REC_CHANGING };
/* Call as often as possible while it's not idle. The last three are said once, and then it's idle. `may_wipe` as in store.h, or
 * 2 if nothing's playing at all */
int recorder_poll(int may_wipe);
void recorder_sounds(int slot, sound_t *s); /* what's been recorded, as this slot's sound or slices */
#define CHOPS_EVEN 0x20
int recorder_chops(int slot);      /* how a drum's cut: into how many, 1-16, and CHOPS_EVEN if that's evenly and not where the hits are */
int recorder_chop_whole(int slot, sound_t *all); /* what there is to cut: from its first slice to its last. 0 if they're not all of one recording */
/* Cuts a drum that way now. If that's where the hits are it may have to listen to it first, and it's cut evenly till then:
 * recorder_cut_poll does 2.7ms of that, and is 1 if there may be more to do. Something else can play meanwhile */
void recorder_chop(int slot);
int recorder_cut_poll(void);
void recorder_cut_forget(void);    /* everything on the chip is new */
extern struct {
  int source;                      /* what to record */
  int grade, trigger;              /* and how. Neither may change while it does */
  int even;                        /* drums are cut into equal slices, not where the hits are, if they've nothing of their own: */
  uint8_t chops[SLOTS - MELODIC];  /* how each is cut, as recorder_chops, or 0 if that's never been set */
  volatile int line;               /* the codec's listening to line in now, whether or not that's it */
  volatile int level;              /* how loud it is, 0-32767, falling back slowly */
  volatile int peak;               /* the loudest in the last second and a half */
  volatile uint32_t clipped;       /* hw_ms when it was last too loud, or 0 */
  int loudest;                     /* in the last recording */
  uint32_t length;                 /* of it, in samples */
  int preparing;                   /* it's waiting for something to hear, but the chip isn't all ready yet */
  int full;                        /* it stopped because there was no more room */
  uint32_t lost;                   /* recordings cut short because the memory chip didn't keep up */
} recorder;
#endif
