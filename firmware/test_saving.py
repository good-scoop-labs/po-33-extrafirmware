#!/usr/bin/env python3
"""What's new in 0.21: saving while patterns play. That what's heard is exactly what it would have been, that it's saved, and that the power can go at any moment of it.
sampler.bin on an emulated Cortex-M3. CHIP=a copy of a real chip for part 2. pip install unicorn numpy pyelftools"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); source = open(HERE + '/test_desk.py').read(); exec(source[:source.index("print('1. every block")])
k = source.index("def open_(po)"); exec(source[k:source.index("F = lambda what")]); OPEN, DONE, FULL, WRONG, KNOCK_3 = 8, 9, 10, 11, 14707
from po33chip import Chip
F = lambda what, x: what << 10 | x
def apply_write(d, op, addr, data, part=1):
    if op == 0x20: a = addr & ~4095; n = int(4096 * part); d[a:a+n] = b'\xff' * n
    else:
        for i in range(int(256 * part)): d[(addr & ~255) + i] &= data[i]
cells = lambda d, p: [c for r in Chip(bytes(d)).pattern(p) for c in r]
clean = lambda po: not po.bad and not po.flash.bad and po.report()[8] == 'GAPS 0 TARDY 0' and po.report()[7] == 'LATE 0 RESTARTS 0'
def dirty(d):
    """The same, but every block that's free has something in it, so it has to be wiped first"""
    d = bytearray(d); c = Chip(bytes(d)); used = {b for f in {s.first for s in c.index.sounds if s.first != 255} for b in c.index.chain(f)} | set(c.index.pattern_blocks) | {c.index_block, 0, 255}
    for b in range(1, 255):
        if b not in used and d[4096*b:4096*b+4] != b'!oiM': d[4096*b:4096*b+4096] = bytes(4096)
    return bytes(d)
def busy(po, tempo):
    """Everything on every step, to pattern 1, with sounds that ring over each other"""
    open_(po); full = [s for s in range(16) if look(po)['filled'] >> s & 1]
    for st in range(16):
        for n, s in enumerate(full[:4]):
            if (st + n) % 2 == 0: assert send(po, F(9, st << 4 | s), (0xf0 if s < 8 else 0x10) | (st * 5 + n) % 16) == DONE
    assert one(po, F(6, 0), tempo) == DONE and one(po, F(7, 1), 0x1000) == DONE; say(po, LEAVE); wait(po)
def wait(po, most=8000):
    n = 0
    while saves(po) == 0 or po.unsaved(): 
        po.run(50); n += 50
        if n > most: return None
    return n
SYM = {s.name: s['st_value'] & ~1 for s in ELFFile(open(FIRMWARE + '.elf', 'rb')).get_section_by_name('.symtab').iter_symbols()}
saves = lambda po: 1
def unsaved(po):
    c = Chip(bytes(po.flash.d)); return c.index.count != word(po, SYM['store'] + 16) or look(po)['saved'] == UNSAVED
PO.unsaved = unsaved; UNSAVED = 1
def start(po): po.press(PLAY); po.run(15); po.release(PLAY)
def writes(po): return len(po.flash.log)

chips = [('a made-up chip', make_chip()), ('one that has to be wiped as it goes', dirty(make_chip()))]
real = os.environ.get('CHIP') or next((p for p in (HERE + '/chip.bin', HERE + '/../chip/chip.bin') if os.path.exists(p)), None)
if real: chips.append(('a real one', open(real, 'rb').read())); chips.append(('a real one, wiped as it goes', dirty(open(real, 'rb').read())))
for name, rom in chips:
    for tempo in (120, 240):
        print('%s, four sounds, %d BPM' % (name, tempo)); po = PO(rom); po.run(1500); busy(po, tempo); base = bytes(po.flash.d) if tempo == 120 else dirty(po.flash.d) if 'wiped' in name else bytes(po.flash.d); out = []
        for change in (0, 1):
            po = PO(base); po.run(1500); open_(po); a = len(po.out); start(po); po.run(1000); n = writes(po); count = Chip(bytes(po.flash.d)).index.count
            if change: assert one(po, F(3, 9 << 4 | 3), 5) == DONE and send(po, F(9, 2 << 4 | 1), 1 << 12 | 0xf6) == DONE and one(po, F(5, 0 << 4 | 11)) == DONE
            else: say(po, 86398 - 5); po.run(8) # as many ms gone by, more or less
            t = 0
            while change and unsaved(po) and t < 9000: po.run(10); t += 10
            po.run(9000 - t); out.append((po, a, n, count, t))
        (still, a0, _, _, _), (po, a1, n, count, t) = out; took = Chip(bytes(po.flash.d)).index.count - count
        check('saved as it plays', look(po)['playing'] == 1 and took >= 1 and writes(po) > n and not unsaved(po), 'after %d ms, %d time%s, %d writes' % (t, took, 's' * (took != 1), writes(po) - n)); d = po.flash.d
        check('   and right', Chip(bytes(d)).index.effects[9][3] == 5 and cells(d, 1)[33][1] == 0xf6 and cells(d, 11) == cells(d, 0) and any(c for w, c in cells(d, 0))); x, y = np.array(still.out[a0:], int), np.array(po.out[a1:], int); m = min(len(x), len(y)) - 400; x, y = x[:m], y[:m]
        same = (x == y).all() and abs(x).max() > 3000; check('what is heard is just what it would have been, to the sample', same, '' if same else 'from %d of %d' % (np.flatnonzero((x != y).any(axis=1))[0], m)); start(po); po.run(2500); check('nothing late, and nothing missed', clean(po), po.report()[7:9])

print('by hand'); po = PO(make_chip()); po.run(1500); start(po); po.run(300); n = desk(po)['written']; po.press(WRITE); po.run(20); po.tap(3); po.run(10); po.release(WRITE); po.run(1000); check('playing, a note recorded: not for a second and a half', not writes(po)); po.run(2500); check('   and then it is', not unsaved(po) and writes(po) > 0 and look(po)['playing']); n = writes(po)
for _ in range(20): po.tap(5); po.run(200)
check('keys pressed all the time: it waits', writes(po) == n or not unsaved(po)); po.run(3000); start(po); po.run(3000); check('well', clean(po), po.report()[7:9])
po = PO(make_chip()); po.run(1500); busy(po, 240); start(po); po.run(500); open_(po); n = 0; got = []
for i in range(60): got.append(one(po, F(3, (i % 16) << 4 | i % 13), i % 15)); po.run(130 + 37 * (i % 11))
po.run(3000); d = po.flash.d; check('changed again and again as it saves: right in the end', set(got) == {DONE} and not unsaved(po) and all(Chip(bytes(d)).index.effects[(i % 16)][i % 13] == i % 15 for i in range(60 - 16, 60)), writes(po))
got = [send(po, F(9, 3 << 4 | 2 | (p >> 3) << 9), (p & 7) << 12 | 0xf4) for p in range(16)]; check('sixteen patterns changed at once: five wait, and the rest are turned down', got[:5] == [DONE] * 5 and FULL in got, got.count(DONE)); start(po); po.run(3000); check('well', clean(po), po.report()[7:9])

print('the power going'); rom = dirty(make_chip()); po = PO(rom); po.run(1500); busy(po, 200); before = bytes(po.flash.d); po = PO(before); po.run(1500); open_(po); start(po); po.run(500); k = writes(po); one(po, F(3, 0x93), 5); send(po, F(9, 2 << 4 | 1), 1 << 12 | 0xf6); one(po, F(0, 0x21), 11); po.run(6000); log = po.flash.log; check('one save as it plays', not unsaved(po), '%d writes' % (len(log) - k)); d = bytearray(before); fails = []; seen = {}
for w in log[:k]: apply_write(d, *w)
old = (Chip(bytes(d)).index.effects[9][3], cells(d, 1)[33][1]); new = (5, 0xf6)
for i in range(k, len(log)):
    for part in (.02, .5, .98) if log[i][0] == 0x20 or i > len(log) - 4 else (.5,):
        t = bytearray(d); apply_write(t, *log[i], part=part); q = PO(t); q.run(300); c = Chip(bytes(q.flash.d)); now = (c.index.effects[9][3], cells(q.flash.d, 1)[33][1]); seen[now] = seen.get(now, 0) + 1
        if now not in (old, new) or q.report()[0] not in ('ALL WELL',) and q.bad: fails.append((i, part, now))
    apply_write(d, *log[i])
check('at any write, part of it done or not: all of the old or all of the new', not fails and len(seen) == 2, seen)

if hasattr(PO(make_chip()), 'c'): # only the quick emulator's batteries run down
    print('batteries that run down as it plays'); volts = lambda po, v: setattr(po.c, 'sees', int(v * 100 * 4095 / 375) + 1); po = PO(make_chip()); po.run(1500); start(po); po.run(1500); volts(po, 2.0); po.run(1500); check('it sees that they have', abs(look(po)['volts'] / 50 - 2.0) < .03, look(po)['volts'] / 50); open_(po); n = writes(po); one(po, F(6, 0), 133); po.run(6000); check('below 2.1 V nothing is written', writes(po) == n and unsaved(po) and look(po)['playing'] == 1, writes(po) - n); volts(po, 2.5); po.run(5000); check('   and once there is enough, it is saved, as it plays', not unsaved(po) and look(po)['playing'] == 1 and Chip(bytes(po.flash.d)).index.tempo == 133); start(po); po.run(3000); check('well', clean(po), po.report()[7:9])

print('settings with no notes'); only = lambda d, p: sum(1 for w, c in cells(d, p) if w and not c); add = lambda po, p: (open_(po), send(po, F(9, 7 << 4 | 2 | (p >> 3) << 9), (p & 7) << 12 | 0xf4), po.run(40), wait(po))
po = PO(make_chip()); po.run(1500); po.press(PATTERN); po.tap(5); po.release(PATTERN); po.run(300); start(po); po.run(300); po.press(WRITE); po.knobs[1] = 3600; po.run(2900); po.release(WRITE); start(po); po.run(5000); d = bytes(po.flash.d); was = cells(d, 5); check('a knob recorded into an empty pattern: on every step', only(d, 5) == 16 and not unsaved(po), only(d, 5))
po = PO(d); po.run(1500); add(po, 5); d = bytes(po.flash.d); now = cells(d, 5); check('turned off and on, and a note added: they are all still there', only(d, 5) == 16 and [a for a, b in zip(was, now) if a != b] == [(0, 0)] and now[7 * 16 + 2][1] == 0xf4, only(d, 5)); po.press(PATTERN); po.press(RECORD); po.release(RECORD); po.release(PATTERN); po.run(1000); wait(po); po = PO(bytes(po.flash.d)); po.run(1500); add(po, 5); check('   until the pattern is cleared', only(po.flash.d, 5) == 0 and sum(1 for w, c in cells(po.flash.d, 5) if c) == 1, only(po.flash.d, 5))
po = PO(make_chip()); po.run(1500); open_(po); send(po, F(10, 256 | 3 << 4 | 6), 0 << 8 | 50)
for i, (w, c) in enumerate(cells(make_chip(), 0)):
    if c: send(po, F(9, i), 0); po.run(5); open_(po) if i % 32 == 31 else None
po.run(40); wait(po); d = bytes(po.flash.d); gone = not any(c for w, c in cells(d, 0)); po = PO(d); po.run(1500); add(po, 0); check('all the notes taken out of a stock pattern: what is left stays too', gone and cells(po.flash.d, 0)[3 * 16 + 6][0] >> 6 & 63 == 50, (gone, cells(po.flash.d, 0)[3 * 16 + 6]))
d = bytearray(make_chip()); at = 200 * 4096 + 768 * 2 + 48 * 4 + 3; d[at:at + 3] = (13 | 9 << 6 | 20 << 12 | 32 << 18).to_bytes(3, 'little'); po = PO(d); po.run(1500); add(po, 2); check("but what stock left in a pattern it doesn't use is not played", only(po.flash.d, 2) == 0 and sum(1 for w, c in cells(po.flash.d, 2) if c) == 1, only(po.flash.d, 2)); check('well', clean(po), po.report()[7:9])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
