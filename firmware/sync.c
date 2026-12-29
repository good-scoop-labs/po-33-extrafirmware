/* See sync.h. Pulses go out at full scale for 5ms. They're AC coupled on the way in, so one arrives as a jump that
 * sags, then dips below zero as it ends: what counts is going over HIGH, having been under LOW since the last. */
#include "sync.h"
#include "voice.h"
#include "recorder.h"
#include "backup.h"
#include "hw.h"

#define PULSE (OUT_RATE / 200)
#define HIGH 8000
#define LOW 2000
#define SOONEST (OUT_RATE / 25) /* 40ms: at 240 BPM they're 125ms apart */
#define THRU 3                  /* blocks */

__typeof__(sync) sync;

static volatile uint32_t pulse_at;
static volatile int pulsing;
static int16_t thru[THRU][2 * BLOCK]; /* line in, on its way out */
static int thru_in, thru_out, thru_count; /* the next to fill and to play, and how many there are */

int sync_follows(void)
{
  return sync.mode >= 2;
}

int sync_sends(void)
{
  return sync.mode & 1;
}

void sync_mode(int mode)
{
  sync.mode = mode;
  audio.sends = sync_sends();
  if (audio.codec_id >= 0) {
    audio_volume(audio.volume);
    recorder_input();
  }
}

void sync_pulse(uint32_t when)
{
  pulsing = 0;
  __DMB();
  pulse_at = when;
  __DMB();
  pulsing = 1;
}

static void find_pulses(const int16_t *frames, int n)
{
  static uint32_t clock, ahead; /* samples in; and voices_now less that, which mustn't waver by a block */
  static int armed;
  uint32_t off = voices_now - clock - ahead;

  if (off > BLOCK) {
    ahead = voices_now - clock;
  }
  for (int i = 0; i < n; i++) {
    int x = frames[2 * i];

    if (armed && x > HIGH) {
      uint32_t now = clock + ahead + (uint32_t)i;

      armed = 0;
      if (!sync.pulses || now - sync.at > SOONEST) {
        sync.at = now;
        sync.pulses++;
        if (sync_sends()) {
          sync_pulse(now + SYNC_LATE);
        }
      }
    } else if (!armed && x < LOW) {
      armed = 1;
    }
  }
  clock += (uint32_t)n;
}

void sync_hear(const int16_t *frames, int n)
{
  int mode = sync.mode;

  if (!recorder.line) { /* it's the microphone, which would howl */
    return;
  }
  if (mode >= 2) {
    find_pulses(frames, n);
  }
  if (mode == 2 || mode == 3) {
    return;
  }
  for (int i = 0; i < 2 * n; i += 2) {
    int left = frames[i], right = frames[i + 1];

    if (mode == 1) {
      left = right = (left + right) / 2;
    } else if (mode >= 4) {
      left = right;
    }
    thru[thru_in][i] = (int16_t)left;
    thru[thru_in][i + 1] = (int16_t)right;
  }
  thru_in = (thru_in + 1) % THRU;
  if (++thru_count == THRU) { /* it's fallen behind: skip one */
    thru_count--;
    thru_out = (thru_out + 1) % THRU;
  }
}

static int16_t clip(int x)
{
  return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}

/* hw.c's: the block that render has just done, for each side */
void render_sides(int16_t *frames, const int16_t *mono, int n)
{
  static int flowing;
  const int16_t *in = 0;
  int sends = audio.sends && audio.plugged; /* not on the speaker, where they'd click */
  uint32_t now = voices_now - (uint32_t)n;

  if (backup.mode) {
    backup_fill(frames, n);
    return;
  }
  recorder_inside(mono, n);
  flowing = thru_count && (flowing || thru_count > 1); /* starts one block behind, so that it needn't ever wait */
  if (flowing) {
    in = thru[thru_out];
    thru_out = (thru_out + 1) % THRU;
    thru_count--;
  }
  for (int i = 0; i < n; i++) {
    frames[2 * i] = in ? clip(mono[i] + in[2 * i]) : mono[i];
    frames[2 * i + 1] = in ? clip(mono[i] + in[2 * i + 1]) : mono[i];
    if (sends) {
      frames[2 * i] = pulsing && now + (uint32_t)i - pulse_at < PULSE ? 32767 : 0;
    }
  }
}
