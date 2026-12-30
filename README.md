# PO-33 EXTRAfirmware

New firmware for the **Teenage Engineering PO-33 K.O.**, written from scratch, with a **screen app** that runs in your
browser. You install it with a [Pocket Integrator](https://github.com/myklemykle/pocketintegrator-kicad), over USB-C.

### [Open the screen app](https://good-scoop-labs.github.io/po-33-extrafirmware/)

> [!WARNING]
> **Installing this erases the PO-33's original firmware for good.** Nobody can save it first or put it back. Only use a
> PO-33 you're happy to convert.

> **Current version: `po-33-extrafirmware-1.01`**. The PO-33's own part is the same as 1.00, which has only been run on one real PO-33 so far. See [Status](#status).

## What it does

It plays, records, sequences and saves as a PO-33 does, and reads the sounds and patterns already on it. It adds:

- **Recording:** three qualities (standard, twice as fine, half as fine), resampling of the PO's own sound, an input level
  meter, and hands-free recording with a trigger level
- **Sounds:** gate or trigger, reverse, start and end, pitch in tenths of a semitone, five scales, and a pitch that follows the tempo
- **Drums:** cut where the hits are or into even parts, 1 to 16 of them
- **Patterns:** note lengths in tenths of a step, copying a step, and a choice of when the next pattern starts
- **Mutes** for each sound, and each sample's own tempo worked out for you
- **Saving while a pattern plays**

Full controls: [docs/USER_GUIDE.md](docs/USER_GUIDE.md).

## The screen app

One web page, for Chrome or Edge on a computer. Nothing is uploaded: it talks to your PO through the Integrator.

| Tab | What it's for |
|---|---|
| **Screen** | A big, live view of what the PO is doing |
| **Sounds** | Every setting of all sixteen sounds. Drop audio files on a slot to put them on the PO |
| **Patterns** | Every note and setting of all sixteen patterns, and the chain |
| **Backup** | Save everything to one file, look inside one, or put one back |
| **Install firmware** | Puts this firmware on a PO-33 |

It works offline too: save the page, and open the file.

## What you need

- A PO-33 K.O. **Late ones with revision D boards aren't known to work.** No other Pocket Operator does
- A Pocket Integrator, with its own firmware at v1.2 or later
- A computer with Chrome or Edge

Then follow [docs/INSTALL.md](docs/INSTALL.md).

## Status

| | |
|---|---|
| **Works on a real PO-33** | Playing, patterns, step editing, recording, effects, saving, the live screen, making a full backup, changing settings from the app |
| **Tested only on an emulated PO-33** | Sending samples from the app, putting a backup back, converting a PO-33 that still has its original firmware from the app, the PO-33's own screen, audio backups to and from stock |
| **Not there yet** | Alarm, factory reset, the play light, the lock tab |

If you try something from the middle row, please [open an issue](https://github.com/good-scoop-labs/po-33-extrafirmware/issues)
and say how it went, with the version and what the page said.

## Thanks

- **Mykle Hansen**, for the Pocket Integrator, and for [po-firmware](https://github.com/myklemykle/po-firmware), whose notes on the
  PO-33's hardware made this possible. This is a separate firmware, not a version of his
- [Hacking the PO](https://hackingthepo.weebly.com/), for the test pads
- [libpo](https://github.com/ericlewis/libpo) by Eric Lewis, [po-backup-decode](https://github.com/danielpradilla/po-backup-decode) by Daniel Pradilla and
  [PO-33-KO-backup-re](https://github.com/cspotcode/PO-33-KO-backup-re), for the audio backup format

## License and disclaimer

[MIT](LICENSE), but for the chip makers' headers in [vendor](vendor/README.md).

Unofficial, and not made or endorsed by Teenage Engineering. "Pocket Operator" and "PO-33" are theirs. There's no Teenage Engineering
code in this repository. It comes with no warranty: you install it at your own risk.
