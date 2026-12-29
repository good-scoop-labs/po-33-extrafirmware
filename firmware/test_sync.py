#!/usr/bin/env python3
"""Sync, and line in to line out: sampler.bin on an emulated Cortex-M3, with one PO's line out played into another's
line in. pip install unicorn numpy"""
import os, sys
os.environ['PARTS'] = ''; ARGS = sys.argv; sys.argv = sys.argv[:1]
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
source = open(os.path.dirname(os.path.abspath(__file__)) + '/test_effects.py').read(); exec(source[:source.index('worst = {')])   # its made-up chips
def pitch(x): f = abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 18)); return np.argmax(f) * RATE / (1 << 18)
look = lambda po: head(bytes(po.uc.mem_read(0x20000000, 88)))
hits = {s: [(8, 0x10 | s)] for s in range(16)}
class Line:
    """What comes in at line in, if the codec's listening to it: a function of the sample number, or a list"""
    def __init__(s, po, wave=None): s.po = po; s.wave = wave; s.n = 0; s.rng = np.random.default_rng(1); po.hears = s.frame
    def frame(s, out):
        s.n += 1; r = s.po.codec.regs
        if r.get(8) != 0x81: return (int(s.rng.normal(0, 20)), 0)
        w = s.wave
        if w is None: return (0, 0)
        return w(s.n) if callable(w) else w[s.n] if s.n < len(w) else (0, 0)
def new(mode, tempo=120, notes=hits, wave=None, plugged=True):
    po = PO(chip(notes, tempo=tempo)); po.jack = int(plugged); po.line_in = int(mode >= 2); po.line = Line(po, wave); po.run(400 if mode < 2 else 1200)  # those are only offered with something in it
    if not po.report()[5].startswith('LINE OUT' if plugged else 'SPEAKER'): po.jack ^= 1; po.run(200)
    po.press(RECORD)
    for _ in range(mode): po.tap(BPM)
    po.release(RECORD); po.run(700); return po
def done(po, k): po.release(k); po.release(RECORD); po.tap(RECORD)  # since 0.12 it's a press of record that stops it
def edges(x, high=16000): on = np.asarray(x) > high; return np.flatnonzero(on[1:] & ~on[:-1]) + 1
def out(po, a): return np.array(po.out[a:], dtype=float)
def play(po): po.press(PLAY); po.run(12); po.release(PLAY)  # as long as a finger, at least: a save can hold up the keys for 9 ms
def pulses(gap, first=2000, n=10**9, level=30000, length=234):
    """as they arrive: AC coupled, so they sag, and dip below zero after"""
    def f(k):
        d = k - first
        if d < 0 or d >= n * gap: return (0, 0)
        t = d % gap; return (int(level * np.exp(-t / 900)) if t < length else int(-level * (1 - np.exp(-length / 900)) * np.exp(-(t - length) / 900)), 0)
    return f

from elftools.elf.elffile import ELFFile
LEADING = next(x['st_value'] for x in ELFFile(open(os.path.dirname(os.path.abspath(__file__)) + '/sampler.elf', 'rb')).get_section_by_name('.symtab').iter_symbols() if x.name == 'leading')
print('1. sending'); po = new(1); h = look(po); r = po.report(); check('record + bpm: SY1', 'SY1' in r[5] and h['tempo'] == 120, r[5]); a = len(po.out); play(po); po.run(2100); x = out(po, a); e = edges(x[:, 0]); L = RATE * 15 / 120
check('pulses on the left, one for every second step', len(e) >= 8 and max(abs(np.diff(e) - 2 * L)) <= 1, '%d apart' % np.diff(e)[0]); wide = [(x[i:i+400, 0] > 16000).sum() for i in e]; check('5 ms long, at full scale, and nothing else there', set(wide) == {234} and set(np.unique(x[:, 0])) == {0, 32767}, wide[0])
n = np.flatnonzero(abs(x[:, 1]) > 200)[0]; check('the sound is on the right, and starts with the first', abs(n - e[0]) < 60, '%d samples apart' % (n - e[0])); check('the left side\'s at full volume, whatever the volume', po.codec.regs[0x21] == 0 and po.codec.regs[0x20] != 0, hex(po.codec.regs[0x20])); po.press(BPM); po.tap(2); po.release(BPM); check('   still, when that\'s changed', po.codec.regs[0x21] == 0 and po.codec.regs[0x20] == 0xb0, hex(po.codec.regs[0x20]))
play(po); po.run(500); a = len(po.out); po.run(800); check('stopped: no more', not edges(out(po, a)[:, 0]).size); po.jack ^= 1; po.run(200); a = len(po.out); play(po); po.run(700); x = out(po, a); check('on the speaker: sound on both sides, and no pulses', (x[:, 0] == x[:, 1]).all() and x.any() and x.max() < 32767)
po = new(0); a = len(po.out); play(po); po.run(800); x = out(po, a); check('SY0: the same on both sides', (x[:, 0] == x[:, 1]).all() and x.any())
po = new(6); check('six presses: round to SY0', 'SY' not in po.report()[5], po.report()[5]); check('and bpm hasn\'t changed the tempo', po.report()[11].startswith('TEMPO 120'))

print('2. following'); which = lambda x, s: int(round((pitch(x[int(s)+150:int(s)+1300]) - 300) / 100))
for bpm in (60, 97, 140, 200, 240):
    gap = RATE * 30 / bpm; po = new(2, tempo=120); play(po); a = len(po.out); po.run(500); quiet = not out(po, a).any(); h = look(po); waiting = h['playing'] and h['step'] == 255
    first = po.line.n + 3000; po.line.wave = pulses(round(gap), first); a = len(po.out); at0 = first - po.line.n; po.run(17 * gap / 2 / 46.875 + 200); x = out(po, a)[:, 0]
    starts = [at0 + round(gap) * k / 2 for k in range(16)]; on = np.flatnonzero(abs(x) > 100)[0]; late = on - at0
    seq = [which(x, s + late) for s in starts[2:]]; steps = seq == list(range(2, 16))
    h = look(po); po = new(2, notes={s: [(2, 0xf4)] for s in range(16)}); play(po); first = po.line.n + 3000; po.line.wave = pulses(round(gap), first); a = len(po.out); at0 = first - po.line.n; po.run(17 * gap / 2 / 46.875 + 200); x = out(po, a)[:, 0]; onset = []      # clicks, that are over by the next. The second step has to guess, and may still be sounding at the third
    for k in range(3, 16): s = int(at0 + round(gap) * k / 2 + late); w = np.flatnonzero(abs(x[s-300:s+300]) > 300); onset.append(w[0] - 300)
    onset = np.array(onset) - 3
    check('%3d BPM: waits for the first, then plays every step in its place' % bpm, quiet and waiting and steps and abs(h['tempo'] - bpm) <= 1 and max(np.abs(onset)) < 40, 'steps %s; each %.1f ms after its pulse, give or take %.1f; it says %d' % ('right' if steps else seq, late / 46.875, max(np.abs(onset)) / 46.875, h['tempo']))
po.line.wave = None; po.run(600); s = look(po)['step']; a = len(po.out); po.run(1500); check('the pulses stop, and so does it', look(po)['step'] == s and not out(po, a)[20000:].any()); po.line.wave = pulses(round(RATE * 30 / 100), po.line.n + 500); po.run(1500); check('they start again, and so does it', look(po)['step'] != s and abs(look(po)['tempo'] - 100) <= 1, look(po)['tempo'])
play(po); po.run(300); check('play stops it', not look(po)['playing']); po.run(1200); r = po.report(); check('nothing late', r[0] == 'ALL WELL' and r[7] == 'LATE 0 RESTARTS 0' and r[8].endswith('TARDY 0') and r[11].startswith('HEARD 100'), r[7:12]); check('its own tempo is still what it was, there and on the chip', {po.flash.d[4096*b + 0x539] for b in range(242, 255) if po.flash.d[4096*b:4096*b+4] == b'!oiM'} == {120})
rng = np.random.default_rng(5); times = np.cumsum(RATE * 30 / 120 + rng.uniform(-90, 90, 40)).astype(int); base = pulses(10**9, 0); po = new(4); play(po); t0 = po.line.n + 1000; lut = {}
def shaky(k):
    i = np.searchsorted(times, k - t0, 'right') - 1; return base(k - t0 - times[i]) if i >= 0 else (0, 0)
po.line.wave = shaky; po.run(2000); led_by = []
for _ in range(100): po.run(30); led_by.append(struct.unpack('<I', po.uc.mem_read(LEADING, 4))[0])
check("a sound that follows the tempo doesn't warble with them", len(set(led_by)) <= 2 and all(abs(v - 120) <= 2 for v in led_by), sorted(set(led_by))); r = look(po); check('pulses that wander by 2 ms either way: no trouble', abs(r['tempo'] - 120) <= 2 and not po.bad, r['tempo'])
po = new(2); po.line.wave = lambda k: (3000 * np.sin(k * .01), 0); play(po); po.run(1500); check('a quiet sound isn\'t a pulse', look(po)['step'] == 255)

for bpm in (97, 160, 240): # saving as it follows: an effect on another pattern, by hand, over and over
    gap = RATE * 30 / bpm; po = new(2, notes={s: [(k, 0xf4) for k in (2, 5, 1, 3)] for s in range(16)}); play(po); po.line.wave = pulses(round(gap), po.line.n + 3000); po.run(1500); n = len(po.flash.log); knob = po.knobs[1]
    for v in (3000, 1200, 2600, 900): po.knobs[1] = v; po.run(3200)
    r = po.report(); h = look(po); play(po); po.run(2500); r = po.report(); check('%d BPM: saving as it follows, no note is late' % bpm, len(po.flash.log) - n >= 48 and h['playing'] == 1 and r[8] == 'GAPS 0 TARDY 0' and not po.bad and not po.flash.bad, (len(po.flash.log) - n, r[8]))
print('3. two of them, by cable: SY1 into SY4'); one = new(1, tempo=133); a = len(one.out); play(one); one.run(5000); wire = np.array(one.out[a:]); two = new(4, tempo=80, notes={s: [(0, 0x24)] for s in (0, 4, 8, 12)}); play(two); two.run(200); s0 = two.line.n; two.line.wave = lambda k: tuple(int(v) for v in wire[k - s0]) if 0 <= k - s0 < len(wire) else (0, 0); b = len(two.out); two.run(4700); x = out(two, b); h = look(two)
check('it follows', h['playing'] and h['step'] < 16 and abs(h['tempo'] - 133) <= 1, h['tempo']); check('both POs are on both sides', (x[:, 0] == x[:, 1]).all()); y = x[:, 0]; w = wire[:, 1].astype(float); n = 60000; lag = max(range(40, 400), key=lambda l: np.dot(y[l + 8000:l + n], w[8000:n])); check('the first is heard through it', 60 <= lag <= 200, '%.1f ms later' % (lag / 46.875)); mine = y[lag:200000] - w[:200000-lag]
on = np.flatnonzero(abs(mine) > 1500)[0]; theirs = np.flatnonzero(abs(w) > 200)[0]; check('and the two start together', abs(on - theirs) < 260, '%.1f ms apart as heard' % ((on - theirs) / 46.875)); check('440 Hz is its own, clear of the other', abs(pitch(mine[on:on+9000]) - 440) < 3, '%.0f Hz' % pitch(mine[on:on+9000])); check('nothing wrong with the hardware\'s use', not one.bad and not two.bad, two.bad or '')

print('4. passing it on, and line in to line out'); po = new(5); s0 = po.line.n + 1000; w5 = pulses(round(RATE * 30 / 120), s0); po.line.wave = lambda k: (w5(k)[0], int(4000 * np.sin(k * .06))); a = len(po.out); po.run(1500); x = out(po, a); e = edges(x[:, 0]); check('SY5: pulses go on, though it isn\'t playing', len(e) >= 5 and set(np.diff(e)) <= {11718, 11719, 11717}, list(np.diff(e))[:4]); r = x[20000:50000, 1]; check('the sound on the right too, and not the pulses', 3900 < abs(r).max() < 4100 and abs(pitch(r) - .06 * RATE / 2 / np.pi) < 1); a = len(po.out); play(po); po.run(1500); x = out(po, a); e = edges(x[:, 0]); n = np.flatnonzero(abs(x[:, 1]) > 6000)[0]; check('its own steps are with the pulses it sends', min(abs(n - e)) < 90, '%d samples apart' % min(abs(n - e)))
po = new(3); po.line.wave = lambda k: (0, 9000 if k % 40 < 20 else -9000); a = len(po.out); po.run(300); check('SY3: what\'s on the right isn\'t passed on', not out(po, a).any())
po = new(0); po.line.wave = lambda k: (int(3000 * np.sin(k * .05)), int(5000 * np.sin(k * .09))); a = len(po.out); po.run(300); check('SY0 on the microphone: nothing\'s passed through', not out(po, a).any()); po.line_in = 1; po.run(620); check('the screen says which', look(po)['message'] == 12); po.run(200); a = len(po.out); po.run(1200); x = out(po, a); f = lambda r: r * RATE / 2 / np.pi; check('on line in: both sides, as they are', abs(pitch(x[:, 0]) - f(.05)) < 1 and abs(pitch(x[:, 1]) - f(.09)) < 1 and 2900 < x[:, 0].max() <= 3000 and 4900 < x[:, 1].max() <= 5000); d = np.abs(np.diff(x[:, 1])).max(); check('   with no gaps', d < 5000 * .0905, d); po.press(RECORD); po.tap(BPM); po.release(RECORD); po.run(200); a = len(po.out); po.run(800); x = out(po, a)[1000:]; check('SY1: the two mixed, on the right', not x[:, 0].any() and 3800 < x[:, 1].max() <= 4000)
a = len(po.out); po.run(5000); d = np.abs(np.diff(out(po, a)[:, 1])).max(); check('   and still none after 5 s', d < 350, d)

def new_mic(mode):
    """From the microphone, with nothing in the jack, and following all the same: record + write offers everything"""
    po = new(0); po.press(RECORD); po.tap(WRITE)
    for _ in range(mode): po.tap(BPM)
    po.release(RECORD); po.run(700); return po
print('5. recording meanwhile'); po = new_mic(2); ix = lambda po: max((b for b in range(242, 255) if po.flash.d[b*4096:b*4096+4] == b'!oiM'), key=lambda b: struct.unpack('<I', po.flash.d[b*4096+4:b*4096+8])[0]) * 4096
def sound(po, slot): v = int.from_bytes(po.flash.d[ix(po)+520+6*(slot-1):ix(po)+526+6*(slot-1)], 'little'); return v & 0xfffff, v >> 20 & 0xfffff, v >> 40
check('it listens to line in, for the pulses', po.codec.regs[8] == 0x81 and po.codec.regs[0x2a] == 0 and not po.codec.regs[3] & 1); t = [None]
def mic(o):
    t[0] = None if t[0] is None else t[0] + 1; return ((int(8000 * np.sin(t[0] * .07)) if t[0] is not None else 0) if po.codec.regs[8] == 0x90 else 30000, 0)
po.hears = mic; po.press(RECORD); po.press(6); po.run(400); check('recording from the microphone: it changes over', po.codec.regs[8] == 0x90); t[0] = 0; po.run(600); done(po, 6); po.run(2500); s = sound(po, 7); check('it\'s recorded', s[2] != 255 and 10000 < s[1] < 16000, s); check('and it\'s back to line in', po.codec.regs[8] == 0x81)
po = new(4); po.line_in = 1; po.run(700); p = pulses(11719, po.line.n); s0 = po.line.n + 8000; po.line.wave = lambda k: (p(k)[0], int(6000 * np.sin(k * .06)) if k > s0 else 0); po.press(RECORD); po.press(6); po.run(1000); done(po, 6); po.run(2500); s = sound(po, 7); raw = np.frombuffer(bytes(po.flash.d[s[2]*4096:s[2]*4096+4096]), np.uint8); dec = lambda c: (lambda q: (lambda m: (((132 + ((m & 15) << 3)) << (m >> 4)) - 132) * (-1 if q < 0 else 1))(-q - 1 if q < 0 else q))(c - 256 if c > 127 else c); y = np.array([dec(int(c)) for c in raw[400:4000]], float); f = abs(np.fft.rfft(y * np.hanning(len(y)), 1 << 17)); check('SY4 from line in: only the right, with no pulses in it', abs(np.argmax(f) * 23437.5 / (1 << 17) - .06 * RATE / 2 / np.pi) < 3 and abs(y).max() < 6300, '%.0f at most' % abs(y).max()); check('nothing wrong with the hardware\'s use', not po.bad and not po.flash.bad, po.bad or '')
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
