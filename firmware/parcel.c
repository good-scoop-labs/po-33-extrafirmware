#include "parcel.h"
#include "desk.h"
#include "store.h"

extern uint8_t __image_end[];
#define P ((const parcel_t *)(((uintptr_t)__image_end + 2047) & ~(uintptr_t)2047))
#define DATA ((const uint8_t *)(P + 1))
#define BLOCK_BYTES 4096UL
#define TOP (204 * 1024UL) /* what's above is futel's */

__typeof__(parcel) parcel;
enum { LOOK, WRITE, CHECK, INDEX };

int parcel_keeps(int b)
{
  return P->magic == PARCEL_MAGIC && P->base == store.written && b < 242 && P->kept[b >> 5] >> (b & 31) & 1;
}

void parcel_start(void)
{
  parcel.stage = LOOK;
  parcel.at = 0;
}

/* The one that's there is whole, and for the chip as it is */
static int good(void)
{
  const uint32_t room = TOP - (uint32_t)(uintptr_t)P;

  return P->magic == PARCEL_MAGIC && P->blocks && P->blocks <= PARCEL_MOST && P->bytes <= room && P->bytes == sizeof(parcel_t) + P->blocks * BLOCK_BYTES
         && P->base == store.written && desk_sum((const uint8_t *)&P->base, P->bytes - 12) == P->crc;
}

int parcel_poll(void)
{
  const uint32_t data = P->blocks - (P->flags & PARCEL_INDEX ? 1 : 0);
  int r;

  switch (parcel.stage) {
  case LOOK:
    if (!good()) {
      return SAVE_FAILED;
    }
    parcel.stage = WRITE;
    store_load(-1, 0);
    break;
  case WRITE:
    if (parcel.at == data) {
      parcel.at = 0;
      parcel.stage = CHECK;
      break;
    }
    r = P->to[parcel.at] < 242 ? store_load(P->to[parcel.at], DATA + parcel.at * BLOCK_BYTES) : SAVE_FAILED;
    if (r != SAVE_WORKING) {
      parcel.at++;
      store_load(-1, 0);
    }
    return r == SAVE_FAILED ? r : SAVE_WORKING;
  case CHECK: /* all that's been written, this time and before */
    if (!(P->flags & PARCEL_INDEX)) {
      return SAVE_DONE;
    }
    if (parcel.at < 242) {
      const int b = parcel.at++;

      return P->kept[b >> 5] >> (b & 31) & 1 && store_sum(b) != P->sums[b] ? SAVE_FAILED : SAVE_WORKING;
    }
    if (!store_would_do(DATA + data * BLOCK_BYTES, P->kept)) {
      return SAVE_FAILED;
    }
    parcel.stage = INDEX;
    break;
  default:
    r = store_load(P->to[data], DATA + data * BLOCK_BYTES);
    parcel.renewed |= r == SAVE_DONE;
    return r;
  }
  return SAVE_WORKING;
}
