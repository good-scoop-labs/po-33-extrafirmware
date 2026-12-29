/* What a computer sends that's too big for the desk's own way in: recordings, and whole backups. The Integrator can only write the PO's own flash, all of the
 * firmware at a time. So the app puts a parcel after the firmware (at the next multiple of 2KB) and installs both; and then, through the desk, has the PO
 * copy it to the memory chip. A parcel is this and then its blocks, 4KB each.
 *
 * The app decides which blocks they go to, out of those that desk.h's DESK_MAP offers, and makes the new index too. Until that's written, last of all, the
 * chip still has all that it had. If it takes more than one trip only the last has an index, and its blocks are left alone
 * meanwhile, even though no index has them, for as long as nothing's saved in between. */
#ifndef PARCEL_H
#define PARCEL_H
#include <stdint.h>

#define PARCEL_MAGIC 0x4c435250UL /* "PRCL" */
#define PARCEL_INDEX 1 /* the last of its blocks is a new index */
#define PARCEL_MOST 64
typedef struct {
  uint32_t magic, bytes; /* all of it */
  uint32_t crc;          /* CRC-32 of all that comes after this */
  uint32_t base;         /* the count in the index that this goes with */
  uint32_t flags, blocks;
  uint32_t kept[8];      /* the blocks that this and the ones before it have written, as bits */
  uint8_t to[PARCEL_MOST];
  uint32_t sums[242];    /* CRC-32 of each of those, by its number: looked at before the index is written */
  uint8_t spare[2048 - 56 - PARCEL_MOST - 242 * 4];
} parcel_t;
_Static_assert(sizeof(parcel_t) == 2048, "a page");

int parcel_keeps(int block);  /* whether it's one of those, and still wanted */
void parcel_start(void);
int parcel_poll(void);        /* a little of it. SAVE_WORKING, SAVE_DONE or SAVE_FAILED: again and again till it isn't the first */
extern struct {
  uint8_t at, stage, renewed; /* how many blocks are done; renewed: there's a new index, so everything has to start again */
} parcel;
#endif
