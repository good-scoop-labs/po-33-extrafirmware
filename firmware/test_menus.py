#!/usr/bin/env python3
"""Everything new in 0.17: scales, the BPM menu, when patterns change, and copies cut where the hits are. sampler.bin on an emulated Cortex-M3 and made-up
memory chips; what's played is told from the sound that comes out. pip install unicorn numpy pyelftools. PARTS=3 runs only part 3"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); PARTS = os.environ.get('PARTS', '12345'); sys.path.insert(0, HERE)
source = open(HERE + '/test_sounds.py').read(); exec(source[:source.index("print('1. copying')")])      # Index, look, pick, rom
import loops
RATE = 46875
def turn(po, i, v):
    """Turns a knob there from somewhere else, since nothing happens till it's moved"""
    po.knobs[i] = 700 if v > 2000 else 3300; po.run(60); po.knobs[i] = v; po.run(80)
def clean(po): r = po.report(); return r[7] == 'LATE 0 RESTARTS 0' and r[8] == 'GAPS 0 TARDY 0' and not po.bad and not po.flash.bad
def pitch(x): f = abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 18)); f[:200] = 0; return np.argmax(f) * RATE / (1 << 18)
def heard(po, a): return np.array(po.out[a:], dtype=float)[:, 0]
def tone(hz, long, decay=1e9): t = np.arange(long); return .7 * np.sin(2 * np.pi * hz / 23437.5 * t) * np.exp(-t / decay) * np.minimum(1, np.minimum(t, long - t) / 40)
def dial(po, i, get, want):
    """Turns a knob as someone would till it says what they want: these go on from what it was, not from where the knob is, and if the knob comes to its end, back and round again"""
    for _ in range(300):
        is_ = get(look(po))
        if is_ == want: return True
        v = po.knobs[i] + (60 if want > is_ else -60)
        if not 0 <= v <= 4095:
            for _ in range(10): po.knobs[i] += -160 if v > 0 else 160; po.run(16)
            continue
        po.knobs[i] = v; po.run(16)
    return False
def about(po, on=1): (po.press if on else po.release)(SOUND); (po.press if on else po.release)(BPM); po.run(40)
def scale(po, which): about(po); dial(po, 0, lambda h: h['scale'], which); h = look(po); about(po, 0); return h
MAJOR = [0, 2, 4, 5, 7, 9, 11]; TABLES = [[-12, -10, -9, -7, -5, -4, -2, -1, 0, 2, 3, 5, 7, 8, 10, 11]] + [[12 * (d // len(s)) + s[d % len(s)] for d in range(-8, 8)] for s in (MAJOR, [0, 3, 5, 7, 10], [0, 2, 4, 7, 9], list(range(12)))]
UP = [12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3]      # the keys from the lowest up
def fresh(rom, slot, x):
    """on_chip leaves what was there in use by nothing, which it isn't on a real one"""
    d = bytearray(loops.on_chip(rom, slot, x)); i = Index(d); use = i.used() | set(i.patterns)
    for b in range(242):
        if d[i.block*4096 + 8 + b] == 0xfe and b not in use: d[i.block*4096 + 8 + b] = d[i.block*4096 + 0x108 + b] = 0xff; d[b*4096:b*4096+4096] = b'\xff' * 4096
    assert Index(d).sane(); return bytes(d)
BASE = 700.0; tones = fresh(fresh(rom, 1, tone(BASE, 24000)), 2, tone(BASE, 24000))

if '1' in PARTS:
    print('1. scales'); po = PO(tones); po.run(1400); pick(po, 1)
    def keys(po):
        got = []
        for k in UP: a = len(po.out); po.press(k); po.run(120); po.release(k); got.append(12 * np.log2(pitch(heard(po, a)[1500:7000]) / BASE)); po.tap(PLAY); po.tap(PLAY); po.run(20)
        return np.array(got)
    x = keys(po); check("to begin with it's stock's", abs(x - TABLES[0]).max() < .12, np.round(x, 1).tolist())
    about(po); h = look(po); check('sound + bpm: the menu', h['hold'] == 10 and h['scale'] == 0); po.release(BPM); po.run(40); check('bpm let go: it stays while sound is held', look(po)['hold'] == 10); po.release(SOUND); po.run(60); check('   and then goes', look(po)['hold'] == 0); check('and the edit page has not changed', look(po)['page'] == 0)
    for n, name in enumerate(('natural minor', 'major', 'minor pentatonic', 'major pentatonic', 'chromatic')):
        h = scale(po, n); x = keys(po); check('%s: all sixteen keys' % name, h['scale'] == n and abs(x - TABLES[n]).max() < .12, np.round(x).astype(int).tolist())
    about(po); turn(po, 1, 3500); h = look(po); check("the other knob does nothing there, and neither changes the sound", (h['pitch'], h['loudness'], h['fine'], h['scale']) == (13, 32, 0, 4)); about(po, 0)
    pick(po, 2); check("it's for that sound only", look(po)['scale'] == 0); scale(po, 1); pick(po, 15); about(po); turn(po, 0, 3900); h = look(po); check('a drum has none: how it is cut instead', h['hold'] == 10 and h['scale'] == 0 and h['chops'] & 31 == 16); about(po, 0); quiet(po, 6000)
    i = Index(po.flash.d); check('saved, and nothing of stock\'s changed', i.sane() and i.sounds == Index(tones).sounds); p2 = PO(bytes(po.flash.d)); p2.run(1400); pick(p2, 1); x = keys(p2); check('there after a restart', abs(x - TABLES[4]).max() < .12 and look(p2)['scale'] == 4); pick(p2, 2); check('   both', look(p2)['scale'] == 1)
    p2.press(RECORD); p2.press(SOUND); p2.release(SOUND); p2.release(RECORD); p2.run(200); check('a deleted sound goes back to the first', look(p2)['scale'] == 0)
    a = len(po.out); pick(po, 1); scale(po, 1); po.press(12); po.run(30); po.release(12); po.run(40); n = len(po.out); scale(po, 2); po.run(60); x = pitch(heard(po, len(po.out) - 2500)); check("a note that's sounding goes with it", abs(12 * np.log2(x / BASE) - TABLES[2][0]) < .3, round(12 * np.log2(x / BASE), 1)); check('all well', clean(po), po.report()[7:10])

# Patterns 1 and 2: a note on every step, each a pitch of its own, and 2's between 1's. So from the sound it's plain what's playing
def patterns():
    d = bytearray(rom); q = d[250*4096+0x5ba:250*4096+0x5be]; short = 2300
    for p in range(3):
        for st in range(16):
            for s in range(16): d[q[p // 5]*4096 + 768*p + 48*st + 3*s:q[p // 5]*4096 + 768*p + 48*st + 3*s + 3] = bytes(3); d[q[3]*4096 + 256*p + 16*st + s] = 0
            if p < 2: d[q[0]*4096 + 768*p + 48*st + 3*p:q[0]*4096 + 768*p + 48*st + 3*p + 3] = (13 | 32 << 6 | 63 << 12 | 32 << 18).to_bytes(3, 'little'); d[q[3]*4096 + 256*p + 16*st + p] = 0xf0 | UP[st]
    d[250*4096+0x539] = 120; d[250*4096+0x5be] = 0; d[250*4096+0x63e] = 1; return fresh(fresh(bytes(d), 1, tone(900, short, 900)), 2, tone(900 * 2 ** (.5 / 12), short, 900))
def told(x, L):
    """Which step of which pattern each step of it is"""
    out = []
    for i in range(int(len(x) // L)):
        y = x[int(i*L) + 60:int(i*L) + 60 + 3600]; f = pitch(y); n = 12 * np.log2(f / 900); p = int(round((n - np.floor(n + .25)) * 2)) & 1; n = round(n - p / 2); out.append((p + 1, TABLES[0].index(n) + 1) if n in TABLES[0] else (0, 0))
    return out
def mode(po, n): po.press(BPM); po.tap(FX); turn(po, 1, (300, 2050, 3800)[n]); h = look(po); po.release(BPM); po.run(1000); return h
def choose(po, *k): po.press(PATTERN); [po.tap(i - 1) for i in k]; po.release(PATTERN)

if '2' in PARTS:
    print('2. the BPM menu'); po = PO(patterns()); po.run(1400); po.press(BPM); po.run(40); h = look(po); check('bpm: the first two', h['hold'] == 3 and h['ways'] & 8 == 0 and h['turned'] == 0); turn(po, 0, 3000); h = look(po); check('left: swing, and that it was that', h['swing'] == 47 and h['turned'] == 7, (h['swing'], h['turned'])); turn(po, 1, 2050); h = look(po); check('right: tempo', h['tempo'] == 150 and h['turned'] == 8, h['tempo']); po.tap(4); h = look(po); check('a number: volume', h['volume'] == 4 and h['turned'] == 11); po.run(1000); check('and then the tempo again', look(po)['turned'] == 0)
    po.tap(FX); h = look(po); check('FX: the second two', h['ways'] & 8 and h['hold'] == 3 and h['page'] == 0); was_ = (h['swing'], h['tempo']); turn(po, 0, 3500); h = look(po); check('left: EVEN', h['ways'] & 1 and h['turned'] == 9); turn(po, 0, 500); check('   and AUTO', not look(po)['ways'] & 1)
    for v, n in ((2050, 1), (3900, 2), (4095, 2), (200, 0), (0, 0)): turn(po, 1, v); h = look(po); check('right at %d: %s' % (v, ('at the end', 'restart', 'in place')[n]), h['ways'] >> 1 & 3 == n and h['turned'] == 10)
    po.knobs[1] = 1365; po.run(100); a = look(po)['ways']; r = [];
    for v in (1300, 1430, 1290, 1425, 1310): po.knobs[1] = v; po.run(60); r.append(look(po)['ways'] >> 1 & 3)
    check("where two meet it doesn't flicker", len(set(r)) == 1, r); h = look(po); check('swing and tempo left alone', (h['swing'], h['tempo']) == was_); po.tap(FX); check('FX again: the first two', not look(po)['ways'] & 8); po.tap(FX); po.release(BPM); po.run(60); check('and the tempo has not been tapped on', look(po)['tempo'] == was_[1]); po.press(BPM); po.run(40); check('it always begins at the first two', not look(po)['ways'] & 8); po.release(BPM); po.run(60)
    check('a tap with nothing else goes on to the next tempo', look(po)['tempo'] == 80); po.tap(PLAY); po.run(300); po.press(BPM); po.press(FX); po.press(6); po.run(300); h = look(po); check('as it plays, FX and a number there is volume, not an effect', h['effect'] == 255 and h['volume'] == 6); po.release(6); po.release(FX); po.release(BPM); po.tap(PLAY)
    po.press(BPM); po.tap(FX); turn(po, 0, 3500); turn(po, 1, 3800); po.release(BPM); quiet(po, 6000); p2 = PO(bytes(po.flash.d)); p2.run(1400); check('remembered', look(p2)['ways'] == 5, look(p2)['ways']); po.press(RECORD); po.tap(FX); a = look(po)['setup']; turn(po, 1, 3900); check('the record menu has nothing for slices now', look(po)['setup'] == a and a < 128); po.release(RECORD); check('all well', clean(po))

if '3' in PARTS:
    print('3. when patterns change'); L = RATE / 8; c = patterns()
    def go(n, at, *k, steps=30, po=None, before=None):
        po = po or PO(c); po.run(1400); h = mode(po, n)
        if before: before(po)
        a = len(po.out); po.tap(PLAY); first = None; po.run(at * 125 - 20); choose(po, *k); po.run((steps - at) * 125); x = heard(po, a); n0 = np.flatnonzero(abs(x) > 300)[0]; return told(x[n0:], L), po
    P = lambda p, a, b: [(p, s) for s in range(a, b + 1)]
    x, po = go(0, 6, 2); check('at the end: all of 1, then 2', x[:28] == P(1, 1, 16) + P(2, 1, 12), x[:20]); check('   on time', clean(po))
    for at in (5, 6, 7, 12):
        x, po = go(1, at, 2); n = next(i for i, y in enumerate(x) if y[0] == 2); check('restart, chosen in step %d: 2 from step 1, on the next' % at, x[:28] == P(1, 1, n) + (P(2, 1, 16) * 2)[:28 - n] and n in (at, at + 1, at + 2), (n, x[n-1:n+3])); check('   on time', clean(po), po.report()[7:10])
        x, po = go(2, at, 2); n = next(i for i, y in enumerate(x) if y[0] == 2); check('in place, chosen in step %d: 2 goes on from there' % at, x[:28] == P(1, 1, n) + (P(2, 1, 16) * 3)[n:28], (n, x[n-1:n+3])); check('   on time', clean(po), po.report()[7:10])
    x, po = go(1, 5, 1); check('restart with the same one: back to its start', x[:5] == P(1, 1, 5) and x[8:16] == [(1, s) for s in range(x[8][1], x[8][1] + 8)] and x[8][1] < 5, x[:12])
    x, po = go(1, 5, 2, 1, steps=40); n = next(i for i, y in enumerate(x) if y[0] == 2); check('two chosen together: the first at once, the next as it ends', x[n:n+24] == P(2, 1, 16) + P(1, 1, 8), x[n:n+20])
    x, po = go(2, 5, 2, 1, steps=40); n = next(i for i, y in enumerate(x) if y[0] == 2); check('   in place too', x[:34] == P(1, 1, n) + P(2, n + 1, 16) + P(1, 1, 16) + P(2, 1, 2), (n, x[14:20]))
    po = PO(c); po.run(1400); mode(po, 2); choose(po, 2); check('stopped: just chosen', look(po)['pattern'] == 1); po.tap(PLAY); a = len(po.out); po.run(500)
    for k in (1, 2, 1, 2, 1, 2, 1, 2): choose(po, k); po.run(90)
    check('back and forth, quickly: it keeps up', clean(po) and look(po)['pattern'] == 1, po.report()[7:10]); po.tap(PLAY); quiet(po, 5000); check('and nothing was changed on the chip but the chain', Index(po.flash.d).notes(0) == Index(c).notes(0) and Index(po.flash.d).chain == [1])
    # with sync: pulses are two steps apart whatever's chosen
    po = PO(c); po.jack = 1
    def sending(po): po.press(RECORD); po.tap(BPM); po.release(RECORD); po.run(900)
    po.run(100); po.run(1400); mode(po, 1); sending(po); a = len(po.out); po.tap(PLAY)
    for at in (330, 480, 700, 560, 650): po.run(at); choose(po, 2)
    po.run(1000); y = np.array(po.out[a:], float); on = y[:, 0] > 16000; e = np.flatnonzero(on[1:] & ~on[:-1]) + 1; check('sending pulses, and restarted at odd moments: the pulses stay even', len(e) > 12 and abs(np.diff(e) - 2 * L).max() <= 1, np.diff(e).tolist())
    z = y[:, 1]; n0 = np.flatnonzero(abs(z) > 300)[0]; x = told(z[n0:], L); starts = [i for i, s in enumerate(x) if s == (2, 1)]; check('   and it starts again only with one', len(starts) >= 4 and all(s % 2 == 0 for s in starts), starts); check('   on time', clean(po))

if '4' in PARTS:
    print('4. copies cut where the hits are'); drums = loops.make('boom', 100, 2); c = fresh(rom, 1, drums); st = 15 / 100 * 23437.5; row = [sum(r[i % 16] != '.' for r in loops.KINDS['boom'][:2]) for i in range(32)]; hits = [i * st for i in range(32) if row[i]]
    cut = lambda po, slot: [Index(po.flash.d).sounds[drum(slot, n)] for n in range(1, 17)]
    def copy_to(po, *slots):
        for s in slots: po.press(SOUND); po.press(WRITE); po.tap(s - 1); po.release(WRITE); po.release(SOUND); po.run(40)
    def even(s): a, e = s[0][0], s[15][1]; return [(x, y) for x, y, f in s] == [(a + (e - a) * n // 16 + (n > 0), a + (e - a) * (n + 1) // 16) for n in range(16)]
    def ways(po, on): po.press(BPM); po.tap(FX); turn(po, 0, 3500 if on else 500); po.release(BPM); po.run(60)
    def on_hits(s, start=0): starts = [a - start for a, e, f in s[1:]]; return sum(min(abs(a - i * st) for i in range(33)) < 260 for a in starts), sum(min(abs(a - h) for a in [0] + starts) < 260 for h in hits)
    def joined(s, a, e): return s[0][0] == a and s[15][1] == e and all(s[i][1] + 1 == s[i + 1][0] and s[i][1] > s[i][0] for i in range(15))
    n = len(drums) - 1; po = PO(c); po.run(1400); pick(po, 1); copy_to(po, 10); quiet(po, 5000); s = cut(po, 10); a, b = on_hits(s); check('AUTO: every slice starts on a step that has something, and the kicks and snares all start one', a == 15 and b >= len(hits) - 1 and joined(s, 0, n) and not even(s), '%d of 15 on steps, %d of %d drums' % (a, b, len(hits))); check('   saved', Index(po.flash.d).sane() and clean(po))
    whole = s; ways(po, 1); copy_to(po, 11); quiet(po, 5000); check('EVEN: sixteen the same, by stock\'s rule', even(cut(po, 11)) and joined(cut(po, 11), 0, n)); ways(po, 0); copy_to(po, 12, 13); quiet(po, 5000); check('two in a row: both', cut(po, 12) == whole and cut(po, 13) == whole)
    copy_to(po, 14); ways(po, 1); copy_to(po, 14); quiet(po, 5000); check('AUTO and then EVEN over it: EVEN', even(cut(po, 14)))
    po = PO(c); po.run(1400); pick(po, 1); [po.tap(FX) for _ in range(2)]; turn(po, 0, 1000); turn(po, 1, 3300); po.run(100); h = look(po); quiet(po, 3500); a0, e0, _ = Index(po.flash.d).sounds[0]; copy_to(po, 10); quiet(po, 5000); s = cut(po, 10); check('only part of a sound: just that part, cut there', joined(s, a0, e0) and on_hits(s)[0] >= 13 and a0 > 1000, (a0, e0, on_hits(s)))
    for name, g, x in (('HI', 1, np.interp(np.arange(2 * len(drums)) / 2, np.arange(len(drums)), drums)), ('LO', 2, drums[::2])):
        d = bytearray(fresh(rom, 1, x)); q = Index(d).block * 4096 + 0xf20; d[q:q + 4 + 36] = b'SMP2' + struct.pack('<I', g) + bytes(32); po = PO(bytes(d)); po.run(1400); pick(po, 1); h = look(po); copy_to(po, 10); quiet(po, 6000); s = cut(po, 10); k = {1: 2, 2: .5}[g]; a = sum(min(abs(a / k - i * st) for i in range(33)) < 260 for a, e, f in s[1:]); check('a %s recording: the same' % name, h['setup'] >> 4 & 3 == g and a == 15 and joined(s, 0, len(x) - 1), '%d of 15 on steps' % a)
    d = bytearray(c); q = Index(c).block * 4096 + 0xf00; d[q:q + 28] = b'SMP1' + struct.pack('<IIIIII', 1, 0, 0, 0, 0, 0); po = PO(bytes(d)); po.run(1400); pick(po, 1); h = look(po); copy_to(po, 10); quiet(po, 6000); d = po.flash.d; q = Index(d).block * 4096 + 0xf04; back = int.from_bytes(d[q:q + 20], 'little') >> drum(10, 1) & 0xffff; check('a backwards one: cut in the same places, and every slice backwards', h['back'] and cut(po, 10) == whole and back == 0xffff, hex(back))
    po = PO(c); po.run(1400); pick(po, 1); po.tap(PLAY); po.run(300); t = po.now; copy_to(po, 10); y = bytes(1)
    while look(po)['sounding'] >= 0 and (po.now - t) / 48000 < 1200: po.run(50)
    r = po.report(); check('while a pattern plays: nothing misses a beat', clean(po), r[7:10]); po.tap(PLAY); quiet(po, 5000); check('   and it comes out the same', cut(po, 10) == whole)
    po = PO(c); po.run(1400); pick(po, 1); copy_to(po, 10); po.run(5); pick(po, 10); po.press(RECORD); po.press(SOUND); po.release(SOUND); po.release(RECORD); quiet(po, 5000); check('deleted before it was done: it stays deleted', all(f == 255 for a, e, f in cut(po, 10)) and Index(po.flash.d).sane())
    short = fresh(rom, 1, tone(500, 700)); po = PO(short); po.run(1400); pick(po, 1); copy_to(po, 10); quiet(po, 5000); s = cut(po, 10); check('one with hardly anything in it: sixteen all the same', joined(s, 0, 699), s[:3]); pick(po, 9); copy_to(po, 11); quiet(po, 5000); check('a drum to a drum: its slices are as they were', cut(po, 11) == cut(po, 9)); check('all well', clean(po))
if '5' in PARTS:
    print('5. things that meet'); look_ = lambda po: (lambda h: (h['pitch'], h['loudness'], h['filter'], h['resonance']))(look(po))
    po = PO(patterns()); po.run(1400); pick(po, 1); po.tap(FX); po.tap(PLAY); po.run(300); po.press(FX); po.press(10); po.run(200); turn(po, 0, 900); h = look(po); check('a knob under an effect changes the sound, not puts it back', h['pitch'] < 9 and h['effect'] == 10, h['pitch']); po.release(10); po.release(FX); po.run(300); turn(po, 0, 1500); po.press(FX); turn(po, 0, 900); check('FX by itself still puts it back', look(po)['pitch'] == 13); po.release(FX); po.tap(PLAY)
    po = PO(rom); po.run(1400); po.press(FX); po.press(BPM); po.run(40); check('FX and then bpm: the second two as well', look(po)['ways'] & 8); po.release(BPM); po.release(FX); po.run(40); h = look(po); check('   with nothing else changed', h['page'] == 0 and h['tempo'] == look(PO(rom))['tempo'] or h['page'] == 0 and h['tempo'] == 96, (h['page'], h['tempo']))
    po.press(SOUND); po.press(BPM); po.run(40); check('sound + bpm', look(po)['hold'] == 10); po.press(FX); po.run(40); check('   and FX: what is muted', look(po)['hold'] == 15); po.release(FX); po.release(BPM); po.release(SOUND); po.run(40)
    po.press(RECORD); po.tap(WRITE); po.knobs[0] = 0; po.run(150); a = look(po)['input'] & 17; po.knobs[0] = 4095; po.run(150); b = look(po)['input'] & 17; po.knobs[0] = 0; po.run(150); check('the input knob from one end to the other at once', (a, b, look(po)['input'] & 17) == (0, 16, 0), (a, b)); po.release(RECORD)
    for name, keys, jack in (('a backup', (PLAY,), 1), ('one with nothing in line out', (PLAY,), 0), ('one to be loaded', (RECORD,), 0)): # it used to wait for the sound, which it had stopped reading, for ever
        po = PO(loops.on_chip(rom, 1, tone(300, 150000))); po.jack = jack; po.run(1500); pick(po, 1); po.tap(4); po.run(300); po.press(WRITE); po.press(SOUND); po.tap(*keys); po.release(SOUND); po.release(WRITE); po.run(300); h = look(po); ok_ = h['hold'] == 9 if jack or keys[0] == RECORD else h['message'] == 17; po.tap(5); po.run(300); po.tap(5); po.run(200); check('%s asked for as a long sound rings: it stops, and the keys still work' % name, ok_ and look(po)['hold'] == 0, (h['hold'], h['message'], look(po)['hold']))
    from elftools.elf.elffile import ELFFile
    MS = next(x['st_value'] for x in ELFFile(open(HERE + '/sampler.elf', 'rb')).get_section_by_name('.symtab').iter_symbols() if x.name == 'hw_ms')
    def later(po, minutes): po.uc.mem_write(MS, struct.pack('<I', (struct.unpack('<I', po.uc.mem_read(MS, 4))[0] + int(minutes * 60000)) & 0xffffffff)); po.run(1500)
    off = lambda po: look(po)['hold'] == 12
    po = PO(rom); po.run(1400); po.press(RECORD); po.tap(5); po.release(RECORD); po.run(300); later(po, 50); check('waiting for something to record: still, after 50 minutes', look(po)['input'] & 2 and not off(po)); later(po, 11); check('   not after an hour', look(po)['hold'] == 0); po.run(6000); later(po, 5.1); check('   and then it turns itself off', off(po))
    po = PO(rom); po.line_in = 1; po.run(1900); po.press(RECORD); po.tap(BPM); po.tap(BPM); po.release(RECORD); po.run(900); po.tap(PLAY); po.run(3500); later(po, 50); check('waiting for sync pulses that never come: the same', look(po)['playing']); later(po, 11); check('   it stops', not look(po)['playing']); po.run(6000); later(po, 61); check('   and turns itself off', off(po))
    po = PO(rom); po.run(1400); po.press(WRITE); po.press(SOUND); po.tap(RECORD); po.release(SOUND); po.release(WRITE); po.run(300); check('waiting for a backup', look(po)['hold'] == 9); later(po, 5.1); later(po, 5.1); check('   for ten minutes, that nobody sends: it gives up, and everything is as it was', look(po)['hold'] in (0, 12) and Index(po.flash.d).sounds == was.sounds); later(po, 5.1); check('   and turns itself off', off(po)); check('all well', not po.bad)
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
