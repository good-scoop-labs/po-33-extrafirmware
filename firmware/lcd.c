/* What keeps this safe for the glass, and for everything else on the board:
 *
 * - The processor's own screen controller makes the voltages, the way stock's does. It turns every one of them round
 *   many times a second, so that they average nothing: a steady voltage is what ruins a glass. It does that by itself,
 *   whatever the program's doing, for as long as the slow clock goes. So nothing's driven till that clock's been seen to
 *   go, and if it ever stops, the glass is let go of.
 * - Only the lines that go to this glass are driven. The controller takes lines in fours: 4-11 are PE8-PE15, where the
 *   memory chip is, so those two fours are never on. In the others, the lines the glass doesn't use are the lights', which
 *   it can't drive because their pins are set to be outputs already.
 * - The pins it does use are never set to be anything else. They're left as they are after a reset, which is what the
 *   controller needs. */
#include "lcd.h"
#include "hw.h"

#define OURS (0x3ffUL & ~(1UL << 1 | 1UL << 2)) /* which fours */
/* Lines 0-3, 12, 13, 15, 17, 21-32, 34-39: all that this glass has */
#define USED_LOW 0xffe2b00fUL
#define USED_HIGH 0xfdUL

__typeof__(lcd) lcd GAP_1;
static struct {
  uint32_t since, last, ticks, seen; /* when it last moved on, in ms; and the slow clock */
  uint8_t stage, slow;               /* slow: on the spare one, which only keeps rough time */
} way GAP_1;
enum { START, WAIT_CRYSTAL, WAIT_TICKS, SET_UP, SWITCH_ON, GOING, GIVEN_UP };

/* What's written to the slow clock's side takes a few of its ticks to get there. These are the quick ones; the controller's
 * own can take many ms, so lcd_poll comes back for them. */
static void settled(void)
{
  for (int us = 0; us < 1000 && CMU->SYNCBUSY; us++) {
    wait_us(1);
  }
}

static void let_go(void)
{
  LCD->SEGEN = 0; /* at once: it doesn't need the clock */
  CMU->LCDCTRL &= ~CMU_LCDCTRL_VBOOSTEN;
  lcd.going = 0;
}

static void next(int stage)
{
  way.stage = (uint8_t)stage;
  way.since = hw_ms;
}

/* The slow clock's been chosen: count it */
static void count(int source)
{
  CMU->LFCLKSEL = (CMU->LFCLKSEL & ~_CMU_LFCLKSEL_LFA_MASK) | (uint32_t)source;
  CMU->LFAPRESC0 = (CMU->LFAPRESC0 & ~(_CMU_LFAPRESC0_LCD_MASK | _CMU_LFAPRESC0_RTC_MASK)) | CMU_LFAPRESC0_LCD_DIV64
                   | CMU_LFAPRESC0_RTC_DIV1;
  settled();
  CMU->LFACLKEN0 |= CMU_LFACLKEN0_RTC | CMU_LFACLKEN0_LCD;
  settled();
  RTC->CTRL = RTC_CTRL_EN | RTC_CTRL_DEBUGRUN;
  way.last = way.seen = RTC->CNT;
}

static void picture(const glass_t *g)
{
  volatile uint32_t *const low[4] = { &LCD->SEGD0L, &LCD->SEGD1L, &LCD->SEGD2L, &LCD->SEGD3L };
  volatile uint32_t *const high[4] = { &LCD->SEGD0H, &LCD->SEGD1H, &LCD->SEGD2H, &LCD->SEGD3H };

  LCD->FREEZE = LCD_FREEZE_REGFREEZE_FREEZE;
  for (int c = 0; c < 4; c++) {
    *low[c] = g->on[c][0] & USED_LOW;
    *high[c] = g->on[c][1] & USED_HIGH;
  }
  LCD->FREEZE = LCD_FREEZE_REGFREEZE_UPDATE;
}

/* Off and blank, then how it's to be driven, then on: each once the last has got there */
static void drive(void)
{
  if (LCD->SYNCBUSY) {
    return;
  }
  switch (way.stage) {
  case WAIT_TICKS:
    CMU->LCDCTRL = (CMU->LCDCTRL & ~_CMU_LCDCTRL_FDIV_MASK) | 1UL << _CMU_LCDCTRL_FDIV_SHIFT; /* 32 pictures a second */
    LCD->CTRL = 0;
    next(SET_UP);
    break;
  case SET_UP:
    picture(&(glass_t){ 0 });
    /* 1/3 bias, and all the drive there is: with less, this glass fades wherever one line's on next to one that's off */
    LCD->DISPCTRL = LCD_DISPCTRL_MUX_QUADRUPLEX | LCD_DISPCTRL_BIAS_ONETHIRD | LCD_DISPCTRL_WAVE_LOWPOWER
                    | LCD_DISPCTRL_VLCDSEL_VEXTBOOST | 7UL << _LCD_DISPCTRL_VBLEV_SHIFT | 31UL << _LCD_DISPCTRL_CONLEV_SHIFT;
    CMU->LCDCTRL |= CMU_LCDCTRL_VBOOSTEN;
    next(SWITCH_ON);
    break;
  case SWITCH_ON:
    LCD->SEGEN = OURS;
    LCD->CTRL = LCD_CTRL_EN;
    lcd.going = 1;
    next(GOING);
  }
}

void lcd_poll(void)
{
  uint32_t now;

  switch (way.stage) {
  case START:
    CMU->HFCORECLKEN0 |= CMU_HFCORECLKEN0_LE;
    CMU->OSCENCMD = CMU_OSCENCMD_LFXOEN;
    next(WAIT_CRYSTAL);
    return;
  case WAIT_CRYSTAL: /* it takes a good part of a second */
    if (CMU->STATUS & CMU_STATUS_LFXORDY) {
      way.ticks += (hw_ms & 0xfff) * 4096 / 125; /* the time that it took */
      count(CMU_LFCLKSEL_LFA_LFXO);
      next(WAIT_TICKS);
    } else if (hw_ms - way.since > 2500) {
      way.slow = 1;
      CMU->OSCENCMD = CMU_OSCENCMD_LFRCOEN;
      count(CMU_LFCLKSEL_LFA_LFRCO);
      next(WAIT_TICKS);
    }
    return;
  case GIVEN_UP:
    return;
  }
  now = RTC->CNT;
  way.ticks += (now - way.last) & 0xffffff;
  way.last = now;
  for (; way.ticks >= 32768; way.ticks -= 32768) {
    lcd.seconds = lcd.seconds >= 86399 ? 0 : lcd.seconds + 1;
  }
  if (way.stage == GOING && now != way.seen) {
    way.seen = now;
    way.since = hw_ms;
  } else if (way.stage < GOING && ((now - way.seen) & 0xffffff) > 300) { /* it's been seen to go */
    drive();
  }
  if (hw_ms - way.since > 1000 && way.stage != GIVEN_UP) { /* it's stopped */
    let_go();
    if (way.slow) {
      next(GIVEN_UP);
    } else {
      way.slow = 1;
      CMU->OSCENCMD = CMU_OSCENCMD_LFRCOEN;
      count(CMU_LFCLKSEL_LFA_LFRCO);
      next(WAIT_TICKS);
    }
  }
}

/* All of it at once, so that none's ever seen half drawn */
int lcd_show(const glass_t *g)
{
  if (way.stage == GOING && !LCD->SYNCBUSY) { /* or it's still taking in the last one, and there'll be another in a moment */
    picture(g);
    return 1;
  }
  return 0;
}

void lcd_clock(uint32_t seconds)
{
  lcd.seconds = seconds % 86400;
  way.ticks = 0;
}
