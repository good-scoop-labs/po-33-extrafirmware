# The PO-33's own screen

What it is, what keeps it safe, and what stock shows on it. `../firmware/lcd.c` drives it and `../firmware/glass.c` decides what's on it.
**None of it has run on a real screen yet**: it's checked in the emulator, against the facts below.

## How it's wired

Facts from po-firmware's `docs/po33_lcd_map.md` and `docs/developing.md` (Mykle Hansen), who traced a real one from photos.

- A bare glass, with no electronics of its own. The processor's own screen controller drives it: 4 common lines (PE4-PE7) by 26 segment lines,
  and each picture, bar or part of a digit is where two of them cross. Three whole digits, a 1 before them, no decimal point, a bar of 37, and pictures.
- 1/3 bias, from the processor's own booster at full strength. This glass fades with less.
- It runs from the 32,768 Hz crystal, about 32 pictures a second.

## Is it safe?

| What could go wrong | What's done about it |
|---|---|
| **A steady voltage on the glass**, which slowly ruins it | The controller turns the voltage round all the time by itself, even if the program stops. Nothing's driven until the crystal's been seen to go. If it stops, the glass is let go of within about a second, and the spare clock takes over |
| **Driving the memory chip's lines.** The controller can also use PE8-PE15, and the memory chip is on PE10-PE13 | Those two groups of lines are never switched on |
| **Driving the lights' pins.** Six lines in the groups it does use are the lights' | The controller can't drive a pin that's set to be an output, which those are from the start |
| **Debug pins** (PF0, PF1), which the Integrator needs | The screen's lines start at PF2. PF0 and PF1 aren't touched |
| **Heat or fire** | A glass takes millionths of an amp. The booster adds about 8 of them. The lights are as before: 42 millionths of a second at most, 47 ohms each. Nothing here can draw more from the batteries than sound already does |
| Half-drawn pictures, flicker | Each picture goes over all at once, and at most once in 16 ms |

The emulator's `../app/screen_model.py` checks each of these at every write, and `../firmware/test_glass.py` runs it, crystal failing included. What it
can't check is the real glass: how dark it looks, and whether anything faint shows that shouldn't.

## What stock shows

Measured on 2026-12-26 from the PO-33 effects video by Latte Chill (y90Lkk2QTYY), at 30 pictures a second, by lining the map up with the picture. At 120 BPM.

| When | What |
|---|---|
| Stopped | The time, AM or PM. K.O! Two winners. The left one's marks flash twice, then the right one's, every two seconds |
| Playing | The play sign and `P06` |
| K.O! | K on step 1, the dot on 2, O on 3, ! on 4, all on 5 and 6, none on 7, all from 8 to 16 |
| The needle by TENCHO | Left for three steps, up for one, right for three, up for one: a metronome, once every two beats |
| The bar | Spreads both ways from the middle with the sound. The first and last bars and OUT stay lit |
| The boxers | Two of them, fighting. Now and then the left one wins, for 10 steps: the other's down, OH for 3 steps, and a spiral that blinks three times. Or the right one, for 5 or 6 |
| The faces, the hand and the bird | Each is lit while a sound is, and all of them for unison, which takes all four voices. So there's one for each voice (?) |
| Effects held | `L16` `L12` `L32` `L48` `uni` `uno` `ocu` `ocd` `St8` `St6` `Scr` `ScF` `6-8` `rtr` `rEu` |

What starts a knockout isn't known: the same bar repeats without one. Ours starts them by chance, on a hit.

## What ours adds, in the same way

A word as something's first touched, then its value, with the bar for how far along it is. Tenths are the last digit, since there's no point: ` 32` is 3.2, `-32` is
-3.2 and `-120` is -12.0.

| When | What |
|---|---|
| A knob | `Ptc` `UoL` `FLt` `rES` `PLy` `dir`, then its value. Filter: `L` or `H` and 1-31, or `oFF`. Mode: `trG` `GAt`. Direction: `For` `rEu` |
| FX, for the next page | `ton` `FLt` `tri` `PLy`, and none, `?`, the `!` bubble or the arrow stays lit |
| Trimming | Start or end in hundredths of a second (tenths from 10 s on), and the bar is the part that's kept |
| **sound** held | The sound, then the slice. `--` if it's muted. In the bar, one for each of the sixteen that can be heard |
| **sound** + **FX** + a number | `oFF` or `on` |
| **sound** + **bpm** | The sample's BPM, to the nearest whole one (`---` if it has no beat). Again: seconds of room. Again: volts, `302` for 3.02 |
| **bpm** held | The tempo, and HIP-HOP (to 99), DISCO (to 129) or TENCHO. `SuG` and `UoL` for swing and volume |
| A step held | `n` and its note or slice. Then its length, `ALL`, or `r` and how many times |
| **record** held | Seconds of room, how loud it is, IN. Then `nic` `LIn` `Int`; `-39` or `oFF` for the trigger; `Std` `H1` `Lo`; `Aut` `Eun` |
| Recording | `rEc` while it waits, with the record sign flashing, then the seconds left. `CLP` if it's too loud |
| Backups | How far it's got in hundredths, `rcu` while it waits, then `End`, `Err` or `StP` |
| Messages | `dEL` `CPy` `cLr` `no` `SY0`-`SY5` `StP` (stop to save) `Cut`. `Er1`-`Er3` as lights 1-3 |
