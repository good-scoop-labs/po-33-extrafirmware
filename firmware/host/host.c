/* store.c and backup.c on a computer, with a memory chip and a clock: each byte to the chip takes as long as it would at 6MHz,
 * and every 64 samples of that the sound's interrupt comes, wherever they've got to. test_backup.py builds and uses it. */
#include "../backup.h"
#include "../store.h"
#include "../sequencer.h"
#include "../voice.h"
#include "hw.h"
#include <string.h>

volatile uint32_t hw_ms;
__typeof__(sequencer) sequencer;
uint8_t chip[1 << 20];
int bad;                      /* what the chip would've ignored, or read wrong */
long writes, stop_after = -1; /* the power goes after this many */
static double us, busy_until, next_block;
static const int16_t *in; static long in_n, in_at;
static int16_t *out; static long out_max; long out_n;
int underrun_ms;
static uint8_t lent_v[9408], lent_k[8192];

uint8_t *voices_lend(uint32_t *size) { *size = sizeof lent_v; return lent_v; }
void voices_return(void) {}
void *sequencer_lend(void) { return lent_k; }
void sequencer_return(void) {}

static void pass(double t)
{
  static int inside;
  us += t; hw_ms = (uint32_t)(us / 1000);
  while (!inside && us >= next_block) {
    int16_t f[128] = { 0 };
    inside = 1;
    next_block += 64e6 / 46875;
    if (backup.mode == BACKUP_RECEIVE) {
      for (int i = 0; i < 64; i++, in_at++) { f[2*i] = in_at < in_n ? in[2*in_at] : 0; f[2*i+1] = in_at < in_n ? in[2*in_at+1] : 0; }
      backup_hear(f, 64);
    } else if (backup.mode) {
      backup_fill(f, 64);
      for (int i = 0; i < 64 && out_n < out_max; i++, out_n++) { out[2*out_n] = f[2*i]; out[2*out_n+1] = f[2*i+1]; }
    }
    inside = 0;
  }
}
void wait_us(uint32_t t) { pass(t); }
void spi_speed(int s) { (void)s; }
static int op, n, enabled, open_; static uint32_t at, got; static uint8_t data[256];
void spi_select(int on)
{
  if (!on && n) {
    int busy = us < busy_until;
    if (op == 0x06) enabled = !busy;
    if (op == 0x98) { open_ |= enabled; enabled = 0; }
    if (op == 0x20 || op == 0x02) {
      if (busy || !enabled || !open_ || n < 4) bad++;
      else if (stop_after < 0 || writes < stop_after) {
        if (op == 0x20) { memset(chip + (at & ~4095u), 0xff, 4096); busy_until = us + 22000; }
        else { for (uint32_t i = 0; i < got; i++) chip[(at & ~255u) | ((at + i) & 255)] &= data[i]; busy_until = us + 1200; }
        writes++;
      } else busy_until = us + (op == 0x20 ? 22000 : 1200);
      enabled = 0;
    }
  }
  n = 0; got = 0;
}
void spi_transfer(const uint8_t *o, uint8_t *i, uint32_t count)
{
  while (count--) {
    uint8_t v = o ? *o++ : 0xff, r = 0xff;
    if (n == 0) { op = v; at = 0; }
    else if (op == 0x9f) r = (uint8_t[]){ 0xbf, 0x26, 0x58 }[(n - 1) % 3];
    else if (op == 5) r = (uint8_t)((us < busy_until) * 0x81);
    else if (n < 4) at = at << 8 | v;
    else if (op == 3) { r = chip[(at + (uint32_t)n - 4) & 0xfffff]; if (us < busy_until) { bad++; r = 0x55; } }
    else if (got < 256) data[got++] = v;
    if (i) *i++ = r;
    n++;
    pass(1.45);
  }
}

int host_open(void) { us = 0; hw_ms = 0; busy_until = 0; next_block = 1365; enabled = 0; backup.mode = 0; return store_open(); }

/* The rest as main.c does it. The stage it ended at */
int host_receive(const int16_t *x, long frames, long cancel_at)
{
  in = x; in_n = frames; in_at = 0; bad = 0;
  backup_start(BACKUP_RECEIVE);
  while (backup_poll() < BACKUP_DONE && in_at < frames + 46875 * 20) { pass(6); if (cancel_at && in_at > cancel_at) { backup_cancel(); cancel_at = 0; } }
  int r = backup.stage, fresh = backup_end();
  if (fresh) store_open();
  return r | fresh << 8;
}
int host_send(int mode, int swing, int16_t *x, long frames)
{
  out = x; out_max = frames; out_n = 0; bad = 0; sequencer.swing = swing;
  backup_start(mode);
  while (backup_poll() < BACKUP_DONE && out_n < out_max) pass(6);
  int r = backup.stage; backup_end(); return r;
}
/* As pressing keys and stopping would: changes the tempo and one pattern, to see that saving goes on working */
int host_save(int tempo, int p)
{
  static pattern_t q; change_t c; int r;
  memset(&c, 0, sizeof c); store_pattern_as_is(p, &q); q.notes[0][8] ^= 1; c.pattern[p] = &q;
  c.tempo = (uint8_t)tempo; c.chain = store.chain; c.chain_length = store.chain_length; c.effects = store.effects;
  r = store_save(&c, 1); while (r == SAVE_WORKING) { pass(1000); r = store_save(&c, 0); }
  for (int i = 0; i < 60000 && store_tidy(); i++) pass(1000);
  return r;
}
uint32_t host_room(void) { return store_room(); }

/* Of what store.c uses, these aren't here */
#include "../desk.h"
#include "../parcel.h"
int parcel_keeps(int b) { (void)b; return 0; }
uint32_t desk_sum_on(uint32_t c, const uint8_t *p, uint32_t n) { c = ~c; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) { c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); } } return ~c; }
