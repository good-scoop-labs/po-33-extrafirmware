# Development

| Folder | What |
|---|---|
| `firmware/` | The PO-33's firmware, in C, and its tests |
| `app/` | The screen app, and the emulated PO-33 that the tests run |
| `screen/` | The code that draws the live screen, from a small description of what the PO is doing (`view.h`) |
| `chip/` | What's on the memory chip, stock's audio backup format, and the PO-33's own screen |
| `docs/` | The guides, and `index.html`, the built app that GitHub Pages serves |
| `vendor/` | The chip makers' register headers |

## Building

    pip install ziglang==0.17.1
    ./build.sh

That builds the firmware, puts it inside the app, and copies the app to `docs/index.html`. The firmware by itself goes in `dist/`, with its version in its name. **Commit `docs/index.html`**: pushing it updates the page.
On Windows, run it in Git Bash or WSL.

## Testing

    pip install -r requirements-dev.txt
    python3 firmware/run_tests.py            # everything, on an emulated PO-33. About ten minutes
    python3 firmware/run_tests.py saving app # only some

They need gcc, Chrome and Node. Some also need a copy of a real PO-33's memory chip at `chip/chip.bin`, and are left out without one. The app's backup file is
one, if you cut it to its first 1,048,576 bytes. **Never commit it: your recordings are on it.**

`python3 firmware/fuzz.py 150 1 2 3` presses keys, turns knobs and cuts the power at random, then checks the chip.

## Releasing

1. Change `VERSION` in `firmware/main.c`, add to `CHANGELOG.md`, and change the version in `README.md` and `docs/USER_GUIDE.md`.
2. `./build.sh`, then run the tests, then try it on a real PO-33.
3. Commit, push, and make a GitHub release with the file in `dist/` attached.

## How the app talks to the PO

The Integrator can read the PO's memory and set its clock, but can't write to its memory or read the sound chip. So:

- **The live screen** is 208 bytes at the start of the PO's RAM (`screen/view.h`), read about ten times a second.
- **Reading the sound chip and changing settings** go by the clock: certain times mean something to `firmware/desk.c`. `desk.h` lists them.
- **Samples and backups** are too big for that. They're put after the firmware as a parcel, installed with it, and unpacked by the PO (`firmware/parcel.c`). The sound chip's index is
  only changed once everything's been checked, so if the power goes, what was there is still there.

## Rules worth keeping

- Every write to the memory chip goes through `may_write` in `store.c`, which refuses any block with a recording in it.
- Never use the memory chip's lock-down commands (8D, E8). E8 can't be undone.
- Leave the top 52 KB of the processor's flash alone: Mykle's futel keeps patterns there.
- Read the top of `lcd.c` and `sleep.c` before changing them.
- **Don't use code from the original firmware, or from projects without a license.** Facts about the hardware are fine.
