/* Turning itself off, but for the clock on its screen, and on again with any key. */
#ifndef SLEEP_H
#define SLEEP_H
#include <stdint.h>

int sleep_can(void);            /* the crystal's going, which is what wakes it to look at the keys */
/* Everything must have been saved, and nothing playing. It doesn't come back: any key starts it again from the beginning */
__attribute__((noreturn)) void sleep_now(void);
/* Whether it's just been woken, and if so what the time is, in seconds. Ask once, first thing */
int sleep_woken(uint32_t *seconds);
#endif
