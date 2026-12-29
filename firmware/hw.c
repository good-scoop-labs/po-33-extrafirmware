/* See hw.h. The pins, the codec's settings and its volume tables are facts about the board, from
 * hackingthepo.weebly.com and po-firmware's docs/developing.md. */
#include "hw.h"

enum { PA, PB, PC, PD, PE, PF };
enum { DISABLED, INPUT, INPUT_PULL, PUSH_PULL = 4, OPEN_DRAIN_PULL = 10 };
typedef struct { uint8_t port, n; } pin_t;

static const pin_t led_rows[4] = { { PC, 0 }, { PA, 5 }, { PB, 3 }, { PB, 15 } };
static const pin_t led_columns[4] = { { PB, 1 }, { PA, 6 }, { PA, 3 }, { PA, 1 } };
static const pin_t key_pins[KEYS] = {
  { PC, 2 }, { PD, 15 }, { PE, 0 }, { PC, 7 }, { PC, 3 }, { PB, 11 }, { PD, 8 }, { PC, 10 },
  { PC, 4 }, { PD, 13 }, { PB, 10 }, { PC, 8 }, { PC, 5 }, { PB, 12 }, { PB, 9 }, { PC, 6 },
  { PC, 1 }, { PD, 14 }, { PE, 1 }, { PC, 12 }, { PC, 11 }, { PC, 9 }, { PE, 3 },
};
static const pin_t key_common = { PC, 14 };
static const pin_t codec_reset = { PC, 13 }, sda = { PD, 6 }, scl = { PD, 7 };
static const pin_t line_out_jack = { PC, 15 };
static const pin_t line_in_jack = { PF, 1 }; /* which is also how the Integrator reads our memory, and writes the flash */
static const pin_t chip_select = { PE, 13 };

static void high(pin_t p) { GPIO->P[p.port].DOUTSET = 1UL << p.n; }
static void low(pin_t p) { GPIO->P[p.port].DOUTCLR = 1UL << p.n; }
static int read_pin(pin_t p) { return GPIO->P[p.port].DIN >> p.n & 1; }

static void mode(pin_t p, uint32_t m)
{
  volatile uint32_t *reg = p.n < 8 ? &GPIO->P[p.port].MODEL : &GPIO->P[p.port].MODEH;
  uint32_t shift = (p.n & 7) * 4u;

  *reg = (*reg & ~(15UL << shift)) | m << shift;
}

static uint32_t cycles_per_us = 14; /* until the crystal's running */

__attribute__((noinline)) void wait_us(uint32_t us)
{
  uint32_t from = DWT->CYCCNT, cycles = us * cycles_per_us;

  while (DWT->CYCCNT - from < cycles) {
  }
}

/* ---- LEDs: a row at a time, for 16 or 42us of every ms by brightness ----
 * Only 47 ohms limits them, so they're never left on. */

volatile uint8_t led[16];
volatile uint32_t hw_ms;
static int row;

static void columns_off(int up_to)
{
  for (int c = 0; c < 4; c++) {
    if (led[row * 4 + c] <= up_to) {
      high(led_columns[c]);
    }
  }
}

void TIMER1_IRQHandler(void)
{
  uint32_t why = TIMER1->IF & TIMER1->IEN;

  TIMER1->IFC = why;
  if (why & TIMER_IF_OF) {
    low(led_rows[row]);
    columns_off(LED_BRIGHT);
    row = (row + 1) & 3;
    if (row == 0) {
      hw_ms++;
    }
    for (int c = 0; c < 4; c++) {
      if (led[row * 4 + c]) {
        low(led_columns[c]);
      }
    }
    high(led_rows[row]);
  } else if (why & TIMER_IF_CC1) {
    low(led_rows[row]);
    columns_off(LED_BRIGHT);
  } else if (why & TIMER_IF_CC0) {
    columns_off(LED_DIM);
  }
}

void leds_dark(void)
{
  TIMER1->IEN = 0;
  for (int i = 0; i < 4; i++) {
    low(led_rows[i]);
  }
}

static void leds_init(void)
{
  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_TIMER1;
  TIMER1->TOP = 250 * 48 - 1;
  TIMER1->CC[0].CTRL = TIMER_CC_CTRL_MODE_OUTPUTCOMPARE;
  TIMER1->CC[0].CCV = 16 * 48;
  TIMER1->CC[1].CTRL = TIMER_CC_CTRL_MODE_OUTPUTCOMPARE;
  TIMER1->CC[1].CCV = 42 * 48;
  TIMER1->IEN = TIMER_IEN_OF | TIMER_IEN_CC0 | TIMER_IEN_CC1;
  NVIC_SetPriority(TIMER1_IRQn, 1);
  NVIC_EnableIRQ(TIMER1_IRQn);
  TIMER1->CMD = TIMER_CMD_START;
}

/* ---- keys ---- */

int keys_moving;

uint32_t keys_read(void)
{
  static uint32_t down, last;
  static uint8_t differs[KEYS]; /* for how many looks, if it's pressed, or ms, if it's let go */
  uint32_t since = hw_ms - last;

  last = hw_ms;
  keys_moving = 0;
  since = since > 6 ? 6 : since < 1 ? 1 : since; /* one look can't say much about a long time */
  for (int k = 0; k < KEYS; k++) {
    int now = !read_pin(key_pins[k]);

    if (now == (int)(down >> k & 1)) {
      differs[k] = 0;
    } else if ((differs[k] = (uint8_t)(differs[k] + (now ? 1 : since))) >= (now ? 3 : 30)) { /* held rubber keys drop out briefly */
      down ^= KEY(k);
      differs[k] = 0;
    }
    keys_moving |= differs[k];
  }
  return down;
}

int keys_any(void)
{
  int any = 0;

  for (int k = 0; k < KEYS; k++) {
    any |= !read_pin(key_pins[k]);
  }
  return any;
}

/* ---- setting up ---- */

static int clock_init(void)
{
  int ms = 1000;

  CMU->OSCENCMD = CMU_OSCENCMD_HFXOEN;
  while (!(CMU->STATUS & CMU_STATUS_HFXORDY)) {
    if (!ms--) {
      return 0;
    }
    wait_us(1000);
  }
  /* 48MHz needs two wait states, and the low-energy peripherals' clock halved */
  MSC->READCTRL = (MSC->READCTRL & ~_MSC_READCTRL_MODE_MASK) | MSC_READCTRL_MODE_WS2;
  CMU->CTRL |= CMU_CTRL_HFLE;
  CMU->HFCORECLKDIV = (CMU->HFCORECLKDIV & ~_CMU_HFCORECLKDIV_HFCORECLKLEDIV_MASK)
                      | CMU_HFCORECLKDIV_HFCORECLKLEDIV_DIV2;
  CMU->CMD = CMU_CMD_HFCLKSEL_HFXO;
  cycles_per_us = 48;
  return 1;
}

int hw_init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_GPIO;
  for (int i = 0; i < 4; i++) {
    low(led_rows[i]);
    high(led_columns[i]);
    mode(led_rows[i], PUSH_PULL);
    mode(led_columns[i], PUSH_PULL);
  }
  low(key_common);
  mode(key_common, PUSH_PULL);
  for (int k = 0; k < KEYS; k++) {
    high(key_pins[k]); /* which way it's pulled */
    mode(key_pins[k], INPUT_PULL);
  }
  high(line_out_jack);
  mode(line_out_jack, INPUT_PULL);
  if (!clock_init()) {
    return 0;
  }
  leds_init();
  return 1;
}

int knob(int which)
{
  uint32_t sum = 0;

  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_ADC0;
  ADC0->CTRL = 47UL << _ADC_CTRL_TIMEBASE_SHIFT | 3UL << _ADC_CTRL_PRESC_SHIFT;
  ADC0->SINGLECTRL = (which == KNOB_A ? ADC_SINGLECTRL_INPUTSEL_CH5 : ADC_SINGLECTRL_INPUTSEL_CH4)
                     | ADC_SINGLECTRL_REF_VDD | ADC_SINGLECTRL_AT_256CYCLES;
  for (int i = 0; i < 9; i++) { /* the first still has some of the last one's voltage in it */
    ADC0->CMD = ADC_CMD_SINGLESTART;
    for (int us = 0; us < 100 && !(ADC0->STATUS & ADC_STATUS_SINGLEDV); us++) {
      wait_us(1);
    }
    uint32_t read = ADC0->SINGLEDATA;

    sum += i ? read : 0;
  }
  return (int)(sum / 8);
}

uint32_t supply(void)
{
  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_ADC0;
  ADC0->CTRL = 47UL << _ADC_CTRL_TIMEBASE_SHIFT | 3UL << _ADC_CTRL_PRESC_SHIFT; /* 1us; 12MHz */
  ADC0->SINGLECTRL = ADC_SINGLECTRL_INPUTSEL_VDDDIV3 | ADC_SINGLECTRL_REF_1V25 | ADC_SINGLECTRL_AT_256CYCLES;
  ADC0->CMD = ADC_CMD_SINGLESTART;
  for (int i = 0; i < 1000; i++) {
    if (ADC0->STATUS & ADC_STATUS_SINGLEDV) {
      return ADC0->SINGLEDATA * 375 / 4095;
    }
    wait_us(1);
  }
  return 0;
}

/* ---- the codec's control lines: I2C, by hand, at about 100kHz ---- */

#define CODEC 0x94

static void bus(pin_t p, int level)
{
  level ? high(p) : low(p);
  for (int us = 0; us < 200 && p.n == scl.n && level && !read_pin(scl); us++) { /* it may hold it low, or be slow to rise */
    wait_us(1);
  }
  wait_us(4);
}

static void i2c_start(void)
{
  bus(sda, 1);
  bus(scl, 1);
  bus(sda, 0);
  bus(scl, 0);
}

static void i2c_stop(void)
{
  bus(sda, 0);
  bus(scl, 1);
  bus(sda, 1);
}

/* 1 if it was acknowledged */
static int i2c_send(uint8_t v)
{
  int ack;

  for (int i = 7; i >= 0; i--) {
    bus(sda, v >> i & 1);
    bus(scl, 1);
    bus(scl, 0);
  }
  bus(sda, 1);
  bus(scl, 1);
  ack = !read_pin(sda);
  bus(scl, 0);
  return ack;
}

static int codec_write(uint8_t reg, uint8_t v)
{
  int ok;

  i2c_start();
  ok = i2c_send(CODEC) && i2c_send(reg) && i2c_send(v);
  i2c_stop();
  return ok;
}

static int codec_read(uint8_t reg)
{
  int v = -1;

  i2c_start();
  if (i2c_send(CODEC) && i2c_send(reg)) {
    i2c_start();
    if (i2c_send(CODEC | 1)) {
      v = 0;
      bus(sda, 1);
      for (int i = 0; i < 8; i++) {
        bus(scl, 1);
        v = v << 1 | read_pin(sda);
        bus(scl, 0);
      }
      bus(sda, 1); /* no more, thanks */
      bus(scl, 1);
      bus(scl, 0);
    }
  }
  i2c_stop();
  return v;
}

__typeof__(audio) audio = { .codec_id = -1, .line_in = -1 };

/* Called between one register and the next. A dozen of them take 5ms, which is as long as a sound has when it's just begun. */
__attribute__((weak)) void audio_between(void)
{
}

static void set(uint8_t reg, uint8_t v)
{
  if (!codec_write(reg, v) && !codec_write(reg, v)) {
    audio.errors++;
  }
  audio_between();
}

void audio_set(uint8_t reg, uint8_t v)
{
  set(reg, v);
}

/* Master volume for each of the PO's sixteen steps */
static const uint8_t speaker_steps[16] = {
  0x38, 0xc4, 0xd8, 0xe8, 0xf0, 0xf4, 0xf8, 0xfc, 0x00, 0x04, 0x08, 0x0c, 0x10, 0x14, 0x16, 0x18,
};
static const uint8_t line_steps[16] = {
  0x38, 0x9c, 0xb0, 0xc4, 0xd8, 0xe0, 0xe8, 0xf0, 0xf8, 0xfc, 0x00, 0x04, 0x08, 0x0c, 0x10, 0x18,
};

void audio_volume(int step)
{
  uint8_t v = (audio.plugged ? line_steps : speaker_steps)[step & 15];

  audio.volume = step & 15;
  set(0x20, v);
  set(0x21, audio.sends && audio.plugged ? 0x00 : v); /* the jack's left */
}

/* The speaker, or line out when something's in the jack: muted while the power moves over, or it
 * pops. */
static void choose_output(void)
{
  set(0x0f, 0xf2);
  if (audio.plugged) {
    audio_volume(audio.volume);
    set(0x04, 0xaf); /* headphones on, speaker off */
    set(0x28, 0x3f); /* limiter off */
    set(0x0f, 0x02);
  } else {
    set(0x04, 0xff);
    audio_volume(audio.volume);
    set(0x27, 0x04);
    set(0x04, 0xfa); /* speaker on, headphones off */
    set(0x0f, 0xc2);
  }
}

static void codec_init(void)
{
  static const uint8_t setup[][2] = {
    { 0x05, 0xa1 }, /* work out the rate; halve MCLK */
    { 0x06, 0x27 }, /* follow our clocks: I2S, 16 bits */
    { 0x02, 0x00 }, /* power up */
    { 0x26, 0xf0 }, /* output sides swapped, as stock has them */
    { 0x27, 0x04 }, /* limiter thresholds at full scale */
    { 0x1e, 0x06 }, /* no beep, no tone control */
  };

  high(sda);
  high(scl);
  mode(sda, OPEN_DRAIN_PULL);
  mode(scl, OPEN_DRAIN_PULL);
  low(codec_reset);
  mode(codec_reset, PUSH_PULL);
  wait_us(1000);
  high(codec_reset); /* which turns its 2.5V supply on too */
  wait_us(10000);
  codec_write(0x00, 0x00); /* the first is always refused */
  wait_us(100);
  audio.codec_id = codec_read(0x01);
  if (audio.codec_id < 0) {
    return;
  }
  for (unsigned i = 0; i < sizeof setup / sizeof setup[0]; i++) {
    set(setup[i][0], setup[i][1]);
  }
  audio.plugged = read_pin(line_out_jack);
  audio.volume = 8;
  choose_output();
}

/* ---- sound out and in: I2S on USART1, moved by DMA through two half-buffers each way, in turn ---- */

#define TX_CHANNEL 0
#define RX_CHANNEL 1

/* It wants two tables of 16, 256 bytes apart, and only two in each are for channels that are used. The rest of the room is for
 * other things: see link.ld, which puts them where they have to be */
static DMA_DESCRIPTOR_TypeDef table[2] __attribute__((section(".dma0")));
static DMA_DESCRIPTOR_TypeDef alternate[2] __attribute__((section(".dma1")));
static int16_t halves[2][BLOCK * 2];
static int16_t *volatile wanted; /* the half to fill next */
static int16_t ears[2][BLOCK * 2];
static int16_t *volatile heard;  /* the half that's just been filled */
static void (*listener)(const int16_t *frames, int n);

static void arm(int half)
{
  DMA_DESCRIPTOR_TypeDef *d = &(half ? alternate : table)[TX_CHANNEL];

  d->SRCEND = &halves[half][BLOCK * 2 - 1];
  d->DSTEND = (void *)&USART1->TXDOUBLE;
  d->CTRL = DMA_CTRL_DST_INC_NONE | DMA_CTRL_SRC_INC_HALFWORD | DMA_CTRL_DST_SIZE_HALFWORD
            | DMA_CTRL_SRC_SIZE_HALFWORD | DMA_CTRL_R_POWER_1
            | (BLOCK * 2 - 1) << _DMA_CTRL_N_MINUS_1_SHIFT | DMA_CTRL_CYCLE_CTRL_PINGPONG;
}

static void arm_ears(int half)
{
  DMA_DESCRIPTOR_TypeDef *d = &(half ? alternate : table)[RX_CHANNEL];

  d->SRCEND = (void *)&USART1->RXDOUBLE;
  d->DSTEND = &ears[half][BLOCK * 2 - 1];
  d->CTRL = DMA_CTRL_DST_INC_HALFWORD | DMA_CTRL_SRC_INC_NONE | DMA_CTRL_DST_SIZE_HALFWORD
            | DMA_CTRL_SRC_SIZE_HALFWORD | DMA_CTRL_R_POWER_1
            | (BLOCK * 2 - 1) << _DMA_CTRL_N_MINUS_1_SHIFT | DMA_CTRL_CYCLE_CTRL_PINGPONG;
}

void DMA_IRQHandler(void)
{
  uint32_t why = DMA->IF;

  DMA->IFC = why;
  if (why >> TX_CHANNEL & 1) {
    int done = !(DMA->CHALTS >> TX_CHANNEL & 1); /* the half it isn't on now */

    arm(done);
    if (wanted) {
      audio.late++;
    }
    wanted = halves[done];
  }
  if (why >> RX_CHANNEL & 1) {
    int done = !(DMA->CHALTS >> RX_CHANNEL & 1);

    arm_ears(done);
    if (heard) {
      audio.late++;
    }
    heard = ears[done];
  }
  SCB->ICSR = SCB_ICSR_PENDSVSET_Msk; /* render at a lower priority, so the LEDs keep time */
}

__attribute__((weak)) void render_sides(int16_t *frames, const int16_t *mono, int n)
{
  for (int i = 0; i < n; i++) {
    frames[2 * i] = frames[2 * i + 1] = mono[i];
  }
}

void PendSV_Handler(void)
{
  static int16_t mono[BLOCK];
  int16_t *into = wanted;
  uint32_t from = DWT->CYCCNT, took;

  if (heard) {
    listener(heard, BLOCK);
    heard = 0;
  }
  if (!into) {
    return;
  }
  render(mono, BLOCK);
  render_sides(into, mono, BLOCK);
  wanted = 0;
  took = DWT->CYCCNT - from;
  if (took > audio.busiest) {
    audio.busiest = took;
  }
}

/* The input has to start on a left sample, or left and right change places. The receiver holds two and says
 * whether the first is a right one, so drop those, singly, until it isn't. Interrupts must be off. */
static void stream_ears(void)
{
  uint32_t from = DWT->CYCCNT;

  arm_ears(0);
  arm_ears(1);
  heard = 0;
  while (DWT->CYCCNT - from < 48000) { /* they come every 512 cycles */
    uint32_t status = USART1->STATUS;

    if (status & USART_STATUS_RXDATAV) {
      if (!(status & USART_STATUS_RXDATAVRIGHT)) {
        break;
      }
      (void)USART1->RXDATAX;
    }
  }
  DMA->CHENS = 1UL << RX_CHANNEL;
}

/* Interrupts must be off. */
static void stream(void)
{
  DMA->CHENC = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  DMA->CHALTC = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  arm(0);
  arm(1);
  wanted = 0;
  DMA->IFC = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  USART1->CMD = USART_CMD_TXDIS | USART_CMD_RXDIS | USART_CMD_MASTERDIS | USART_CMD_CLEARTX | USART_CMD_CLEARRX;
  USART1->CMD = USART_CMD_MASTEREN | USART_CMD_TXEN | (listener ? USART_CMD_RXEN : 0);
  DMA->CHENS = 1UL << TX_CHANNEL;
  if (listener) {
    stream_ears();
  }
}

void audio_start(void (*hears)(const int16_t *frames, int n))
{
  listener = hears;
  /* 24MHz for the codec: timer 3 on PE2 */
  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_TIMER3 | CMU_HFPERCLKEN0_USART1;
  mode((pin_t){ PE, 2 }, PUSH_PULL);
  TIMER3->TOP = 1;
  TIMER3->CC[2].CCV = 1;
  TIMER3->CC[2].CTRL = TIMER_CC_CTRL_MODE_PWM;
  TIMER3->ROUTE = TIMER_ROUTE_CC2PEN | TIMER_ROUTE_LOCATION_LOC1;
  TIMER3->CMD = TIMER_CMD_START;

  mode((pin_t){ PD, 0 }, PUSH_PULL);
  mode((pin_t){ PD, 2 }, PUSH_PULL);
  mode((pin_t){ PD, 3 }, PUSH_PULL);
  USART1->CTRL = USART_CTRL_SYNC | USART_CTRL_MSBF | USART_CTRL_AUTOCS;
  USART1->FRAME = USART_FRAME_DATABITS_SIXTEEN | USART_FRAME_STOPBITS_DEFAULT | USART_FRAME_PARITY_DEFAULT;
  USART1->CLKDIV = 256UL * (CPU_HZ / (2 * OUT_RATE * 32) - 1); /* 1.5MHz, 32 bits a frame */
  USART1->I2SCTRL = USART_I2SCTRL_FORMAT_W16D16 | USART_I2SCTRL_JUSTIFY_LEFT | USART_I2SCTRL_DELAY | USART_I2SCTRL_EN;
  USART1->ROUTE = USART_ROUTE_TXPEN | USART_ROUTE_CSPEN | USART_ROUTE_CLKPEN | USART_ROUTE_LOCATION_LOC1
                  | (listener ? USART_ROUTE_RXPEN : 0);
  if (listener) {
    mode((pin_t){ PD, 1 }, INPUT);
  }

  CMU->HFCORECLKEN0 |= CMU_HFCORECLKEN0_DMA;
  DMA->CONFIG = DMA_CONFIG_EN;
  DMA->CTRLBASE = (uint32_t)table;
  DMA->CH[TX_CHANNEL].CTRL = DMA_CH_CTRL_SOURCESEL_USART1 | DMA_CH_CTRL_SIGSEL_USART1TXBL;
  DMA->CH[RX_CHANNEL].CTRL = DMA_CH_CTRL_SOURCESEL_USART1 | DMA_CH_CTRL_SIGSEL_USART1RXDATAV;
  DMA->CHUSEBURSTC = DMA->CHREQMASKC = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  DMA->IEN = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  NVIC_SetPriority(DMA_IRQn, 0);
  NVIC_SetPriority(PendSV_IRQn, 2);
  __disable_irq();
  stream();
  NVIC_EnableIRQ(DMA_IRQn);
  __enable_irq();
  codec_init();
}

/* The jack's switch: high with something in it. The pin's an input for a microsecond and then the debugger's again, which
 * Mykle Hansen's notes say it doesn't mind. If the Integrator's talking just then we read one of its bits instead, so it
 * takes 30 of the last 32 to agree, over half a second. */
static void line_in_poll(void)
{
  static uint32_t last = 0xaaaaaaaa;
  static int wait;
  uint32_t masked, was, ones = 0;

  if (++wait < 16) {
    return;
  }
  wait = 0;
  masked = __get_PRIMASK();
  __disable_irq();
  was = GPIO->P[line_in_jack.port].MODEL;
  mode(line_in_jack, INPUT);
  for (int i = 0; i < 8; i++) {
    __NOP();
  }
  last = last << 1 | (uint32_t)read_pin(line_in_jack);
  GPIO->P[line_in_jack.port].MODEL = was;
  __set_PRIMASK(masked);
  for (int i = 0; i < 32; i++) {
    ones += last >> i & 1;
  }
  audio.line_in = ones >= 30 ? 1 : ones <= 2 ? 0 : audio.line_in;
}

void audio_poll(void)
{
  static int differs;

  line_in_poll();

  if (!(DMA->CHENS >> TX_CHANNEL & 1) || (listener && !(DMA->CHENS >> RX_CHANNEL & 1))) { /* it ran dry, and the codec goes quiet for good */
    audio.restarts++;
    __disable_irq();
    stream();
    __enable_irq();
  }
  if (read_pin(line_out_jack) == audio.plugged) {
    differs = 0;
  } else if (++differs >= 50) {
    differs = 0;
    audio.plugged = !audio.plugged;
    if (!audio.plugged) {
      audio.volume = 4; /* as stock: the next thing plugged in shouldn't start loud */
    }
    if (audio.codec_id >= 0) {
      choose_output();
    }
  }
}

void hw_off(void)
{
  static const pin_t to_codec[] = { { PD, 0 }, { PD, 1 }, { PD, 2 }, { PD, 3 }, { PE, 2 } };

  NVIC->ICER[0] = NVIC->ICER[1] = 0xffffffff;
  leds_dark();
  TIMER1->CMD = TIMER_CMD_STOP;
  if (audio.codec_id >= 0) {
    set(0x0f, 0xf2); /* quiet first, or it pops */
  }
  DMA->CHENC = 1UL << TX_CHANNEL | 1UL << RX_CHANNEL;
  USART1->CMD = USART_CMD_TXDIS | USART_CMD_RXDIS | USART_CMD_MASTERDIS;
  low(codec_reset); /* and its supply */
  TIMER3->CMD = TIMER_CMD_STOP;
  USART1->ROUTE = 0;
  TIMER3->ROUTE = 0;
  for (unsigned i = 0; i < sizeof to_codec / sizeof to_codec[0]; i++) { /* nothing should feed a chip that's off */
    low(to_codec[i]);
    mode(to_codec[i], i == 1 ? DISABLED : PUSH_PULL);
  }
  low(sda);
  low(scl);
  mode(sda, DISABLED);
  mode(scl, DISABLED);
  high(chip_select);
  NVIC->ICPR[0] = NVIC->ICPR[1] = 0xffffffff;
  SCB->ICSR = SCB_ICSR_PENDSVCLR_Msk;
  CMU->OSCENCMD = CMU_OSCENCMD_HFRCOEN; /* what it wakes with: 14MHz */
  for (int i = 0; i < 10000 && !(CMU->STATUS & CMU_STATUS_HFRCORDY); i++) {
  }
  CMU->CMD = CMU_CMD_HFCLKSEL_HFRCO;
  CMU->OSCENCMD = CMU_OSCENCMD_HFXODIS;
  cycles_per_us = 14;
}

void spare_pins(int how)
{
  static const uint8_t spare[3] = { 8, 9, 14 };

  for (int i = 0; i < 3; i++) {
    pin_t p = { PE, spare[i] };

    how == 2 ? low(p) : high(p);
    mode(p, how ? PUSH_PULL : INPUT_PULL);
  }
}

/* ---- the memory chip: SPI on USART0 ---- */

void spi_speed(int speed)
{
  static const uint32_t divide[SPI_SPEEDS] = { 256 * 3, 256 * 7, 256 * 15 };

  CMU->HFPERCLKEN0 |= CMU_HFPERCLKEN0_USART0;
  high(chip_select);
  mode(chip_select, PUSH_PULL);
  mode((pin_t){ PE, 10 }, PUSH_PULL);
  mode((pin_t){ PE, 12 }, PUSH_PULL);
  mode((pin_t){ PE, 11 }, INPUT);
  for (uint8_t n = 8; n < 16; n++) { /* its neighbours, as they were when it was first read */
    if (n < 10 || n > 13) {
      high((pin_t){ PE, n });
      mode((pin_t){ PE, n }, INPUT_PULL);
    }
  }
  USART0->CMD = USART_CMD_RXDIS | USART_CMD_TXDIS | USART_CMD_MASTERDIS | USART_CMD_CLEARRX | USART_CMD_CLEARTX;
  USART0->CTRL = USART_CTRL_SYNC | USART_CTRL_MSBF;
  USART0->FRAME = USART_FRAME_DATABITS_EIGHT | USART_FRAME_STOPBITS_DEFAULT | USART_FRAME_PARITY_DEFAULT;
  USART0->CLKDIV = divide[speed];
  USART0->ROUTE = USART_ROUTE_TXPEN | USART_ROUTE_RXPEN | USART_ROUTE_CLKPEN | USART_ROUTE_LOCATION_LOC0;
  USART0->CMD = USART_CMD_MASTEREN | USART_CMD_TXEN | USART_CMD_RXEN;
}

void spi_select(int on)
{
  on ? low(chip_select) : high(chip_select);
}

/* Never more than two bytes ahead of what's been read: the receiver holds two, so an interrupt in
 * the middle, however long, loses nothing. */
void spi_transfer(const uint8_t *out, uint8_t *in, uint32_t n)
{
  uint32_t sent = 0, got = 0;

  while (got < n) {
    if (sent < n && sent - got < 2 && (USART0->STATUS & USART_STATUS_TXBL)) {
      USART0->TXDATA = out ? out[sent] : 0;
      sent++;
    }
    if (USART0->STATUS & USART_STATUS_RXDATAV) {
      uint8_t v = (uint8_t)USART0->RXDATA;

      if (in) {
        in[got] = v;
      }
      got++;
    }
  }
}
