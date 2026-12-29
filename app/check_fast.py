#!/usr/bin/env python3
"""Runs the same things on fast.c and on the Python emulator with Unicorn's processor, and compares everything: time to the quarter of a cycle, each sample
that comes out, all the memory, the registers, what's on the memory chip, the audio chip's registers, and the screen."""
import os, sys, time
os.environ['SLOW'] = '1'; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emulator as E, fast, numpy as np
Slow = E.PO; Fast = fast.quick(Slow, E.IMAGE, lambda rom: E.Flash(rom)); SOUND, PATTERN, BPM, RECORD, FX, PLAY, WRITE = range(16, 23); took = [0, 0]
def same(a, b, what):
    x = np.array(a.out[:], np.int16).reshape(-1, 2); y = np.array(b.out[:], np.int16).reshape(-1, 2); n = min(len(x), len(y)); d = np.flatnonzero((x[:n] != y[:n]).any(1)); m = bytes(a.uc.mem_read(0x20000000, 0x8000)); w = bytes(b.uc.mem_read(0x20000000, 0x8000))
    off = [i for i in range(0x8000) if m[i] != w[i] and w[i:i+2] != b'\x30\xbf']  # the old one takes waits out of the program, and there's one in RAM
    good = a.now == b.now and len(x) == len(y) and not len(d) and not off and bytes(a.flash.d) == bytes(b.flash.d) and a.codec.log == b.codec.log and a.screen.history == b.screen.history and a.bad == b.bad and a.min_sp == b.min_sp and a.flash.log == b.flash.log and a.flash.ops == b.flash.ops and list(a.dout) == list(b.dout)
    print('%s  %-46s %.1f s of it; %.1f s slowly, %.2f quickly' % ('same' if good else 'DIFFERENT', what, a.now / 48e6, *took), '' if good else (a.now, b.now, len(x), len(y), d[:3], [hex(0x20000000 + i) for i in off[:6]], a.bad, b.bad, hex(a.min_sp), hex(b.min_sp)), flush=True); return good
def both(f):
    """The old one first, and where each of its batches of instructions ended, for the new one to end its own at"""
    ends.clear(); t = time.time(); f(pair[0]); took[0] += time.time() - t; at = np.array(ends, np.uint32); lib.po_follow(pair[1].p, at.ctypes.data, len(at)); t = time.time(); f(pair[1]); took[1] += time.time() - t
def noise(seed):
    r = np.random.default_rng(seed); x = np.clip(r.normal(0, 6000, (1 << 16, 2)), -30000, 30000).astype(int).tolist(); k = [0]
    def f(out): k[0] += 1; return x[k[0] & 0xffff]
    return f
def do(*steps):
    def f(po):
        for s in steps: getattr(po, s[0])(*s[1:]) if isinstance(s, tuple) else s(po)
    return f
rom = E.make_chip(); pair = [Slow(rom), Fast(rom)]; ok = []; ends = []; lib = fast.library(); begin = pair[0].uc.emu_start
def emu_start(*a, **k): begin(*a, **k); ends.append(pair[0].uc.reg_read(E.UC_ARM_REG_PC) & ~1 | (pair[0].returned or pair[0].wfi))
pair[0].uc.emu_start = emu_start
for what, f in (('starting up', do(('run', 1300))), ('keys', do(('tap', 4), ('run', 300), ('press', SOUND), ('tap', 8), ('release', SOUND), ('tap', 3))), ('playing', do(('press', PLAY), ('release', PLAY), ('run', 1500))),
                ('every effect', lambda po: [(po.press(FX), po.press(k), po.run(400), po.release(k), po.release(FX)) for k in range(15)]), ('stopped, and saved', do(('press', PLAY), ('release', PLAY), ('press', PATTERN), ('press', WRITE), ('tap', 6), ('release', WRITE), ('release', PATTERN), ('run', 4500))),
                ('knobs', lambda po: [(po.knobs.__setitem__(k, v), po.run(150)) for k, v in ((0, 3000), (1, 500), (0, 100), (1, 4000))]), ('recording, from line in', lambda po: (setattr(po, 'line_in', 1), po.run(700), setattr(po, 'hears', noise(1)), po.press(RECORD), po.tap(2), po.run(1500), po.release(RECORD), po.tap(RECORD), po.run(3000))),
                ('a drum, resampled', lambda po: (po.press(RECORD), po.knobs.__setitem__(0, 4000), po.run(200), po.tap(10), po.release(RECORD), po.press(PLAY), po.release(PLAY), po.run(1500), po.tap(RECORD), po.run(400), po.tap(PLAY), po.run(3500)))):
    both(f); ok.append(same(*pair, what))
    if not ok[-1]: break
print('\nALL THE SAME' if all(ok) else '\nNOT THE SAME'); sys.exit(not all(ok))
