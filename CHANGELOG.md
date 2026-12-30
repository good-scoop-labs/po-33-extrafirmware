# Changelog

## po-33-extrafirmware-1.01

Four fixes. To update, install it from the app: sounds and patterns stay.

- **Settings recorded in a pattern with no notes were lost** once it was turned off, or enough other patterns had been chosen. The app can clear a pattern like that now, too
- **It could save with the batteries too low while a pattern played.** It only looked at them when it was stopped. Now it waits, as it says it does, till there's 2.1 V
- **Deleting a sound on the PO-33 as a pattern played** stopped the app from changing anything until the pattern was stopped
- **Play on the PO**, in the app, was silent for up to a few seconds after a sound was changed

## The screen app, 2026-12-30

Two fixes. The firmware is still `po-33-extrafirmware-1.00`, so there's nothing to install: reload the page.

- **Backups could have the wrong sounds in them.** If you connected another PO-33 in the same page, or the same one after it had been turned off and on, the app could
  use sounds that it had read before. Putting a backup on another PO-33 could go wrong in the same way, and still say that it was done.
  **If you made a backup like that before this date, make another**
- **A backup that didn't fit deleted every sound before it said so.** Now nothing's deleted unless it fits, and one from a PO-33 that's recorded full can go back

## po-33-extrafirmware-1.00

The first public version.

**On the PO-33**

- Plays, records, sequences and saves, and reads the sounds and patterns already on it
- All sixteen effects, by hand and in patterns, and sync modes SY0 to SY5
- Three recording qualities, resampling, an input level meter, and a trigger level
- Gate or trigger, reverse, start and end, pitch in tenths of a semitone, five scales, and a pitch that follows the tempo
- Drums cut where the hits are or evenly, into 1 to 16
- Note lengths in tenths of a step, copying a step, mutes, and three ways to change patterns
- Saves while patterns play

**In the screen app**

- A live view of what the PO is doing
- Every setting of all sixteen sounds and patterns, changed while it plays
- Audio files dropped on a slot are converted and sent to the PO
- Full backups to one file, and back again
- Installs the firmware

See Status in the README for what hasn't been tried on a real PO-33 yet.
