# Stock's backup, as sound

2026-12-26. What a stock PO-33 sends with write + sound + play, and loads with write + sound + record. From
[libpo](https://github.com/ericlewis/libpo)'s documents (MIT) and [po-backup-decode](https://github.com/danielpradilla/po-backup-decode)'s FORMAT.md, except where it says "ours". No stock code was used.

## Can the two be compatible?

**On paper, yes, both ways.** The PO-33 keeps the same data on its memory chip (LAYOUT.md) as it sends, so nothing has to be guessed at.

| | |
|---|---|
| A stock backup into our firmware | Everything in it has a place: sounds, slices, patterns, locks, effects, chain, tempo and swing |
| Ours into a stock PO-33 | The same things carry over. Gates, reverse, tenths of a step and the rest of our settings have no place there |
| HI and LO sounds on stock | It would play them an octave low or high. They have to be turned into ordinary ones first |
| Ours into ours, any version | Ours follows stock's part as a second one, once stock has stopped listening. Each piece has a name, so a version skips what it doesn't know |

**Not settled:** whether a stock PO-33 minds sound after its end packet; whether stock's swing number means the same as ours.

## The signal

- Stereo, both sides needed. 7,812.5 symbols a second: six samples each at our 46,875 Hz.
- A symbol is one turn of a sine in one of four phases. How far the phase has moved on is two bits. It fades into the next from 0.6 to 0.9 of the way.
- Each four bits: the upper two are left, the lower two right. The low half of a byte goes first.
- 4,092 bytes counting up from 0, then `4D B8 16 5D`. Then packets: tag (2 bytes, low first), length (1), that many bytes, checksum (2, low first).
- The checksum is CRC-16/CCITT from `1D0F` and never starts again. Each byte is sent with the low half of it, as it stands, added.

## The packets, in order

| Tag | What |
|---|---|
| `985B` | Begin. Empty |
| `7D5C` x 2 | Settings: two of 255 bytes, below |
| `A041`, `C498` x 5 | A pattern's number; then 768 bytes of settings, 256 of notes and 8 of effects, 255 to a packet. All 16 |
| `68B5`, `EF78`... | A sound's number, 0-135; then its start and end (4 bytes each), the number of the sound whose recording it uses, and the recording if that's itself. Nothing if it's empty |
| `826F` | End. Empty |

**Packets of recordings must end where 4 KB blocks do.** libpo's author found that stock loses some of any that doesn't. So 9 + 4,096 bytes go as
16 x 255 + 25, and each block after as 16 x 255 + 16. A stock PO-33 took 241 blocks and refused 242.

## The settings, all of them (ours)

libpo says 363 of the 510 bytes are "a fixed pattern" without saying what it is, and nothing can be sent without it. We worked it out from
[PO-33-KO-backup-re](https://github.com/cspotcode/PO-33-KO-backup-re), whose `workbook2.xlsx` has the times of 28,970 zero crossings on one side of a real PO-33's
backup, the first two seconds. That's half the bits, with every checksum.

| Bytes | What | That backup |
|---|---|---|
| 0-254 | `(147 x i + 42) mod 256` | All 255 fit, and of 65,536 sequences like it no other fits more than four |
| 255-382 | The chain, 128 | 2, 3, ... |
| 383, 384, 385 | How long it is, tempo, swing | 2, 80, 0 |
| 386-401 | Sixteen numbers, 0-15: not known. **On the chip they're at 641-650 of the index** | |
| 402-509 | `(147 x (i + 1) + 42) mod 256` | All 108 fit |

## Where it stands

`../firmware/backup.c` sends and receives all this. `../firmware/test_backup.py` tests it:

- What it sends of a real PO-33's chip is byte for byte what stock would send, by the table above. Daniel Pradilla's decoder, which he tried on Teenage
  Engineering's own packs, reads all of it.
- It receives stock's format at 44.1 and 48 kHz, 300 parts in a million fast or slow, stretched by 0.2%, with hiss 26 dB down, through 60 Hz to 14 kHz, far
  too loud, 30 dB too quiet, and with the sides swapped.
- 241 blocks fit, as in stock, over a chip that's already full. To make room it lets data into the index's own blocks, all but four.
- **Until it's all come, what was there is still there, if there's room for both.** If not, it goes once the room's needed, and if the signal then fails, the
  sounds that came whole are kept.

**Not tried on any real PO-33**, stock or ours.
