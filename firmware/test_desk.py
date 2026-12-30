#!/usr/bin/env python3
"""What's new in 0.19 and 0.20: a computer reading the memory chip through the PO, and changing settings (desk.h), over the only thing the Integrator can write, the time.
sampler.bin on an emulated Cortex-M3, with a made-up memory chip. ../app/test_book.py has the app's side of it. pip install unicorn numpy pyelftools"""
import os, sys, struct, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.argv = sys.argv[:1]; sys.path[:0] = [HERE + '/../app', HERE + '/../chip']
from emulator import *
from screen_model import digits
from elftools.elf.elffile import ELFFile
SYM = {s.name: s['st_value'] & ~1 for s in ELFFile(open(FIRMWARE + '.elf', 'rb')).get_section_by_name('.symtab').iter_symbols()}
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('   %s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
AWAY, READY, BUSY, PLAYING, SAVING, CANNOT, KEY, UNSTEADY = range(8); KNOCK, KNOCK_2, LEAVE = 12813, 22284, 86399
look = lambda po: head(bytes(po.uc.mem_read(0x20000000, 88)))
word = lambda po, a: struct.unpack('<I', po.uc.mem_read(a, 4))[0]
NAMES = 'magic state sequence block blocks data crc0 crc1 index written recordings ms hands'.split()
desk = lambda po: dict(zip(NAMES, struct.unpack('<13I', po.uc.mem_read(word(po, 0x178), 52))))
loud = lambda po, a: int(np.abs(np.array(po.out[a:], int).reshape(-1, 2)).max(initial=0))
well = lambda po: not po.bad and not po.flash.bad and po.report()[0] == 'ALL WELL'
def say(po, seconds, ms=400):
    a = word(po, 0x168); po.uc.mem_write(a + 4, struct.pack('<I', seconds)); po.uc.mem_write(a, b'!SET')
    for _ in range(ms):
        po.run(1)
        if po.uc.mem_read(a, 4) == b'DONE': return 1
    return 0
def ask(po, seconds):
    n = desk(po)['sequence']; say(po, seconds)
    for _ in range(300):
        d = desk(po)
        if d['sequence'] != n and d['state'] != BUSY: return d
        po.run(1)
    return desk(po)
def enter(po): say(po, KNOCK); return ask(po, KNOCK_2)
def let_in(po):
    for _ in range(40):
        d = enter(po)
        if d['state'] != SAVING: return d
        po.run(250)
    return d
def plays(po): a = len(po.out); po.tap(4); po.run(120); return loud(po, a) > 500

print('1. every block of it'); po = PO(make_chip()); po.run(1500); d = desk(po); check('it can be found, and is not open', d['magic'] == 0x324b5344 and d['state'] == AWAY); was = bytes(po.flash.d); clock = look(po)['clock']
d = let_in(po); check('two knocks, and it lets a computer in', d['state'] == READY, d['state']); wrong = []
for b in range(0, 256, 2):
    d = ask(po, b); got = bytes(po.uc.mem_read(d['data'], 8192))
    if d['state'] != READY or d['block'] != b or d['blocks'] != 2 or got != was[4096*b:4096*b+8192] or [d['crc0'], d['crc1']] != [zlib.crc32(got[:4096]), zlib.crc32(got[4096:])]: wrong.append(b)
check('all 256, two at a time, with their checksums', not wrong, wrong[:5]); d = ask(po, 255); check('the last one alone', d['blocks'] == 1 and bytes(po.uc.mem_read(d['data'], 4096)) == was[-4096:])
check('which one is the list of sounds', was[4096*d['index']:][:4] == b'!oiM' and d['written'] == max(struct.unpack('<I', was[4096*b+4:][:4])[0] for b in range(242, 255) if was[4096*b:][:4] == b'!oiM')); check('its screen says so', look(po)['hold'] == 16 and digits(po.screen.cells).strip() == 'CoP', digits(po.screen.cells)); a = len(po.out); po.run(200); check('and it is silent', loud(po, a) < 40)
d = ask(po, LEAVE); check('it leaves when told', d['state'] == AWAY); po.run(60); check('the screen is back', look(po)['hold'] == 0); check('and it plays', plays(po)); check('nothing on the chip has changed', bytes(po.flash.d) == was)

print('2. the time'); po.run(1500); say(po, 9 * 3600 + 41 * 60); po.run(100); check('one by itself sets the clock', look(po)['clock'] == 9 * 60 + 41 and desk(po)['state'] == AWAY, look(po)['clock'])
say(po, KNOCK); po.run(3500); check('so does 03:33:33, if nothing comes after it', look(po)['clock'] == 213 and look(po)['hold'] == 0, look(po)['clock']); d0 = desk(po)['sequence']; say(po, KNOCK_2); po.run(50); check('and 06:11:24, if it was not after that', look(po)['clock'] == 371 and desk(po)['sequence'] == d0, look(po)['clock'])
let_in(po); say(po, 17 * 3600 + 5 * 60); po.run(100); check('a time while it is being read: it leaves, and sets it', look(po)['clock'] == 1025 and look(po)['hold'] == 0, look(po)['clock'])

print('3. when it says no'); po.press(PLAY); po.run(15); po.release(PLAY); po.run(300); check('playing', enter(po)['state'] == PLAYING); check('   and it plays on', look(po)['playing'] == 1); po.press(PLAY); po.run(15); po.release(PLAY); po.run(2500)
po.press(4); po.run(50); check('a key held', enter(po)['state'] == KEY); po.release(4); po.run(2500)
n = desk(po)['written']; po.knobs[1] = 900 if po.knobs[1] > 2000 else 3300; po.run(300); d = enter(po); check('something not saved yet: it is saved first', d['state'] == SAVING, d['state']); d = let_in(po); check('   and then it is let in, to what is new', d['state'] == READY and d['written'] > n, (n, d['written'])); index = bytes(po.flash.d[4096*d['index']:][:4096]); d = ask(po, d['index']); check('   which is what it reads', bytes(po.uc.mem_read(d['data'], 4096)) == index); ask(po, LEAVE)

print('4. left alone'); let_in(po); ask(po, 3); po.run(14000); check('it waits a while', look(po)['hold'] == 16); po.run(1500); check('then it goes back to what it was', look(po)['hold'] == 0 and desk(po)['state'] == AWAY); check('and plays', plays(po)); po.run(2500)
let_in(po); a = len(po.out); po.press(4); po.run(100); po.release(4); po.run(100); check('a key: it stops at once, says why, and plays', desk(po)['state'] == KEY and loud(po, a) > 500, (desk(po)['state'], loud(po, a))); po.run(2500)
a = SYM['off_poll.touched']; idle = lambda m: po.uc.mem_write(a, struct.pack('<I', (word(po, a) - int(m * 60000)) & 0xffffffff)); idle(4.9); let_in(po); [ask(po, b) or po.run(700) for b in range(0, 24, 2)]; ask(po, LEAVE); po.run(1500); check('being read counts as being used: it does not turn itself off right after', not po.asleep); idle(5); po.run(1500); check('but does in the end', po.asleep > 0)
print('5. recordings are counted'); po = PO(make_chip()); po.run(1500); n = desk(po)['recordings']; check('none yet', n == 0)
po.hears = lambda out: (int(9000 * np.sin(len(po.out) / 9)),) * 2; po.press(RECORD); po.press(6); po.run(1200); po.release(6); po.release(RECORD); po.tap(RECORD); po.run(4500); d = desk(po); check('one more, so that the app fetches the sound again', d['recordings'] > n and (look(po)['filled'] >> 6) & 1, d['recordings']); check('and it is well', well(po), (po.bad, po.report()[:2]))
kept_at = lambda po, at: po.flash.d[4096 * Chip(bytes(po.flash.d)).index_block + at]
print('6. changes'); OPEN, DONE, FULL, WRONG = 8, 9, 10, 11; KNOCK_3 = 14707; po = PO(make_chip()); po.run(1500)
def open_(po): po.turn = 0; say(po, KNOCK); return ask(po, KNOCK_3)
QUICK = [(0, 4, 16, 1, 0, 64), (0, 4, 16, 2, 0, 64), (0, 4, 16, 3, 0, 64), (0, 4, 16, 0, 0, 241), (0, 4, 16, 0, 1000, 1), (0, 4, 16, 4, 0, 2), (0, 4, 16, 5, 0, 2), (0, 4, 8, 6, 0, 5), (0, 4, 8, 0x87, 0, 64), (3, 0, 256, 0, 0, 16), (4, 0, 16, 0, 0, 1), (5, 0, 256, 0, 0, 1),
         (6, 0, 1, 0, 60, 181), (6, 0, 1, 1, 0, 65), (6, 0, 1, 2, 0, 16), (6, 0, 1, 3, 0, 2), (6, 0, 1, 4, 0, 2), (6, 0, 1, 5, 0, 3), (7, 0, 1, 1, 0x1000, 16), (8, 0, 256, 0, 0, 1), (11, 0, 16, 0, 0, 1), (12, 0, 16, 0, 0, 1)] # as edits.js has them
def quick(w0, w1=0):
    n = 256
    for what, shift, many, and_, least, most in QUICK:
        x = [k for k in range(many) if what << 10 | k << shift | and_ == w0]
        if x and least <= w1 < least + most: return n + x[0] * most + w1 - least
        n += many * most
    assert n <= KNOCK
def send(po, *words, twice=0):
    before = desk(po)
    for w in words:
        for _ in range(1 + twice): say(po, 14710 + (po.turn << 15) + w)
        po.turn ^= 1
    for _ in range(200):
        po.run(1); d = desk(po)
        if d['sequence'] != before['sequence']: return (DONE if d['block'] == before['block'] + 1 and d['blocks'] == before['blocks'] else d['state'])
def one(po, w0, w1=0): b = desk(po); say(po, quick(w0, w1)); po.run(1); d = desk(po); return DONE if (d['block'], d['blocks']) == (b['block'] + 1, b['blocks']) else d['state']
F = lambda what, x: what << 10 | x
check('it opens, and the PO goes on as ever', open_(po)['state'] == OPEN and look(po)['hold'] == 0 and plays(po)); slot = look(po)['slot']
check('volume, in one', one(po, F(0, slot << 4 | 1), 47) == DONE); po.run(40); check('   at once', look(po)['loudness'] == 47, look(po)['loudness']); check('   and in two', send(po, F(0, slot << 4 | 1), 46) == DONE and (po.run(40) or look(po)['loudness'] == 46)); check('each word sent twice over counts once', send(po, F(0, slot << 4 | 1), 45, twice=1) == DONE and (po.run(40) or look(po)['loudness'] == 45) and send(po, F(0, slot << 4 | 1), 44) == DONE)
bad = [(F(0, 1), 0), (F(0, 1), 64), (F(0, 2), 0), (F(0, 3), 64), (F(0, 0), 301), (F(0, 6), 5), (F(0, 0x86), 0), (F(0, 7), 4), (F(0, 0x87), 0), (F(0, 0x87), 17), (F(0, 0x87), 0x60), (F(0, 9), 1), (F(1, 0x70), 0, 500, 0), (F(1, 0x00), 100, 162, 0), (F(2, 0), 0x1000, 0, 0), (F(2, 0), 0x14, 0, 10 << 9), (F(2, 0), 0, 0, 1 << 9), (F(3, 0), 16), (F(4, 16),), (F(5, 0x33),), (F(6, 0), 59), (F(6, 0), 241), (F(6, 1), 65), (F(6, 2), 16), (F(6, 3), 2), (F(6, 5), 3), (F(6, 6), 0), (F(7, 1), 5), (F(7, 2), 0x1000),
       (F(9, 0), 10 << 8 | 0x14), (F(9, 0), 1 << 8), (F(10, 0), 0), (F(10, 0), 32), (F(10, 256), 0), (F(10, 512), 64), (F(10, 0), 0x1001), (F(11, 16),), (F(12, 7),), (F(13, 0),), (F(31, 1023),)]
wrong = [w for w in bad if send(po, *w) != WRONG]; check('%d things that make no sense: all turned down' % len(bad), not wrong, wrong)
raw = lambda po, p, st, s: None
cells = lambda po: Chip(bytes(po.flash.d))
from po33chip import Chip
def cell(po, p, st, s):
    let_in(po); ask(po, LEAVE); w, c = cells(po).pattern(p)[st][s]; open_(po); return w, c
one(po, F(0, 0x21), 33); one(po, F(0, 0x22), 20); check('a note, in two: it has the sound\'s own settings', send(po, F(9, 5 << 4 | 2), 6 << 12 | 3 << 8 | 0x25) == DONE and cell(po, 6, 5, 2) == (13 | 33 << 6 | 20 << 12 | 32 << 18, 0x25), [hex(x) for x in cell(po, 6, 5, 2)])
check('   its volume: the rest stays', send(po, F(10, 256 | 5 << 4 | 2), 6 << 8 | 50) == DONE and cell(po, 6, 5, 2) == (13 | 50 << 6 | 20 << 12 | 32 << 18, 0x25)); check('   another note there: that stays', send(po, F(9, 5 << 4 | 2), 6 << 12 | 0xf7) == DONE and cell(po, 6, 5, 2) == (13 | 50 << 6 | 20 << 12 | 32 << 18, 0xf7)); check('   none: nothing is left of it', send(po, F(9, 5 << 4 | 2), 6 << 12) == DONE and cell(po, 6, 5, 2) == (0, 0)); check('pattern 16, and a drum with a length', send(po, F(9, 512 | 256 | 9), 7 << 12 | 0x43) == DONE and cell(po, 15, 0, 9)[1] == 0x43 and cell(po, 15, 0, 9)[0] & 32)
c = look(po)['clock']; say(po, LEAVE); po.run(60); check('it closes, and the clock is as it was', look(po)['clock'] == c and desk(po)['state'] == AWAY, (look(po)['clock'], c)); open_(po); po.run(15500); check('left alone, it closes by itself', desk(po)['state'] == AWAY); say(po, 40000); po.run(60); check('   and then a time is a time again', look(po)['clock'] == 40000 // 60, look(po)['clock'])
open_(po); check('a change, and then straight to reading', one(po, F(0, 0x21), 31) == DONE and let_in(po)['state'] == READY); d = desk(po); d = ask(po, d['index']); check('   which has it', po.uc.mem_read(d['data'] + 0xf50 + 32 + 8 + 1, 1)[0] == 31); ask(po, LEAVE); open_(po); check('a time from something else while it is open: the clock is set', say(po, 23 * 3600) and (po.run(60) or look(po)['clock'] == 1380) and desk(po)['state'] == AWAY, look(po)['clock'])
let_in(po); check('a knock while it is being read counts', open_(po)['state'] == OPEN and look(po)['hold'] == 0); a = len(po.out); one(po, F(8, 4)); po.run(200); check('played from there', loud(po, a) > 300, loud(po, a)); po.run(1500)
open_(po); h = desk(po)['hands']; one(po, F(0, 0x31), 22); one(po, F(3, 0x4a), 3); one(po, F(6, 0), 99); po.run(20); check('it says what is not saved yet', desk(po)['crc0'] == 1); t = 0
while desk(po)['crc0'] and t < 5000: po.run(20); t += 20
check('   and it is, soon after', t < 1500, '%d ms' % t); check('none of that was by hand', desk(po)['hands'] == h); po.tap(3); po.run(300); check('   nor is playing', desk(po)['hands'] == h); po.knobs[1] = 900 if po.knobs[1] > 2000 else 3300; po.run(400); check('   but turning a knob is', desk(po)['hands'] > h); check('and it is well', well(po), po.report()[:9])
early = []
for v in range(20, 28): # what it says is saved really is, on the chip, at that very moment
    one(po, F(0, 0x51), v); po.run(30)
    while desk(po)['crc0']: po.run(1)
    early.append(kept_at(po, 0xf50 + 32 + 4 * 5 + 1) == v)
for gap in range(400, 700, 12): # one change breaks off the saving of another
    v = 10 + (gap // 12) % 40; one(po, F(0, 0x51), v); po.run(gap); one(po, F(6, 5), 0); t = 0
    while desk(po)['crc0'] or t < 30: po.run(10); t += 10
    early.append(kept_at(po, 0xf50 + 32 + 4 * 5 + 1) == v)
check('when it says that it is saved, it is', all(early), early)
print('7. changes while a pattern plays, and while it finds a tempo'); po = PO(make_chip()); po.run(1500); po.tap(PLAY); po.run(500); slot = look(po)['slot']; po.press(RECORD); po.press(SOUND); po.release(SOUND); po.release(RECORD); po.run(4000)
check('a sound deleted by hand as it plays: saved, and it plays on', look(po)['playing'] == 1 and not look(po)['filled'] >> slot & 1 and cells(po).index.sounds[slot].first == 255); open_(po); d = one(po, F(6, 0), 131); po.run(40); check('   and it goes on taking changes', d == DONE and look(po)['tempo'] == 131, (d, look(po)['tempo'])); po.tap(PLAY); po.run(2500); check('   and is well', well(po), po.report()[:2])
quiet = []
for ms in (30, 150, 300, 450): # it takes half a second for one this short
    po = PO(make_chip()); po.run(6000); open_(po); assert send(po, F(1, 0), 100, 19999, 0) == DONE; po.run(ms); finding = look(po)['sample_tempo'] == 0xffff; a = len(po.out); d = one(po, F(8, 4)); po.run(200); quiet.append((finding, d == DONE, loud(po, a) > 300))
check('played from there just after it was trimmed, as its tempo is being found: it is heard', all(q == (True, True, True) for q in quiet), quiet); po.run(4000); check('   and the tempo is found after that', look(po)['sample_tempo'] != 0xffff, look(po)['sample_tempo']); check('   and it is well', well(po), po.report()[:2])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
