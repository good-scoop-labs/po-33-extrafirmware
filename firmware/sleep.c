/* Deep sleep: only the slow clock runs, and with it the screen. The keys can't all wake the processor (many share a line), so
 * the clock does, 32 times a second, for just long enough to look at them.
 *
 * Waking is starting again. Nothing here has to remember how to bring the audio chip, its clocks and the sound streams back
 * to life in the right order, since that's what starting does; and everything it was set to has been saved. Only the time
 * is carried over, in a little memory that starting doesn't clear.
 *
 * Two faults in the chip itself, from its maker's list of them (EFM32LG errata, 1.50):
 * - EMU_E107: an interrupt from anything on the fast clock, just as it goes to sleep, keeps it half awake. They're all off by then.
 * - EMU_E110, on revision E: the first thing it reads from flash after waking can come out wrong. So `doze` is in RAM, and
 *   reads something that doesn't matter first. Interrupts are held off, so none is what comes first either. */
#include "sleep.h"
#include "glass.h"
#include "hw.h"
#include "lcd.h"

static struct {
  uint32_t mark, seconds, check;
} kept __attribute__((section(".kept")));
#define MARK 0x504f4b5aUL

int sleep_woken(uint32_t *seconds)
{
  int woken = kept.mark == MARK && kept.check == ~kept.seconds && kept.seconds < 86400;

  *seconds = kept.seconds;
  kept.mark = 0;
  return woken;
}

int sleep_can(void)
{
  return lcd.going;
}

__attribute__((section(".data.doze"), noinline)) static void doze(void)
{
  __DSB();
  __WFI();
  (void)*(const volatile uint32_t *)0x100;
}

void sleep_now(void)
{
  uint32_t shown = 0xffffffff;
  glass_t g;

  __disable_irq();
  hw_off();
  RTC->IFC = _RTC_IFC_MASK;
  RTC->IEN = RTC_IEN_COMP1;
  NVIC_EnableIRQ(RTC_IRQn); /* it's never answered, only woken by */
  SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
  for (;;) {
    lcd_poll();
    if (lcd.seconds / 60 != shown) {
      glass_clock(lcd.seconds, &g);
      shown = lcd_show(&g) ? lcd.seconds / 60 : shown;
    }
    if (keys_any()) {
      wait_us(4000);
      if (keys_any()) {
        break;
      }
    }
    RTC->COMP1 = (RTC->CNT + 1024) & 0xffffff;
    for (int i = 0; i < 2000 && RTC->SYNCBUSY; i++) { /* it has to have got there: three ticks */
    }
    RTC->IFC = _RTC_IFC_MASK;
    NVIC_ClearPendingIRQ(RTC_IRQn);
    doze();
  }
  kept.seconds = lcd.seconds;
  kept.check = ~kept.seconds;
  kept.mark = MARK;
  NVIC_SystemReset();
}
