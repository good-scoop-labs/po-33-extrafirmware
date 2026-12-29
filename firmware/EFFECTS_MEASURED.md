# What the stock effects do, measured from recordings

2026-12-25. `voice.c` and `sequencer.c` follow this.

**Sources.** Two videos of stock PO-33s: [Latte Chill's effects overview](https://www.youtube.com/watch?v=y90Lkk2QTYY) (A) and
[Adam Baker's](https://www.youtube.com/watch?v=JRAA9SLu6Dw) (B). The recordings aren't kept here, since
they're other people's work. A is the better one: 120 BPM, one bar round and round, recorded by cable, and the plain bars are
0.994-1.000 alike. B is 80 BPM, four bars, with other effects before and after. Key lights in the picture gave the presses.

**How.** Each effect was compared with the same steps of the bar without one: which part of it was playing when, which way and
how fast. Times are good to about 1 ms where the likeness is above 0.8.

**How sure.** S: seen many times, no other reading fits. P: fits what was heard, but seen once or twice, or something else fits nearly
as well.

## All of them

- They start and stop with a step, not with the key. (S: ten scratches out of ten ended exactly on one)
- They only move where each voice is reading. **The song doesn't go on underneath**: afterwards each voice carries on from wherever
  it had got to. (S)

## One by one

| Keys | What it does | |
|---|---|---|
| 1-4, loops | The piece starts at the step the effect starts on. Its length, and how often it's played before moving on: 1 step x 4, 4/3 x 3, 1/2 x 4, 1/3 x 8 | S |
| | At each repeat, every slot **that's still sounding** goes back to where it was as the piece began. One that has finished isn't started again | S |
| | A slot that's silent plays the song's new notes. One that's sounding doesn't, until the next piece. At a repeat, a slot with a new note goes back to what it had as the piece began, or is cut if that was nothing | S |
| | The next piece begins where the last left off, not where the song would be | S |
| 5-6, unison | One sound at a time: any new note stops everything else. Of two on one step, the highest slot wins | S |
| | The layers begin together, so a hit starts about twice as loud as it is plain | P |
| 7-8, octaves | Glides evenly in semitones, a whole octave in 256 ms, at 80 and 120 BPM. Back to normal in 16-20 ms | S |
| 9-10, stutters | Half on, half off, with hard edges, four or three to a beat. They count from the beat, even when pressed off it | S |
| 11, scratch | Forwards at 1.00 times its speed for a step, back at 1.00 for a step, with hard turns. Then the same again, from the same place | S |
| 12, scratch fast | The same, half a step each way | S |
| 11-12 | Which way it goes follows the song: forwards on steps 1, 3, 5... for 11, and in the first half of each step for 12. So a ringing sound caught on an even step goes back first | S |
| | Nothing new is played, in any slot, while something's being scratched | S |
| | A sound that ends on the way there waits at its end, then comes back | S |
| | Let go after going forwards, it plays on from there. Let go as it gets back to its start, it's over | S |
| | As it turns back it jumps about 26.5 ms further on. Sure for 12. For 11 the bass fits 28 or 43 ms, and B's chord fits 17 better than 30 | S, P |
| 13, 6/8 | Steps 1-3 of each beat in thirds, the fourth not played | S |
| 14, retrigger | Goes back to step 1, and round as many steps as it was into the bar. With s and s0 from 0, for the song's step and the one it was pressed on: `s >= s0 ? (s - s0) % s0 : (s + 10) % s0`, and always 0 if s0 is 0. The 10 is only what fits | S, P |
| 15, reverse | Backwards from where it is. New notes start from their ends. Afterwards forwards again from where it is | S |

This also explains libpo's two scratch figures. Started on step 2, the note goes back first and is over a step later: 0.205 of it heard.
Started on step 3, it goes forwards first: 0.990.

## How close 0.11 is

A bar of A was put on an emulated memory chip as one sound, the same effects were run at the same steps, and the result was compared
with A, each half step by itself. Likeness is of the waveform, 1 at best.

| | 0.10 | 0.11 |
|---|---|---|
| Scratch fast | 0.20-0.26, up to 30 ms out | 0.75-0.94, within 1 ms |
| Scratch, forwards | 0.23-0.37 | 0.95-1.00, within 0.1 ms, but for one that began with other sounds ringing (0.5-0.8) |
| Scratch, back | 0.11-0.41 | 0.28-0.88. The last half step is within 5 ms in four of six; the rest is not settled |
| Loop shorter, second beat | 0.33-0.68 | 0.58-0.93, within 3 ms |
| Loop 16 and 12, stutters | the same in both | 0.83-1.00 for the loops |

One sound can't show what the loops and unison do with several slots. `test_effects.py` checks those rules on made-up sounds instead.

## Not known

- What the jump depends on for the slow scratch
- What swing does to where a scratch turns
- Whether notes played by hand are also shut out by a scratch. Here they aren't
