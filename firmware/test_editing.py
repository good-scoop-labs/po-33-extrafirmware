#!/usr/bin/env python3
"""Checks changing patterns and saving them, on the emulator in emulate.py: that what's saved is right by
po33chip.py's reading of the chip, that recordings are never touched, and that the power can go at any
moment.   python3 test_editing.py chip.bin"""
from test_patterns import *
WRITE, RECORD, FX = 22, 19, 20
recorded = {b for s in chip.index.sounds if s.first != 255 for b in chip.index.chain(s.first)} | {255}
def recordings_safe(d): return all(bytes(d[b*4096:b*4096+4096]) == ROM[b*4096:b*4096+4096] for b in recorded)
def cells(d, p, slot=None):
    return {(s + 1, n + 1): c for s, row in enumerate(po33chip.Chip(bytes(d)).pattern(p)) for n, c in enumerate(row) if any(c) and slot in (None, n + 1)}
def good(d):
    """The chip adds up, by the reader's own rules, and recordings are as they were"""
    c = po33chip.Chip(bytes(d)); ix = c.index; used = recorded | {b for i, b in c.copies} | {b for i, _ in c.copies for b in i.pattern_blocks}
    return recordings_safe(d) and ix.sounds == chip.index.sounds and len(c.copies) == 2 and c.copies[0][0].count == ix.count - 1 and \
        all(ix.state[b] == 0xfe for b in ix.pattern_blocks) and ix.state[c.index_block] == 0xfc and ix.state[c.copies[0][1]] == 0x7c and \
        sum(x == 0xfe for x in ix.state) == 209 and all(set(c.block(b)) == {255} for b in range(256) if b not in used)
def settle(po, ms=3200): po.run(ms)
def fresh(d=None, **k): po = PO(Flash(d or ROM, **k)); po.run(300); return po
def turn(po, knob, to): po.knobs[knob] = to; po.run(60)
def writes(po): return [k for k in po.flash.ops if k not in (0xab, 0x9f, 3)]

if __name__ == '__main__':
    print('1. leaving it alone'); po = fresh(); po.tap(4); po.run(2600); po.tap(PLAY); po.run(700); po.tap(PLAY); settle(po, 4000); r = po.report()
    check('playing keys and patterns writes nothing at all', not writes(po) and po.flash.d == ROM, '%s; %s' % (r[14], r[15]))

    print('2. the first save'); po.tap(BPM); po.run(1300); check('nothing for the first moment', not writes(po)); lit = set()
    for i in range(12): lit |= {len(po.lit_during(40))}
    settle(po, 2200); r = po.report(); d = po.flash.d; c = po33chip.Chip(bytes(d)); check('a new tempo is saved', c.index.tempo == 120 and c.index.count == 248 and 'ALL SAVED' in r[14], '%s; %s' % (r[14], r[15])); check('all the lights flash', 16 in lit)
    check('the chip adds up', good(d)); check('and only the index was written', {a >> 12 for o, a, _ in po.flash.log} == {c.index_block, 253}, sorted({a >> 12 for o, a, _ in po.flash.log}))
    n = len(po.flash.log); settle(po, 5000); check('it isn\'t saved again', len(po.flash.log) == n)

    print('3. step editing'); choose(po, 2); po.select(9); po.tap(2); po.run(200); po.tap(WRITE); check('no steps yet', po.lit_during(20) == {})
    for k in (1, 5, 9, 13): po.tap(k - 1)
    check('lit where there are steps', set(po.lit_during(20)) == {1, 5, 9, 13}); po.press(4); turn(po, 0, 11 * 256 + 100); po.release(4); po.press(8); po.tap(BPM); po.tap(BPM); po.tap(BPM); po.release(8); po.tap(12); po.knobs[0] = 2000; po.run(60)
    l = po.lit_during(20); check('the note last played or chosen is bright, the others dim', set(l) == {1, 5, 9} and l[5] > 30 > l[1], l)
    po.tap(WRITE); po.select(1); po.tap(4); po.stop(); po.tap(WRITE); po.tap(0); po.press(0); turn(po, 1, 1100); po.release(0); po.tap(WRITE); po.stop(); settle(po, 3600)
    want = {(1, 9): (0x83F80D, 0x12), (5, 9): (0x83F80D, 0x1b), (9, 9): (0x83F80D, 0x42), (1, 1): (0x83F80D, 0x24)}; got = cells(po.flash.d, 1); ix = po33chip.Chip(bytes(po.flash.d)).index_block; tenths = po.flash.d[ix*4096 + 0x700 + 128:ix*4096 + 0x780 + 128]; check('saved: steps, a changed slice, a repeat, a length of 1.8 (../chip/LAYOUT.md)', got == want and tenths[0] >> 4 == 15 - 2 and all(n in (0, 15) for b in tenths[1:] for n in (b >> 4, b & 15)), {k: '%06X/%02X' % v for k, v in got.items()})
    check('the chip adds up', good(po.flash.d)); check('the other patterns are as they were', all(cells(po.flash.d, p) == cells(ROM, p) for p in range(16) if p != 1)); r = po.report(); check('tempo unchanged by bpm with a step', r[11].startswith('TEMPO 120'), r[11])
    health(po, 'so far')

    print('4. recording as it plays'); po = fresh(po.flash.d); r = po.report(); check('after power off and on, it\'s all there', r[11].startswith('TEMPO 120') and r[12].startswith('PATTERN 2 ') and r[13] == 'USED 12--5---9---D--G', '; '.join(r[11:14]))
    choose(po, 3); po.select(10); po.tap(BPM); po.tap(BPM); po.knobs = [2000, 2000]; po.tap(PLAY); f0 = None; po.press(WRITE); played = lambda: struct.unpack('<I', po.uc.mem_read(SYM['voices'], 4))[0]
    step_ms = 60000 / 80 / 4; p0 = played(); base = struct.unpack('<I', po.uc.mem_read(SYM['voices_now'], 4))[0]; sq = lambda: struct.unpack('<i', po.uc.mem_read(SYM['sequencer'] + 4*3 + 128 + 8, 4))[0]
    def wait_for(step, into):      # till `into` of the way through a step, 0-1
        while sq() == (step + 1) % 16: po.run(1)
        while sq() != (step + 1) % 16: po.run(1)
        po.run(into * step_ms + 6)
    wait_for(2, .3); po.press(3); po.release(3); wait_for(6, .7); po.press(5); po.release(5); a = played(); wait_for(15, .8); po.press(7); po.release(7); po.run(300); b = played(); po.release(WRITE)
    check('each is heard once, not twice', a - p0 == 2 and b - a == 1, (a - p0, b - a)); po.run(16 * step_ms); check('and then every time round', played() - b == 3, played() - b); po.tap(PLAY); settle(po)
    got = cells(po.flash.d, 2); check('on the nearest steps', {k: v[1] for k, v in got.items()} == {(3, 10): 0x13, (8, 10): 0x15, (1, 10): 0x17}, {k: '%06X/%02X' % v for k, v in got.items()}); check('the chip adds up', good(po.flash.d))

    choose(po, 5); po.select(12); po.select(9); po.tap(0); po.tap(PLAY); po.run(400); choose(po, 16); po.tap(WRITE); po.tap(15); po.tap(WRITE); po.run(100); po.tap(PLAY); settle(po); d = po.flash.d
    check('a step added while a change of pattern waits goes in the one playing', (16, 9) in cells(d, 4) and cells(d, 15) == cells(ROM, 15) and good(d))

    print('5. the sound knobs'); choose(po, 9); po.select(11); po.run(300); po.tap(PLAY); po.run(400); before = cells(po.flash.d, 8, 11); po.press(WRITE); turn(po, 1, 4095); po.run(16.5 * step_ms); po.release(WRITE); po.run(100); po.tap(PLAY); settle(po)
    got = cells(po.flash.d, 8, 11); check('write + the volume knob, for a bar: every step of slot 11 is at full volume', len(got) == 16 and all(w >> 6 & 63 == 63 for w, n in got.values())); same = lambda w: w & ~(63 << 6)
    check('nothing else about them changed', all(got[k][1] == before[k][1] and same(got[k][0]) == same(before[k][0]) for k in before)); check('nor any other slot', {k: v for k, v in cells(po.flash.d, 8).items() if k[1] != 11} == {k: v for k, v in cells(ROM, 8).items() if k[1] != 11})
    po.run(300); po.select(1); po.tap(FX); l = po.lit_during(20); po.run(700); turn(po, 0, 300); turn(po, 1, 2500); turn(po, 1, 4095); a = len(po.out); po.tap(4); po.run(1500); x = left(po, a); y = note_sound(chip, 0, 4, W(filt=1 + 300 * 31 // 1948, res=63)); c = against(x, y[:len(x)]); check('fx, then the knobs: filter and resonance, on the keys', set(l) == {2} and c[1] <= 32, c[2])
    po.stop(); po.tap(FX); po.run(200); po.press(FX); turn(po, 0, 1500); turn(po, 1, 100); po.release(FX); a = len(po.out); po.tap(4); po.run(800); c = compare(left(po, a), 1, 5); check('FX + the knobs puts them back', c.startswith('exact'), c); po.stop()

    print('6. copying and clearing'); choose(po, 9); po.press(WRITE); po.press(PATTERN); po.tap(3); po.release(PATTERN); po.release(WRITE); choose(po, 13); po.press(RECORD); po.press(PATTERN); po.release(PATTERN, RECORD); settle(po); d = po.flash.d
    check('pattern 9 copied to 4', cells(d, 3) == cells(d, 8) != {}); check('13 cleared', cells(d, 12) == {}); check('the chip adds up', good(d)); health(po, 'so far'); ok.append(not po.bad and not po.flash.bad)

    print('7. round and round'); po = fresh(); 
    for i in range(16):
        choose(po, 1 + i % 3); po.press(WRITE); po.press(PATTERN); po.tap(5 + i % 3); po.release(PATTERN); po.release(WRITE); po.run(2600)
        if not good(po.flash.d): check('save %d' % (i + 1), False); break
    r = po.report(); c = po33chip.Chip(bytes(po.flash.d)); check('16 saves, right round the index\'s blocks', c.index.count >= 247 + 16 and good(po.flash.d), '%s; %s' % (r[14], r[15])); health(po, 'so far')

    print('8. the power going at every stage of a save'); po = fresh(edited({})); d0 = bytes(po.flash.d); 
    choose(po, 9); po.tap(BPM); po.press(WRITE); po.press(PATTERN); po.tap(5); po.release(PATTERN); po.release(WRITE); settle(po); log = po.flash.log; new = bytes(po.flash.d); outcomes = {}; fails = []
    for i in range(len(log)):
        for part in (.02, .5, .98) if log[i][0] == 0x20 or i % 16 == 0 or i > len(log) - 4 else (.5,):
            d = bytearray(d0)
            for w in log[:i]: apply_write(d, *w)
            apply_write(d, *log[i], part=part); q = PO(Flash(d)); q.run(300); used = struct.unpack('<I', q.uc.mem_read(SYM['store'] + 4*5 + 260, 4))[0]; tempo = q.uc.mem_read(SYM['store'] + 20, 1)[0]
            which = 'new' if (tempo, used >> 5 & 1) == (120, 1) else 'old' if (tempo, used >> 5 & 1) == (80, 0) else 'MIXED'; outcomes[which] = outcomes.get(which, 0) + 1
            if which == 'MIXED' or not recordings_safe(d) or q.flash.log: fails.append((i, part, which, tempo, hex(used)))
    check('always all of the old or all of the new', not fails, '%d writes, %s%s' % (len(log), outcomes, fails[:4] or ''))
    bad = 0
    for i in range(0, len(log), 7):
        d = bytearray(d0)
        for w in log[:i]: apply_write(d, *w)
        apply_write(d, *log[i], part=.5); q = fresh(bytes(d)); q.tap(BPM); settle(q, 3000); g = po33chip.Chip(bytes(q.flash.d)); bad += not (recordings_safe(q.flash.d) and g.index.tempo in (120, 140) and 'ALL SAVED' in q.report()[14])
    check('and saving works again afterwards', not bad, '%d tried' % len(range(0, len(log), 7)))

    print('9. when it can\'t save'); po = fresh(stuck=True); po.tap(BPM); po.run(4200); r = po.report(); check('a chip that stays protected: says so, and changes nothing', r[0] == 'COULD NOT SAVE' and po.flash.d == ROM and set(po.lit_during(600)) == {1, 3}, '%s; %s; %s' % (r[0], r[14], r[15])); a = len(po.out); po.tap(4); po.run(200); check('and still plays', left(po, a).any())
    po = PO(Flash(None)); po.run(400); po.tap(WRITE); po.tap(3); po.tap(BPM); po.run(4000); check('no memory chip: nothing written, nothing breaks', not po.bad and not writes(po), po.report()[0])
    print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
