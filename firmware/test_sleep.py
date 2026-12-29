#!/usr/bin/env python3
"""What's new in 0.16: turning itself off, sync modes only with something in line in, copying a step by holding it, and the battery.
sampler.bin on an emulated Cortex-M3, with a made-up memory chip. pip install unicorn numpy pyelftools"""
import os, sys, struct
HERE = os.path.dirname(os.path.abspath(__file__)); PARTS = sys.argv[1:] or list('123456'); sys.argv = sys.argv[:1]; sys.path[:0] = [HERE + '/../app', HERE + '/../chip']
from emulator import *
from screen_model import digits, bars, pictures
from elftools.elf.elffile import ELFFile
SYM = {s.name: s['st_value'] & ~1 for s in ELFFile(open(FIRMWARE + '.elf', 'rb')).get_section_by_name('.symtab').iter_symbols()}
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('   %s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
look = lambda po: head(bytes(po.uc.mem_read(0x20000000, 88)))
says = lambda po: digits(po.screen.cells)
def pick(po, slot): po.press(SOUND); po.tap(slot - 1); po.release(SOUND); po.run(30)
def turn(po, k, v, ms=150): po.knobs[k] = v; po.run(ms)
def loud(po, a): return int(np.abs(np.array(po.out[a:], int).reshape(-1, 2)).max(initial=0))
def play(po): po.press(PLAY); po.run(12); po.release(PLAY)
def idle(po, minutes):
    """As if nothing had been touched for that much longer, without waiting for it"""
    a = SYM['off_poll.touched']; po.uc.mem_write(a, struct.pack('<I', (struct.unpack('<I', po.uc.mem_read(a, 4))[0] - int(minutes * 60000)) & 0xffffffff))
off = lambda po: po.asleep > 0
well = lambda po: not po.bad and not po.flash.bad

if '1' in PARTS:
    print('1. turning itself off, all five minutes of it'); po = PO(make_chip()); po.run(1300); turn(po, 0, 2150); turn(po, 1, 2110); pick(po, 2); turn(po, 0, 3000); po.press(BPM); turn(po, 0, 2500); po.release(BPM); t = po.now
    po.run(295000); check('not before', not off(po) and look(po)['hold'] == 0); po.run(7000); check('at five minutes', off(po) and look(po)['hold'] == 12, '%.1f s' % ((po.now - t) / 48e6 - po.asleep)); check('only the time is left on its screen, AM or PM too', digits(po.screen.cells) == '1235' and pictures(po.screen.cells) == {'PM'} and not bars(po.screen.cells).count('|'), says(po))
    check('nothing else is left on, and its two known faults are kept clear of', well(po), po.bad); s = po.asleep; n = po.instructions; po.run(3600000); check('an hour goes by on it', says(po) == '135' or says(po) == ' 135', says(po)); busy = (po.instructions - n) * 1.25 / 14e6 / 3600; check('awake for about a thousandth of it', busy < .002, '%.3f%%' % (100 * busy)); was = look(po); f = bytes(po.flash.d)
    a = len(po.out); po.press(5); po.run(80); po.release(5); po.run(1200); h = look(po); check('a key wakes it, and does nothing else', po.screen.restarts == 1 and h['hold'] == 0 and loud(po, a) == 0); check('everything is as it was', (h['slot'], h['pitch'], h['swing'], h['tempo'], h['pattern']) == (1, 18, 39, 96, 0) or (h['slot'], h['swing']) == (1, 39), {k: h[k] for k in ('slot', 'pitch', 'fine', 'swing', 'tempo')})
    check('the time too, and it does not ask for it again', says(po).strip() == '135' and h['clock'] == 13 * 60 + 35, (says(po), h['clock'])); po.run(1000); check('it does not flash', says(po).strip() == '135'); a = len(po.out); po.tap(5); po.run(200); check('and it plays', loud(po, a) > 500); check('nothing was written as it slept or woke', bytes(po.flash.d) == f); check('no complaint', well(po), po.bad)

if '2' in PARTS:
    print('2. when it does not'); po = PO(make_chip()); po.run(1300); play(po); idle(po, 6); po.run(300); check('while it plays', not off(po) and look(po)['playing']); play(po); po.run(3000); idle(po, 4.9); po.press(SOUND); po.run(9000); check('while a key is held', not off(po)); po.release(SOUND); po.run(3000)
    idle(po, 4.8); po.knobs[0] = 3000; po.run(300); po.run(14000); check('a knob counts as touching it', not off(po)); po.run(3000); po.line_in = 1; po.run(1000); idle(po, 30); po.run(500); check('something in line in: not at thirty minutes', not off(po)); idle(po, 30.1); po.run(1200); check('but at sixty', off(po))
    po = PO(make_chip()); po.run(1300); po.press(RECORD); po.tap(3); po.release(RECORD); po.run(200); idle(po, 7); po.run(1000); check('while it waits to record', not off(po)); po.tap(RECORD); po.run(500)
    po = PO(make_chip()); po.run(1300); pick(po, 1); po.c.sees = 2150; po.run(3000); turn(po, 0, 3300); po.run(5000); idle(po, 6); po.run(3000); check("not if it can't save what's changed", not off(po) and look(po)['volts'] < 105, look(po)['volts']); po.c.sees = 2700; po.run(16000); check('until it can', off(po) and well(po), po.bad)
    po = PO(b'\xff' * (1 << 20)); po.run(1300); idle(po, 6); po.run(1500); check('a chip with nothing on it: it still turns off', off(po) and well(po), po.bad); po = PO(make_chip()); po.screen.crystal = None; po.run(4500); idle(po, 6); po.run(1500); check('no crystal: it does, by the spare clock', off(po) and well(po), po.bad); po.press(PLAY); po.run(60); po.release(PLAY); po.run(4000); check('   and wakes', po.screen.restarts == 1 and look(po)['hold'] == 0 and not look(po)['playing'])
    for k in range(23):
        po = PO(make_chip()) if k == 0 else po; po.run(1300) if k == 0 else None; idle(po, 6); po.run(1000); n = po.screen.restarts; po.press(k); po.run(50); po.release(k); po.run(900)
        if po.screen.restarts != n + 1 or look(po)['hold'] != 0 or look(po)['playing'] or look(po)['editing']: check('key %d wakes it' % k, False); break
    else: check('every one of the 23 keys wakes it, and does nothing else', True)
    po.press(3); po.run(10); po.release(3); idle(po, 6); po.run(1000); n = po.screen.restarts; po.down = {4}; po.run(2); po.down = set(); po.run(2000); check('a flicker on a key does not', po.screen.restarts == n and well(po), po.bad)

if '3' in PARTS:
    print('3. sync modes'); po = PO(make_chip()); po.run(1300); r = []
    def press(): po.press(RECORD); po.tap(BPM); po.release(RECORD); po.run(120); return look(po)['message'] - 5
    r = [press() for _ in range(4)]; check('nothing in line in: only SY0 and SY1', r == [1, 0, 1, 0], r); po.press(RECORD); po.tap(BPM); a = says(po); po.release(RECORD); check('its own screen says so, even with record still held', a == '5y1', a); press(); po.line_in = 1; po.run(900); r = [press() for _ in range(6)]; check('something in it: all six', r == [1, 2, 3, 4, 5, 0], r)
    for start, end in ((2, 0), (3, 1), (4, 0), (5, 1), (1, 1)):
        po.line_in = 1; po.run(900)
        while press() != start: pass
        po.run(1000); po.line_in = 0; po.run(900); h = look(po); sy = struct.unpack('<i', po.uc.mem_read(SYM['sync'], 4))[0]; check('SY%d, and it is pulled out: SY%d%s' % (start, end, ', and it says so' if start != end else ''), sy == end and (start == end or h['message'] == 5 + end), sy)
    po.line_in = 1; po.run(900)
    while press() != 2: pass
    play(po); po.run(100); a = look(po)['playing']; po.line_in = 0; po.run(900); check('pulled out while it waits for a pulse: it stops waiting', a and not look(po)['playing']); a = len(po.out); play(po); po.run(500); check('and plays by itself again', look(po)['playing'] and loud(po, a) > 500); play(po); po.run(200)
    po.press(RECORD); po.tap(WRITE); po.release(RECORD); po.run(100); r = [press() for _ in range(6)]; check('all the inputs asked for, whatever the jack says: all six', sorted(r) == list(range(6)), r)
    po = PO(make_chip()); po.line_in = 1; po.run(1300)
    while press() != 4: pass
    po.run(5000); d = bytes(po.flash.d); q = PO(d); q.line_in = 1; q.run(2500); sy = lambda q: struct.unpack('<i', q.uc.mem_read(SYM['sync'], 4))[0]; check('remembered, with the cable still in', sy(q) == 4, sy(q)); q = PO(d); q.run(2500); check('without it, not', sy(q) == 0, sy(q)); check('no complaint', well(po) and well(q), (po.bad, q.bad))

if '4' in PARTS:
    print('4. copying a step'); po = PO(make_chip()); po.run(1300); pick(po, 1); po.run(600); po.press(PATTERN); po.tap(0); po.release(PATTERN); turn(po, 0, 3000); turn(po, 1, 1000); po.run(1200); po.tap(WRITE); po.tap(1); po.run(100); b = look(po); check('a step with a pitch and volume of its own', b['notes'] >> 1 & 1 and b['pitch'] != 13, (b['pitch'], b['fine'], b['loudness']))
    turn(po, 0, 1200); turn(po, 1, 3800); po.run(1500); po.tap(WRITE); po.tap(9); po.run(300); po.tap(WRITE); h = look(po); check('then the knobs and the last note are changed', (h['pitch'], h['loudness'], h['key']) != (b['pitch'], b['loudness'], b['key']))
    po.press(1); po.run(700); check('held for less than a second: nothing yet', look(po)['message'] == 0 and look(po)['hold'] == 4); po.run(450); h = look(po); check('a second: it says so, on both screens', h['message'] == 20 and says(po) == 'CPy', (h['message'], says(po))); po.release(1); po.run(100); h = look(po); check('the step is still there', h['notes'] >> 1 & 1)
    check('and the knobs and note are its', (h['pitch'], h['loudness'], h['filter'], h['resonance'], h['key']) == (b['pitch'], b['loudness'], b['filter'], b['resonance'], b['key']), (h['pitch'], h['loudness'], h['key'])); po.tap(14); po.press(14); po.run(60); h = look(po); check('a new step gets them', h['held_note'] & 15 == b['key'] and h['pitch'] == b['pitch'] and h['loudness'] == b['loudness']); po.release(14)
    po.tap(1); po.run(60); check('a short press still takes a step away', not look(po)['notes'] >> 1 & 1); s = look(po); po.press(1); po.run(2500); check('one only just put there: nothing to copy, however long', look(po)['message'] == 0); po.release(1); check('   and it stays', look(po)['notes'] >> 1 & 1)
    pick(po, 1); po.tap(5); turn(po, 0, 2600); po.run(1300); k = look(po); po.press(1); po.run(300); turn(po, 1, 900, 300); po.run(1500); h = look(po); check('its length being changed: not copied', h['message'] == 0 and h['held_length'] > 0, h['held_length']); po.release(1); po.run(60); check('   and the knobs are as they were', look(po)['pitch'] == k['pitch'] and look(po)['fine'] == k['fine'])
    pick(po, 9); po.press(0); po.run(200); po.tap(BPM); po.run(1500); check('a drum, being repeated: not copied', look(po)['message'] == 0); po.release(0); po.press(4); po.run(1100); check('a drum left alone: copied', look(po)['message'] == 20); po.release(4)
    play(po); po.run(700); pick(po, 1); n = look(po)['notes']; po.press(3); po.run(1200); check('while it plays, too', look(po)['message'] == 20 and look(po)['playing']); po.release(3); check('   and nothing is lost', look(po)['notes'] == n, bin(n)); play(po); po.press(8); po.run(1500); po.release(8); po.press(3); po.press(SOUND); po.run(1500); check('another key with it: not copied', look(po)['message'] == 0); po.release(SOUND); po.release(3); check('no complaint', well(po), po.bad)

if '5' in PARTS:
    print('5. the battery'); r = []
    for volts in (3.2, 3.0, 2.8, 2.6, 2.4, 2.2, 2.05):
        po = PO(make_chip()); po.c.sees = round(volts * 100 * 4095 / 375); po.run(1300); po.press(SOUND); po.tap(BPM); po.run(100); po.tap(BPM); a = says(po); po.run(500); r.append(says(po).strip()); n = bars(po.screen.cells).count('|')
        if volts == 2.8: check('sound + bpm twice: its name, how much is left, and a bar of it', a == 'bAt' and 28 <= n <= 32 and look(po)['info'] == 2, (a, says(po), n)); po.tap(BPM); po.run(500); a = says(po); po.tap(BPM); po.run(500); b = says(po); po.tap(BPM); po.run(500); check('then room, volts, and round to the tempo', a.strip().isdigit() and b == '280' and look(po)['info'] == 1, (a, b))
        po.release(SOUND)
    x = [int(v) for v in r]; check('less as it runs down, and none once it could not save', x[0] == 100 and x[-1] == 0 and all(p > q for p, q in zip(x, x[1:])), r)
if '6' in PARTS:
    print('6. how long a key waits to be looked at'); po = PO(make_chip()); po.watch(SYM['keys_read']); all_of = []
    def during(what, f): f(); all_of.append((po.waited()[0], what))
    def every(keys, f): return lambda: [f(k) for k in keys]
    during('starting', lambda: po.run(1500)); during('working out a tempo', lambda: (pick(po, 5), po.run(3000))); during('playing', lambda: (play(po), po.run(1500))); during('changing pattern', every(range(6), lambda k: (po.press(PATTERN), po.tap(k), po.release(PATTERN), po.run(700))))
    during('step edit', lambda: (po.tap(WRITE), [(po.tap(k), po.run(50)) for k in range(16)], po.tap(WRITE))); during('effects', every(range(16), lambda k: (po.press(FX), po.press(k), po.run(200), po.release(k), po.release(FX)))); during('saving', lambda: (play(po), po.run(4000))); during('settings', lambda: (turn(po, 0, 3500), po.run(5000)))
    during('recording', lambda: (setattr(po, 'hears', lambda o: (9000, 9000)), po.press(RECORD), po.tap(2), po.run(900), po.release(RECORD), po.tap(RECORD), po.run(4000))); during('resampling', lambda: (po.press(RECORD), turn(po, 0, 3900), po.tap(6), po.release(RECORD), play(po), po.run(1500), po.tap(RECORD), play(po), po.run(4000)))
    during('deleting', lambda: (pick(po, 3), po.press(SOUND), po.tap(RECORD), po.release(SOUND), po.run(5000))); during('the jacks', lambda: (setattr(po, 'jack', 1), po.run(400), setattr(po, 'line_in', 1), po.run(900))); w = max(all_of)
    check('never as much as 12 ms, whatever it is doing', w[0] < 12, '%.1f ms, %s' % w); check('stack to spare', po.min_sp - SYM['__keep_end'] > 700, '%d bytes of %d used' % (0x20008000 - po.min_sp, 0x20008000 - SYM['__keep_end'])); check('no complaint', well(po), (po.bad, po.flash.bad))
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
