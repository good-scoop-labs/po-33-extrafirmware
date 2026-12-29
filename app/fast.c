/* The PO-33 for emulator.py and ../firmware/emulate.py, in C so that it's quick: a Cortex-M3, and what's round it, to exactly the
 * same rules as the Python there (SLOW=1 runs that instead, and check_fast.py compares them). Whatever's rare is still done in
 * Python, by the calls in `ask`. Built by fast.py. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t (*screen_read)(uint32_t a, uint32_t v);
  void (*screen_write)(uint32_t a, uint32_t v);
  int (*codec)(int c, int d);              /* its two lines have changed: what it holds the data line at */
  void (*flash_end)(void);                 /* a command that may write has ended */
  void (*problem)(int which);
  void (*hears)(int l, int r, int32_t *in); /* a frame's gone out: the one that's come in */
} ask_t;
enum { P_LOST, P_NOT_THERE, P_OVERFILLED, P_SWAPPED, P_FLASH_CONTROLLER, P_DEBUG_PINS, P_DMA_OUT, P_DMA_IN, P_OWN_FLASH, P_STRANGE, P_NOWHERE, P_LEFT_ON, P_NO_ALARM, P_FLASH_FIRST };

typedef struct { double at; uint8_t v; } byte_t;
typedef struct { int pri; uint32_t r[6], pc, sp; uint32_t flags; } frame_t;

typedef struct {
  /* What Python reads and sets, in this order: see fast.py */
  double now, until, idle, instructions, longest, passed, wait, wait_at;
  uint32_t down, knobs[2], dout[6], min_sp, pc;
  int32_t jack, line_in, chatter, hold, sees, dma, sel, n, op, enabled, limit, count, listening, there, busy_read, stopped, deep, restarts, watch;
  uint32_t addr;
  uint32_t ops[256];
  double on_time[16], lit[16];
  int32_t is_lit[16];
  uint32_t frames, room;
  int16_t *out;
  uint8_t *flash, data[4096];
  uint32_t data_n;
  /* and the rest is ours */
  ask_t ask;
  uint8_t image[0x40000], ram[0x8000];
  uint32_t *reg;                           /* what was last written, for 0x40000000 on, and then 0xE0000000 on */
  uint32_t r[16], n_, z, c, v, q, it, primask;
  int trapped, wfi;
  double t1, borrowed, next_frame, line_free, told;
  int t1_on, t1if, cc[2], dmaif, alt, pos, rpos, right, pend, txn, rxn, depth;
  byte_t tx[8];
  uint8_t rx[8];
  frame_t stack[8];
  const uint32_t *follow;                  /* for check_fast.py: where each batch is to end, since Unicorn's sometimes go on a little */
  uint32_t follows;
  double asleep;                           /* for how long, in all */
  int fresh;                               /* it's only just woken: nothing's been read from flash yet */
} po_t;

#define TRAP 0x0F000000u
enum { GPIO = 0x40006000, U0 = 0x4000C000, U1 = 0x4000C400, T1 = 0x40010400, DMA = 0x400C2000, CMU = 0x400C8000, ADC = 0x40002000 };
enum { PA, PB, PC, PD, PE, PF };
static const uint8_t KEYS[23][2] = { {PC,2},{PD,15},{PE,0},{PC,7},{PC,3},{PB,11},{PD,8},{PC,10},{PC,4},{PD,13},{PB,10},{PC,8},{PC,5},{PB,12},{PB,9},{PC,6},
                                     {PC,1},{PD,14},{PE,1},{PC,12},{PC,11},{PC,9},{PE,3} };
static const uint8_t ROWS[4][2] = { {PC,0},{PA,5},{PB,3},{PB,15} }, COLS[4][2] = { {PB,1},{PA,6},{PA,3},{PA,1} };

static uint32_t *regs(po_t *s, uint32_t a) { return &s->reg[(a >> 31 ? 0x40000 : 0) + ((a & 0xfffff) >> 2)]; }
#define R(a) (*regs(s, (a)))

/* ---- what's round the processor ---- */

static void lights(po_t *s)
{
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      int k = r * 4 + c, on = (s->dout[ROWS[r][0]] >> ROWS[r][1] & 1) && !(s->dout[COLS[c][0]] >> COLS[c][1] & 1);

      if (on && !s->is_lit[k]) {
        s->is_lit[k] = 1;
        s->lit[k] = s->now;
      } else if (!on && s->is_lit[k]) {
        double t = (s->now - s->lit[k]) / 48;

        s->is_lit[k] = 0;
        s->longest = t > s->longest ? t : s->longest;
        s->on_time[k] += t;
      }
    }
  }
}

static void pins(po_t *s, int port, uint32_t now)
{
  uint32_t ch = s->dout[port] ^ now;

  s->dout[port] = now;
  if (port == PE && ch >> 13 & 1) {
    int on = !(now >> 13 & 1);

    if (s->sel && !on && s->there && s->n && (s->op == 0x06 || s->op == 0x98 || s->op == 0x20 || s->op == 0x02)) {
      s->ask.flash_end();
    }
    s->sel = on;
    s->n = 0;
  }
  if (port == PD && ch & 0xC0) {
    s->hold = s->ask.codec(now >> 7 & 1, now >> 6 & 1);
  }
  if (port <= PC) {
    lights(s);
  }
}

static uint8_t flash_byte(po_t *s, uint8_t v, double mhz)
{
  int n = s->n;
  uint8_t out = 0xff;

  if (!s->sel || !s->there) {
    return 0xff;
  }
  s->n++;
  if (n == 0) {
    s->op = v;
    s->ops[v]++;
    s->addr = 0;
    return 0xff;
  }
  switch (s->op) {
  case 0x9f:
    out = ((const uint8_t[]){ 0xbf, 0x26, 0x58 })[(n - 1) % 3];
    break;
  case 3:
    if (n < 4) {
      s->addr = s->addr << 8 | v;
    } else {
      out = s->flash[(s->addr + (uint32_t)n - 4) & 0xfffff];
    }
    if (s->now < s->until) {
      s->busy_read = 1;
      out = 0x55;
    }
    break;
  case 5:
    out = (uint8_t)((s->now < s->until) * 0x81 | s->enabled * 2);
    break;
  case 0x20:
  case 0x02:
    if (n == 1) {
      s->data_n = 0;
    }
    if (n < 4) {
      s->addr = s->addr << 8 | v;
    } else if (s->data_n < sizeof s->data) {
      s->data[s->data_n++] = v;
    }
  }
  s->count++;
  if (mhz > s->limit && s->count % 97 == 0) {
    out ^= 0x10;
  }
  return out;
}

static uint32_t rd(po_t *s, uint32_t a)
{
  uint32_t v = R(a);

  s->now += 6;
  if (a == 0xE0001004) {
    return (uint32_t)(int64_t)s->now;
  }
  if (a >= GPIO && a < GPIO + 6 * 0x24 && (a - GPIO) % 0x24 == 0x1C) {
    int p = (int)(a - GPIO) / 0x24;

    v = s->dout[p];
    for (int k = 0; k < 23; k++) {
      if (KEYS[k][0] == p) {
        v |= 1u << KEYS[k][1];
      }
    }
    for (int k = 0; k < 23 && !(s->dout[PC] >> 14 & 1); k++) {
      if (s->down >> k & 1 && KEYS[k][0] == p) {
        v &= ~(1u << KEYS[k][1]);
      }
    }
    v = p == PD && !s->hold ? v & ~0x40u : v;
    v = p == PC ? (v & 0x7fff) | (uint32_t)s->jack << 15 : v;
    if (p == PF) {
      uint64_t t = (uint64_t)s->now * 0x9E3779B97F4A7C15ull;

      v = s->chatter ? (uint32_t)(t >> 40 & 1) << 1 : (R(GPIO + 0x24 * PF + 4) ? (uint32_t)s->line_in : 1) << 1;
    }
    return v;
  }
  switch (a) {
  case U0 + 0x10:
    while (s->txn && s->tx[0].at <= s->now) {
      if (s->rxn < 8) {
        s->rx[s->rxn++] = s->tx[0].v;
      }
      s->txn--;
      memmove(s->tx, s->tx + 1, sizeof s->tx[0] * (size_t)s->txn);
    }
    if (s->rxn > 2) {
      s->ask.problem(P_LOST);
      s->rxn = 2;
    }
    return (uint32_t)(s->txn < 2) << 6 | (uint32_t)(s->rxn > 0) << 7;
  case U0 + 0x18:
  case U0 + 0x1C:
    if (!s->rxn) {
      s->ask.problem(P_NOT_THERE);
      return 0;
    }
    v = s->rx[0];
    memmove(s->rx, s->rx + 1, (size_t)--s->rxn);
    return v;
  case U1 + 0x10:
    return 0x80 | (uint32_t)s->right << 11;
  case U1 + 0x18:
    s->right ^= 1;
    return v;
  case T1 + 0x10:
    return (uint32_t)s->t1if;
  case DMA + 0x028:
    return (uint32_t)s->dma;
  case CMU + 0x2C:
    return s->ask.screen_read(a, 0xffffffff);
  case ADC + 0x08:
    return 1u << 16;
  case ADC + 0x24:
    v = R(ADC + 0x0C) >> 8 & 15;
    return v == 4 ? s->knobs[1] : v == 5 ? s->knobs[0] : (uint32_t)s->sees;
  case DMA + 0x030:
    return (uint32_t)s->alt;
  case DMA + 0x1000:
    return (uint32_t)s->dmaif;
  }
  if (a >> 12 == 0x40080 || a >> 12 == 0x4008A) {
    return s->ask.screen_read(a, v);
  }
  return v;
}

static void wr(po_t *s, uint32_t a, uint32_t val)
{
  s->now += 4;
  if (a >= GPIO && a < GPIO + 6 * 0x24) {
    int p = (int)(a - GPIO) / 0x24, r = (int)(a - GPIO) % 0x24;

    if (p == PF) { /* the line-in jack's switch is on one: it may be an input, with interrupts off, for a moment */
      if (r != 4 || (val != 0 && val != 0x10) || (val && !s->primask) || (!val && s->now - s->borrowed > 480)) {
        s->ask.problem(P_DEBUG_PINS);
      }
      s->borrowed = val ? s->now : 1e18;
    }
    if (r == 0x10) {
      pins(s, p, s->dout[p] | val);
    } else if (r == 0x14) {
      pins(s, p, s->dout[p] & ~val);
    } else if (r == 0x0C) {
      pins(s, p, val);
    } else {
      R(a) = val;
    }
    if (r == 4 || r == 8) {
      s->ask.screen_write(a, val);
    }
    return;
  }
  R(a) = a == 0xE000E100 ? R(a) | val : val;
  if (a >> 12 == 0x400C8 || a >> 12 == 0x4008A || a >> 12 == 0x40080) {
    s->ask.screen_write(a, val);
  }
  switch (a) {
  case U0 + 0x34: {
    int div = (int)(R(U0 + 0x14) / 256);
    double mhz = 48.0 / (2 * (div + 1)), start = s->now > s->line_free ? s->now : s->line_free;

    s->line_free = start + 48 / mhz * 8;
    if (s->txn < 8) {
      s->tx[s->txn].v = flash_byte(s, (uint8_t)val, mhz);
      s->tx[s->txn++].at = s->line_free;
    }
    if (s->txn > 2) {
      s->ask.problem(P_OVERFILLED);
    }
    break;
  }
  case T1 + 0x04:
    if (val & 1) {
      s->t1 = s->now;
      s->t1_on = 1;
    }
    break;
  case T1 + 0x18:
    s->t1if &= (int)~val;
    break;
  case DMA + 0x028:
    s->dma |= (int)val;
    if (val & 1) {
      s->pos = 0;
      s->next_frame = s->now + 1024;
      s->right = 1;
    }
    if (val & 2) {
      s->rpos = 0;
      if (s->right) {
        s->ask.problem(P_SWAPPED);
      }
    }
    break;
  case DMA + 0x02C:
    s->dma &= (int)~val;
    break;
  case DMA + 0x030:
    s->alt |= (int)val;
    break;
  case DMA + 0x034:
    s->alt &= (int)~val;
    break;
  case DMA + 0x1008:
    s->dmaif &= (int)~val;
    break;
  case 0xE000ED04:
    s->pend |= val >> 28 & 1;
    s->pend &= !(val >> 27 & 1);
    break;
  case 0xE000E180: /* interrupts off */
    R(0xE000E100) &= ~val;
    break;
  case 0xE000ED0C:
    s->restarts += val == 0x05FA0004;
    break;
  case 0x400C0004:
    break;
  default:
    if (a >> 12 == 0x400C0) {
      s->ask.problem(P_FLASH_CONTROLLER);
    }
  }
}

static uint8_t *at(po_t *s, uint32_t a, uint32_t n)
{
  if (a - 0x20000000u <= 0x8000u - n) {
    return s->ram + (a - 0x20000000u);
  }
  return a <= 0x40000u - n ? s->image + a : 0;
}

static uint32_t word_at(po_t *s, uint32_t a)
{
  uint32_t v = 0;
  uint8_t *p = at(s, a, 4);

  if (p) {
    memcpy(&v, p, 4);
  }
  return v;
}

static void listen(po_t *s, const int32_t *in)
{
  uint32_t base = R(DMA + 0x008) + 16 + (s->alt & 2 ? 256 : 0), src = word_at(s, base), dst = word_at(s, base + 4), ctl = word_at(s, base + 8);
  uint8_t *p = at(s, dst - 254 + (uint32_t)s->rpos * 4, 4);

  if ((ctl & 7) != 3 || src != U1 + 0x24 || (ctl >> 4 & 0x3ff) != 127 || !p) {
    s->ask.problem(P_DMA_IN);
    s->dma &= ~2;
    return;
  }
  for (int i = 0; i < 2; i++) {
    int16_t v = (int16_t)(in[i] > 32767 ? 32767 : in[i] < -32768 ? -32768 : in[i]);

    memcpy(p + 2 * i, &v, 2);
  }
  if (++s->rpos == 64) {
    s->rpos = 0;
    ctl &= ~0x3ff7u;
    memcpy(at(s, base + 8, 4), &ctl, 4);
    s->alt ^= 2;
    s->dmaif |= 2;
  }
}

static void devices(po_t *s)
{
  if (s->t1_on && !s->deep) {
    double top = (double)R(T1 + 0x1C) + 1;

    while (s->now - s->t1 >= top) {
      s->t1 += top;
      s->t1if |= 1;
      s->cc[0] = s->cc[1] = 0;
    }
    for (int i = 0; i < 2; i++) {
      if (s->now - s->t1 >= (i ? 42 * 48 : 16 * 48) && !s->cc[i]) {
        s->cc[i] = 1;
        s->t1if |= 16 << i;
      }
    }
  }
  while (s->dma & 1 && !s->deep && s->now >= s->next_frame) {
    uint32_t base = R(DMA + 0x008) + (s->alt & 1 ? 256 : 0), src = word_at(s, base), dst = word_at(s, base + 4), ctl = word_at(s, base + 8);
    uint8_t *p = at(s, src - 254 + (uint32_t)s->pos * 4, 4);

    if ((ctl & 7) != 3 || dst != U1 + 0x3C || (ctl >> 4 & 0x3ff) != 127 || !p) {
      s->ask.problem(P_DMA_OUT);
      s->dma = 0;
      break;
    }
    if (s->frames == s->room) {
      s->room = s->room ? s->room * 2 : 1 << 18;
      s->out = realloc(s->out, (size_t)s->room * 4);
    }
    memcpy(&s->out[2 * s->frames], p, 4);
    s->frames++;
    s->pos++;
    s->next_frame += 1024;
    if (s->pos == 64) {
      s->pos = 0;
      ctl &= ~0x3ff7u;
      memcpy(at(s, base + 8, 4), &ctl, 4);
      s->alt ^= 1;
      s->dmaif |= 1;
      if (!(word_at(s, R(DMA + 0x008) + (s->alt & 1 ? 256 : 0) + 8) & 7)) {
        s->dma &= ~1;
      }
    }
    if (s->dma & 2) {
      int32_t in[2] = { 0, 0 };

      if (s->listening) {
        s->ask.hears(s->out[2 * s->frames - 2], s->out[2 * s->frames - 1], in);
      }
      listen(s, in);
    }
  }
}

static double next_event(po_t *s, double otherwise)
{
  double t = 1e300;

  if (s->t1_on) {
    t = s->t1 + 12000;
    for (int i = 0; i < 2; i++) {
      double c = s->t1 + (i ? 2016 : 768);

      t = !s->cc[i] && c < t ? c : t;
    }
  }
  if (s->dma & 1) {
    double d = s->next_frame + 1024.0 * (63 - s->pos);

    t = d < t ? d : t;
  }
  return t > 1e299 ? otherwise : t;
}

static uint32_t flags_of(const po_t *s)
{
  return s->n_ << 31 | s->z << 30 | s->c << 29 | s->v << 28 | s->q << 27 | (s->it & 3) << 25 | (s->it >> 2 & 63) << 10 | 1u << 24;
}

static void flags_from(po_t *s, uint32_t x)
{
  s->n_ = x >> 31;
  s->z = x >> 30 & 1;
  s->c = x >> 29 & 1;
  s->v = x >> 28 & 1;
  s->q = x >> 27 & 1;
  s->it = (x >> 25 & 3) | (x >> 10 & 63) << 2;
}

static void interrupts(po_t *s)
{
  static const uint8_t keep[6] = { 0, 1, 2, 3, 12, 14 };
  const uint32_t en = R(0xE000E100);
  const int want[3][3] = {
    { 0, 16 + 0, (s->dmaif & (int)R(DMA + 0x100C)) && en & 1 }, { 1, 16 + 12, (s->t1if & (int)R(T1 + 0x0C)) && en >> 12 & 1 }, { 2, 14, s->pend },
  };

  for (int i = 0; i < 3; i++) {
    if (want[i][2] && !(s->depth && s->stack[s->depth - 1].pri <= want[i][0])) {
      frame_t *f = &s->stack[s->depth];
      uint32_t entry;

      if (s->primask || s->it || s->depth == 8) {
        return;
      }
      if (want[i][1] == 14) {
        s->pend = 0;
      }
      f->pri = want[i][0];
      for (int k = 0; k < 6; k++) {
        f->r[k] = s->r[keep[k]];
      }
      f->pc = s->pc;
      f->sp = s->r[13];
      f->flags = flags_of(s);
      s->depth++;
      s->r[13] = (s->r[13] - 32) & ~7u;
      s->r[14] = TRAP | 1;
      s->min_sp = f->sp - 32 < s->min_sp ? f->sp - 32 : s->min_sp;
      memcpy(&entry, s->image + want[i][1] * 4, 4);
      s->pc = entry & ~1u;
      s->now += 12;
      return;
    }
  }
}

static void returned(po_t *s)
{
  static const uint8_t keep[6] = { 0, 1, 2, 3, 12, 14 };
  frame_t *f = &s->stack[--s->depth];

  for (int k = 0; k < 6; k++) {
    s->r[keep[k]] = f->r[k];
  }
  s->pc = f->pc;
  s->r[13] = f->sp;
  flags_from(s, f->flags);
}

/* ---- the processor ---- */

static uint32_t load(po_t *s, uint32_t a, int n)
{
  uint8_t *p = at(s, a, (uint32_t)n);
  uint32_t v = 0;

  s->fresh = a < 0x40000 ? 0 : s->fresh;
  if (p) {
    memcpy(&v, p, (size_t)n);
    return v;
  }
  if (a >> 20 == 0x400 || a >> 20 == 0xE00) {
    v = rd(s, a);
    return n == 4 ? v : v & ((1u << 8 * n) - 1);
  }
  s->ask.problem(P_NOWHERE);
  s->stopped = 1;
  return 0;
}

static void store(po_t *s, uint32_t a, uint32_t v, int n)
{
  if (a - 0x20000000u <= 0x8000u - (uint32_t)n) {
    memcpy(s->ram + (a - 0x20000000u), &v, (size_t)n);
  } else if (a >> 20 == 0x400 || a >> 20 == 0xE00) {
    wr(s, a, n == 4 ? v : v & ((1u << 8 * n) - 1));
  } else if (a < 0x40000) {
    s->ask.problem(P_OWN_FLASH);
  } else {
    s->ask.problem(P_NOWHERE);
    s->stopped = 1;
  }
}

static inline void nz(po_t *s, uint32_t v)
{
  s->n_ = v >> 31;
  s->z = !v;
}

static inline uint32_t sum(po_t *s, uint32_t a, uint32_t b, uint32_t carry, int set)
{
  uint64_t u = (uint64_t)a + b + carry;
  uint32_t r = (uint32_t)u;

  if (set) {
    nz(s, r);
    s->c = (uint32_t)(u >> 32);
    s->v = (~(a ^ b) & (a ^ r)) >> 31;
  }
  return r;
}

/* The barrel shifter, with its carry: type 0-3 is LSL LSR ASR ROR. `n` as it is in a register: 0 does nothing */
static inline uint32_t shift(uint32_t v, int type, uint32_t n, uint32_t *carry)
{
  if (!n) {
    return v;
  }
  switch (type) {
  case 0:
    *carry = n <= 32 ? v >> (32 - n) & 1 : 0;
    return n < 32 ? v << n : 0;
  case 1:
    *carry = n <= 32 ? v >> (n - 1) & 1 : 0;
    return n < 32 ? v >> n : 0;
  case 2:
    n = n > 32 ? 32 : n;
    *carry = n == 32 ? v >> 31 : v >> (n - 1) & 1;
    return n == 32 ? (uint32_t)((int32_t)v >> 31) : (uint32_t)((int32_t)v >> n);
  }
  n &= 31;
  v = n ? v >> n | v << (32 - n) : v;
  *carry = v >> 31;
  return v;
}

static inline uint32_t shift_imm(uint32_t v, int type, uint32_t n, uint32_t *carry)
{
  if (type == 3 && !n) { /* RRX */
    uint32_t was = *carry;

    *carry = v & 1;
    return v >> 1 | was << 31;
  }
  return shift(v, type, !n && (type == 1 || type == 2) ? 32 : n, carry);
}

static inline uint32_t expand(uint32_t i12, uint32_t *carry)
{
  uint32_t b = i12 & 255, n;

  if (!(i12 >> 10 & 3)) {
    switch (i12 >> 8 & 3) {
    case 0: return b;
    case 1: return b << 16 | b;
    case 2: return b << 24 | b << 8;
    }
    return b << 24 | b << 16 | b << 8 | b;
  }
  b = 0x80 | (i12 & 127);
  n = i12 >> 7 & 31;
  b = b >> n | b << (32 - n);
  *carry = b >> 31;
  return b;
}

static inline int holds(const po_t *s, uint32_t cond)
{
  int r;

  switch (cond >> 1) {
  case 0: r = (int)s->z; break;
  case 1: r = (int)s->c; break;
  case 2: r = (int)s->n_; break;
  case 3: r = (int)s->v; break;
  case 4: r = s->c && !s->z; break;
  case 5: r = s->n_ == s->v; break;
  case 6: r = s->n_ == s->v && !s->z; break;
  default: return 1;
  }
  return cond & 1 ? !r : r;
}

#define SX8(v) ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v) ((uint32_t)(int32_t)(int16_t)(v))

static inline void go(po_t *s, uint32_t a)
{
  s->pc = a & ~1u;
}

/* AND ORR and so on, for both kinds of 32-bit ones */
static void work(po_t *s, int op, int rn, int rd_, uint32_t b, uint32_t carry, int set)
{
  uint32_t a = s->r[rn], r;

  switch (op) {
  case 0: r = a & b; break;
  case 1: r = a & ~b; break;
  case 2: r = rn == 15 ? b : a | b; break;
  case 3: r = rn == 15 ? ~b : a | ~b; break;
  case 4: r = a ^ b; break;
  case 8: r = sum(s, a, b, 0, set); goto arithmetic;
  case 10: r = sum(s, a, b, s->c, set); goto arithmetic;
  case 11: r = sum(s, a, ~b, s->c, set); goto arithmetic;
  case 13: r = sum(s, a, ~b, 1, set); goto arithmetic;
  case 14: r = sum(s, ~a, b, 1, set); goto arithmetic;
  default:
    s->ask.problem(P_STRANGE);
    s->stopped = 1;
    return;
  }
  if (set) {
    nz(s, r);
    s->c = carry;
  }
arithmetic:
  if (rd_ != 15) { /* or it's TST, TEQ, CMN or CMP */
    s->r[rd_] = r;
  }
}

static void wide(po_t *s, uint32_t h, uint32_t l, uint32_t pc)
{
  const int rn = (int)(h & 15), rt = (int)(l >> 12), rd_ = (int)(l >> 8 & 15), rm = (int)(l & 15);
  uint32_t carry = s->c, a, v;

  if ((h & 0xfe00) == 0xe800) {
    if (!(h & 0x40)) { /* LDM, STM */
      const int up = (h >> 7 & 3) == 1, back = h >> 5 & 1, into = h >> 4 & 1, n = __builtin_popcount(l);

      a = up ? s->r[rn] : s->r[rn] - 4 * (uint32_t)n;
      v = up ? a + 4 * (uint32_t)n : a;
      if (back && !(into && l >> rn & 1)) {
        uint32_t was = s->r[rn];

        s->r[rn] = v;
        for (int i = 0; i < 16; i++) {
          if (l >> i & 1) {
            if (into) {
              v = load(s, a, 4);
              i == 15 ? go(s, v) : (void)(s->r[i] = v);
            } else {
              store(s, a, i == rn ? was : s->r[i], 4);
            }
            a += 4;
          }
        }
        return;
      }
      for (int i = 0; i < 16; i++) {
        if (l >> i & 1) {
          if (into) {
            v = load(s, a, 4);
            i == 15 ? go(s, v) : (void)(s->r[i] = v);
          } else {
            store(s, a, s->r[i], 4);
          }
          a += 4;
        }
      }
      return;
    }
    if ((h & 0xfff0) == 0xe8d0 && (l & 0xffe0) == 0xf000) { /* TBB, TBH */
      const int half = l >> 4 & 1;

      a = (rn == 15 ? pc + 4 : s->r[rn]) + (s->r[rm] << half);
      go(s, pc + 4 + 2 * load(s, a, 1 + half));
      return;
    }
    if (h & 0x120) { /* LDRD, STRD */
      const uint32_t i = (l & 255) * 4, base = rn == 15 ? (pc + 4) & ~3u : s->r[rn], moved = h & 0x80 ? base + i : base - i;

      a = h & 0x100 ? moved : base;
      if (h & 0x10) {
        v = load(s, a, 4);
        s->r[rd_] = load(s, a + 4, 4);
        s->r[rt] = v;
      } else {
        store(s, a, s->r[rt], 4);
        store(s, a + 4, s->r[rd_], 4);
      }
      if (h & 0x20) {
        s->r[rn] = moved;
      }
      return;
    }
  } else if ((h & 0xfe00) == 0xea00) { /* with a shifted register */
    v = shift_imm(s->r[rm], (int)(l >> 4 & 3), (l >> 10 & 28) | (l >> 6 & 3), &carry);
    if ((h >> 5 & 15) != 6) {
      work(s, (int)(h >> 5 & 15), rn, rd_, v, carry, h >> 4 & 1);
      return;
    }
  } else if ((h & 0xf800) == 0xf000 && !(l & 0x8000)) {
    const uint32_t i12 = (h >> 10 & 1) << 11 | (l >> 12 & 7) << 8 | (l & 255);

    if (!(h & 0x200)) { /* with a constant */
      v = expand(i12, &carry);
      work(s, (int)(h >> 5 & 15), rn, rd_, v, carry, h >> 4 & 1);
      return;
    }
    a = rn == 15 ? (pc + 4) & ~3u : s->r[rn];
    switch (h >> 4 & 31) {
    case 0: s->r[rd_] = a + i12; return;
    case 10: s->r[rd_] = a - i12; return;
    case 4: s->r[rd_] = (h & 15) << 12 | i12; return;
    case 12: s->r[rd_] = (s->r[rd_] & 0xffff) | ((h & 15) << 12 | i12) << 16; return;
    case 16: case 18: case 24: case 26: { /* SSAT, USAT */
      const uint32_t n = (l >> 10 & 28) | (l >> 6 & 3), bits = l & 31;
      int64_t x = (int32_t)shift(s->r[rn], h >> 5 & 1 ? 2 : 0, h >> 5 & 1 && !n ? 32 : n, &carry), most, least;

      most = h & 0x80 ? ((int64_t)1 << bits) - 1 : ((int64_t)1 << bits) - 1;
      least = h & 0x80 ? 0 : -((int64_t)1 << bits);
      if (x > most || x < least) {
        x = x > most ? most : least;
        s->q = 1;
      }
      s->r[rd_] = (uint32_t)x;
      return;
    }
    case 20: case 28: { /* SBFX, UBFX */
      const uint32_t from = (l >> 10 & 28) | (l >> 6 & 3), w = (l & 31) + 1;

      v = s->r[rn] << (32 - from - w);
      s->r[rd_] = (h >> 7 & 1) ? v >> (32 - w) : (uint32_t)((int32_t)v >> (32 - w));
      return;
    }
    case 22: { /* BFI, BFC */
      const uint32_t from = (l >> 10 & 28) | (l >> 6 & 3), w = (l & 31) + 1 - from, m = (w == 32 ? ~0u : (1u << w) - 1) << from;

      s->r[rd_] = (s->r[rd_] & ~m) | ((rn == 15 ? 0 : s->r[rn] << from) & m);
      return;
    }
    }
  } else if ((h & 0xf800) == 0xf000) { /* branches and so on */
    if (l & 0x5000) { /* B.W far, BL */
      const uint32_t sign = h >> 10 & 1, i1 = !((l >> 13 & 1) ^ sign), i2 = !((l >> 11 & 1) ^ sign);

      v = sign << 24 | i1 << 23 | i2 << 22 | (h & 0x3ff) << 12 | (l & 0x7ff) << 1;
      v = (uint32_t)((int32_t)(v << 7) >> 7);
      if (l & 0x4000) {
        s->r[14] = (pc + 4) | 1;
      }
      if ((l & 0x5000) != 0x4000) {
        go(s, pc + 4 + v);
        return;
      }
    } else if ((h >> 6 & 14) != 14) {
      if (holds(s, h >> 6 & 15)) {
        v = (h >> 10 & 1) << 20 | (l >> 11 & 1) << 19 | (l >> 13 & 1) << 18 | (h & 63) << 12 | (l & 0x7ff) << 1;
        go(s, pc + 4 + (uint32_t)((int32_t)(v << 11) >> 11));
      }
      return;
    } else if ((h & 0xfff0) == 0xf3b0 || (h & 0xfff0) == 0xf3a0) { /* barriers, hints */
      return;
    } else if ((h & 0xffe0) == 0xf3e0) { /* MRS */
      const uint32_t m = l & 255;

      s->r[rd_] = m == 16 ? s->primask : m < 4 ? flags_of(s) & 0xf8000000 : m == 8 ? s->r[13] : 0;
      return;
    } else if ((h & 0xffe0) == 0xf380) { /* MSR */
      if ((l & 255) == 16) {
        s->primask = s->r[rn] & 1;
        return;
      }
      if ((l & 255) < 4) {
        v = s->r[rn];
        s->n_ = v >> 31, s->z = v >> 30 & 1, s->c = v >> 29 & 1, s->v = v >> 28 & 1, s->q = v >> 27 & 1;
        return;
      }
    }
  } else if ((h & 0xfe00) == 0xf800) { /* one load or store */
    const int size = 1 << (h >> 5 & 3), into = h >> 4 & 1, sign = h >> 8 & 1;
    uint32_t back = 0;
    int keep = 0;

    if (rn == 15) {
      a = h & 0x80 ? ((pc + 4) & ~3u) + (l & 0xfff) : ((pc + 4) & ~3u) - (l & 0xfff);
    } else if (h & 0x80) {
      a = s->r[rn] + (l & 0xfff);
    } else if (l & 0x800) {
      const uint32_t i = l & 255;

      back = l & 0x200 ? s->r[rn] + i : s->r[rn] - i;
      a = l & 0x400 ? back : s->r[rn];
      keep = l >> 8 & 1;
    } else {
      a = s->r[rn] + (s->r[rm] << (l >> 4 & 3));
    }
    if (size <= 4) {
      if (into) {
        if (rt == 15 && size < 4) {
          return; /* PLD */
        }
        v = load(s, a, size);
        v = sign ? (size == 1 ? SX8(v) : SX16(v)) : v;
        if (keep) {
          s->r[rn] = back;
        }
        rt == 15 ? go(s, v) : (void)(s->r[rt] = v);
      } else {
        store(s, a, s->r[rt], size);
        if (keep) {
          s->r[rn] = back;
        }
      }
      return;
    }
  } else if ((h & 0xff00) == 0xfa00) {
    if (!(h & 0x80) && (l & 0xf0f0) == 0xf000) { /* shifts by a register */
      v = shift(s->r[rn], (int)(h >> 5 & 3), s->r[rm] & 255, &carry);
      if (h & 0x10) {
        nz(s, v);
        s->c = carry;
      }
      s->r[rd_] = v;
      return;
    }
    if (!(h & 0x80) && (l & 0xf080) == 0xf080) { /* SXTH and so on, and adding it */
      v = s->r[rm];
      a = (l >> 4 & 3) * 8;
      v = a ? v >> a | v << (32 - a) : v;
      switch (h >> 4 & 7) {
      case 0: v = SX16(v); break;
      case 1: v &= 0xffff; break;
      case 4: v = SX8(v); break;
      case 5: v &= 0xff; break;
      default: goto strange;
      }
      s->r[rd_] = rn == 15 ? v : s->r[rn] + v;
      return;
    }
    if ((h & 0xfff0) == 0xfab0 && (l & 0xf0f0) == 0xf080) {
      s->r[rd_] = s->r[rm] ? (uint32_t)__builtin_clz(s->r[rm]) : 32;
      return;
    }
    if ((h & 0xfff0) == 0xfa90) { /* REV, REV16, RBIT, REVSH */
      v = s->r[rm];
      switch (l >> 4 & 15) {
      case 8: s->r[rd_] = __builtin_bswap32(v); return;
      case 9: s->r[rd_] = (v & 0xff00ff) << 8 | (v >> 8 & 0xff00ff); return;
      case 11: s->r[rd_] = SX16(__builtin_bswap16((uint16_t)v)); return;
      case 10:
        for (int i = a = 0; i < 32; i++) {
          a = a << 1 | (v >> i & 1);
        }
        s->r[rd_] = a;
        return;
      }
    }
  } else if ((h & 0xff80) == 0xfb00) {
    if ((h & 0x70) == 0 && !(l & 0xe0)) {
      v = s->r[rn] * s->r[rm];
      s->r[rd_] = l & 0x10 ? s->r[rt] - v : rt == 15 ? v : v + s->r[rt];
      return;
    }
  } else if ((h & 0xff80) == 0xfb80) {
    const uint32_t x = s->r[rn], y = s->r[rm];
    uint64_t both = (uint64_t)s->r[rd_] << 32 | s->r[rt], z;

    switch (h >> 4 & 7) {
    case 0: z = (uint64_t)((int64_t)(int32_t)x * (int32_t)y); break;
    case 2: z = (uint64_t)x * y; break;
    case 4: z = both + (uint64_t)((int64_t)(int32_t)x * (int32_t)y); break;
    case 6: z = both + (uint64_t)x * y; break;
    case 1: s->r[rd_] = !y ? 0 : x == 0x80000000u && y == ~0u ? x : (uint32_t)((int32_t)x / (int32_t)y); return;
    case 3: s->r[rd_] = y ? x / y : 0; return;
    default: goto strange;
    }
    s->r[rt] = (uint32_t)z;
    s->r[rd_] = (uint32_t)(z >> 32);
    return;
  }
strange:
  s->pc = pc;
  s->ask.problem(P_STRANGE);
  s->stopped = 1;
}

static void one(po_t *s)
{
  const uint32_t pc = s->pc;
  uint32_t h, v, carry, a;
  int set, skip = 0;
  const uint8_t *code = at(s, pc, 4);

  if (!code) {
    s->ask.problem(P_NOWHERE);
    s->stopped = 1;
    return;
  }
  if (s->fresh && pc < 0x40000) { /* EMU_E110: that could be wrong */
    s->ask.problem(P_FLASH_FIRST);
    s->fresh = 0;
  }
  h = (uint32_t)code[0] | (uint32_t)code[1] << 8;
  set = !s->it;
  if (s->it) {
    skip = !holds(s, s->it >> 4);
    s->it = s->it & 7 ? (s->it & 0xe0) | (s->it << 1 & 31) : 0;
  }
  if (h >= 0xe800) {
    s->pc = pc + 4;
    if (!skip) {
      wide(s, h, (uint32_t)code[2] | (uint32_t)code[3] << 8, pc);
    }
    return;
  }
  s->pc = pc + 2;
  if (skip) {
    return;
  }
#define LO(n) s->r[h >> (n) & 7]
  carry = s->c;
  switch (h >> 11) {
  case 0: case 1: case 2:
    v = shift_imm(LO(3), (int)(h >> 11), h >> 6 & 31, &carry);
    if (set) {
      nz(s, v);
      s->c = carry;
    }
    LO(0) = v;
    return;
  case 3:
    v = h & 0x400 ? h >> 6 & 7 : LO(6);
    LO(0) = h & 0x200 ? sum(s, LO(3), ~v, 1, set) : sum(s, LO(3), v, 0, set);
    return;
  case 4:
    LO(8) = h & 255;
    if (set) {
      nz(s, h & 255);
    }
    return;
  case 5:
    sum(s, LO(8), ~(h & 255), 1, 1);
    return;
  case 6:
    LO(8) = sum(s, LO(8), h & 255, 0, set);
    return;
  case 7:
    LO(8) = sum(s, LO(8), ~(h & 255), 1, set);
    return;
  case 8:
    if (h & 0x400) {
      const int rd_ = (int)((h >> 4 & 8) | (h & 7)), rm = (int)(h >> 3 & 15);

      v = rm == 15 ? pc + 4 : s->r[rm];
      switch (h >> 8 & 3) {
      case 0:
        rd_ == 15 ? go(s, pc + 4 + v) : (void)(s->r[rd_] += v);
        return;
      case 1:
        sum(s, s->r[rd_], ~v, 1, 1);
        return;
      case 2:
        rd_ == 15 ? go(s, v) : (void)(s->r[rd_] = v);
        return;
      }
      if (h & 0x80) {
        s->r[14] = (pc + 2) | 1;
      }
      go(s, v);
      return;
    }
    a = LO(0);
    v = LO(3);
    switch (h >> 6 & 15) {
    case 0: a &= v; break;
    case 1: a ^= v; break;
    case 2: a = shift(a, 0, v & 255, &carry); break;
    case 3: a = shift(a, 1, v & 255, &carry); break;
    case 4: a = shift(a, 2, v & 255, &carry); break;
    case 5: LO(0) = sum(s, a, v, s->c, set); return;
    case 6: LO(0) = sum(s, a, ~v, s->c, set); return;
    case 7: a = shift(a, 3, v & 255, &carry); break;
    case 8: nz(s, a & v); return;
    case 9: LO(0) = sum(s, ~v, 0, 1, set); return;
    case 10: sum(s, a, ~v, 1, 1); return;
    case 11: sum(s, a, v, 0, 1); return;
    case 12: a |= v; break;
    case 13: a *= v; break;
    case 14: a &= ~v; break;
    case 15: a = ~v; break;
    }
    if (set) {
      nz(s, a);
      s->c = carry;
    }
    LO(0) = a;
    return;
  case 9:
    LO(8) = load(s, ((pc + 4) & ~3u) + (h & 255) * 4, 4);
    return;
  case 10: case 11:
    a = LO(3) + LO(6);
    switch (h >> 9 & 7) {
    case 0: store(s, a, LO(0), 4); return;
    case 1: store(s, a, LO(0), 2); return;
    case 2: store(s, a, LO(0), 1); return;
    case 3: v = load(s, a, 1); LO(0) = SX8(v); return;
    case 4: LO(0) = load(s, a, 4); return;
    case 5: LO(0) = load(s, a, 2); return;
    case 6: LO(0) = load(s, a, 1); return;
    }
    v = load(s, a, 2);
    LO(0) = SX16(v);
    return;
  case 12: store(s, LO(3) + (h >> 6 & 31) * 4, LO(0), 4); return;
  case 13: LO(0) = load(s, LO(3) + (h >> 6 & 31) * 4, 4); return;
  case 14: store(s, LO(3) + (h >> 6 & 31), LO(0), 1); return;
  case 15: LO(0) = load(s, LO(3) + (h >> 6 & 31), 1); return;
  case 16: store(s, LO(3) + (h >> 6 & 31) * 2, LO(0), 2); return;
  case 17: LO(0) = load(s, LO(3) + (h >> 6 & 31) * 2, 2); return;
  case 18: store(s, s->r[13] + (h & 255) * 4, LO(8), 4); return;
  case 19: LO(8) = load(s, s->r[13] + (h & 255) * 4, 4); return;
  case 20: LO(8) = ((pc + 4) & ~3u) + (h & 255) * 4; return;
  case 21: LO(8) = s->r[13] + (h & 255) * 4; return;
  case 22: case 23:
    if ((h & 0xff00) == 0xb000) {
      s->r[13] += h & 0x80 ? -((h & 127) * 4) : (h & 127) * 4;
      return;
    }
    if ((h & 0xf500) == 0xb100) { /* CBZ, CBNZ */
      if ((LO(0) != 0) == (int)(h >> 11 & 1)) {
        go(s, pc + 4 + ((h >> 9 & 1) << 6 | (h >> 3 & 31) << 1));
      }
      return;
    }
    if ((h & 0xff00) == 0xb200) {
      v = LO(3);
      LO(0) = (h >> 6 & 3) == 0 ? SX16(v) : (h >> 6 & 3) == 1 ? SX8(v) : (h >> 6 & 3) == 2 ? v & 0xffff : v & 0xff;
      return;
    }
    if ((h & 0xfe00) == 0xb400) { /* PUSH */
      const uint32_t list = (h & 255) | (h >> 8 & 1) << 14;

      a = s->r[13] -= 4 * (uint32_t)__builtin_popcount(list);
      for (int i = 0; i < 15; i++) {
        if (list >> i & 1) {
          store(s, a, s->r[i], 4);
          a += 4;
        }
      }
      return;
    }
    if ((h & 0xfe00) == 0xbc00) { /* POP */
      const uint32_t list = (h & 255) | (h >> 8 & 1) << 15;

      a = s->r[13];
      s->r[13] += 4 * (uint32_t)__builtin_popcount(list);
      for (int i = 0; i < 16; i++) {
        if (list >> i & 1) {
          v = load(s, a, 4);
          i == 15 ? go(s, v) : (void)(s->r[i] = v);
          a += 4;
        }
      }
      return;
    }
    if ((h & 0xffe8) == 0xb660) {
      s->primask = h & 1 ? s->primask : h >> 4 & 1;
      s->primask = h & 2 ? h >> 4 & 1 : s->primask;
      return;
    }
    if ((h & 0xff00) == 0xba00) {
      v = LO(3);
      LO(0) = (h >> 6 & 3) == 0 ? __builtin_bswap32(v) : (h >> 6 & 3) == 1 ? (v & 0xff00ff) << 8 | (v >> 8 & 0xff00ff) : SX16(__builtin_bswap16((uint16_t)v));
      return;
    }
    if ((h & 0xff00) == 0xbf00) { /* IT, and hints */
      if (h & 15) {
        s->it = h & 255;
      }
      return;
    }
    break;
  case 24:
    a = LO(8);
    for (int i = 0; i < 8; i++) {
      if (h >> i & 1) {
        store(s, a, s->r[i], 4);
        a += 4;
      }
    }
    LO(8) = a;
    return;
  case 25: {
    const uint32_t rn = h >> 8 & 7;

    a = s->r[rn];
    for (int i = 0; i < 8; i++) {
      if (h >> i & 1) {
        s->r[i] = load(s, a, 4);
        a += 4;
      }
    }
    if (!(h >> rn & 1)) {
      s->r[rn] = a;
    }
    return;
  }
  case 26: case 27:
    if ((h >> 8 & 15) < 14) {
      if (holds(s, h >> 8 & 15)) {
        go(s, pc + 4 + 2 * SX8(h));
      }
      return;
    }
    break;
  case 28:
    go(s, pc + 4 + (uint32_t)((int32_t)(h << 21) >> 20));
    return;
  }
  s->pc = pc;
  s->ask.problem(P_STRANGE);
  s->stopped = 1;
}

/* ---- */

po_t *po_new(const uint8_t *image, uint32_t n, uint8_t *flash, const ask_t *ask)
{
  po_t *s = calloc(1, sizeof *s);

  s->reg = calloc(0x80000, 4);
  s->ask = *ask;
  memcpy(s->image, image, n);
  memset(s->ram, 0xa5, sizeof s->ram);
  memcpy(&s->r[13], image, 4);
  memcpy(&s->pc, image + 4, 4);
  s->pc &= ~1u;
  s->flash = flash;
  s->there = flash != 0;
  s->hold = s->right = 1;
  s->borrowed = 1e18;
  s->min_sp = 0x20008000;
  s->cc[0] = s->cc[1] = 1;
  s->sees = 2523;
  s->limit = 99;
  return s;
}

void po_free(po_t *s)
{
  free(s->reg);
  free(s->out);
  free(s);
}

uint8_t *po_ram(po_t *s) { return s->ram; }
uint8_t *po_image(po_t *s) { return s->image; }
uint32_t *po_regs(po_t *s) { return s->reg; }
uint32_t *po_core(po_t *s) { return s->r; }
uint32_t po_flags(po_t *s) { return flags_of(s); }

/* Everything but the memory, the time and what's plugged in is as it is when it's turned on */
static void restart(po_t *s)
{
  s->ask.screen_write(0xE000ED0C, 0);
  memset(s->reg, 0, 0x80000 * 4);
  memset(s->r, 0, sizeof s->r);
  memset(s->dout, 0, sizeof s->dout);
  s->primask = s->it = 0;
  s->depth = s->t1_on = s->t1if = s->dma = s->dmaif = s->alt = s->pos = s->rpos = s->pend = s->txn = s->rxn = s->sel = s->n = 0;
  s->cc[0] = s->cc[1] = s->right = s->hold = 1;
  s->borrowed = 1e18;
  lights(s);
  memcpy(&s->r[13], s->image, 4);
  memcpy(&s->pc, s->image + 4, 4);
  s->pc &= ~1u;
}

/* Deep sleep, till the slow clock's alarm. What's still on is a problem: it'd run the batteries down */
static void sleep_deep(po_t *s, double end)
{
  uint32_t cycles = s->ask.screen_read(0x40080FFC, 0); /* till then, or 0 if it's not set */
  int lit = 0;

  for (int k = 0; k < 16; k++) {
    lit |= s->is_lit[k];
  }
  if (lit || s->dma & 3 || s->dout[PC] >> 13 & 1 || !(s->dout[PE] >> 13 & 1) || (R(0xE000E100) & 0x3fffffff) || !s->primask) {
    s->ask.problem(P_LEFT_ON);
  }
  if (!cycles || !(R(0xE000E100) >> 30 & 1)) {
    s->ask.problem(P_NO_ALARM);
    s->now = end;
    return;
  }
  s->asleep += cycles;
  s->now += cycles;
  s->fresh = 1;
  s->passed = 0;
}

double po_asleep(po_t *s) { return s->asleep; }
void po_follow(po_t *s, const uint32_t *pcs, uint32_t n) { s->follow = pcs, s->follows = n; }

/* As emulator.py's run: 60 instructions at a time, and what's round it looked at between */
void po_run(po_t *s, double end)
{
  while (s->now < end && !s->stopped) {
    int over = 0;

    devices(s);
    interrupts(s);
    for (int i = 0; !s->stopped; i++) {
      const uint32_t aim = s->follow && s->follows ? *s->follow : 0; /* the lowest bit's set if it was one of these two */

      if (s->pc == TRAP && (!aim || aim & 1)) {
        over = 1;
        break;
      }
      {
        const uint8_t *code = at(s, s->pc, 2);

        if (code && code[0] == 0x30 && code[1] == 0xbf && (!aim || aim & 1)) {
          over = 2;
          break;
        }
      }
      if (i >= 60 && (!aim || s->pc == aim || i >= 200)) {
        break;
      }
      if (s->pc == (uint32_t)s->watch) { /* how long it's been since it was last here, at the longest */
        if (s->passed && s->now - s->passed > s->wait) {
          s->wait = s->now - s->passed;
          s->wait_at = s->now;
        }
        s->passed = s->now;
      }
      one(s);
      if (s->restarts) {
        break;
      }
    }
    if (s->follow && s->follows) {
      s->follow++;
      s->follows--;
    }
    s->now += 75;
    s->instructions += 60;
    s->min_sp = s->r[13] < s->min_sp ? s->r[13] : s->min_sp;
    if (s->restarts) {
      s->restarts = 0;
      restart(s);
    } else if (over == 1) {
      returned(s);
    } else if (over == 2 && R(0xE000ED10) & 4) {
      s->pc += 2;
      sleep_deep(s, end);
    } else if (over == 2) {
      double t = next_event(s, end);

      s->pc += 2;
      if (t > s->now) {
        s->idle += t - s->now;
        s->now = t;
      }
    }
  }
}
