#!/usr/bin/env python3
"""Mode and direction: gates, sounds that play backwards, and recording how long a key's held. sampler.bin on an
emulated Cortex-M3, with a made-up memory chip. pip install unicorn numpy pyelftools"""
import os, sys
ONLY = sys.argv[1:] or list('123456'); sys.argv = sys.argv[:1]; os.environ['PARTS'] = ''; HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
source = open(HERE + '/test_sounds.py').read(); exec(source[:source.index("print('1. copying')")])      # Index, look
source = open(HERE + '/test_effects.py').read(); exec(source[:source.index('sweep = {0:')])                 # chip, play, pitch, same
heard = lambda po, a: np.array(po.out[a:], float)[:, 0]
OURS = 250 * 4096 + 0xf00
def flags(rom, back=(), gates=()):
    """back: sounds as the index numbers them, 0-7 then 16 for each drum"""
    d = bytearray(rom); b = sum(1 << i for i in back); d[OURS:OURS + 28] = b'SMP1' + b.to_bytes(20, 'little') + sum(1 << s for s in gates).to_bytes(4, 'little'); return bytes(d)
def turned_round(rom):
    """The same chip, but with each sound's audio itself the other way round"""
    d = bytearray(rom); i = Index(rom)
    for a, e, f in set(i.sounds):
        if f != 255: d[f*4096+a:f*4096+e+1] = d[f*4096+a:f*4096+e+1][::-1]                                  # these are all in a row on the chip
    return bytes(d)
def ours(po): b = Index(po.flash.d).block * 4096 + 0xf00; x = po.flash.d[b:b+28]; return bytes(x[:4]), int.from_bytes(x[4:24], 'little'), int.from_bytes(x[24:28], 'little')
def page(po, n):
    for _ in range(n): po.tap(FX)
def cell(po, p, step, slot): i = Index(po.flash.d); q = i.patterns; at = 768*p + 48*step + 3*slot; return i.notes(p)[16*step + slot], po.flash.d[q[at >> 12]*4096 + (at & 4095)] >> 5 & 1
def length(po, p, step, slot): n = cell(po, p, step, slot)[0] >> 4; two = po.flash.d[Index(po.flash.d).block*4096 + 0x700 + 128*p + 8*step + slot//2]; less = 15 - (two & 15 if slot & 1 else two >> 4); return 0 if n == 15 else round(n - (less if less < 10 else 0) / 10, 1)
every = range(136); hold = {0: [(0, 0xf4)]}; hits = {s: [(8, 0x10 | s)] for s in range(16)}; eff = lambda e, *steps: [e if i in steps else 15 for i in range(16)]

if '1' in ONLY:
    print('1. the second screen'); rom0 = make_chip(); po = PO(rom0); po.run(400); page(po, 2); po.run(60); h = look(po); a = h['page']; page(po, 1); po.run(60); h = look(po); check('fx goes on to a fourth page', (a, h['page'], h['gate'], h['back']) == (2, 3, 0, 0))
    po.knobs[0] = 3200; po.run(120); h = look(po); check('left knob, turned right: gate', h['turned'] == 5 and h['gate'] == 1 and h['back'] == 0); po.knobs[1] = 3200; po.run(120); h = look(po); check('right knob, turned right: reverse', h['turned'] == 6 and h['back'] == 1); po.knobs[0] = 900; po.run(120); check('left again: trigger', look(po)['gate'] == 0); po.knobs[0] = 3000; po.run(120)
    po.press(FX); po.knobs[1] = 3700; po.run(120); po.release(FX); check('FX and a knob: forward again', look(po)['back'] == 0 and look(po)['gate'] == 1); po.knobs[1] = 1000; po.run(1200); po.knobs[1] = 3000; po.run(120)
    pick(po, 9); po.tap(4); page(po, 3); po.knobs[1] = 1000; po.run(1200); po.knobs[1] = 3000; po.run(200); h = look(po); check('a drum: just the slice', h['back'] == 1 and h['key'] == 4); po.tap(5); po.run(60); h = look(po); check('   the next is forward, on the same page', h['back'] == 0 and h['page'] == 3); po.run(3500); i = Index(po.flash.d); w = Index(rom0)
    check('saved: sound 1 and slice 5 of 9 backwards, 1 a gate', ours(po) == (b'SMP1', 1 | 1 << 12, 1) and i.sane() and i.count == w.count + 1, ours(po)); o = lambda ix: ix.d[ix.block*4096 + 0x208:ix.block*4096 + 0xf00]; check('   and nothing of stock\'s changed', o(i) == o(w))
    po2 = PO(bytes(po.flash.d)); po2.run(400); check('there after a restart, at the sound it was left on', look(po2)['slot'] == 8); pick(po2, 1); po2.run(60); h = look(po2); check('   and so is sound 1', h['back'] == 1 and h['gate'] == 1); po2.press(SOUND); po2.press(WRITE); po2.tap(2); po2.release(WRITE); po2.run(60); po2.release(SOUND); po2.press(RECORD); po2.press(SOUND); po2.release(SOUND); po2.release(RECORD); po2.run(3500); check('copies take their direction with them; deleting clears it, and the mode', ours(po2)[1:] == (1 << 2 | 1 << 12, 0), ours(po2)); check('nothing wrong with the hardware\'s use', not po.bad and not po2.bad and not po.flash.bad)

if '2' in ONLY:
    print('2. gates'); rom = flags(chip({}), gates=(0, 8)); po = PO(rom); po.run(400); a = len(po.out); po.press(4); po.run(300); po.release(4); n = len(np.trim_zeros(heard(po, a))) / 46.875; po.run(20); a = len(po.out); po.run(300); check('a key plays while it\'s held', 295 < n < 345 and not heard(po, a).any(), '%d ms' % n)
    po.press(4); po.run(60); po.press(6); po.run(60); po.release(4); po.run(60); h = look(po); check('letting go of the one before doesn\'t stop the new one', h['sounding'] == 1 and h['key'] == 6); po.release(6); po.run(60); check('   letting go of that does', not look(po)['sounding'])
    pick(po, 9); a = len(po.out); po.press(3); po.run(20); po.release(3); po.run(200); n = len(np.trim_zeros(heard(po, a))) / 46.875; check('a drum too', 20 < n < 75, '%d ms, of 102' % n); pick(po, 2); a = len(po.out); po.press(4); po.run(100); po.release(4); po.run(300); check('one that isn\'t: on it goes', look(po)['sounding'] == 2); check('no trouble', not po.bad and po.min_sp > 0x20007000)

if '3' in ONLY:
    print('3. backwards: against the same audio turned round')
    tune = {0: [(1, 0xf4), (8, 0x10)], 3: [(8, 0x13)], 4: [(1, 0xf0), (0, 0xf4)], 6: [(8, 0x26)], 8: [(1, 0xfb)], 10: [(8, 0x4a), (2, 0xf4)], 13: [(0, 0x26)]}
    for e in range(16):
        r1 = chip(tune, eff(e, 2, 3, 4, 5, 8, 9, 10, 11)); x, r = play(flags(r1, every), 2200); y, _ = play(turned_round(r1), 2200); lag = max(range(-3, 4), key=lambda l: same(x[10 + l:60000 + l], y[10:60000])); s = same(x[10 + lag:100000 + lag], y[10:100000]); check('under %s' % NAMES[e], s > .995 and r[8].startswith('GAPS 0'), '%.5f, %s' % (s, r[8]))
    r1 = chip({0: [(8, 0x12)], 4: [(8, 0x12)]}); x, _ = play(flags(r1, [8 + 2]), 300); y, _ = play(r1, 300); z = y[:4800][::-1]; s, lag = max((same(x[100 + l:4600 + l], z[100:4600]), l) for l in range(-60, 60)); check('a slice is the slice, last sample first', s > .99, '%.4f, %d samples along' % (s, lag))
    x, _ = play(flags(chip({0: [(1, 0xf4)]}, [14] * 16), every), 1500); y, _ = play(chip({0: [(1, 0xf4)]}), 1500); check('reverse of backwards is forwards', same(x[3:60000], y[3:60000]) > .999, '%.5f' % same(x[3:60000], y[3:60000]))

if '4' in ONLY:
    print('4. recording how long it\'s held for'); L = 125
    def take(slot, key, ms, gate=True, at=30): 
        po = PO(flags(chip({}), gates=(slot - 1,) if gate else ())); po.run(400); pick(po, slot); po.press(PLAY); po.release(PLAY); po.run(250 - 40 + at); po.press(WRITE); po.press(key); po.run(ms - 16); po.release(key); po.release(WRITE); po.run(60); return po
    for slot, key, ms, want in ((1, 4, 15, .3), (1, 4, 40, .5), (1, 4, 90, .9), (1, 4, 240, 2.1), (1, 6, 480, 4.1), (1, 4, 1000, 8.2), (1, 13, 1700, 13.8), (1, 13, 1900, 0), (3, 4, 480, 0), (9, 5, 40, .5), (9, 5, 75, .8), (9, 5, 300, 0)):   # as heard: a key takes 27 ms to be let go of
        po = take(slot, key, ms); po.tap(PLAY); po.run(3500); c = [(st, cell(po, 0, st, slot - 1)) for st in range(16) if cell(po, 0, st, slot - 1)[0]]; n = length(po, 0, c[0][0], slot - 1) if c else None
        check('sound %d held %4d ms: %s' % (slot, ms, '%.1f steps' % want if want else 'all of it'), len(c) == 1 and c[0][0] in (2, 3) and c[0][1][0] & 15 == key and c[0][1][1] == int(slot > 8) and (abs(n - want) < .16 if want else n == 0) and (n > 0) == (want > 0), n)
    po = take(1, 4, 480); po.run(1400); a = len(po.out); po.run(2000); y = abs(heard(po, a)) > 0; quiet = np.convolve(y, np.ones(200), 'same') > 0; check('and it plays for as long', abs(quiet.sum() / 46.875 - 507) < 20, '%d ms a bar' % (quiet.sum() / 46.875))
    for slot, want in ((1, 0xf4), (9, 0x14)): po = take(slot, 4, 240, False); po.tap(PLAY); po.run(3500); c = [cell(po, 0, st, slot - 1) for st in range(16) if cell(po, 0, st, slot - 1)[0]]; check('sound %d as a trigger: as before' % slot, c == [(want, 0)], c)
    po = take(9, 5, 40); po.press(PLAY); po.release(PLAY); po.run(300); po.press(WRITE); po.release(WRITE); st = [k for k in range(16) if look(po)['notes'] >> k & 1][0]; po.press(st); po.run(30); h = look(po); check('step edit says how long', h['held_sized'] == 1 and h['held_length'] in (4, 5, 6) and h['held_note'] == 0x15, h['held_length']); seen = {}
    for v in range(2100, 4096, 32): po.knobs[1] = v; po.run(40); seen[look(po)['held_length']] = v
    for v in range(4090, 1, -32): po.knobs[1] = v; po.run(40); seen[look(po)['held_length']] = v
    check('   the right knob: tenths to 4, halves to 14, then all', sorted(seen) == [0] + list(range(1, 41)) + list(range(45, 141, 5)), '%d of them' % len(seen)); po.knobs[1] = 25 * 64 + 32; po.run(120); check('   2.6', look(po)['held_length'] == 26); po.knobs[0] = 2700; po.run(120); po.knobs[0] = 2800; po.run(120); h = look(po); check('   the left one changes the slice, not that', h['held_length'] == 26 and h['held_note'] == 0x3a, hex(h['held_note'])); po.tap(BPM); h = look(po); check('   bpm makes it hits instead', (h['held_sized'], h['held_note']) == (0, 0x1a)); po.tap(BPM); h = look(po); check('   and again', h['held_note'] == 0x2a); po.release(st)
    new = (st + 5) % 16; po.press(new); po.run(30); h = look(po); check('a new step of a gate is all of it, until it\'s changed', (h['held_sized'], h['held_note'] >> 4, h['held_length']) == (1, 15, 0)); po.knobs[1] = 700; po.run(120); po.release(new); po.run(3500); check('saved', cell(po, 0, new, 8) == (0x2a, 1) and length(po, 0, new, 8) == 1.1 and length(po, 0, st, 8) == 2 and po.report()[0] == 'ALL WELL' and not po.bad, length(po, 0, new, 8))
    po2 = PO(bytes(po.flash.d)); po2.run(400); pick(po2, 9); po2.tap(WRITE); po2.press(new); po2.run(30); h = look(po2); check('   and there after a restart', h['held_length'] == 11, h['held_length']); po2 = PO(bytes(po.flash.d)); po2.run(400); pick(po2, 9)
    po2.press(WRITE); po2.press(PATTERN); po2.tap(2); po2.release(PATTERN); po2.release(WRITE); po2.press(RECORD); po2.press(PATTERN); po2.release(PATTERN); po2.release(RECORD); po2.run(3500); check('a copy of the pattern has them too; clearing takes them away', length(po2, 2, new, 8) == 1.1 and not any(Index(po2.flash.d).notes(0)) and po2.report()[0] == 'ALL WELL', length(po2, 2, new, 8))
    ends = []
    for tenths in (1, 5, 13, 26, 77):
        steps = -(-tenths // 10); d = bytearray(chip({0: [(0, steps << 4 | 4)]})); d[250*4096 + 0x700] = 15 - (steps * 10 - tenths) << 4 | 15; x, r = play(bytes(d), 1500); z = np.flatnonzero(abs(x) > 300).max() / 46.875; ends.append((tenths, round(z - tenths * L / 10)))
    check('0.1, 0.5, 1.3, 2.6 and 7.7 steps are just that long', all(abs(e) <= 3 for _, e in ends), ends)
    rom = chip({0: [(8, 0x43)], 4: [(8, 0x24)]}); d = bytearray(rom); d[200*4096 + 48*4 + 24] |= 0x20; x, _ = play(bytes(d), 1200); y = abs(x[int(4*5859.4) + 200:int(8*5859.4)]) > 0; check('a pattern with repeats still has them, and one with a length has that', abs(np.flatnonzero(y).max() + 200 - 4790) < 300 and abs(x[int(.5*5859.4):int(.95*5859.4)]).max() > 1000, np.flatnonzero(y).max())
    po = PO(flags(rom, gates=(8,))); po.run(400); pick(po, 9); po.press(PLAY); po.release(PLAY); po.press(WRITE); po.knobs[0] = 3600; po.run(2100); po.release(WRITE); po.tap(PLAY); po.run(3500); check('locking a knob over them leaves both kinds alone', cell(po, 0, 0, 8) == (0x43, 0) and cell(po, 0, 4, 8) == (0x24, 0)); po = PO(bytes(d)); po.run(400); pick(po, 9); po.press(PLAY); po.release(PLAY); po.press(WRITE); po.knobs[0] = 3600; po.run(2100); po.release(WRITE); po.tap(PLAY); po.run(3500); check('   and with the length', cell(po, 0, 4, 8) == (0x24, 1), cell(po, 0, 4, 8))

if '5' in ONLY:
    print('5. as hard as it can be'); bad = {}; busy = {s: [(k, 0xf0 | (s + k) % 16) for k in (0, 1)] + [(8, 0x40 | s), (2, 0xf0)] for s in range(16)}
    for e in range(16):
        worst.update(late=0, gaps=0, tardy=0); x, r = play(flags(chip(busy, [e] * 16, tempo=240), every), 700)
        if worst['late'] or worst['gaps']: bad[NAMES[e]] = (worst['late'], worst['gaps'])
    check('four voices, all backwards, at 240 BPM, every effect: never late, no gaps', not bad, bad or '')

if '6' in ONLY:
    print('6. the power going at every write'); rom = make_chip(); po = PO(rom); po.run(400); page(po, 3); po.knobs[0] = 3300; po.run(100); po.knobs[1] = 3300; po.run(3600); d = bytearray(rom); odd = 0; n = 0
    for op, addr, data in po.flash.log:
        apply_write(d, op, addr, data); i = Index(d); b = i.block * 4096 + 0xf00; n += 1; new = i.count > Index(rom).count; odd += (bytes(d[b:b+4]) == b'SMP1') != new
    check('modes and index change together', not odd and new, '%d writes' % n)
    rom = flags(chip({}), gates=(0,)); po = PO(rom); po.run(400); po.press(PLAY); po.release(PLAY); po.run(200); po.press(WRITE); po.press(4); po.run(300); po.release(4); po.release(WRITE); po.tap(PLAY); po.run(3600); d = bytearray(rom); states = []
    for op, addr, data in po.flash.log: apply_write(d, op, addr, data); i = Index(d); b = i.block * 4096; s = (bytes(i.notes(0)), bytes(d[b+0x700:b+0xf00])); states += [s] if s not in states else []
    check('a note and its tenths too', len(states) == 2 and not any(states[0][0]) and states[0][1] == b'\xff' * 2048 and any(states[1][0]) and states[1][1] != states[0][1], len(states))
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
