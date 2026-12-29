/* Backups as sound, over the jacks: in stock's own format, so a stock PO-33 can load ours and this can load a stock one's.
 *
 * Ours has a second part after it, once a stock PO-33 has stopped listening: whatever stock has no place for. Each piece of
 * that says what it is, so one that a version doesn't know is left out, and one that's missing is as if it had never been set.
 *
 * What's known of the format, and how: ../chip/BACKUP.md. */
#ifndef BACKUP_H
#define BACKUP_H
#include <stdint.h>

enum { BACKUP_NONE, BACKUP_SEND, BACKUP_SEND_STOCK, BACKUP_RECEIVE };
/* WAITING is for a signal. After GOING it's DONE, or one of those after it */
enum { BACKUP_WAITING, BACKUP_GOING, BACKUP_FINISHING, BACKUP_DONE, BACKUP_BAD_SIGNAL, BACKUP_NO_ROOM, BACKUP_CHIP, BACKUP_TOO_LONG, BACKUP_CANCELLED };

/* Everything must have been saved, and nothing playing: this borrows the voices' memory and the sequencer's.
 * SEND_STOCK leaves out our part, and turns HI and LO sounds into ordinary ones, which are all that stock can play in tune. */
void backup_start(int mode);
int backup_poll(void);                 /* as often as possible. The stage it's at */
void backup_cancel(void);
/* Once it's DONE or anything after. 1 if what's on the chip is new, so that everything has to be read again */
int backup_end(void);

void backup_hear(const int16_t *frames, int n);
void backup_fill(int16_t *frames, int n);
extern struct {
  volatile int mode;
  int stage;
  int percent;                         /* of it, near enough */
  uint32_t left;                       /* seconds to go, if it's sending */
} backup;
#endif
