#!/usr/bin/env python3
"""Choosing a sound, and the level meter: sampler.bin on an emulated Cortex-M3, with a
made-up memory chip. pip install unicorn numpy pyelftools"""
import os, sys
sys.argv = sys.argv[:1]; os.environ['PARTS'] = ''; HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
source = open(HERE + '/test_sounds.py').read(); exec(source[:source.index("print('1. copying')")])      # Index, look
source = open(HERE + '/test_effects.py').read(); exec(source[:source.index('sweep = {0:')])                 # chip, play, pitch, same
from elftools.elf.elffile import ELFFile
SYM = {s.name: s['st_value'] & ~1 for s in ELFFile(open(FIRMWARE + '.elf', 'rb')).get_section_by_name('.symtab').iter_symbols()}
heard = lambda po, a: np.array(po.out[a:], float)[:, 0]
def done(po, k): po.release(k); po.release(RECORD); po.tap(RECORD)  # since 0.12 it's a press of record that stops it
def lights(po, ms=20):
    """How long each is on, a little at a time"""
    on = {}
    for _ in range(int(ms * 20)):
        po.run(.05)
        for r, (p, n) in enumerate(ROWS):
            for c, (q, m) in enumerate(COLS):
                if po.dout[p] >> n & 1 and not po.dout[q] >> m & 1: on[4*r + c + 1] = on.get(4*r + c + 1, 0) + 1
    return on

print('1. choosing a sound, as stock does'); po = PO(rom); po.run(400); a = len(po.out); po.press(SOUND); po.press(0); po.run(250); on = heard(po, a); po.release(0); po.run(30); a = len(po.out); po.run(400); check('a melodic sound plays while its key is held, and stops with it', abs(on[-4000:]).max() > 3000 and not heard(po, a).any())
po.press(1); po.run(100); po.press(2); po.release(1); po.run(60); h = look(po); check('changing over: the new one goes on', h['sounding'] == 1 << 2, h['sounding']); po.release(SOUND); po.run(60); check('letting go of sound doesn\'t stop it, only its own key', look(po)['sounding'] == 1 << 2); po.release(2); po.run(60); check('   which does', not look(po)['sounding'])
po.tap(3); po.run(150); check('played by itself, it still goes on to its end', look(po)['sounding'] == 1 << 2); po.tap(PLAY); po.tap(PLAY); po.press(SOUND); keys = []
for n in range(19): po.press(8); po.run(30); h = look(po); keys.append((h['key'], h['sounding'])); po.release(8)
check('a drum: its last slice first, then the next with each press, and round', [k for k, s in keys] == [n % 16 for n in range(19)] and all(s >> 8 & 1 for k, s in keys), [k + 1 for k, s in keys]); po.run(300); po.press(8); a = len(po.out); po.release(8); po.run(120); y = np.trim_zeros(heard(po, a)); check('let go of, a slice stops too', len(y) < 50 * 46, '%d ms' % (len(y) / 46.875)); po.release(SOUND); po.run(500)
po.tap(PLAY); po.run(300); po.press(SOUND); po.press(4); po.run(60); po.release(4); po.release(SOUND); po.run(200); check('while patterns play too', look(po)['playing'] and not po.bad)

print('2. the level meter'); po = PO(rom); po.run(400); vol, n, line = [0], [0], [0]
def hear(o): n[0] += 1; v = int(vol[0] * np.sin(n[0] * .09)); return (v, v) if (po.codec.regs.get(8) == 0x81) == bool(line[0]) else (0, 0)
po.hears = hear; po.press(RECORD); po.run(200); h = look(po); check('nothing coming in', h['hold'] == 6 and h['level'] == h['peak'] == h['input'] == 0 and h['left'] > 200, '%.1f s left' % (h['left'] / 10)); got = []
for db in (-48, -36, -24, -12, -6, -1.5):
    vol[0] = 32767 * 10 ** (db / 20); po.run(2200); h = look(po); l = lights(po); got.append((round(84 + db * 8 / 6), h['level'], h['peak'], len(l)))
check('it follows the level, from -48 dB up', all(abs(w - l) <= 2 and abs(w - p) <= 2 for w, l, p, _ in got), [g[:3] for g in got]); check('and on the lights, 3 dB each', all(abs(k - (16 + db / 3)) <= 1.1 for db, (*_, k) in zip((-48, -36, -24, -12, -6, -1.5), got)), [g[3] for g in got])
vol[0] = 40000; po.run(200); h = look(po); check('too loud: it says so', h['input'] & 8 and h['peak'] == 84); vol[0] = 0; po.run(800); h = look(po); check('   and stops saying so', not h['input'] & 8 and h['level'] < 20, h['level'])
vol[0] = 8000; po.run(1700); check('nothing\'s been written', not po.flash.log); po.press(6); po.run(400); h = look(po); check('then a number: it records, with the time going down', h['input'] & 4 and h['so_far'] >= 2 and h['slot'] == 6 and h['level'] > 60, (h['so_far'], h['left'])); po.release(6); po.run(900); h2 = look(po); po.release(RECORD); po.run(300); h3 = look(po); check('both let go: it goes on', h2['input'] & 4 and h2['so_far'] > h['so_far'] + 6 and h3['input'] & 4 and h3['so_far'] > h2['so_far'], h3['so_far']); po.tap(RECORD); po.run(3500); i = Index(po.flash.d); s = i.sounds[6]; check('until record\'s pressed again', s[2] != 255 and 1.3 < s[1] / 23437.5 < 1.8 and i.sane(), '%.2f s' % (s[1] / 23437.5))
po.press(RECORD); po.press(7); po.run(900); done(po, 7); po.run(3500); s = Index(po.flash.d).sounds[7]; check('held all along: just the same', .75 < s[1] / 23437.5 < 1, '%.2f s' % (s[1] / 23437.5)); line[0] = 1; po.line_in = 1; po.run(700); po.press(RECORD); po.run(900); h = look(po); check('line in is measured too', h['input'] == 1 and h['level'] > 60, h['level']); po.release(RECORD); po.run(300); check('nothing wrong with the hardware\'s use', not po.bad and not po.flash.bad, po.bad or '')
po = PO(rom); po.run(400); po.hears = lambda o: (9000, -9000) if po.codec.regs.get(8) == 0x90 else (0, 0); po.press(RECORD); po.tap(WRITE); po.tap(BPM); po.tap(BPM); po.release(RECORD); po.run(100); a = po.codec.regs[8]; po.press(RECORD); po.run(300); b = po.codec.regs[8]; l = look(po)['level']; po.release(RECORD); po.run(100); check('following sync, it changes to the microphone to measure it, and back', (a, b, po.codec.regs[8]) == (0x81, 0x90, 0x81) and l > 60, (hex(a), hex(b), l))

print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
