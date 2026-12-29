#!/usr/bin/env python3
"""Checks recording, on the emulator in emulate.py, with sound coming in as the audio chip would send it.
What's on the memory chip afterwards is judged by po33chip.py.   python3 test_recording.py chip.bin [parts]"""
from test_editing import *
import scipy.signal
SOUNDS = chip.index.sounds
def adds_up(d, tidy=True):
    """'' if the chip's all in order, or what isn't"""
    c = po33chip.Chip(bytes(d)); ix = c.index; owned = {}
    for s in ix.sounds:
        if s.first == 255: continue
        ch = ix.chain(s.first); owned.setdefault(s.first, ch)
        if s.end >= 4096 * len(ch) or s.start >= s.end: return 'a sound runs past its recording: %s' % (s,)
    used = [b for ch in owned.values() for b in ch] + ix.pattern_blocks
    if len(used) != len(set(used)): return 'a block is used twice'
    if any((ix.state[b] == 0xfe) != (b in used) for b in range(242)): return 'states are wrong'
    if any(ix.next[b] != 255 for b in range(242) if b not in used): return 'a free block has a next one'
    if ix.state[c.index_block] != 0xfc or ix.state[c.copies[0][1]] != 0x7c or len(c.copies) != 2: return 'the index blocks are wrong'
    before = {b for i, _ in c.copies for b in i.pattern_blocks} | {b for s in c.copies[0][0].sounds if s.first != 255 for b in c.copies[0][0].chain(s.first)}  # kept until the save after
    dirty = [b for b in range(242) if b not in used and b not in before and set(c.block(b)) != {255}]
    return 'free blocks not erased: %s' % dirty if dirty and tidy else ''
def others_same(d, *but, rom=ROM):
    a, b = po33chip.Chip(bytes(rom)), po33chip.Chip(bytes(d))
    for i, s in enumerate(a.index.sounds):
        slot = i + 1 if i < 8 else 9 + (i - 8) // 16
        if slot in but: continue
        if b.index.sounds[i] != s or (s.first != 255 and a.pool(s.first) != b.pool(s.first)): return False
    return all(a.pattern(p) == b.pattern(p) for p in range(16))
class Mic:
    """`x` at 46875 a second, -32768 to 32767, from when play() is called. It's heard only through the right settings."""
    def __init__(s, po, noise=20): s.po = po; s.t = None; s.rng = np.random.default_rng(3); s.noise = noise; po.hears = s.frame; s.k = 0; s.n = s.rng.normal(0, noise, 4096)
    def play(s, x, on='mic'): s.x = np.asarray(x, float); s.t = 0; s.on = on
    def frame(s, out):
        s.k += 1; n = s.n[s.k & 4095]; v = 0
        if s.t is not None and s.t < len(s.x): v = s.x[s.t]; s.t += 1
        if s.k % 64 == 1:
            r = s.po.codec.regs; g = lambda a: r.get(a, 0)
            s.mic = g(3) & 1 == 0 and g(8) == 0x90 and g(16) == 0x48 and g(3) & 2 == 0; s.line = g(8) == g(9) == 0x81
        if s.mic: return (v if s.on_('mic') else 0) + n, 25000 * (s.k & 1)       # the right side is nothing but rubbish
        if s.line: return ((v if s.on_('line') else 0) + n, (v if s.on_('line') else 0) - n)
        return 0, 0
    def on_(s, w): return s.t is not None and s.on == w
def twice(x): return scipy.signal.resample_poly(np.asarray(x, float), 2, 1)      # to 46875 a second
def recorded_in(d, slot):
    c = po33chip.Chip(bytes(d)); s = c.index.sounds[slot - 1 if slot < 9 else 8 + 16 * (slot - 9)]
    return None if s.first == 255 else np.array(po33chip.pcm(c.pool(s.first)[:4096 * len(c.index.chain(s.first))]), float)
def likeness(got, want):
    """Where `want` is in `got`, and the noise between them in dB below it. It may have come in half a sample out of step."""
    return max((alike(got, w) for w in (want, twice(want)[1::2])), key=lambda r: r[1])
def alike(got, want):
    k = scipy.signal.correlate(got, want[:len(got)], 'full', 'fft'); at = k.argmax() - len(want[:len(got)]) + 1
    g = got[max(0, at):]; w = want[max(0, -at):]; n = min(len(g), len(w)); g, w = g[:n], w[:n]; a = (g * w).sum() / (w * w).sum()
    return at, 10 * np.log10((a * a * w * w).sum() / ((g - a * w) ** 2).sum()), a
def done(po, k): po.release(k); po.release(RECORD); po.tap(RECORD)  # since 0.12 it's a press of record that stops it
def record(po, slot, ms, keep=200): po.press(RECORD); po.press(slot - 1); po.run(ms); done(po, slot - 1); po.run(keep)
sound = lambda slot, key=1: np.array(po33chip.pcm(chip.pool(SOUNDS[slot-1 if slot < 9 else 8+16*(slot-9)+key-1].first)), float)

if __name__ == '__main__':
    parts = sys.argv[2:] or list('123456')
    if '1' in parts:
        print('1. from the microphone, into an empty slot'); po = fresh(); mic = Mic(po); r = po.report(); print('     ', '; '.join(r[3:10]))
        po.press(RECORD); po.press(5); po.run(300); l = po.lit_during(200); check('waiting: a light flashes', 6 in l, l); check('and nothing\'s written yet', not writes(po)); w = sound(1)[:47000]; mic.play(twice(w)); po.run(700); l = po.lit_during(40); check('recording: the lights show how loud it is', len(l) >= 5, len(l)); po.run(1000); done(po, 5)
        lit = 0
        for i in range(12): lit = max(lit, len(po.lit_during(25)))
        check('all the lights flash when it\'s safe', lit == 16); po.run(4000); d = po.flash.d; g = recorded_in(d, 6); s = po33chip.Chip(bytes(d)).index.sounds[5]; at, db, a = likeness(g[:s.end+1], w); check('it\'s there, and it\'s what was heard', db > 25 and .95 < a < 1.05, '%.2f s, noise %.0f dB down, %.0f ms before it starts, level x%.2f' % (s.end / 23437.5, db, at / 23.4, a))
        check('the chip adds up', not adds_up(d), adds_up(d)); check('every other sound and pattern is untouched', others_same(d, 6)); a = len(po.out); po.tap(4); po.run(500); x = left(po, a); y = twice(po33chip.pcm(po33chip.Chip(bytes(d)).pool(s.first)[:s.end+1])); check('the keys play it', likeness(x.astype(float), y)[1] > 25, 'noise %.0f dB down' % likeness(x.astype(float), y)[1]); po.stop(); po.run(1100); r = po.report(); print('     ', '; '.join(r[3:10])); check('never late', r[7] == 'LATE 0 RESTARTS 0' and 'CUT' not in r[9]); health(po, 'so far')
        n = len(po.flash.log); record(po, 7, 700); check('nothing to hear: nothing recorded, nothing written', len(po.flash.log) == n and po33chip.Chip(bytes(po.flash.d)).index.sounds[6].first == 255)
        q = fresh(bytes(d)); check('still there after power off and on', '6' in q.report()[3], q.report()[3])
        print('   from line in'); po.line_in = 1; po.run(800); po.press(RECORD); po.press(6); po.run(200); mic.play(twice(w), 'line'); po.run(900); done(po, 6); po.run(4500); g = recorded_in(po.flash.d, 7); check('both sides of it, mixed', g is not None and likeness(g[:18000], w[:30000])[1] > 25, '%.0f dB' % likeness(g[:18000], w[:30000])[1]); check('the chip adds up', not adds_up(po.flash.d), adds_up(po.flash.d)); check('others untouched', others_same(po.flash.d, 6, 7)); health(po, 'last'); ok.append(not po.bad and not po.flash.bad)
    if '2' in parts:
        print('2. deleting, then a drum kit'); po = fresh(); mic = Mic(po); po.run(800); room = float(po.report()[5].split()[-1][:-1]); po.select(9)
        po.press(RECORD); po.press(SOUND); po.release(SOUND, RECORD); po.run(4500); r = po.report(); check('record + sound: slot 9 is gone, and there\'s more room', '9' not in r[3] and float(r[5].split()[-1][:-1]) > room + 7, '%s s to %s; %s' % (room, r[5], r[3])); d = po.flash.d; check('the chip adds up', not adds_up(d), adds_up(d)); check('others untouched', others_same(d, 9)); start = len(po.flash.log)
        w = sound(9)[:164801]; po.press(RECORD); po.press(8); po.run(150); mic.play(twice(w)); po.run(7150); done(po, 8); po.run(4500); d = po.flash.d; c = po33chip.Chip(bytes(d)); s = c.index.sounds[8:24]; at, db, a = likeness(recorded_in(d, 9), w)
        stock = [x.start for x in SOUNDS[8:24]][1:]; mine = [x.start - at for x in s]; found = sum(min(abs(m - t) for m in mine) < 900 for t in stock)
        check('stock\'s own drum recording, played in: the same cuts', found >= 12, '%d of 15 within 38 ms' % found); check('slices follow on from each other, to the end', all(s[i].start == s[i-1].end + 1 for i in range(1, 16)) and s[0].start == 0 and all(x.first == s[0].first for x in s)); check('the chip adds up', not adds_up(d), adds_up(d)); check('others untouched', others_same(d, 9)); r = po.report(); print('     ', '; '.join(r[3:10])); health(po, 'last'); ok.append(not po.bad and not po.flash.bad)
        old = {b for x in SOUNDS[8:24] if x.first != 255 for b in chip.index.chain(x.first)}; again = old & set(c.index.chain(s[0].first)); d = bytearray(ROM); bad = []
        for i, w in enumerate(po.flash.log):
            apply_write(d, *w)
            if i >= start and i % 9 == 0 and not others_same(d, 9): bad.append(i)
        check('it needed some of what was deleted, and the power could have gone at any time', len(again) > 5 and not bad, '%d blocks%s' % (len(again), bad[:4] or ''))
        po.select(1); po.press(SOUND); po.press(WRITE); po.tap(4); po.release(WRITE); po.release(SOUND); po.run(4000); po.press(RECORD); po.press(0); po.run(150); mic.play(twice(sound(3)[:9000])); po.run(400); done(po, 0); po.run(6000); po.tap(BPM); po.run(5000); c = po33chip.Chip(bytes(po.flash.d)); check('recording over a sound that\'s been copied leaves the copy', c.pool(c.index.sounds[4].first) == chip.pool(SOUNDS[0].first) and c.index.sounds[4] == SOUNDS[0] != c.index.sounds[0] and not adds_up(po.flash.d), adds_up(po.flash.d))
        po.select(9); po.press(RECORD); po.press(11); po.run(150); mic.play(8000 * np.sin(np.arange(40000) * .06)); po.run(700); done(po, 11); po.run(1500); s = po33chip.Chip(bytes(po.flash.d)).index.sounds[8+48:24+48]; n = [x.end - x.start + 1 for x in s]; check('a sound with no hits in it: sixteen parts', len([x for x in s if x.first != 255]) == 16 and max(n) <= 2.1 * min(n), n)
    if '3' in parts:
        print('3. until it\'s full'); po = fresh(); mic = Mic(po); room = float(po.report()[5].split()[-1][:-1]); po.press(RECORD); po.press(6); po.run(150); mic.play(9000 * np.sin(np.arange(46875 * 9) * .05)); po.run(1000 * room + 400); check('it stops by itself, and light 4 flashes', set(po.lit_during(300)) == {4}); done(po, 6); po.run(2500); d = po.flash.d; s = po33chip.Chip(bytes(d)).index.sounds[6]
        check('what was recorded is kept', abs(s.end / 23437.5 - room) < .2, '%.2f s, %.1f promised' % (s.end / 23437.5, room)); check('the chip adds up', not adds_up(d), adds_up(d)); check('others untouched', others_same(d, 7)); r = po.report(); check('no room left', r[5].endswith(' 0.0S'), r[5]); n = len(po.flash.log); record(po, 8, 200); check('another try: light 4, and nothing written', set(po.lit_during(300)) == {4} and len(po.flash.log) == n); po.run(2500)
        for i in range(3):
            choose(po, 2 + i); po.press(WRITE); po.press(PATTERN); po.tap(5 + i); po.release(PATTERN); po.release(WRITE); choose(po, 9); po.press(WRITE); po.press(PATTERN); po.tap(9 + i); po.release(PATTERN); po.release(WRITE); po.run(3000)
        r = po.report(); d = po.flash.d; check('patterns can still be saved', 'ALL SAVED' in r[14] and cells(d, 11) == cells(ROM, 8) != {} and not adds_up(d), '%s; %s' % (r[14], adds_up(d))); health(po, 'last'); ok.append(not po.bad and not po.flash.bad)
    if '4' in parts:
        print('4. over an old sound, on a slow chip that\'s full of old data, while patterns were waiting to be saved'); d = bytearray(ROM); used = {b for s in SOUNDS if s.first != 255 for b in chip.index.chain(s.first)} | set(chip.index.pattern_blocks)
        for b in range(242):
            if b not in used: d[b*4096:b*4096+4096] = bytes(4096)
        po = fresh(bytes(d)); mic = Mic(po); po.tap(BPM); po.run(1550); po.press(RECORD); po.press(0); po.run(150); w = sound(3)[:50000]; mic.play(twice(w)); po.run(1900); done(po, 0); po.run(4500); d = po.flash.d; at, db, a = likeness(recorded_in(d, 1)[:40000], w); r = po.report()
        check('all of it, with no gaps', db > 25 and 'CUT' not in r[9], '%.0f dB; %s' % (db, r[9])); check('the tempo was saved too', po33chip.Chip(bytes(d)).index.tempo == 120); check('the chip adds up', not adds_up(d, tidy=False), adds_up(d, tidy=False)); po.tap(BPM); po.run(6000); d = po.flash.d; check('slot 1\'s old recording is erased after the next save', all(set(d[b*4096:b*4096+4096]) <= {255} or b in po33chip.Chip(bytes(d)).index.chain(po33chip.Chip(bytes(d)).index.sounds[0].first) or b in po33chip.Chip(bytes(d)).copies[0][0].pattern_blocks for b in chip.index.chain(SOUNDS[0].first))); check('others untouched', others_same(d, 1)); health(po, 'last'); ok.append(not po.bad and not po.flash.bad)
        po = fresh(stuck=True); mic = Mic(po); po.press(RECORD); po.press(5); po.run(150); mic.play(twice(w)); po.run(500); check('a chip that stays protected: light 3', set(po.lit_during(300)) == {3}); done(po, 5); po.run(500); check('nothing changed, and it still plays', po.flash.d == ROM); a = len(po.out); po.select(1); po.tap(4); po.run(200); check('', left(po, a).any() and not po.bad, po.bad or '')
    if '5' in parts:
        print('5. the power going, all through a recording over slot 5\'s neighbour, slot 3'); po = fresh(); mic = Mic(po); po.tap(BPM); po.press(RECORD); po.press(2); po.run(150); mic.play(twice(sound(1)[:9000])); po.run(420); done(po, 2); po.run(3500); log = po.flash.log; new = po33chip.Chip(bytes(po.flash.d)); outcomes = {}; fails = []; picks = sorted(set(list(range(0, len(log), 5)) + list(range(len(log) - 24, len(log))) + [i for i, w in enumerate(log) if w[0] == 0x20]))
        for i in picks:
            d = bytearray(ROM)
            for w in log[:i]: apply_write(d, *w)
            apply_write(d, *log[i], part=.5); q = PO(Flash(d)); q.run(300); c = po33chip.Chip(bytes(d)); b = q.uc.mem_read(SYM['store'] + 8, 1)[0]; ix = po33chip.Index(c.block(b)); s = ix.sounds[2]; which = 'old' if s == SOUNDS[2] else 'new' if s == new.index.sounds[2] else 'MIXED'; outcomes[which] = outcomes.get(which, 0) + 1
            pool = lambda first: b''.join(c.block(x) for x in ix.chain(first)); same = all(pool(o.first) == chip.pool(o.first) for n, o in enumerate(ix.sounds) if o.first != 255 and n != 2) and (pool(s.first) == (chip if which == 'old' else new).pool(s.first))
            if which == 'MIXED' or not same or q.flash.log: fails.append((i, which, same))
        check('always the old sound or the new one, whole, and the others whole', not fails, '%d of %d writes tried, %s%s' % (len(picks), len(log), outcomes, fails[:4] or ''))
        bad = []
        for i in range(3, len(log), max(1, len(log) // 6)):
            d = bytearray(ROM)
            for w in log[:i]: apply_write(d, *w)
            apply_write(d, *log[i], part=.5); q = fresh(bytes(d)); m = Mic(q); q.press(RECORD); q.press(6); q.run(150); m.play(twice(sound(1)[:9000])); q.run(420); done(q, 6); q.run(2500); e = adds_up(q.flash.d, tidy=False)
            if e or not others_same(q.flash.d, 3, 7): bad.append((i, e))
        check('and recording works again afterwards', not bad, bad or '')
    if '6' in parts:
        print('6. let go at once, again and again, and with a pattern playing'); po = fresh(); mic = Mic(po, noise=300); po.tap(PLAY); po.run(300); n = 0
        for i in range(6): mic.play(9000 * np.sin(np.arange(9000) * .05)); record(po, 6 + i % 2, 40 + 35 * i, 60)
        po.run(3500); d = po.flash.d; check('the chip adds up', not adds_up(d), adds_up(d)); check('others untouched', others_same(d, 6, 7)); a = len(po.out); po.tap(PLAY); po.run(3000); x = left(po, a); c = against(x, model(chip, steps_of(chip, [8, 8], 80), len(x) + 3000)); check('patterns play as before', c[1] <= 32, c[2]); po.tap(PLAY); po.run(1200); r = po.report(); check('nothing late', r[7] == 'LATE 0 RESTARTS 0' and r[8] == 'GAPS 0 TARDY 0', '%s; %s; %s' % (r[7], r[8], r[9])); health(po, 'last'); ok.append(not po.bad and not po.flash.bad)
    print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
