#!/usr/bin/env python3
"""Deleting, copying and trimming sounds: sampler.bin on an emulated Cortex-M3 and a made-up memory chip, then the
chip's index read separately, and the power cut at every write. pip install unicorn numpy pyelftools"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + '/../app')
from emulator import *
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
class Index:
    """What a chip holds, by stock's rules, written apart from store.c"""
    def __init__(s, d):
        counts = {b: struct.unpack('<I', d[b*4096+4:b*4096+8])[0] for b in range(242, 255) if d[b*4096:b*4096+4] == b'!oiM'}
        good = [b for b, c in counts.items() if len(counts) == 1 or c - 1 in counts.values()]
        s.block = max(good, key=counts.get); s.count = counts[s.block]; x = bytes(d[s.block*4096:s.block*4096+4096]); s.state = x[8:264]; s.next = x[264:520]; s.sounds = []
        for i in range(136): v = int.from_bytes(x[520+6*i:526+6*i], 'little'); s.sounds.append((v & 0xfffff, v >> 20 & 0xfffff, v >> 40))
        s.tempo = x[0x539]; s.effects = [[x[0x53a+8*p+i//2] >> (4 if i % 2 == 0 else 0) & 15 for i in range(16)] for p in range(16)]; s.patterns = list(x[0x5ba:0x5be]); s.chain = list(x[0x5be:0x5be+x[0x63e]]); s.d = bytes(d)
    def blocks(s, f):
        r = []
        while f != 255: r.append(f); f = s.next[f]
        return r
    def used(s): return {b for a, e, f in s.sounds for b in s.blocks(f)}
    def audio(s, i): a, e, f = s.sounds[i]; return b''.join(s.d[b*4096:b*4096+4096] for b in s.blocks(f))[a:e+1] if f != 255 else None
    def sane(s):
        """Every block with something in is in use, and the other way round"""
        use = s.used() | set(s.patterns); return all((s.state[b] == 0xfe) == (b in use) for b in range(242)) and [b for b in range(242, 255) if s.state[b] == 0xfc] == [s.block]
    def notes(s, p): return s.d[s.patterns[3]*4096+256*p:s.patterns[3]*4096+256*p+256]
def look(po): return head(bytes(po.uc.mem_read(0x20000000, 88)))
def pick(po, slot): po.press(SOUND); po.tap(slot - 1); po.release(SOUND); po.tap(PLAY); po.tap(PLAY)      # it's played as it's chosen: cut that short
def quiet(po, ms=3200): po.run(ms)
rom = make_chip(); was = Index(rom); drum = lambda slot, i: 8 + (slot - 9) * 16 + i - 1

print('1. copying'); po = PO(rom); po.run(400); po.press(BPM); po.tap(FX); po.knobs[0] = 3500; po.run(80); po.release(BPM); po.run(40)  # EVEN: stock's rule. test_menus.py has AUTO
def copy_to(slot, piece=None, first=SOUND):
    a, b = (SOUND, WRITE) if first == SOUND else (WRITE, SOUND)
    po.press(a); po.press(b); po.tap(slot - 1); mid = look(po)
    if piece: po.tap(piece - 1)
    end = look(po); po.release(WRITE); po.run(60); m = look(po)['message']; po.release(SOUND); return mid, end, m
mid, _, m = copy_to(6); check('sound 1 to 6: the screen says so', mid['hold'] == 7 and mid['copy_to'] == 5 and m == 2 and look(po)['filled'] >> 5 & 1); check('it\'s still sound 1 that\'s chosen, and step edit is off', look(po)['slot'] == 0 and not look(po)['editing'])
copy_to(10, first=WRITE); pick(po, 9); po.tap(4); po.run(200); _, end, m = copy_to(9, 16); check('slice 5 of 9 over its slice 16', end['copy_slice'] == 15 and m == 2)
copy_to(11); copy_to(7); x = copy_to(9); check('a slot over itself: nothing copied', x[2] == 3); pick(po, 15); check('an empty one: nothing copied', copy_to(3)[2] == 3)
quiet(po); i = Index(po.flash.d); r = po.report(); check('saved', r[0] == 'ALL WELL' and i.count == was.count + 1 and i.sane(), r[14])
check('1 and 6 are the same sound', i.sounds[5] == i.sounds[0] == was.sounds[0]); a, e, f = was.sounds[0]
want = [(a + ((e - a) * n // 16 + 1 if n else 0), a + (e - a) * (n + 1) // 16, f) for n in range(16)]; check('10 is sound 1 in sixteen equal slices, by stock\'s rule', i.sounds[drum(10, 1):drum(10, 17)] == want)
check('9\'s slice 16 is its slice 5, the rest as they were', i.sounds[drum(9, 16)] == was.sounds[drum(9, 5)] and i.sounds[drum(9, 1):drum(9, 16)] == was.sounds[drum(9, 1):drum(9, 16)]); check('11 is all of 9', i.sounds[drum(11, 1):drum(11, 17)] == i.sounds[drum(9, 1):drum(9, 17)])
check('7 is all that 9\'s slices cover', i.sounds[6] == (was.sounds[drum(9, 1)][0], was.sounds[drum(9, 15)][1], was.sounds[8][2]), i.sounds[6]); check('no recording takes any more room', i.used() == was.used() and [i.notes(p) for p in range(16)] == [was.notes(p) for p in range(16)])
first_log = len(po.flash.log); after_copies = bytes(po.flash.d)

print('2. trimming'); pick(po, 2); po.tap(FX); po.tap(FX); po.run(80); h = look(po); check('third page', h['page'] == 2 and h['from_'] == 0 and h['to'] == 119)
whole = was.sounds[1][1] + 1; po.knobs[0] = 1024; po.run(150); h = look(po); check('left knob: where it starts', abs(h['start'] - whole / 4) < 60 and h['from_'] in (29, 30), '%d of %d' % (h['start'], whole)); check('the end hasn\'t passed the recording\'s', h['start'] + h['length'] == whole)
end = lambda h: h['start'] + h['length']; po.knobs[1] = 1500; po.run(150); h2 = look(po); check('right knob: where it ends', h2['start'] == h['start'] and abs(end(h2) - whole * 1500 / 4095) < 80, end(h2)); po.knobs[0] = 3000; po.run(150); h3 = look(po); check('the start pushes the end along', abs(h3['start'] - whole * 3000 / 4095) < 80 and h3['length'] == 64, (h3['start'], end(h3))); po.knobs[0] = 4095; po.run(150); h3 = look(po); check('as far as there is', h3['length'] == 64 and end(h3) == whole, (h3['start'], end(h3)))
po.knobs[0] = 200; po.run(150); h3 = look(po); check('and back: the end is where it was', h3['start'] < h2['start'] and end(h3) == end(h2), (h3['start'], end(h3))); po.knobs[1] = 60; po.run(150); h4 = look(po); check('the end stops at the start', h4['start'] == h3['start'] and h4['length'] == 64, (h4['start'], end(h4))); po.knobs[1] = 1500; po.run(150); h3 = look(po)
a = len(po.out); po.tap(4); po.run(h3['length'] / 23.4375 + 80); g = np.array(po.out[a:])[:, 0]; nz = np.flatnonzero(g); check('it plays just that', abs(len(np.trim_zeros(g)) - 2 * h3['length']) < 600, '%d samples out for %d' % (len(np.trim_zeros(g)), h3['length']))
pick(po, 9); check('choosing a sound goes back to the first page', look(po)['page'] == 0); po.tap(3); po.run(400); po.press(SOUND); po.press(0); po.run(60); h = look(po); check('and plays it: sound 1', h['slot'] == 0 and h['sounding'] == 1); po.release(0); po.press(8); po.run(60); h = look(po); check('then 9, with the slice last played', h['slot'] == 8 and h['sounding'] == 1 << 8 | 1 and h['key'] == 3 or (h['slot'] == 8 and h['sounding'] & 1 << 8 and h['key'] == 3), h['key']); po.release(8); po.release(SOUND); po.run(1000); po.tap(2); po.run(150); po.tap(FX); po.tap(FX); po.knobs[1] = 480; po.run(150); po.tap(6); po.run(1100)
quiet(po); i = Index(po.flash.d); check('saved', i.count == was.count + 2 and i.sane()); check('sound 2 has the trim', i.sounds[1] == (h3['start'], h3['start'] + h3['length'] - 1, was.sounds[1][2])); s3 = was.sounds[drum(9, 3)]
check('slice 3 of 9 is shorter, from the same place; no other slice moved', i.sounds[drum(9, 3)][0] == s3[0] and i.sounds[drum(9, 3)][1] < s3[1] and all(i.sounds[drum(9, n)] == Index(after_copies).sounds[drum(9, n)] for n in range(1, 17) if n != 3), i.sounds[drum(9, 3)])
pick(po, 2); po.tap(FX); po.tap(FX); po.press(FX); po.knobs[0] = 1000; po.run(120); po.knobs[1] = 1000; po.run(150); po.release(FX); h = look(po); check('FX and each knob: all of it again', h['start'] == 0 and abs(h['length'] - whole) < 2, h['length']); quiet(po)

print('3. deleting'); start = len(po.flash.log); before = bytes(po.flash.d); ib = Index(before); pick(po, 3); po.press(RECORD); po.tap(SOUND); m = look(po); po.release(RECORD); check('says so, and it\'s empty', m['message'] == 1 and not m['filled'] >> 2 & 1 and m['length'] == 0); po.tap(4); check('silent', look(po)['sounding'] == 0)
quiet(po); i = Index(po.flash.d); gone = was.blocks(was.sounds[2][2]); check('saved', i.sounds[2][2] == 255 and i.sane() and i.count == ib.count + 1); check('its recording is free, but still whole on the chip', all(i.state[b] == 0xff for b in gone) and all(po.flash.d[b*4096:b*4096+4096] == rom[b*4096:b*4096+4096] for b in gone))
check('the others all sound as they did', all(i.audio(n) == ib.audio(n) for n in range(136) if n != 2)); pick(po, 1); po.press(RECORD); po.press(SOUND); po.release(RECORD); po.release(SOUND); quiet(po, 9000); i = Index(po.flash.d)
check('sound 1 deleted: its copies on 6 and 10 still have it', i.sounds[0][2] == 255 and i.audio(5) == was.audio(0) and len(i.used() & set(was.blocks(was.sounds[0][2])))); check('sound 3\'s blocks are wiped now that no index has them', all(po.flash.d[b*4096:b*4096+4096] == b'\xff' * 4096 for b in gone))
check('nothing wrong with the hardware\'s use', not po.bad and not po.flash.bad, po.bad or po.flash.bad or ''); log = po.flash.log; final = bytes(po.flash.d)

print('4. the power going at every write, %d of them' % len(log)); d = bytearray(rom); bad = []; seen = set(); good = [was.sounds]; torn = None
for n, (op, addr, data) in enumerate(log):
    for half in (True, False):
        c = d[:]; 
        if half and op == 0x02: apply_write(c, op, addr, data[:len(data) // 2])
        elif half: a = addr & ~4095; c[a:a+2048] = b'\xff' * 2048
        else: apply_write(c, op, addr, data); d = c
        i = Index(c); seen.add(i.count)
        if not i.sane():
            if half: torn = bytes(c)
            else: bad.append((n, half, 'not sane'))
        # every sound in the index has all of its recording as it was first made
        for f in {f for _, _, f in i.sounds if f != 255}:
            if any(c[b*4096:b*4096+4096] != rom[b*4096:b*4096+4096] for b in i.blocks(f)): bad.append((n, half, 'recording %d hurt' % f))
        if any(i.notes(p) != was.notes(p) for p in range(16)): bad.append((n, half, 'patterns'))
check('always all of the old or all of the new, and every recording whole', not bad, bad[:3] or 'indexes %s' % sorted(seen)); check('that adds up to the chip', bytes(d) == final)
po = PO(torn); po.run(400); pick(po, 5); po.press(WRITE, SOUND); po.tap(7); po.release(WRITE, SOUND); quiet(po); i = Index(po.flash.d); check('cut off in the very last page, block marks lost: the next save puts them right', not Index(torn).sane() and i.sane() and i.count == Index(torn).count + 1 and i.sounds[7] == i.sounds[4] and i.notes(0) == was.notes(0), (Index(torn).count, i.count, i.sane(), i.sounds[7], i.sounds[4], po.report()[0], po.report()[14:]))
po = PO(final); po.run(400); check('and it starts from what\'s there', po.report()[0] == 'ALL WELL' and not look(po)['filled'] & 5, po.report()[3])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
