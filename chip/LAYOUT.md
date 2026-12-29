# How the stock PO-33 uses its sample memory chip

Worked out on 2026-12-23 from one copy of one PO-33's chip, read out through a Pocket Integrator. It's the data the PO saved: no firmware is on
the chip. `po33chip.py` reads a copy and saves its sounds.

**It adds up:** following the index accounts for exactly the 212 blocks that hold anything, with none left over, none blank and
none used twice. Rows marked (?) are guesses.

The chip is 256 blocks of 4 KB. All numbers are little-endian.

| Blocks | What |
|---|---|
| 0-241 | Recordings and patterns, in any order |
| 242-254 | The index. Each time it's written it moves on a block, and round again. The higher count is current; the one before it is kept, and older ones are erased |
| 255 | Starts `pex.`, then rising runs of block numbers. Not worked out |

## The index

| Offset | Bytes | What |
|---|---|---|
| 000 | 4 | `!oiM` |
| 004 | 4 | How many times the index has been written |
| 008 | 256 | A state for each block: FF free, FE in use. Among 242-254: FD free, FC this index, 7C the one before it. Block 255 is 7E |
| 108 | 256 | For each block, the next one of the same recording. FF ends it |
| 208 | 816 | 136 sounds, 6 bytes each, below |
| 538 | 1 | Not known. 5 here |
| 539 | 1 | Tempo in BPM |
| 53A | 128 | Effects: 8 bytes a pattern, 4 bits a step, first step in the high half. F is none |
| 5BA | 4 | The pattern blocks: three of settings, then one of notes |
| 5BE | 128 | The pattern chain, counting patterns from 0 |
| 63E | 1 | How many patterns are in the chain |
| 63F | 21 | Not worked out: swing and a byte for each pattern are among them (?) |

**A sound**, 48 bits, low bits first: start (20 bits), end (20), first block (8, FF for empty). Start and end are samples from the
start of the recording. Sounds 0-7 are melodic slots 1-8. Then 16 slices for each of slots 9-16.

**Recordings** are signed 8-bit mu-law at 23,437.5 Hz, filling whole blocks. Slots and slices share a recording by naming the
same first block, which is how copies cost no space.

**Patterns:** pattern p has 768 bytes of settings, at 768 x p through the first three pattern blocks joined together, and 256 bytes of
notes, at 256 x p in the fourth. Settings are 3 bytes for each of 16 sounds, for each of 16 steps. Notes are one byte the
same way: the low half is the key or slice, counting from 0, and the high half is 1 for a plain drum hit. The meaning of both is
in libpo's `PO33.md`: this is the same data as in an audio backup, split differently.

## What that tells us about stock

- **Free blocks are kept erased.** All 44 were blank, so a recording can start writing at once.
- **Index changes are safe from a power cut:** the one before is still in the previous block.
- **Equal slicing** cuts a recording into sixteen as evenly as they'll go. On two copied kits it gives 27 of 32 slices exactly, and the other five
  have been changed since.
- **Direct drum recordings** are cut at uneven places, with each slice starting on the sample where the last ended. So stock does look
  for hits, at least here.
- **Patterns and settings survive** without batteries.

## For the new firmware

If we keep this layout, sounds and patterns already on a PO-33 carry straight over. It's also a good design to copy as it is: small,
shares recordings, and safe if power is lost.
