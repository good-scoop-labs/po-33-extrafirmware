#!/usr/bin/env python3
"""Everything new in 0.18: the lights as stock has them, keys that don't set off a recording, a pitch that follows the tempo, and how each drum's cut. sampler.bin on an
emulated Cortex-M3 and made-up memory chips. pip install unicorn numpy pyelftools. PARTS=3 runs only part 3"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); WANTED = os.environ.get('PARTS', '123456'); os.environ['PARTS'] = '-'; sys.path.insert(0, HERE)
source = open(HERE + '/test_menus.py').read(); exec(source[:source.index("if '1' in PARTS")])          # turn, clean, pitch, tone, fresh
source = open(HERE + '/test_grades.py').read(); exec(source[source.index('def decode'):source.index("if '1' in PARTS")])  # Ear, settings, choose, arm, stop
RISES = lambda x: sum(b and not a for a, b in zip(x, x[1:]))
from elftools.elf.elffile import ELFFile
LED = next(x['st_value'] for x in ELFFile(open(HERE + '/sampler.elf', 'rb')).get_section_by_name('.symtab').iter_symbols() if x.name == 'led')
def lit(po, ms):
    """How bright each light is over that long: 40 is bright, 10 dim"""
    got = {}
    for _ in range(ms // 2):
        po.run(2)
        for k, v in enumerate(po.uc.mem_read(LED, 16)): got[k + 1] = got.get(k + 1, 0) + (0, 10, 40)[v] * 2 / ms
    return {k: v for k, v in got.items() if v}
def watch(po, k, ms): 
    """How brightly light k is lit, each 8 ms"""
    return [lit(po, 8).get(k, 0) for _ in range(ms // 8)]
def flashes(x): top = max(x); return RISES([v > top * .6 for v in x])
def menu(po, a=None, b=None):
    about(po)
    if a is not None: dial(po, 0, lambda h: h['chops'] >> 5 & 1, int(a > 2048))
    if b is not None: dial(po, 1, lambda h: h['chops'] & 31, b // 256 + 1)
    h = look(po); about(po, 0); return h
at = lambda n: (n - 1) * 256 + 128
cut = lambda po, slot: [Index(po.flash.d).sounds[drum(slot, n)] for n in range(1, 17)]
def evenly(a, e, n): return [(a + (e - a) * i // n + (i > 0), a + (e - a) * (i + 1) // n) for i in range(n)]
spans = lambda s: [(a, e) for a, e, f in s if f != 255]
def joined(s, a, e): s = spans(s); return s[0][0] == a and s[-1][1] == e and all(x[1] + 1 == y[0] and x[1] > x[0] for x, y in zip(s, s[1:]))

if '1' in WANTED:
    print('1. lights'); po = PO(rom); po.run(1400); pick(po, 1); po.press(SOUND); po.run(40); x = watch(po, 1, 1280); y = watch(po, 9, 640); check('sound held: the one chosen flashes, three times a second', 3 <= flashes(x) <= 5, flashes(x)); check('   between bright and dim, since it has something', min(x) > 0 and max(x) > 3 * min(x), (min(x), max(x))); check('   and the others that have something are dim, and still', max(y) < max(x) / 3 and min(y) > 0, (min(y), max(y)))
    empty = next(k for k in range(16) if not look(po)['filled'] >> k & 1); po.release(SOUND); pick(po, empty + 1); po.press(SOUND); po.run(40); x = watch(po, empty + 1, 960); check('an empty one: between bright and nothing', min(x) == 0 and flashes(x) >= 2); po.release(SOUND)
    po.press(PATTERN); po.run(40); n = look(po)['pattern'] + 1; x = watch(po, n, 960); check('pattern held: the same', flashes(x) >= 2 and max(x) > 30, (n, flashes(x))); po.tap(6); x = watch(po, 7, 960); check('   another chosen: that one instead', flashes(x) >= 2 and max(watch(po, n, 480)) < max(x) / 2); po.release(PATTERN); po.run(40)
    pick(po, 1); po.press(SOUND); po.press(FX); po.tap(1); po.release(FX); po.run(40); x = watch(po, 2, 1024); check("one that's muted only blinks", 0 < sum(v > 0 for v in x) < len(x) / 3, sum(v > 0 for v in x) / len(x)); po.press(FX); po.tap(1); po.release(FX); po.release(SOUND); po.run(40)
    def runs(po):
        """The bright light each 10 ms, and the step it says it's at"""
        got = []
        for _ in range(290): l = lit(po, 10); s = look(po)['step']; b = [k for k in l if l[k] > 25]; got.append((b, s + 1 if s < 16 else 0))
        return got
    for slot in (1, 9):
        po = PO(rom); po.run(1400); pick(po, slot); po.tap(PLAY); po.run(300); g = runs(po); seen = [b[0] for b, s in g if len(b) == 1]; order = [s for i, s in enumerate(seen) if i == 0 or s != seen[i-1]]
        check('playing, not in step edit, sound %d: 1 to 16 in turn' % slot, len(order) >= 16 and all(b == a % 16 + 1 for a, b in zip(order, order[1:])), order); check('   one at a time, the step that is sounding', sum(b == [s] for b, s in g) > .8 * len(g), sum(b == [s] for b, s in g) / len(g))
    po.press(SOUND); po.run(30); l = lit(po, 300); check('sound held as it plays: the sounds, not the steps', set(l) == {k + 1 for k in range(16) if look(po)['filled'] >> k & 1}, l); po.release(SOUND); po.tap(PLAY); po.run(1500); check('stopped: just the one chosen', set(lit(po, 40)) == {9}, lit(po, 40)); check('all well', clean(po))

if '2' in WANTED:
    print('2. keys while it waits to record')
    for on in ('mic', 'line'):
        po = PO(rom); po.line_in = on == 'line'; po.run(1500); ear = Ear(po, on=on); quietly = lambda k: 20 * np.sin(k / 9)
        spikes = []; ear.wave = lambda k: quietly(k) + sum(12000 * np.exp(-(k - c) / 500) * (1 if k & 8 else -1) for c in spikes if 0 <= k - c < 4000)
        spike = lambda ms=0: spikes.append(ear.k + int(ms * 46.875))
        choose(po, trigger=6); po.press(RECORD); po.run(400); check('%s: record held, the meter is quiet' % on, look(po)['level'] < 30, look(po)['level']); spike(-4); po.press(5); po.run(150); spike(); po.release(5); po.run(60); spike(); po.release(RECORD); po.run(400); h = look(po); check('   the keys that ask for it do not set it off', h['input'] & 6 == 2, h['input']); worst = 0; ups = 0
        for keys in ((SOUND, 3), (SOUND, 11), (PATTERN, 2), (BPM,), (FX,), (WRITE,), (PLAY,), (4,), (SOUND, FX, 8)):
            for k in keys:
                spike(-3); po.down |= {k}
                for _ in range(12): po.run(12); worst = max(worst, look(po)['level'], look(po)['peak'])
            for k in keys[::-1]: 
                spike(-2); po.down -= {k}
                for _ in range(12): po.run(12); worst = max(worst, look(po)['level'], look(po)['peak'])
            ups += look(po)['input'] & 4
        check('   nor do sound and a number, or any others: down or up', not ups and look(po)['input'] & 6 == 2, look(po)['input']); check('   nor is it seen on the meter', worst < 35, worst)
        ear.wave = lambda k: 9000 * np.sin(k / 12); po.run(60); check('   and what it is waiting for does', look(po)['input'] & 4); po.run(700); stop(po); po.run(3500); i = Index(po.flash.d); a, e, f = i.sounds[5]; check('   all of it', f != 255 and e - a > 23437 * .6 and i.sane(), e - a); check('   all well', clean(po))
    po = PO(rom); po.run(1500); ear = Ear(po, lambda k: 9000 * np.sin(k / 12)); choose(po, trigger=6); arm(po, 6); po.run(250); check('noise from the start: it still starts by itself, once the keys are done with', look(po)['input'] & 4); po.run(500); a = look(po)['so_far']; po.tap(SOUND); po.run(300); check("a key once it's well under way doesn't stop or restart it", look(po)['so_far'] > a and look(po)['input'] & 4); stop(po)
    po = PO(rom); po.run(1500); choose(po, source=3000, trigger=3); arm(po, 6); po.run(400); worst = 0; po.press(SOUND); po.press(0)
    for _ in range(20): po.run(16); worst = max(worst, look(po)['level'])
    po.release(0); po.release(SOUND); po.run(100); worst = max(worst, look(po)['level']); check('INT: a sound heard as it is chosen is not on the meter either, and does not start it', worst < 8 and look(po)['input'] & 6 == 2, (worst, look(po)['input'])); po.press(4); po.run(80); check('   but one that is played does', look(po)['input'] & 4 and look(po)['level'] > 8); po.release(4); stop(po); po.run(100); check('   all well', clean(po))

if '3' in WANTED:
    print('3. a pitch that follows the tempo'); drums = loops.make('boom', 100, 1); hz = 700.0; beat = np.zeros(len(drums)); L = len(drums) // 16
    for i in range(0, 16, 2): beat[i*L:i*L+1400] = tone(hz, 1400, 700)
    c = fresh(fresh(rom, 1, drums), 9, drums)
    def tempo_to(po, v): po.press(BPM); turn(po, 1, int((v - 60 + .5) * 4096 / 181)); po.release(BPM); po.run(40); return look(po)['tempo']
    def lasts(po, k=4):
        """How long that key's sound is, in 48000ths: from its first sample to its last"""
        po.run(20); a = len(po.out); po.press(k); po.release(k); po.run(4200); x = np.abs(np.array(po.out[a:], float)[:, 0]); n = np.flatnonzero(x > 0); po.tap(PLAY); po.tap(PLAY); return n[-1] - n[0]
    def wait(po):
        for _ in range(400):
            if look(po)['sample_tempo'] != 0xffff: return
            po.run(50)
    po = PO(c); po.run(1400); pick(po, 1); quiet(po, 3000); wait(po); h = look(po); check('its own tempo is found first', abs(h['sample_tempo'] - 1000) < 5, h['sample_tempo']); t = tempo_to(po, 120); turn(po, 0, 3950); h = look(po); check('the knob nearly all the way: an octave up, and not following', (h['pitch'], h['fine']) == (25, 0) and not h['ways'] & 16, (h['pitch'], h['fine'], h['ways'])); po.knobs[0] = 4080; po.run(100); h = look(po); check('all the way: it follows', h['ways'] & 16 and h['turned'] == 1, h['ways'])
    po.run(100); h = look(po); check('   it says its tempo is now the pattern\'s', abs(h['sample_tempo'] - 10 * t) <= 1, (h['sample_tempo'], t)); st = 12 * np.log2(t / 100); check('   and what pitch that makes', abs((h['pitch'] - 13) + h['fine'] / 10 - st) < .11, (h['pitch'], h['fine'], round(st, 2)))
    q = PO(c); q.run(1400); pick(q, 1); po.run(1000); po.tap(PLAY); po.tap(PLAY); own, now = lasts(q), lasts(po); check('   one bar of it takes one bar: to a hundredth', abs(now / own - 100 / t) < .003, (own, now, round(own / now * 100, 2)))
    for v in (80, 143, 240): t = tempo_to(po, v); po.run(100); h = look(po); now = lasts(po); check('the tempo changed to %d: so does it, by itself' % t, abs(now / own * t / 100 - 1) < .003 and abs(h['sample_tempo'] - 10 * t) <= 1, round(own / now * 100, 2))
    po.press(BPM); turn(po, 1, 1370); po.knobs[1] += 25; po.run(60); po.release(BPM); po.run(100); h = look(po); check('one BPM more is one BPM more', h['tempo'] in (121, 122) and h['sample_tempo'] == 10 * h['tempo'] and abs(lasts(po) / own * h['tempo'] / 100 - 1) < .003, (h['tempo'], h['sample_tempo']))
    t = tempo_to(po, 120); a = len(po.out); po.press(4); po.release(4); po.run(200); tempo_to(po, 150); po.run(2500); n = np.flatnonzero(np.abs(np.array(po.out[a:], float)[:, 0]) > 0); d = n[-1] - n[0]; check('as it sounds: it goes with it', own * 100 / 150 * 1.02 < d < own * 100 / 120 * .99, (d, own)); tempo_to(po, 120)
    x = lasts(po, 5); check('another key: up from there', abs(x / (own * 100 / 120) * 2 ** (2 / 12) - 1) < .01, round(x / own, 3)); po.press(WRITE); po.run(20); po.tap(PLAY); turn(po, 0, 1500); po.release(WRITE); check('the knob for the steps leaves it following', look(po)['ways'] & 16); po.tap(PLAY); po.run(1500)
    pick(po, 2); check('it is for that sound only', not look(po)['ways'] & 16); pick(po, 9); quiet(po, 3000); wait(po); turn(po, 0, 4090); po.run(100); h = look(po); check('a drum: all of it does', h['ways'] & 16 and abs(h['sample_tempo'] - 1200) <= 1, h['sample_tempo']); quiet(po, 6000); i = Index(po.flash.d); check('saved, and nothing of stock\'s changed', i.sane() and i.sounds == Index(c).sounds)
    p2 = PO(bytes(po.flash.d)); p2.run(1400); pick(p2, 1); h = look(p2); check('there after a restart, at once', h['ways'] & 16 and h['sample_tempo'] == 1200 and abs(lasts(p2) / own * 1.2 - 1) < .003, (h['ways'], h['sample_tempo'])); turn(p2, 0, 1976); h = look(p2); check('the knob turned back: it stops following', not h['ways'] & 16 and (h['pitch'] - 13) * 10 + h['fine'] == 0, (h['pitch'], h['fine'])); turn(p2, 0, 4080); p2.run(1200); p2.press(FX); turn(p2, 0, 900); p2.release(FX); h = look(p2); check('FX and the knob: back to how it was recorded', not h['ways'] & 16 and (h['pitch'], h['fine']) == (13, 0))
    turn(p2, 0, 4080); p2.run(1300); p2.press(SOUND); p2.run(30); p2.knobs[0] = 3940; p2.run(100); h = look(p2); check('sound held: slowly, on from the pitch it had', not h['ways'] & 16 and 25 < (h['pitch'] - 13) * 10 + h['fine'] < 33, (h['pitch'], h['fine'])); p2.release(SOUND)
    turn(p2, 0, 4080); p2.press(RECORD); p2.press(SOUND); p2.release(SOUND); p2.release(RECORD); p2.run(200); check('deleted: it does not any more', not look(p2)['ways'] & 16)
    hit = fresh(rom, 1, loops.one_hit()); p3 = PO(hit); p3.run(1400); pick(p3, 1); quiet(p3, 2000); wait(p3); x = lasts(p3); turn(p3, 0, 4080); p3.run(100); h = look(p3); check('one with no beat: it says so, and plays as it was recorded', h['ways'] & 16 and h['sample_tempo'] == 0 and h['pitch'] == 13 and abs(lasts(p3) - x) < 30, (h['sample_tempo'], h['pitch']))
    # in a pattern whose steps have pitches of their own
    d = bytearray(c); q = d[250*4096+0x5ba:250*4096+0x5be]
    for st in range(16):
        for s in range(16): d[q[0]*4096 + 48*st + 3*s:q[0]*4096 + 48*st + 3*s + 3] = bytes(3); d[q[3]*4096 + 16*st + s] = 0
    d[q[0]*4096:q[0]*4096+3] = (18 | 32 << 6 | 63 << 12 | 32 << 18).to_bytes(3, 'little'); d[q[3]*4096] = 0xf4; d[250*4096+0x539] = 120; d[250*4096+0x5be] = 0; d[250*4096+0x63e] = 1
    po = PO(bytes(d)); po.run(1400); pick(po, 1); quiet(po, 2500); wait(po); t = tempo_to(po, 130); turn(po, 0, 4080); po.run(1200); a = len(po.out); po.tap(PLAY); po.run(int(3.2 * 240000 / t)); x = heard(po, a); n0 = np.flatnonzero(np.abs(x) > 0)[0]; bar = 60 / t * 4 * RATE; y = [np.abs(x[int(n0 + bar * i):int(n0 + bar * i) + int(bar) - 300]) for i in range(2)]; check('a bar of it in a pattern fills the bar exactly, whatever pitch the step has', max(abs(np.flatnonzero(z > 0)[-1] - own * 100 / t) for z in y) < 60, [int(np.flatnonzero(z > 0)[-1] - own * 100 / t) for z in y]); check('all well', clean(po) and clean(p2) and clean(p3), po.report()[7:9])

if '4' in WANTED:
    print("4. how each drum's cut"); drums = loops.make('boom', 100, 2); st = 15 / 100 * 23437.5; c = fresh(rom, 9, drums); n = len(drums) - 1; hits = [i * st for i in range(32) if sum(r[i % 16] != '.' for r in loops.KINDS['boom'][:2])]
    near = lambda s: sum(min(abs(a - i * st) for i in range(33)) < 260 for a, e in spans(s)[1:])
    po = PO(c); po.run(1400); pick(po, 9); about(po); h = look(po); check('sound + bpm: how it is cut, and into 16 to begin with', h['hold'] == 10 and h['chops'] == 16, (h['hold'], h['chops'])); before = Index(po.flash.d).sounds; about(po, 0); quiet(po, 3000); check('   looking changes nothing', Index(po.flash.d).sounds == before)
    h = menu(po, b=at(8)); check('knob B: 8', h['chops'] == 8, h['chops']); quiet(po, 5000); s = cut(po, 9); check('   where the hits are, and the other eight have nothing', len(spans(s)) == 8 and all(f == 255 for a, e, f in s[8:]) and near(s) == 7 and joined(s, 0, n), (len(spans(s)), near(s))); check('   it starts with the strongest: every one on a kick or a snare', sum(min(abs(a - h) for h in hits) < 260 for a, e in spans(s)[1:]) >= 6)
    h = menu(po, a=3500); check('knob A: EVEN', h['chops'] == 8 | 32, h['chops']); quiet(po, 5000); check('   eight the same', spans(cut(po, 9)) == evenly(0, n, 8))
    for k in (1, 3, 16, 5): h = menu(po, b=at(k)); quiet(po, 4000); s = spans(cut(po, 9)); check('   %d' % k, h['chops'] == k | 32 and s == evenly(0, n, k), len(s))
    a = len(po.out); po.tap(5); po.run(200); check('a key with nothing does nothing', np.abs(np.array(po.out[a:], float)).max() == 0); po.tap(2); po.run(100); check('   and one with something plays', look(po)['key'] == 2 and look(po)['sounding'] == 1 << 8)
    po.tap(PLAY); po.tap(PLAY); h = menu(po, a=500, b=at(16)); quiet(po, 5000); s = cut(po, 9); check('AUTO and 16: sixteen, on the steps', h['chops'] == 16 and len(spans(s)) == 16 and near(s) == 15 and joined(s, 0, n), near(s)); check('nothing of the recording was touched', Index(po.flash.d).sane() and Index(po.flash.d).audio(drum(9, 1)) is not None and clean(po))
    menu(po, a=500, b=at(4)); quiet(po, 5000); p2 = PO(bytes(po.flash.d)); p2.run(1400); pick(p2, 9); check('there after a restart', look(p2)['chops'] == 4 and len(spans(cut(p2, 9))) == 4); pick(p2, 10); check('   and only for that one', look(p2)['chops'] == 16); four = spans(cut(p2, 9))
    menu(p2, b=at(6)); check('chosen before anything is there: kept', look(p2)['chops'] == 6)
    # turned quickly, up and down, and with a pattern going
    about(po)
    for v in list(range(0, 4096, 90)) + list(range(4095, 1000, -130)): po.knobs[1] = v; po.run(14)
    dial(po, 1, lambda h: h['chops'] & 31, 4); about(po, 0); quiet(po, 5000); check('turned quickly up and down, and back to 4: the same 4', spans(cut(po, 9)) == four, spans(cut(po, 9))[:4]); po.tap(PLAY); po.run(300); menu(po, a=500, b=at(11)); po.run(3000); r = po.report(); check('as a pattern plays: nothing misses a beat', clean(po), r[7:9]); po.tap(PLAY); quiet(po, 6000); s = cut(po, 9); check('   and it is done', len(spans(s)) == 11 and near(s) >= 9 and joined(s, 0, n), (len(spans(s)), near(s)))
    # recorded, copied, put together from others, trimmed, backwards, deleted
    c1 = fresh(c, 1, drums); po = PO(c1); po.run(1400); pick(po, 12); po.press(RECORD); po.press(SOUND); po.release(SOUND); po.release(RECORD); po.run(300); menu(po, a=3500, b=at(7)); pick(po, 1); po.press(SOUND); po.press(WRITE); po.tap(11); po.release(WRITE); po.release(SOUND); quiet(po, 5000); check('a melodic sound copied to one that is set to 7 and EVEN: that', spans(cut(po, 12)) == evenly(0, n, 7))
    pick(po, 12); po.press(SOUND); po.press(WRITE); po.tap(12); po.release(WRITE); po.release(SOUND); quiet(po, 4000); pick(po, 13); check('a drum to a drum: how it is cut goes too', look(po)['chops'] == 7 | 32 and cut(po, 13) == cut(po, 12))
    ear = Ear(po, lambda k: 9000 * (k % 9000 < 3000) * np.sin(k / 12)); po.run(100); choose(po, trigger=6); arm(po, 12); po.run(2200); stop(po); ear.wave = None; po.run(4500); s = cut(po, 12); check('recorded into: that too', len(spans(s)) == 7 and spans(s) == evenly(0, spans(s)[-1][1], 7) and Index(po.flash.d).sane(), len(spans(s))); menu(po, a=500); quiet(po, 4000); s = cut(po, 12); check('   then AUTO: on the bursts', all(min(abs(a - k * 4500 - b) for k in range(9) for b in (0, 240, -240, 120)) < 600 for a, e in spans(s)[1:]), [a for a, e in spans(s)])
    pick(po, 1); po.press(SOUND); po.press(WRITE); po.tap(8); po.tap(2); po.release(WRITE); po.release(SOUND); quiet(po, 4000); pick(po, 9); b = cut(po, 9); h = menu(po, a=3500, b=at(5)); quiet(po, 4000); check("slices from separate recordings: it's left as it is, and says so", h['chops'] & 64 and cut(po, 9) == b, h['chops'])
    po = PO(c); po.run(1400); pick(po, 9); [po.tap(FX) for _ in range(3)]; po.run(60)
    for k in range(16): po.tap(k); po.run(900); turn(po, 1, 3500)
    menu(po, b=at(4)); po.run(300); po.tap(1); po.run(60); check('all backwards: they still are', look(po)['back'] == 1); po.tap(PLAY); po.tap(PLAY); po.press(RECORD); po.press(SOUND); po.release(SOUND); po.release(RECORD); quiet(po, 4000); check('deleted: back to 16, where the hits are', look(po)['chops'] == 16 and not spans(cut(po, 9))); check('all well', clean(po), po.report()[7:9])
    po = PO(c); po.run(1400); pick(po, 9); po.press(SOUND); po.press(FX); po.run(30); po.tap(1); h = look(po); check('sound + FX: the numbers mute', h['muted'] == 2 and h['hold'] == 15); po.tap(1); turn(po, 0, 100); turn(po, 0, 4000); turn(po, 1, 100); turn(po, 1, 4000); check('   and no knob cuts anything there', look(po)['chops'] == 16); po.press(BPM); po.run(30); check('and with bpm too it is still that', look(po)['hold'] == 15); po.release(BPM); po.release(FX); po.release(SOUND); po.press(BPM); po.tap(FX); turn(po, 0, 3500); po.release(BPM); pick(po, 9); check("SLICES in the BPM menu is for those that have nothing of their own", look(po)['chops'] == 48); menu(po, a=500); po.press(BPM); po.tap(FX); turn(po, 0, 500); turn(po, 0, 3500); po.release(BPM); check('   this has now', look(po)['chops'] == 16, look(po)['chops'])
if '5' in WANTED:
    print('5. the knobs there go on from what it was'); drums = loops.make('boom', 100, 1); c = fresh(rom, 9, drums)
    for where in (0, 700, 2048, 3300, 4095):
        po = PO(c); po.knobs[:] = [where, where]; po.run(1400); pick(po, 9); before = Index(po.flash.d).sounds; about(po); said = set()
        for d in (-200, 200, -190, 180, 0): po.knobs[:] = [min(4095, max(0, where + d))] * 2; po.run(60); said.add(look(po)['chops'])
        about(po, 0); quiet(po, 3000); check('bumped 15 degrees either way, both knobs at %d: nothing changes' % where, said == {16} and Index(po.flash.d).sounds == before, said)
        about(po); got = [dial(po, 1, lambda h: h['chops'] & 31, n) for n in (1, 16, 7, 8, 2)] + [dial(po, 0, lambda h: h['chops'] >> 5, n) for n in (1, 0, 1)]; about(po, 0); check('   and turned on purpose it gets to anything', all(got), got)
    po = PO(c); po.knobs[:] = [2048, 2048]; po.run(1400); pick(po, 9); about(po); dial(po, 1, lambda h: h['chops'] & 31, 8); po.run(1200); v = po.knobs[1]; seen = []
    for k in range(40): po.knobs[1] = v = max(0, v - 30); po.run(16); seen.append(look(po)['chops'])
    check('one at a time, with no jumps', all(0 <= a - b <= 1 for a, b in zip([8] + seen, seen)) and seen[-1] < 8, seen); about(po, 0)
    po.press(BPM); po.press(SOUND); po.run(40); check('bpm first and then sound: the same', look(po)['hold'] == 10 and look(po)['tempo'] == look(PO(c))['tempo'] or look(po)['hold'] == 10); t = look(po)['tempo']; turn(po, 1, 200); turn(po, 1, 3900); check('   and there the knob is not for the tempo', look(po)['tempo'] == t); po.release(SOUND); turn(po, 1, 1000); check('   with sound let go it is', look(po)['tempo'] != t); po.release(BPM); check('all well', clean(po))

if '6' in WANTED:
    print('6. two ways to mute'); long = np.concatenate([tone(300 + 20 * k, 2343, 9000) for k in range(30)]); d = fresh(fresh(fresh(fresh(fresh(rom, 1, long), 2, long), 3, long), 4, long), 5, long); way = lambda h: h['muting']
    def mute(po, *ks): po.press(SOUND); po.press(FX); [po.tap(k - 1) for k in ks]; po.release(FX); po.release(SOUND); po.run(12)
    def muting(po, w): po.press(SOUND); po.press(FX); po.run(40); got = dial(po, 0, way, w); po.release(FX); po.release(SOUND); po.run(40); return got
    twin, po = PO(d), PO(d); [(q.run(1400), pick(q, 1), quiet(q, 3500)) for q in (twin, po)]; check('audio to begin with', way(look(po)) == 0)
    a, b = len(twin.out), len(po.out); [(q.press(4), q.release(4), q.run(300)) for q in (twin, po)]; mute(po, 1); m = len(po.out); po.run(400); x = heard(po, m); check('AUDIO: silent within 15 ms', not x[700:].any() and np.abs(x).max() < 3000, np.abs(x).max()); jump = np.abs(np.diff(heard(po, b))).max(); check('   with no click', jump <= np.abs(np.diff(heard(twin, a))).max() * 1.05, jump); check('   it runs on: its place can be seen to move', look(po)['sounding'] & 1)
    mute(po, 1); u = len(po.out); po.run(700); twin.run(2200); x, y = heard(po, b), heard(twin, a); s = u - b + 1400; n = min(len(x) - s, 20000); off = min(range(-3, 4), key=lambda o: np.abs(x[s:s+n] - y[s+o:s+o+n]).max()); check('   heard again: just where it would have been, sample for sample', np.abs(x[s:s+n] - y[s+off:s+off+n]).max() <= 1 and np.abs(y[s:s+n]).max() > 1000, (off, np.abs(x[s:s+n] - y[s+off:s+off+n]).max())); jump = np.abs(np.diff(x[u-b-2000:u-b+4000])).max(); check('   and with no click either', jump <= np.abs(np.diff(y)).max() * 1.1, (jump, np.abs(np.diff(y)).max())); quiet(po, 4000)
    mute(po, 1); a = len(po.out); po.press(4); po.release(4); po.run(200); check('played while muted: not heard', not heard(po, a)[-4000:].any() and look(po)['message'] == 18); mute(po, 1); po.run(60); check('   and then it is, part way through', np.abs(heard(po, a)[-1500:]).max() > 500); quiet(po, 4000)
    # five at once, when only four can be: what's muted gives way, and never takes a place
    mute(po, 1)
    def play(po, k): po.press(SOUND); po.press(k - 1); po.release(k - 1); po.release(SOUND); po.run(12); po.tap(4); po.run(20)
    for k in (1, 2, 3, 4, 5): play(po, k)
    s = look(po)['sounding']; check('a fifth sound: the muted one goes, not one that can be heard', s == 0b11110, bin(s)); play(po, 1); s = look(po)['sounding']; check('   and it can\'t push one out', s == 0b11110, bin(s)); quiet(po, 4000)
    # by triggers
    check('knob A: TRIGGER', muting(po, 1)); mute(po, 1); pick(po, 1); po.tap(4); po.run(100); mute(po, 1); a = len(po.out); po.run(100); check('TRIGGER: it stops', not heard(po, a)[-2000:].any() and not look(po)['sounding'] & 1); mute(po, 1); a = len(po.out); po.run(300); check('   and stays stopped once it is not muted', not heard(po, a).any()); a = len(po.out); po.tap(4); po.run(60); check('   till it is played again', np.abs(heard(po, a)).max() > 500); mute(po, 1); quiet(po, 6500)
    q = PO(bytes(po.flash.d)); q.run(1400); h = look(q); check('both are there after a restart', h['muting'] == 1 and h['muted'] == 1, (h['muting'], h['muted'])); muting(q, 0); q.press(SOUND); q.press(FX); q.run(30); where = q.knobs[0]
    for v in (-200, 200, 0): q.knobs[0] = min(4095, max(0, where + v)); q.run(50); q.tap(5); q.tap(5)
    check('a bump while muting leaves AUDIO as it is', way(look(q)) == 0); q.release(FX); q.release(SOUND)
    # changed as it sounds
    mute(q, 1); pick(q, 1); q.tap(4); q.run(200); mute(q, 1); check('running unheard', look(q)['sounding'] & 1); muting(q, 1); check('   to TRIGGER: it stops', not look(q)['sounding'] & 1)
    # in a pattern, with every effect
    for w in (0, 1):
        q = PO(rom); q.run(1400); quiet(q); muting(q, w); f = look(q)['filled']; mute(q, *[k + 1 for k in range(16) if f >> k & 1]); a = len(q.out); q.press(PLAY); q.run(12); q.release(PLAY); q.run(400)
        for e in range(16): q.press(FX); q.press(e); q.run(260); q.release(e); q.release(FX); q.run(130)
        check('all of a pattern muted, under all sixteen effects, %s: not a sound' % ('TRIGGER' if w else 'AUDIO'), not heard(q, a).any(), np.abs(heard(q, a)).max()); r = q.report(); mute(q, *[k + 1 for k in range(16) if f >> k & 1]); q.run(1500); check('   and then all there again', np.abs(heard(q, a)[-60000:]).max() > 500); check('   all well', clean(q), r[7:9])
    check('all well', clean(po) and clean(twin), po.report()[7:9])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
