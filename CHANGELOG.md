# Changelog

## po-33-extrafirmware-1.01

Two fixes in the screen app. Nothing on the PO-33 itself has changed but the version number, so there's no need to install it over 1.00.

- **Backups could have the wrong sounds in them.** If you connected another PO-33 in the same page, or the same one after it had been turned off and on, the app could
  use sounds that it had read before. Putting a backup on another PO-33 could go wrong in the same way, and still say that it was done.
  **If you made a backup like that with 1.00, make another**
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
