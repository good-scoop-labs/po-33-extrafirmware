/* How everything was set when it was last saved: change_t's settings, in store.h. A byte that's 0xff was never set, so it's
 * whatever it is to begin with. Anything new goes after this, with a name of its own, so every version can read every other's. */
#ifndef SETTINGS_H
#define SETTINGS_H
#include <stdint.h>

#define SETTINGS_NAME 0x33504d53UL /* "SMP3" */
#define SETTINGS_NAME_2 0x34504d53UL /* "SMP4" */
#define SETTINGS_NAME_3 0x35504d53UL /* "SMP5" */
typedef struct {
  uint32_t name;
  uint8_t swing, volume, slot, page;
  uint8_t sync, source, trigger, grade;
  uint8_t even, any_input;   /* drums are cut into equal slices; the inputs offered aren't just what fits the jack */
  uint8_t spare[2];
  uint8_t last_key[16];
  uint8_t sounds[16][4];     /* what the knobs are set to for each slot: pitch, volume, filter, resonance */
  /* Since 0.15. Without the name, there's none of it */
  uint32_t name_2;           /* SETTINGS_NAME_2 */
  uint16_t muted;            /* slots, as bits */
  uint8_t spare_2[2];
  int8_t fine[16];           /* tenths of a semitone on from that pitch, -5 to 4 */
  /* Since 0.17. Without its name, there's none of it */
  uint32_t name_3;           /* SETTINGS_NAME_3 */
  uint8_t scale[8];          /* what each melodic slot's keys play: SCALE_ */
  uint8_t change;            /* when a pattern that's chosen starts: CHANGE_ */
  uint8_t spare_3;
  uint16_t follows[16];      /* since 0.18: 0xffff, or the slot's pitch follows the pattern's tempo, and this is its own in tenths of a BPM, 0 if that's not known */
  uint8_t chops[8];          /* and how each drum's cut, as recorder_chops. 0xff if that's never been set */
  uint8_t muting;            /* since 0.18.1: MUTE_, or 0xff if that's never been set */
  uint8_t spare_4;
} settings_kept_t;
_Static_assert(sizeof(settings_kept_t) == 176, "SETTINGS_BYTES");
#endif
