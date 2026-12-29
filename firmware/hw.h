/* The PO-33's hardware: clocks, keys, LEDs, the codec, sound out, and the line to the memory chip. */
#ifndef HW_H
#define HW_H
#include <stdint.h>
#include "em_device.h"

#define CPU_HZ 48000000UL
/* Two pieces of memory, 224 bytes each, that lie between the tables the DMA reads: see link.ld */
#define GAP_0 __attribute__((section(".gap0")))
#define GAP_1 __attribute__((section(".gap1")))
#define OUT_RATE 46875 /* exactly twice the samples' 23437.5 */
#define BLOCK 64       /* frames rendered at a time: 1.4ms */

/* Clocks, pins and LEDs. 0 if the crystal won't start, without which there's no sound. */
int hw_init(void);
void wait_us(uint32_t us);
extern volatile uint32_t hw_ms; /* counts up from hw_init */
enum { KNOB_A, KNOB_B };            /* left, right */
int knob(int which);            /* 0-4095; takes 200us */
uint32_t supply(void);          /* in hundredths of a volt; 0 if it can't be read */

/* Keys, as bits: 0-15 are the numbered ones. */
enum { K_SOUND = 16, K_PATTERN, K_BPM, K_RECORD, K_FX, K_PLAY, K_WRITE, KEYS };
#define KEY(k) (1UL << (k))
uint32_t keys_read(void); /* debounced; call once a ms */
extern int keys_moving;   /* and one of them may be about to change, but it isn't sure yet */
int keys_any(void);       /* whether any is down just now, bounces and all */

enum { LED_OFF, LED_DIM, LED_BRIGHT };
extern volatile uint8_t led[16];
void leds_dark(void); /* at once, for when the interrupts have stopped */

/* Sound out, and in if `hears` isn't 0: it's called with each block that comes in, left and right in turn.
 * render() is called for each block to go out. Both are called from an interrupt. */
void audio_start(void (*hears)(const int16_t *frames, int n)); /* the stream, then the codec itself */
void audio_poll(void);   /* follows both jacks; call once a ms */
void audio_volume(int step); /* 0-15 */
void render(int16_t *out, int n);
/* Left and right, from what render() made: the same on both, unless the program has one of its own */
void render_sides(int16_t *frames, const int16_t *mono, int n);
void audio_set(uint8_t reg, uint8_t v); /* one of the codec's registers */
void audio_between(void);               /* called after each, for whatever can't wait for a dozen of them */
extern struct {
  int codec_id;          /* E3 or so; -1 if it never answered */
  int errors;            /* codec writes that failed */
  int plugged, volume;
  int line_in;           /* there's something in the line-in jack: 1, 0, or -1 if it isn't clear yet */
  int sends;             /* line out's left is sync pulses, so it's always at full level */
  volatile uint32_t late, restarts;  /* blocks rendered too late; times the stream had stopped */
  volatile uint32_t busiest;         /* the longest block took this many cycles, of 65536 */
} audio;

/* For deep sleep: the lights, the sound and the audio chip off, and the fast clock slower. Interrupts must be off. Only starting
 * again undoes it */
void hw_off(void);

/* PE8, PE9 and PE14, which do nothing that's known: 0 leaves them alone, 1 is high, 2 is low */
void spare_pins(int how);

/* The memory chip. */
enum { SPI_6MHZ, SPI_3MHZ, SPI_1_5MHZ, SPI_SPEEDS };
void spi_speed(int speed);
void spi_select(int on);
void spi_transfer(const uint8_t *out, uint8_t *in, uint32_t n); /* either may be 0 */
#endif
