/* The tempo of a recording, worked out from where its sounds begin. */
#ifndef TEMPO_H
#define TEMPO_H
#include <stdint.h>

/* Tenths of a BPM as it was recorded, or 0 if it hasn't one: it's too short, or has no beat. TEMPO_UNKNOWN: not yet */
#define TEMPO_UNKNOWN (-1)
int tempo_of(int slot);
/* A little of whatever's left to do for this slot. It needs the voices' memory, so call it only while nothing plays,
 * and tempo_stop before anything's to. 0 if there's nothing left */
int tempo_poll(int slot);
void tempo_stop(void);
#endif
