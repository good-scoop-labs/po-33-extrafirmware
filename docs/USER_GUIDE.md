# User guide

For `po-33-extrafirmware-1.00`. Anything not here works as on a stock PO-33.

## Playing

| Press | What happens |
|---|---|
| **play** | starts or stops the patterns |
| a number | plays the selected sound: 1-8 at sixteen pitches, 9-16 as slices |
| hold **sound** + a number | selects that sound, and plays it while the number's held |
| hold **pattern** + a number | chooses a pattern. Several in a row make a chain, up to 128 |
| **bpm** | tempo 80, 120, 140 in turn |
| hold **bpm** + left or right knob | swing, or tempo from 60 to 240 |
| hold **bpm** + a number | volume |
| hold **bpm** and **FX** + left knob | how drums are cut, unless they have their own setting: AUTO or EVEN |
| hold **bpm** and **FX** + right knob | when the next pattern starts: AT END, RESTART (at once, from step 1) or IN PLACE (at once, from the same step) |
| while playing, hold **FX** + a number | an effect, until it's let go. 16 is none |
| hold **sound** + **bpm** | the sample's tempo. Again for the battery, seconds of room, then volts |

## A sound's settings

**FX** goes round four pages for the two knobs. Lights 1-4 show which one it's on.

| Page | Left knob | Right knob |
|---|---|---|
| 1 | pitch, an octave either way, in tenths of a semitone | volume |
| 2 | filter | resonance |
| 3 | start | end |
| 4 | TRIG (plays to its end) or GATE (only while it's held) | FWD or REV |

- Hold **FX** and turn a knob to put it back to normal.
- Hold **sound** and turn the left knob, on page 1, to change the pitch slowly.
- **Pitch all the way right** makes the sample follow the pattern's tempo. If its tempo was found as half or double, it plays at double or half speed.

### Scales, for sounds 1-8

Hold **sound** and **bpm**, and turn the left knob: natural minor (as stock), major, minor pentatonic, major pentatonic, chromatic.
Patterns remember which key was pressed, so their notes change with the scale.

### Chops, for sounds 9-16

Hold **sound** and **bpm**. The left knob is AUTO (where the hits are) or EVEN, and the right how many, 1 to 16. **It cuts the drum again at once**, so
any starts and ends you'd set for its slices are lost.

### Muting

Hold **FX** and **sound**, then a number. The left knob chooses what muting does:

- **AUDIO:** the sound plays on without being heard, and comes back where it would have been
- **TRIGGER:** it stops, and is silent till its next note

### Copying and deleting

| Press | What happens |
|---|---|
| hold **write** and **sound** + a number | copies the selected sound there |
| the same, then a second number | copies only the last slice played, to that slice |
| hold **record** + **sound** | **deletes the selected sound, at once** |

## Recording

| Press | What happens |
|---|---|
| hold **record** | shows how loud the input is |
| then a number | records there, **over whatever's there**. Let go of both |
| **record** again | stops |
| hold **record** + left knob | input: the microphone or line in, whichever fits the jack, or INT, the PO's own sound |
| hold **record** + right knob | trigger: how loud it has to be to start, or OFF to start at once |
| hold **record** and **FX** + left knob | quality |
| hold **record** + **write** | offers every input, in case the jack can't be read |

| Quality | Samples a second | Room |
|---|---|---|
| STD | 23,437.5, as stock | as stock |
| HI | 46,875 | half the seconds |
| LO | 11,718.75 | twice the seconds |

- The lights show the level. Aim for 10-13 at the loudest parts. **13-16 flashing: too loud.**
- **INT** records patterns, keys, effects and knobs as you play them. Choose the slot to record to first.

## Patterns

| Press | What happens |
|---|---|
| **write** | step editing on or off. The numbers are then the steps of the selected sound |
| hold a step + left knob | its note or slice |
| hold a step + right knob | its length: tenths of a step up to 4, halves up to 14, then all of it |
| hold a step + **bpm** | plays it 1, 2, 3, 4, 6 or 8 times (sounds 9-16) |
| hold a step for a second | copies it: new steps are like it |
| while playing, hold **write** + play | records on the nearest step |
| while playing, hold **write** + turn a knob | records that setting on every step it passes |
| while playing, hold **write** and **FX** + a number | puts that effect on every step it passes. 16 takes them off |
| hold **write** and **pattern** + a number | copies the pattern there |
| hold **record** + **pattern** | **clears the pattern, at once** |

## Sync

Hold **record** and press **bpm** for the next mode. SY0 to SY5 are as on stock. SY2 to SY5, which follow another device, are only offered with a cable in line in.

## Saving, and turning itself off

- It saves by itself, 1.5 s after the last change, while a pattern plays too. **When nothing's playing, all the lights flash once when it's done.**
- After five minutes untouched it turns itself off. With a cable in line in, that's an hour. Any key wakes it.

## Audio backups

As sound, in stock's format. You need a stereo cable. **Not tried on a real PO-33 yet**: the app's Backup tab is the safer way.

| Press | What happens |
|---|---|
| hold **write** and **sound** + **play** | sends everything out of line out |
| the same + **record** | waits for a backup in line in. **It replaces everything on this one** |
| the same + **FX** | sends it for a stock PO-33 |

## The screen app

- Press **Connect**, and choose the Integrator. Only one page can use it at a time.
- **Sounds** and **Patterns:** press **Read the PO** first. Stop the pattern, since the PO can't play while it's read. After that, changes are sent as you make them, and you can play meanwhile.
- **Dropping in samples:** drop audio files on a slot, choose the quality, then press **Send to the PO**. They're made mono and converted for you. Each trip carries about 3 seconds of STD
  sound and installs the firmware again, so leave everything plugged in till it's done.
- **Putting a backup back** replaces everything on the PO. What was there is saved to your downloads first.
