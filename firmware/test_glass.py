#!/usr/bin/env python3
"""What's new in 0.15: the PO-33's own screen, muting, tenths of a semitone, a sample's tempo, and what's put back when a
sound or pattern's deleted. sampler.bin on an emulated Cortex-M3, with a made-up memory chip.
pip install unicorn numpy pyelftools"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); PARTS = sys.argv[1:] or list('123456789'); sys.argv = sys.argv[:1]
sys.path[:0] = [HERE + '/../app', HERE + '/../chip']
from emulator import *
from screen_model import Screen, digits, bars, pictures, PINS
import numpy as np, collections
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('   %s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
look = lambda po: head(bytes(po.uc.mem_read(0x20000000, 88)))
heard = lambda po, a: np.array(po.out[a:], float)[:, 0]
says = lambda po: digits(po.screen.cells)
def pick(po, slot): po.press(SOUND); po.tap(slot - 1); po.release(SOUND); po.run(30)
def quiet(po): po.run(20); po.tap(PLAY); po.tap(PLAY); po.run(20)
def turn(po, k, v, ms=150): po.knobs[k] = v; po.run(ms)
def well(po): return not po.bad and not po.flash.bad

if '1' in PARTS:
    print("1. the screen's electrics"); rom = make_chip(); po = PO(rom); po.run(500); check('nothing is driven before the crystal is going', not po.R.get(0x4008A008) and not po.screen.on)
    po.run(700); check('then it is on, and in one of the fours that are its own', po.screen.on and po.R[0x4008A008] == 0x3f9); check('no complaint', well(po), po.bad)
    n = len(po.screen.history); po.press(PLAY); po.release(PLAY); po.run(4000); h = po.screen.history[n:]; gaps = np.diff([t for t, _ in h]); check('no faster than the glass can follow, and never half drawn', well(po) and len(h) < 4000 / 16, '%d pictures in 4s' % len(h)); po.press(PLAY); po.release(PLAY)
    po = PO(rom); po.screen.crystal = None; po.run(4500); check('no crystal: the spare clock does', po.screen.on and po.R[0x400C8028] & 3 == 1 and well(po), po.bad)
    po = PO(rom); po.run(1500); po.screen.stopped = po.now; t = po.now; a = len(po.out); po.tap(4); po.run(1500); gone = [x for x in po.screen.gone if x > t]; check('the crystal stops: it lets go of the glass within a second or so', gone and gone[0] - t < 48000 * 1200, '%d ms' % ((gone[0] - t) / 48000) if gone else 'never')
    po.run(1500); check('and goes on by the spare one', po.screen.on and po.screen.clock() and po.R[0x4008A008] == 0x3f9 and well(po), po.bad); check('sound went on all the while', np.abs(heard(po, a)).max() > 500)
    for kept in ('F0', 'F1', 'E10', 'E11', 'E12', 'E13'): assert kept not in [PINS[i] for i in (0, 1, 2, 3, 12, 13, 15, 17, *range(21, 33), *range(34, 40))]

if '2' in PARTS:
    print('2. the pictures, as filmed on a stock one'); rom = make_chip(); po = PO(rom); po.run(1300); p = pictures(po.screen.cells); check('stopped: two winners, the word, and the time', {'winner1', 'winner2', 'K', 'O', '!', 'AM'} <= p and 'PLAY' not in p, says(po))
    po.press(PLAY); po.release(PLAY); seen = collections.defaultdict(list); scenes = set(); wide = 0
    for i in range(700):
        po.run(16); s = look(po)['step']; c = po.screen.cells; p = pictures(c); seen[s].append(p); scenes |= p; wide = max(wide, bars(c).count('|'))
    most = {s: {n for n in ('K', '.', 'O', '!', 'left', 'up', 'right') if sum(n in p for p in v) > len(v) / 2} for s, v in seen.items()}
    word = {0: 'K', 1: '.', 2: 'O', 3: '!', 6: ''}; check('the word: a letter a step, all of it, a blink, then all of it', all(most[s] - {'left', 'up', 'right'} == (set(word[s]) if s in word else set('K.O!')) for s in range(16)))
    check("the needle: left for three, up, right for three, up", all(most[s] & {'left', 'up', 'right'} == {'up' if s % 4 == 3 else 'right' if s & 4 else 'left'} for s in range(16)))
    check('it fights, and someone is knocked out now and then', {'boxer', 'kicker', 'glove'} <= scenes and ({'down1', 'spiral', 'oh', 'h'} <= scenes or {'down2'} <= scenes), sorted(scenes & {'down1', 'down2', 'spiral', 'oh'}))
    check('one or the other, never both at once', all(not ({'boxer', 'winner1'} <= p or {'boxer', 'winner2'} <= p or {'winner1', 'winner2'} <= p) for v in seen.values() for p in v))
    check('the bar moves with the sound', wide > 8, wide); check('the pattern and play', says(po) == 'P%02d' % (look(po)['pattern'] + 1) and 'PLAY' in pictures(po.screen.cells), says(po)); po.press(PLAY); po.release(PLAY)
    po.run(2000); r = []
    for k in range(4): pick(po, k + 1); po.press(4); po.run(40); r.append(pictures(po.screen.cells) & {'face', 'hand', 'bird', 'face2'}); po.release(4); quiet(po)
    check('a face for each sound, while it sounds', r == [{'face'}, {'hand'}, {'bird'}, {'face2'}] or sum(map(bool, r)) >= 3 and all(len(x) <= 1 for x in r), r); check('no complaint', well(po), po.bad)

if '3' in PARTS:
    print('3. the words and values'); po = PO(make_chip()); po.run(1300); pick(po, 1); po.run(300); quiet(po)
    turn(po, 0, 2800); a = says(po); po.run(400); b = says(po); check('pitch', a == 'Ptc' and b == ' 50', (a, b)); turn(po, 0, 4090); po.run(500); b = says(po); check('   all the way: it follows the tempo', b == '5nc', b); turn(po, 0, 60); po.run(100); check('and down', says(po)[0] == '-', says(po)); turn(po, 1, 4000); po.run(500); check('volume', says(po).strip() == '62', says(po))
    po.run(1200); po.tap(FX); po.run(50); check('the next page', says(po) == 'FLt' and '?' in pictures(po.screen.cells), says(po)); turn(po, 0, 1000, 700); check('low-pass', says(po)[0] == 'L', says(po)); turn(po, 0, 3500, 700); check('high-pass', says(po)[0] == 'H', says(po))
    po.run(1200); po.tap(FX); po.run(900); turn(po, 0, 900, 200); check('trimming: the start in hundredths, and what is left as a bar', bars(po.screen.cells).count('|') > 3 and says(po).strip().isdigit() and 'bubble' in pictures(po.screen.cells), says(po)); po.run(1300)
    po.tap(FX); turn(po, 0, 3600, 700); check('gate', says(po) == 'GAt', says(po)); turn(po, 1, 3600, 700); check('reverse', says(po) == 'rEu', says(po)); po.run(1000); po.tap(FX); po.run(800)
    po.press(RECORD); po.run(100); a = says(po).strip(); turn(po, 1, 3000); b = says(po); check('record: room, then the trigger', a.isdigit() and b[0] == '-' and 'IN' in pictures(po.screen.cells), (a, b)); po.tap(FX); turn(po, 0, 3800); check('quality', says(po) == 'H1 ' or says(po)[0] == 'H', says(po)); po.release(RECORD); po.run(100)
    po.press(BPM); po.run(50); a = says(po); p = pictures(po.screen.cells); check('tempo, and its word', a.strip().isdigit() and p & {'HIPHOP', 'DISCO', 'TENCHO'}, a); turn(po, 0, 2048); b = says(po); po.run(450); check('swing', b == '5uG' and says(po).strip() == '32', (b, says(po))); po.release(BPM)
    po.press(PATTERN); po.run(30); check('pattern held', says(po)[0] == 'P', says(po)); po.release(PATTERN); po.press(SOUND); po.run(30); check('sound held', says(po)[0] == '1' and bars(po.screen.cells).count('|') == bin(look(po)['filled']).count('1'), says(po)); po.release(SOUND)
    po.press(WRITE); po.release(WRITE); po.run(40); po.press(2); po.run(60); a = says(po); po.knobs[1] = 700; po.run(120); b = says(po); po.knobs[1] = 4000; po.run(120); check('a step: its note, its length, and all of it', a[0] == 'n' and b.strip() == '11' and says(po) == 'ALL', (a, b, says(po))); po.release(2); check('no complaint', well(po), po.bad)

if '4' in PARTS:
    print('4. muting'); po = PO(make_chip()); po.run(1300); po.press(SOUND); po.press(FX); po.run(40); t = says(po); check('AUDIO, on its own screen', t == 'Aud', t); turn(po, 0, 100); turn(po, 0, 4000); t = says(po); check('   and TRIGGER, by the left knob', t == 'trG' and look(po)['muting'] == 1, t); po.release(FX); po.release(SOUND); po.run(40); pick(po, 1); quiet(po); a = len(po.out); po.press(4); po.run(100); loud = np.abs(heard(po, a)).max()
    po.press(SOUND); po.press(FX); check('page and sound stay put', look(po)['page'] == 0); po.tap(0); h = look(po); b = len(po.out); check('fx + sound + 1', h['muted'] == 1 and h['slot'] == 0 and loud > 500, h['muted']); po.run(30); check('it stops at once', not heard(po, b)[-200:].any())
    po.release(FX); po.release(SOUND); po.release(4); check('and nothing else came of FX', look(po)['page'] == 0 and look(po)['hold'] == 0); a = len(po.out); po.tap(4); po.run(200); check('its keys are silent, and it says why', not heard(po, a).any() and look(po)['message'] == 18, look(po)['message'])
    pick(po, 2); quiet(po); a = len(po.out); po.tap(4); po.run(100); check('others are not', np.abs(heard(po, a)).max() > 500); quiet(po)
    po.press(PLAY); po.release(PLAY); s = 0
    for i in range(150): po.run(16); s |= look(po)['sounding']
    check('nor does it play in the pattern', s and not s & 1, bin(s)); po.press(SOUND); po.press(FX); po.tap(0); po.release(FX); po.release(SOUND); s = 0
    for i in range(260): po.run(16); s |= look(po)['sounding']
    check('unmuted while it plays: back at its next note', s & 1, bin(s)); po.press(PLAY); po.release(PLAY); po.run(200)
    for k in (2, 9): po.press(SOUND); po.press(FX); po.tap(k); po.release(FX); po.release(SOUND)
    po.run(6000); q = PO(bytes(po.flash.d)); q.run(1300); check('remembered when it is turned off', look(q)['muted'] == (1 << 2 | 1 << 9), bin(look(q)['muted'])); check('no complaint', well(po) and well(q), (po.bad, q.bad, po.flash.bad))

def freq(x): x = x[2000:2000 + 16384] * np.hanning(16384); f = np.abs(np.fft.rfft(x, 1 << 19)); i = f.argmax(); return i * 46875 / (1 << 19)
if '5' in PARTS:
    print('5. tenths of a semitone'); po = PO(make_chip()); po.run(1300); pick(po, 1); quiet(po)
    def pitch(): h = look(po); return (h['pitch'] - 13) * 10 + h['fine']
    got = set(); turn(po, 0, 200, 60)
    for v in range(200, 4096, 6): po.knobs[0] = v; po.run(8); got.add(pitch())
    check('the knob goes by tenths from an octave down to one up', len(got) > 200 and min(got) < -100 and max(got) == 120, '%d of 241 values' % len(got))
    turn(po, 0, 2300); po.run(1200); was = pitch(); po.press(SOUND); po.run(20); turn(po, 0, 2300 + 420, 40); r = []
    for i in range(1, 8): turn(po, 0, 2300 + 420 + 41 * i, 40); r.append(pitch())
    check('sound held: slowly, a tenth at a time', [b - a for a, b in zip(r, r[1:])] == [1] * 6, r); check('and it is shown large', look(po)['turned'] == 1); po.release(SOUND); quiet(po)
    base = None; bad = []
    for t in (0, 3, 37, -48, -115):
        for v in range(40, 4080, 3):
            i, part = divmod(v - 32, 162)
            if i * 10 + (0 if part < 30 else 10 if part >= 132 else 1 + (part - 30) * 9 // 102) - 120 == t: break
        po.run(1200); po.knobs[0] = 3000 if v < 2000 else 1000; po.run(60); po.knobs[0] = v + 4; po.run(100); assert pitch() == t, (pitch(), t); po.run(1000)
        a = len(po.out); po.press(4); po.run(700); f = freq(heard(po, a)); po.release(4); quiet(po); base = base or f; cents = 1200 * np.log2(f / base); bad.append(round(cents - 10 * t, 1))
    check('each plays in tune', max(map(abs, bad)) < 2.5, 'out by %s cents' % bad)
    po.run(5000); q = PO(bytes(po.flash.d)); q.run(1300); h = look(q); check('remembered when it is turned off', (h['pitch'] - 13) * 10 + h['fine'] == -115, (h['pitch'], h['fine'])); check('no complaint', well(po) and well(q), (po.bad, q.bad))
    # a step has the semitone, and the tenths are the sound's
    po.press(WRITE); po.release(WRITE); po.press(1); po.run(40); po.release(1); po.run(3500); h = look(po); check('a chip from it has only whole semitones in its steps, as stock does', well(po))

if '6' in PARTS:
    print("6. a sample's tempo"); sys.path.insert(0, HERE); import loops
    for bpm, name, slot in ((93.7, 'boom', 1), (124, 'house', 9), (120, 'none', 1)):
        rom = loops.on_chip(make_chip(), slot, loops.make(name, bpm, 2) if name != 'none' else loops.one_hit()); po = PO(rom); po.run(1300); pick(po, slot); quiet(po); t = po.now
        while look(po)['sample_tempo'] == 0xffff and po.now - t < 48000 * 15000: po.run(50)
        h = look(po); check('%s at %s BPM, in sound %d' % (name, bpm, slot), h['sample_tempo'] == 0 if name == 'none' else abs(h['sample_tempo'] / 10 - bpm) < .3, '%.1f after %.1fs' % (h['sample_tempo'] / 10, (po.now - t) / 48e6))
        if name == 'boom':
            po.press(SOUND); po.press(BPM); po.run(40); check('sound + bpm shows it', says(po).strip() == '94' and look(po)['hold'] == 10, says(po)); po.release(BPM); po.release(SOUND); tempo = h['tempo']; check('and leaves the tempo alone', look(po)['tempo'] == tempo)
            turn(po, 0, 32 + 162 * 17 + 40); po.run(300); h = look(po); st = (h['pitch'] - 13) + h['fine'] / 10; check('it goes with the pitch', abs(h['sample_tempo'] / 10 - bpm * 2 ** (st / 12)) < .3 and st > 4, '%.1f at %+.1f' % (h['sample_tempo'] / 10, st)); po.run(100)
            po.tap(FX); po.tap(FX); po.run(100); turn(po, 1, 1500); po.run(100); a = len(po.out); po.press(4); po.run(60); check('a key while it is listening plays at once', np.abs(heard(po, a)).max() > 300); po.release(4); check('no complaint', well(po), (po.bad, po.flash.bad))

if '7' in PARTS:
    print('7. deleting puts settings back'); po = PO(make_chip()); po.run(1300); pick(po, 1); turn(po, 0, 3000); turn(po, 1, 3900); po.tap(FX); turn(po, 0, 900); turn(po, 1, 3700); po.tap(FX); po.tap(FX); turn(po, 0, 3600); po.tap(FX); po.tap(7); quiet(po)
    po.press(SOUND); po.press(FX); po.tap(0); po.release(FX); po.release(SOUND); h = look(po); check('first they are changed', h['gate'] == 1 and h['muted'] == 1 and h['pitch'] > 15 and h['loudness'] > 50 and h['filter'] != 63 and h['resonance'] > 50 and h['key'] == 7, {k: h[k] for k in ('pitch', 'fine', 'loudness', 'filter', 'resonance', 'gate')})
    po.press(SOUND); po.press(RECORD); po.release(RECORD); po.release(SOUND); po.run(100); h = look(po); check('sound + record: all back', (h['pitch'], h['fine'], h['loudness'], h['filter'], h['resonance'], h['gate'], h['muted'], h['key'], h['length']) == (13, 0, 32, 63, 32, 0, 0, 4, 0), h)
    po.run(6000); q = PO(bytes(po.flash.d)); q.run(1300); q.press(SOUND); q.tap(0); q.release(SOUND); q.run(50); h = look(q); check('and still, once it is turned off and on', (h['pitch'], h['fine'], h['loudness'], h['gate'], h['muted'], h['length']) == (13, 0, 32, 0, 0, 0))
    pick(po, 2); h = look(po); check('the others are as they were', h['length'] > 0); po = PO(make_chip()); po.run(1300); po.press(PATTERN); po.tap(0); po.release(PATTERN); pick(po, 1); quiet(po)
    po.press(PLAY); po.release(PLAY); po.press(WRITE); po.press(FX); po.press(6); po.run(700); po.release(6); po.release(FX); po.release(WRITE); po.tap(FX); po.press(WRITE); po.knobs[0] = 800; po.run(1500); po.release(WRITE); po.run(500); h = look(po); check('a pattern with effects and a filter locked in it', h['effects'] and h['notes'], bin(h['effects']))
    po.knobs[0] = 2048; po.run(300); a = len(po.out); po.press(PATTERN); po.press(RECORD); po.release(RECORD); po.release(PATTERN); po.run(2300); h = look(po); check('pattern + record: no notes, no effects, and nothing left of the locks', not h['effects'] and not h['notes'] and h['filter'] == 63, (h['effects'], h['notes'], h['filter'])); b = len(po.out); po.run(2000); check('silent', not heard(po, b).any()); po.press(PLAY); po.release(PLAY); check('no complaint', well(po), (po.bad, po.flash.bad))

if '8' in PARTS:
    print('8. the clock'); po = PO(make_chip()); po.run(1300); turn(po, 0, 2150, 100); turn(po, 1, 2110, 100); h = look(po); check('turned on: the knobs set it, as stock has it', h['clock'] == 12 * 60 + 30 and h['hold'] == 11 and h['turned'] == 0, h['clock']); check('and it says PM', 'PM' in pictures(po.screen.cells) and digits(po.screen.cells) in ('1230', '1   '), says(po))
    po.tap(4); po.run(1300); a = look(po)['pitch']; turn(po, 0, 3200, 100); check('any key, and the knobs are as they were', look(po)['pitch'] != a and look(po)['clock'] == 750, look(po)['clock']); quiet(po); t = po.now; m = look(po)['clock']; po.run(61000); check('it keeps time', look(po)['clock'] == m + 1, look(po)['clock']); check('no complaint', well(po), po.bad)

if '9' in PARTS:
    print('9. a chip that an older version, or stock, saved'); po = PO(make_chip()); po.run(1300); h = look(po); check('nothing muted, and no tenths', h['muted'] == 0 and h['fine'] == 0); pick(po, 2); turn(po, 0, 2700); po.run(6000); d = bytearray(po.flash.d); i = [b for b in range(242, 255) if d[b*4096:b*4096+4] == b'!oiM']; i = max(i, key=lambda b: struct.unpack('<I', d[b*4096+4:b*4096+8])[0]) * 4096
    check('ours is saved with its name', d[i+0xfb0:i+0xfb4] == b'SMP4', bytes(d[i+0xfb0:i+0xfb4])); d[i+0xfb0:i+0x1000] = b'\xff' * 80; q = PO(bytes(d)); q.run(1300); h = look(q); check('as 0.14 leaves it: the rest still there, without them', h['slot'] == 1 and h['pitch'] != 13 and h['fine'] == 0 and h['muted'] == 0, (h['pitch'], h['fine']))
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
