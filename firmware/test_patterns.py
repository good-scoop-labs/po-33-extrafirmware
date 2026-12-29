#!/usr/bin/env python3
"""Checks how sampler.bin plays patterns, on the emulator in emulate.py, against a separate model of
what each should sound like (its filter is scipy's, from the frequencies in filter_table.py). They may
differ by 32 of 65536: the model adds up the fades of cut notes a little differently.

  python3 test_patterns.py chip.bin [folder for WAVs]"""
import scipy.signal
from emulate import *
from filter_table import hz

ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''))

def note_sound(chip, slot, key, word, most=None):
    """The whole of a note, slot and key from 0, or as much of its sound as takes `most` at its own speed"""
    pitch, vol, filt, res = (word >> s & 63 for s in (0, 6, 12, 18)); pitch &= 31
    snd = chip.index.sounds[slot if slot < 8 else 8 + 16*(slot - 8) + key]
    if snd.first == 255 or snd.end <= snd.start: return None
    x = np.array(po33chip.pcm(chip.pool(snd.first)[snd.start:snd.end + 1]), dtype=np.int64)
    step = step_for((po33chip.SCALE[key] if slot < 8 else 0) + pitch - 13)
    if most: x = x[:max(1, most * step >> 16)]
    n = len(x); x = np.append(x, x[-1:])
    p = np.arange((n << 16) // step + 2, dtype=np.int64) * step; p = p[(p >> 16) < n]; i, f = p >> 16, p & 0xffff
    y = (x[i] + ((x[i+1] - x[i]) * (f >> 1) >> 15)).astype(float)
    if filt != 63:
        q = 1.5 * 8 ** (res / 63); w = 2 * 46875 * np.tan(np.pi * hz(filt) / 46875)
        b, a = scipy.signal.bilinear([w*w] if filt < 32 else [1, 0, 0], [1, w / q, w*w], 46875)
        y = np.clip(scipy.signal.lfilter(b, a, y), -32768, 32767)
    return np.clip(np.floor(y * ((vol*vol + 240) * 4096 // 1264) / 4096), -32768, 32767)

def steps_of(chip, order, tempo, swing=0):
    """(time, slot, key, word, length) for each note, in order, with stock's rules on who's cut"""
    length = 46875 * 15 / tempo; whole = int(46875 * 15 * 256 // tempo) >> 8; events = []; t = 0; n = 0; live = {}
    for p in order:
        for s, row in enumerate(chip.pattern(p)):
            when = int(length * n * 256 // 1 // 256) + (whole * swing // 128 if s & 1 else 0); n += 1
            for slot, (w, c) in enumerate(row):
                old = live.get(slot, 13 | 32 << 6 | 63 << 12 | 32 << 18)
                if w: live[slot] = sum((((w >> b) & 63) or (old >> b & 63 if b < 18 else 0)) << b for b in (0, 6, 12, 18))
                if c:
                    hits = c >> 4 if slot >= 8 and c >> 4 > 1 else 1
                    for h in range(hits):
                        events.append([when + h * (whole // hits), slot, c & 15, live.get(slot, old), (c >> 4) * whole if slot < 8 and 0 < c >> 4 < 15 else None])
    return events

def model(chip, events, frames):
    mix = np.zeros(frames + 100000); left_over = np.zeros(len(mix) + 1); events.sort(key=lambda e: e[0])
    for k, (t, slot, key, w, most) in enumerate(events):
        y = note_sound(chip, slot, key, w, most)
        if y is None: continue
        cut = [e[0] for e in events[k+1:] if e[1] == slot][:1]
        n = min([len(y)] + [c - t for c in cut]); y = y[:max(0, len(mix) - t)][:n]; mix[t:t+len(y)] += y
        if n and t + n < len(mix): left_over[t+n] += y[n-1]
    tail = 0                                # what's left of cut notes dies away together
    for t in np.unique(np.concatenate([np.flatnonzero(left_over)])):
        i = t; tail = left_over[t]
        while i < len(mix) and tail: 
            mix[i] += tail; i += 1; tail -= int(tail / 64); tail -= np.sign(tail) if abs(tail) < 64 else 0
            if i < len(left_over) and left_over[i]: left_over[i] += tail; break
    return np.clip(mix, -32768, 32767)[:frames]

def against(got, want):
    """How closely they match, lined up on the first sound"""
    a = np.flatnonzero(got)[0] - np.flatnonzero(want)[0]; n = min(len(got) - a, len(want)); d = got[a:a+n] - want[:n]
    worst = abs(d).max(); return a, worst, 'biggest difference %d of 65536, over %.1f s' % (worst, n / 46875)

def choose(po, *patterns):
    po.press(PATTERN)
    for p in patterns: po.tap(p - 1)
    po.release(PATTERN)

def edited(patterns, sounds=None, tempo=None, chain=None):
    """A copy of the chip with patterns {number from 0: {(step, slot): (word, note)}}"""
    d = bytearray(ROM); ix = chip.index; base = chip.index_block * 4096
    for p, cells in patterns.items():
        for s in range(16):
            for n in range(16):
                w, c = cells.get((s, n), (0, 0)); at = 768*p + 48*s + 3*n
                d[ix.pattern_blocks[at // 4096] * 4096 + at % 4096:][:0]
                for i in range(3): d[ix.pattern_blocks[(at + i) // 4096] * 4096 + (at + i) % 4096] = w >> 8*i & 255
                d[ix.pattern_blocks[3] * 4096 + 256*p + 16*s + n] = c
    if tempo: d[base + 0x539] = tempo
    if chain is not None: d[base + 0x5be:base + 0x5be + len(chain)] = bytes(chain); d[base + 0x63e] = len(chain)
    return bytes(d)
W = lambda pitch=13, vol=32, filt=63, res=32: pitch | vol << 6 | filt << 12 | res << 18

if __name__ == '__main__':
    bar = lambda tempo: 60000 / tempo * 4
    print('1. your own patterns'); po = PO(); po.run(300); r = po.report(); check('the report', r[11:14] == ['TEMPO 80 SWING 0', 'PATTERN 9 CHAIN OF 1', 'USED 1---5---9---D--G'], '; '.join(r[11:14]))
    po.press(PATTERN); l = po.lit_during(20); po.release(PATTERN); check('holding pattern lights the used ones', set(l) == {1, 5, 9, 13, 16} and l[9] > 30, l)
    a = len(po.out); po.tap(PLAY); po.run(2 * bar(80)); lit = po.lit_during(5); x = left(po, a); save('pattern 9', x)
    at, worst, d = against(x, model(chip, steps_of(chip, [8, 8, 8], 80), len(x) + 3000)); check('pattern 9, twice round', worst <= 32, d); check('starts soon after play', at < 1200, '%.0f ms' % (at / 46.875))
    choose(po, 1); po.tap(PLAY); po.run(100); a = len(po.out); po.tap(PLAY); po.run(bar(80)); x = left(po, a); c = against(x, model(chip, steps_of(chip, [0, 0], 80), len(x) + 3000)); check('pattern 1', c[1] <= 32, c[2])
    choose(po, 5); po.tap(PLAY); po.run(100); a = len(po.out); po.tap(PLAY); po.run(300); choose(po, 9, 1); po.run(3 * bar(80)); x = left(po, a); save('5 then 9 1', x)
    c = against(x, model(chip, steps_of(chip, [4, 8, 0, 8], 80), len(x) + 3000)); check('changing to a chain of 9 and 1 while 5 plays: waits for the end of the bar', c[1] <= 32, c[2])
    po.tap(PLAY); a = len(po.out); po.run(1300); check('play again stops it', not left(po, a)[2000:].any()); r = po.report(); check('nothing late', r[7:9] == ['LATE 0 RESTARTS 0', 'GAPS 0 TARDY 0'], '%s; %s' % (r[8], r[9])); health(po, 'so far')

    print('2. tempo and swing'); a = len(po.out); po.tap(BPM); po.run(1100); check('bpm: 80 to 120', po.report()[11] == 'TEMPO 120 SWING 0'); po.tap(BPM); po.tap(BPM); po.run(1100); check('to 140, and back to 80', po.report()[11].startswith('TEMPO 80'))
    po.press(BPM); po.run(60); po.knobs[1] = 4095; po.run(80); po.knobs[0] = 1000; po.run(80); po.release(BPM); po.run(1100); check('bpm with the knobs', po.report()[11] == 'TEMPO 240 SWING 15', po.report()[11])
    po.knobs[1] = 100; po.run(60); po.press(BPM); po.tap(8); po.release(BPM); po.run(1100); check('a knob turned beforehand changes nothing, nor does bpm + number', po.report()[11] == 'TEMPO 240 SWING 15')
    po.press(BPM); po.run(60); po.knobs[1] = 1360; po.knobs[0] = 4095; po.run(120); po.release(BPM); po.run(1100); print('     ', po.report()[11]); tempo = int(po.report()[11].split()[1])
    choose(po, 9); a = len(po.out); po.tap(PLAY); po.run(bar(tempo) * 1.5); x = left(po, a); c = against(x, model(chip, steps_of(chip, [8, 8], tempo, 64), len(x) + 3000)); check('pattern 9 with full swing', c[1] <= 32, c[2]); po.tap(PLAY); health(po, 'so far')

    print('3. what your patterns don\'t use')
    cells = {(0, 0): (W(), 0x24), (4, 0): (W(vol=50), 0xf5), (8, 0): (W(), 0x3c), (4, 1): (W(16, 20, 47, 0), 0xf4), (0, 8): (W(), 0x30), (3, 8): (W(filt=16, res=63), 0x81), (6, 8): (0, 0x12), (12, 9): (W(20, 63), 0x63)}
    rom = edited({2: cells, 3: {}}, tempo=100, chain=[2, 3]); c2 = po33chip.Chip(rom); po = PO(Flash(rom)); po.run(300); a = len(po.out); po.tap(PLAY); po.run(bar(100) * 3); x = left(po, a); save('lengths and repeats', x)
    want = model(c2, steps_of(c2, [2, 3, 2, 3], 100), len(x) + 3000); c = against(x, want); check('note lengths, repeated hits, volumes, both kinds of filter, an empty pattern in a chain', c[1] <= 32, c[2]); po.tap(PLAY); po.run(1200); r = po.report(); check('nothing late', r[8] == 'GAPS 0 TARDY 0', '%s; %s' % (r[8], r[9])); health(po, 'so far')

    cells = {(0, 0): (W(), 0xf4), (4, 0): (W(vol=1), 0), (8, 0): (W(25), 0), (12, 0): (63 << 6, 0)}
    rom = edited({2: cells}, tempo=120, chain=[2]); po = PO(Flash(rom)); po.run(300); a = len(po.out); po.tap(PLAY); po.run(1900); x = left(po, a); a = np.flatnonzero(x)[0]; y = note_sound(chip, 0, 4, W()); q = 23437
    seg = lambda i: np.sqrt((x[a + i*q + 2000:a + (i+1)*q - 2000].astype(float) ** 2).mean()); dry = lambda i: np.sqrt((y[i*q + 2000:(i+1)*q - 2000] ** 2).mean())
    check('settings on steps with no note change the one that\'s sounding', abs(20*np.log10(seg(1) / dry(1)) + 14.4) < .3, 'volume 1 is %.1f dB' % (20*np.log10(seg(1) / dry(1))))

    print('4. as hard as it can be driven')
    for up in (0, 3, 6, 9):
        rows = {(s, n): (W(13 + up, 40, 20, 63), 0xf3) for s in range(0, 16, 4) for n in (0, 1, 2, 4)}; rom = edited({2: rows}, tempo=120, chain=[2]); po = PO(Flash(rom)); po.run(300); po.tap(PLAY); po.run(1500); po.tap(PLAY); po.run(1200); r = po.report(); line = '%s; %s; %s' % (r[8], r[7], r[9])
        if up < 6: check('four melodic at the highest key, pitch %d up, filtered, every beat' % up, r[8] == 'GAPS 0 TARDY 0' and r[7].startswith('LATE 0'), line)
        else: print('      the same, pitch %d up: %s' % (up, line))
    rows = {(s, n): (W(31, 40, 20, 63), 0xf3) for s in range(0, 16, 1) for n in (0, 1, 2, 4)}
    rom = edited({2: rows}, tempo=240, chain=[2]); po = PO(Flash(rom)); po.run(300); po.tap(PLAY); po.run(1500); po.tap(PLAY); po.run(1200); r = po.report(); print('     four melodic, 29 semitones up, filtered, on every step at 240 BPM: %s; %s; %s' % (r[8], r[7], r[9])); ok.append(not po.bad and r[7].startswith('LATE 0'))
    rows = {(s, n): (W(31, 40, 20, 63), 0x84 if n < 12 else 0x15) for s in range(16) for n in range(8, 16)}; rom = edited({2: rows}, tempo=240, chain=[2]); po = PO(Flash(rom)); po.run(300); po.tap(PLAY); po.run(1500); po.tap(PLAY); po.run(1200); r = po.report(); print('     three drum slots of eight hits a step at 240 BPM: %s; %s; %s; %s' % (r[8], r[7], r[9], r[6])); ok.append(not po.bad and r[7].startswith('LATE 0'))
    rows = {(s, n): (W(13, 40, 20, 63), 0x15 if n > 7 else 0xf3) for s in range(16) for n in range(16)}; rom = edited({2: rows}, tempo=240, chain=[2]); po = PO(Flash(rom)); po.run(300); po.tap(PLAY); po.run(1500); po.tap(PLAY); po.run(1200); r = po.report(); check('every sound on every step at 240 BPM', r[8] == 'GAPS 0 TARDY 0' and r[7].startswith('LATE 0'), '; '.join(r[6:10])); health(po, 'last')
    po = PO(Flash(None)); po.run(400); po.tap(PLAY); po.run(500); po.tap(PLAY); check('no memory chip: play does nothing, safely', not left(po, 0).any() and not po.bad)
    print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
