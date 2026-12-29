/* Keeping time with other Pocket Operators, as stock does: a pulse on the left for every second step, and sound on
 * the right. Also what goes from line in to line out. */
#ifndef SYNC_H
#define SYNC_H
#include <stdint.h>

/*        line in             line out             keeps time
 * SY0    stereo              stereo               by itself
 * SY1    stereo              pulses, sound        by itself, and sends it
 * SY2    pulses              stereo               with the pulses
 * SY3    pulses              pulses, sound        with the pulses, and passes them on
 * SY4    pulses, sound       stereo               with the pulses
 * SY5    pulses, sound       pulses, sound        with the pulses, and passes them on */
#define SYNC_MODES 6
#define SYNC_LATE 224 /* samples from a pulse coming in to the step that it starts: time to load four notes */

extern struct {
  int mode;
  volatile uint32_t pulses; /* heard */
  volatile uint32_t at;     /* when the last was, against voices_now */
} sync;
void sync_mode(int mode);
int sync_follows(void);
int sync_sends(void);
void sync_pulse(uint32_t when); /* sends one */
void sync_hear(const int16_t *frames, int n);
#endif
