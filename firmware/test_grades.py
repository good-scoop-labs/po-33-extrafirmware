#!/usr/bin/env python3
"""Recording as of 0.12: hands-free, its menu, the three qualities, the PO's own sound, and the line-in jack. sampler.bin on an
emulated Cortex-M3 with a made-up memory chip. pip install unicorn numpy pyelftools pillow. Needs gcc for the pictures.
  python3 test_grades.py [folder for pictures]        PARTS=34 runs only parts 3 and 4"""
import ctypes, os, subprocess, sys
OUT = sys.argv[1] if len(sys.argv) > 1 else None; sys.argv = sys.argv[:1]; HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE); PARTS = os.environ.get('PARTS', '123456789'); os.environ['PARTS'] = ''
source = open(HERE + '/test_sounds.py').read(); exec(source[:source.index("print('1. copying')")])      # Index, look, rom
LINE, INSIDE, WAITING, GOING = 1, 16, 2, 4; STD, HI, LO = 0, 1, 2; RATES = (23437.5, 46875, 11718.75)
subprocess.check_call(['gcc', '-O1', '-shared', '-fPIC', '-o', '/tmp/libview.so', HERE + '/../screen/view.c', HERE + '/../screen/draw.c']); lib = ctypes.CDLL('/tmp/libview.so')
def picture(po, name):
    lib.view_draw(bytes(po.uc.mem_read(0x20000000, 208))); f = bytes((ctypes.c_uint8 * 4125).in_dll(lib, 'screen_frame'))
    if OUT:
        from PIL import Image
        os.makedirs(OUT, exist_ok=True); im = Image.new('L', (250, 122))
        for x in range(250):
            for y in range(122): im.putpixel((x, y), 25 if f[(249 - x >> 1) * 33 + (y + 10 >> 2)] & 0x80 >> ((y + 10 & 3) * 2 + (249 - x & 1)) else 205)
        im.resize((750, 366), 0).save('%s/%s.png' % (OUT, name))
    return f
grade_of = lambda d, i: (lambda x: int.from_bytes(x[0xf24 + i // 16 * 4:0xf28 + i // 16 * 4], 'little') >> 2 * (i % 16) & 3 if x[0xf20:0xf24] == b'SMP2' else 0)(bytes(d[Index(d).block * 4096:Index(d).block * 4096 + 4096]))
def decode(b): c = np.frombuffer(b, np.int8).astype(int); m = np.where(c < 0, -c - 1, c); x = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132; return np.where(c < 0, -x, x).astype(float)
class Ear:
    """Whatever `wave(k)` gives, k at 46875 a second, on the input that the audio chip is really listening to"""
    def __init__(s, po, wave=None, on='mic'): s.po = po; s.wave = wave; s.on = on; s.k = 0; s.clicks = []; po.hears = s.frame
    def frame(s, out):
        s.k += 1
        if s.k % 64 == 1: r = s.po.codec.regs; s.what = 'line' if r.get(8) == 0x81 else 'mic' if r.get(8) == 0x90 else ''
        v = s.wave(s.k) if s.wave and s.on == s.what else 0
        if s.what == 'mic':
            for c in s.clicks: v += 9000 * np.exp(-(s.k - c) / 60) * (1 if s.k & 4 else -1) if 0 <= s.k - c < 400 else 0
        return (v, v)
    def click(s, ms=0): s.clicks.append(s.k + int(ms * 46.875))
def settings(po, knob, value): po.knobs[knob] = 4000 if value < 2000 else 100; po.run(150); po.knobs[knob] = value; po.run(150)
def choose(po, source=None, trigger=None, grade=None):
    """With record held: the menu. source: which third or half of the knob"""
    po.press(RECORD); po.run(120)
    if source is not None: settings(po, 0, source)
    if trigger is not None: settings(po, 1, trigger * 256 + 128)
    if grade is not None: po.tap(FX); settings(po, 0, {LO: 600, STD: 2048, HI: 3500}[grade]); po.tap(FX)
    po.run(100); h = look(po); po.release(RECORD); return h
def arm(po, slot, ear=None):
    """Both keys, let go one after the other, as people do, each with its click a little before the PO can tell"""
    po.press(RECORD); po.run(30); po.press(slot - 1)
    if ear: ear.click(-3)
    po.run(120)
    if ear: ear.click()
    po.release(slot - 1); po.run(25)
    if ear: ear.click()
    po.release(RECORD)
def stop(po, ear=None):
    if ear: ear.click(-6)
    po.press(RECORD); po.run(60); po.release(RECORD)
sine = lambda hz, amp=9000: lambda k: amp * np.sin(2 * np.pi * hz * k / 46875)
def loudest(x, rate): x = np.asarray(x, float); w = abs(np.fft.rfft(x * np.hanning(len(x)))); return np.argmax(w) * rate / len(x)
def level(x, hz, rate): x = np.asarray(x, float); t = np.arange(len(x)) / rate; w = np.hanning(len(x)); return 4 * abs((x * w * np.exp(-2j * np.pi * hz * t)).sum()) / len(x)
clean = lambda po: not po.bad and not po.flash.bad and po.report()[7] == 'LATE 0 RESTARTS 0' and po.report()[8] == 'GAPS 0 TARDY 0'

if '1' in PARTS:
    print('1. hands-free, from the microphone'); po = PO(rom); po.run(400); ear = Ear(po); n = len(po.flash.log); arm(po, 6, ear); po.run(500); h = look(po)
    check('both keys let go: it waits, and their clicks don\'t start it', h['hold'] == 6 and h['input'] == WAITING and h['copy_to'] == 5, (h['hold'], h['input'])); picture(po, '1 waiting')
    ear.wave = sine(500); po.run(1500); h = look(po); check('a sound does', h['input'] == GOING and 12 <= h['so_far'] <= 16, h['so_far'] / 10); picture(po, '2 recording'); po.tap(3); po.run(60); check('other keys do nothing meanwhile', look(po)['input'] == GOING)
    stop(po, ear); po.run(200); check('record stops it', look(po)['input'] & 6 == 0 and look(po)['slot'] == 5); po.run(4000); i = Index(po.flash.d); x = decode(i.audio(5)); check('it\'s saved, and the keys\' clicks aren\'t in it', abs(x).max() < 9700 and 1.4 < len(x) / 23437.5 < 1.75 and i.sane() and abs(loudest(x, 23437.5) - 500) < 2, '%.2f s, peak %d' % (len(x) / 23437.5, abs(x).max()))
    ear.wave = None; n = len(po.flash.log); arm(po, 7, ear); po.run(300); stop(po, ear); po.run(300); check('record while it waits: never mind', look(po)['input'] == 0 and Index(po.flash.d).sounds[6][2] == 255); po.run(3000); check('   and nothing\'s there', Index(po.flash.d).sounds[6][2] == 255)
    ear.wave = sine(500); po.press(RECORD); po.press(6); po.run(900); po.release(6); po.release(RECORD); po.run(400); check('held all along, as before: it still records, and goes on', look(po)['input'] == GOING and look(po)['so_far'] >= 11, look(po)['so_far'] / 10)
    po.press(SOUND); stop(po, ear); po.run(300); po.release(SOUND); po.run(3000); check('stopped with sound held: not taken for deleting', Index(po.flash.d).sounds[6][2] != 255 and Index(po.flash.d).sounds[5][2] != 255); check('all well', clean(po) and po.min_sp > 0x20008000 - 2300, (po.bad, po.report()[7:9], 'stack %d' % (0x20008000 - po.min_sp)))

if '2' in PARTS:
    print('2. the menu while record\'s held'); po = PO(rom); po.run(400); ear = Ear(po, sine(500, 32768 * 10 ** (-30 / 20))); po.press(RECORD); po.run(300); h = look(po); left = h['left']; check('microphone, -39 dB, STD to begin with', h['input'] == 0 and h['setup'] == 6, (h['input'], h['setup'])); picture(po, '3 menu')
    settings(po, 1, 100); check('right knob, left end: trigger off', look(po)['setup'] & 15 == 0); picture(po, '4 trigger off'); settings(po, 1, 4000); check('   right end: -12 dB', look(po)['setup'] & 15 == 15); settings(po, 0, 3000); h = look(po); check('left knob: the PO\'s own sound', h['input'] == INSIDE); settings(po, 0, 1000); check('   and back', look(po)['input'] == 0)
    po.tap(FX); check('FX: the knobs are for quality', look(po)['setup'] & 64); settings(po, 0, 3500); h = look(po); check('   HI, and half the time left', h['setup'] >> 4 & 3 == HI and abs(h['left'] - left / 2) <= 1, (left, h['left'])); picture(po, '5 quality'); settings(po, 0, 500); h = look(po); check('   LO, and twice as much', h['setup'] >> 4 & 3 == LO and abs(h['left'] - left * 2) <= 1, (left, h['left'])); settings(po, 1, 2000); check('   only the left knob does', look(po)['setup'] >> 4 & 3 == LO); settings(po, 0, 2048); check('   back to STD', look(po)['setup'] >> 4 & 3 == STD); po.tap(FX); check('   FX again: back', not look(po)['setup'] & 64)
    po.release(RECORD); po.run(100); h = look(po); check('none of that touched the sound', (h['pitch'], h['loudness'], h['filter'], h['resonance'], h['page']) == (13, 32, 63, 32, 0) and h['hold'] == 0)
    for trigger, starts in ((7, 1), (10, 0), (15, 0)): choose(po, trigger=trigger); arm(po, 7); po.run(500); g = look(po)['input']; stop(po); po.run(3000); check('a sound at -30 dB, trigger at %d: %s' % (3 * trigger - 57, 'starts' if starts else 'doesn\'t'), g == (GOING if starts else WAITING))
    ear.wave = None; choose(po, trigger=0); arm(po, 8); po.run(300); check('off: it starts at once, with nothing to hear', look(po)['input'] == GOING); po.run(500); stop(po); po.run(3500); check('   and that\'s kept', Index(po.flash.d).sounds[7][2] != 255 and .7 < Index(po.flash.d).sounds[7][1] / 23437.5 < 1.3, Index(po.flash.d).sounds[7][1] / 23437.5)
    print('   and FX'); po.press(FX); po.run(300); h = look(po); check('held by itself: the screen stays as it was', h['hold'] == 0); po.release(FX); po.run(30); check('a tap still turns the page', look(po)['page'] == 1); po.knobs[0] = 100; po.run(60); settings(po, 0, 700); check('filter turned', look(po)['filter'] < 63); po.press(FX); po.knobs[0] = 3000; po.run(150); h = look(po); po.release(FX); check('FX held + the knob: back to normal, and shown', look(po)['filter'] == 63 and h['hold'] == 0 and h['turned'] == 3 and look(po)['page'] == 1); check('all well', not po.bad and not po.flash.bad, po.bad)

if '3' in PARTS:
    print('3. three qualities'); po = PO(rom); po.run(400); ear = Ear(po); lengths = {}; tones = {HI: (6, 700), STD: (7, 900), LO: (8, 1100)}
    for g, (slot, hz) in tones.items():
        choose(po, grade=g); arm(po, slot, ear); po.run(200); t0 = ear.k; ear.wave = lambda k: (6000 * np.sin(2 * np.pi * hz * k / 46875) + 3000 * np.sin(2 * np.pi * 15000 * k / 46875)) * (k < t0 + 46875); po.run(1400); stop(po); po.run(4500); d = po.flash.d; i = Index(d); x = decode(i.audio(slot - 1)); lengths[g] = np.flatnonzero(abs(x) > 1000)[-1] + 1
        high = level(x[2000:20000], 15000 if g == HI else 23437.5 - 15000 if g == STD else 15000 - 11718.75, RATES[g]); check('%s: a second is %d samples, at its own pitch' % ('STD HI LO'.split()[g], RATES[g]), abs(lengths[g] / RATES[g] - 1) < .03 and abs(loudest(x[:lengths[g]], RATES[g]) - hz) < 3 and grade_of(d, slot - 1) == g, '%d, %.0f Hz' % (lengths[g], loudest(x[:lengths[g]], RATES[g]))); check('   15 kHz is %s' % ('there' if g == HI else 'gone, and not folded down'), (2500 < high < 3500) if g == HI else high < 40, round(high))
    ear.wave = None
    for again in (0, 1):
        for g, (slot, hz) in tones.items():
            pick(po, slot); a = len(po.out); po.tap(4); po.run(500); y = np.array(po.out[a:], float)[3000:20000, 0]; h = look(po); check('%splayed: %s Hz, %.2f s long on the screen' % ('after a restart, ' if again else '', hz, h['length'] / 23437.5), abs(loudest(y, 46875) - hz) < 3 and abs(h['length'] / 23437.5 - lengths[g] / RATES[g]) < .5, round(loudest(y, 46875)))
        po.press(SOUND) if False else None
        for g, (slot, hz) in tones.items(): po.press(SOUND); po.press(slot - 1); po.release(SOUND); po.run(20)
        a = len(po.out); po.run(300); y = np.array(po.out[a:], float)[:12000, 0]; check('all three at once', all(level(y, hz, 46875) > 3500 for s, hz in tones.values()), [round(level(y, hz, 46875)) for s, hz in tones.values()]); po.release(*[s - 1 for s, h in tones.values()]); po.run(300); r = po.report(); check('nothing late', clean(po), r[7:10]); d = bytes(po.flash.d); po = PO(d); po.run(400)
    pick(po, 6); a = len(po.out); po.tap(12); po.run(300); y = np.array(po.out[a:], float)[3000:12000, 0]; check('the HI one an octave down, on key 13', abs(loudest(y, 46875) - 350) < 4, round(loudest(y, 46875)))
    po.press(SOUND); po.press(WRITE); po.tap(9); po.release(WRITE); po.release(SOUND); po.run(4000); d = po.flash.d; i = Index(d); check('copied to drums: every slice keeps the quality', all(grade_of(d, drum(10, n)) == HI for n in range(1, 17)) and i.sane()); pick(po, 10); a = len(po.out); po.tap(4); po.run(200); y = np.trim_zeros(np.array(po.out[a:], float)[:, 0]); n = i.sounds[drum(10, 5)]; check('   and a slice is as long as it should be', -60 < len(y) - (n[1] - n[0]) < 400, (len(y), n[1] - n[0]))
    po = PO(rom); po.run(400); check('a chip from before this: all STD', all(grade_of(po.flash.d, k) == 0 for k in range(136))); ear = Ear(po, lambda k: 12000 * np.exp(-(k % 5860) / 700) * np.sin(k * .3)); choose(po, grade=HI); arm(po, 12); po.run(1700); stop(po); po.run(4500); i = Index(po.flash.d); s = [i.sounds[drum(12, n)] for n in range(1, 17)]; hits = np.diff([a for a, e, f in s]); check('drums at HI: cut where the hits are', sum(abs(x / 5860 - round(x / 5860)) < .06 or abs(x / 2930 - round(x / 2930)) < .06 for x in hits) >= 12 and all(grade_of(po.flash.d, drum(12, n)) == HI for n in range(1, 17)), [round(x / 5860, 2) for x in hits])

def resample(rom, grade, ms=2500):
    global ready
    po = PO(rom); po.run(400); choose(po, source=3000, grade=grade); arm(po, 7); po.run(60); ready = 0
    while look(po)['input'] & 32: po.run(50); ready += 50
    w = look(po); a = len(po.out); po.tap(PLAY); po.run(ms / 2); picture(po, '7 inside'); po.tap(2); po.press(FX); po.run(20); alone = look(po)['hold']; po.press(6); po.run(20); h = look(po); h['alone'] = alone; po.run(180); po.release(6); po.release(FX); po.run(ms / 2); g = look(po); stop(po); b = len(po.out); po.run(150); m = look(po); picture(po, '8 stop to save'); po.run(300); p = look(po)['playing']; po.tap(PLAY); po.run(5000); return po, w, h, g, m, p, np.array(po.out[a:b], float)[:, 0]
def like(got, out, grade):
    """How far below it, in dB, the difference is between a recording and what was heard"""
    y = out if grade == HI else np.convolve(out, np.sinc(np.arange(-60, 61) / 2) / 2 * np.kaiser(121, 6), 'same')[::2] if grade == STD else np.convolve(out, np.sinc(np.arange(-120, 121) / 4) / 4 * np.kaiser(241, 6), 'same')[::4]; best = -99
    if grade == LO: got = np.fft.irfft(np.fft.rfft(got) * (np.arange(len(got) // 2 + 1) < .7 * len(got) / 2), len(got)); y = np.fft.irfft(np.fft.rfft(y) * (np.arange(len(y) // 2 + 1) < .7 * len(y) / 2), len(y))
    n = len(got) - 3000; mid = got[1000:1000 + n]; L = len(y) + n; c = np.fft.irfft(np.fft.rfft(y, L) * np.conj(np.fft.rfft(mid, L)), L)[:len(y) - n + 1] if len(y) >= n else [0]; k = int(np.argmax(c)); F = np.fft.rfft(y[k:k + n]); f = np.arange(len(F)) / n
    for d in np.arange(-1, 1.01, .05): z = np.fft.irfft(F * np.exp(2j * np.pi * f * d), n)[50:-50]; e = mid[50:-50] - z; best = max(best, 10 * np.log10((z * z).sum() / (e * e).sum()))
    return best
if '4' in PARTS:
    print('4. the PO\'s own sound'); dirty = bytearray(rom); ix = Index(rom); busy = ix.used() | set(ix.patterns)
    for b in range(242):
        if b not in busy: dirty[b*4096:b*4096+4096] = bytes(4096)
    for grade, chip, what in ((STD, rom, ''), (HI, rom, ', HI'), (LO, rom, ', LO'), (STD, bytes(dirty), ', on a chip that has to be wiped as it goes'), (HI, bytes(dirty), ', HI and wiped as it goes')):
        po, w, h, g, m, p, out = resample(chip, grade); i = Index(po.flash.d); x = decode(i.audio(6)) if i.sounds[6][2] != 255 else np.zeros(9999); db = like(x, out, grade); r = po.report()
        check('a pattern, a key and an effect%s: what was heard is what\'s recorded' % what, w['input'] == INSIDE | WAITING and g['input'] & ~8 == INSIDE | GOING and db > (24 if grade != LO else 18), '%.2f s, difference %.0f dB down' % (len(x) / RATES[grade], db)); check('   the pattern went on playing, and nothing suffered', p and r[7] == 'LATE 0 RESTARTS 0' and r[8] == 'GAPS 0 TARDY 0' and 'CUT' not in r[9] and not po.bad and not po.flash.bad, (r[7:10], po.bad, po.flash.bad or ''))
        check('   ready after %.1f s' % (ready / 1000), ready < (1500 if chip is rom else 9000))
        check('   it\'s saved', m['message'] != 15 and i.sane() and grade_of(po.flash.d, 6) == grade and look(po)['saved'] == 0 and look(po)['slot'] == 6, (m['message'], look(po)['saved'])); first = np.flatnonzero(x)[0] / RATES[grade] * 1000; check('   and it starts with the sound', first < 3, '%.1f ms' % first) if what == '' else None
        check('   other sounds are as they were', all(i.audio(n) == ix.audio(n) for n in range(136) if n != 6))
    check('the FX menu, held while it records, but not for FX by itself', h['hold'] == 8 and h['alone'] == 6 and h['effect'] in (6, 255), h['hold']); check('stack', po.min_sp > 0x20008000 - 2300, 0x20008000 - po.min_sp)
    po = PO(bytes(dirty)); po.run(400); choose(po, source=3000, grade=HI, trigger=0); po.tap(PLAY); po.run(700); arm(po, 6); po.run(3000); h = look(po); stop(po); po.run(300); po.tap(PLAY); po.run(6000); i = Index(po.flash.d); check('the worst of it: HI, begun as a pattern plays, on a chip that isn\'t ready. Whatever it got is whole, and it goes on', i.sane() and all(i.audio(n) == ix.audio(n) for n in range(136) if n != 5) and not po.bad and not po.flash.bad, (h['input'], '%.2f s' % (i.sounds[5][1] / 46875 if i.sounds[5][2] != 255 else 0), po.report()[8:10]))
    po = PO(rom); po.run(400); choose(po, source=3000, trigger=0); po.tap(PLAY); po.run(700); arm(po, 6); po.run(600); h = look(po); check('trigger off, with a pattern going: at once', h['input'] == INSIDE | GOING and h['so_far'] >= 6 and h['playing'], h['so_far']); stop(po); po.run(100); po.tap(PLAY); po.run(4000); pick(po, 6); a = len(po.out); po.tap(4); po.run(400); check('   and it plays back', abs(np.array(po.out[a:])).max() > 3000)
    po = PO(rom); po.run(400); choose(po, source=3000); arm(po, 6); po.run(200); pick(po, 9); po.tap(0); po.run(100); po.tap(3); po.run(500); check('played by hand from another sound, with nothing running', look(po)['input'] & ~8 == INSIDE | GOING); stop(po); po.run(5000); i = Index(po.flash.d); check('   recorded into the one that was asked for', i.sounds[5][2] != 255 and i.sane() and clean(po), po.report()[7:9])

if '5' in PARTS:
    print('5. the line-in jack'); po = PO(rom); ear = Ear(po, sine(700), 'line'); po.run(800); check('nothing in it: the microphone', po.codec.regs[8] == 0x90); po.line_in = 1; po.run(600); h = look(po); check('plugged in: it changes to line in, and says so', po.codec.regs[8] == 0x81 and h['message'] == 12, (h['message'], hex(po.codec.regs[8]))); a = len(po.out); po.run(100); check('   and it\'s heard', abs(np.array(po.out[a:])).max() > 5000)
    po.press(RECORD); po.run(200); s = []
    for v in range(0, 4096, 100): po.knobs[0] = v; po.run(40); s.append(look(po)['input'] & 17)
    check('only line in and itself are offered', set(s) == {LINE, INSIDE} and s == sorted(s), s); picture(po, '9 line'); po.knobs[0] = 1000; po.run(100); po.release(RECORD); arm(po, 6); po.run(700); check('recording from it', look(po)['input'] == LINE | GOING); po.line_in = 0; po.run(800); check('pulled out while it records: it waits till that\'s done', look(po)['input'] & 1); stop(po); po.run(4000); check('   then it\'s the microphone', po.codec.regs[8] == 0x90 and Index(po.flash.d).sounds[5][2] != 255)
    po.press(RECORD); po.run(100); s = []
    for v in range(0, 4096, 100): po.knobs[0] = v; po.run(40); s.append(look(po)['input'] & 17)
    check('empty: only the microphone and itself', set(s) == {0, INSIDE} and s == sorted(s), s); po.tap(WRITE); check('record + write: any of them, whatever the jack says', look(po)['message'] == 13); s = []
    for v in range(0, 4096, 100): po.knobs[0] = v; po.run(40); s.append(look(po)['input'] & 17)
    check('   all three', set(s) == {0, LINE, INSIDE}, s); po.knobs[0] = 2000; po.run(60); po.tap(WRITE); po.release(RECORD); po.run(200); check('   and back to only what fits', po.codec.regs[8] == 0x90 and not look(po)['editing'])
    po.chatter = 1; po.run(3000); check('the Integrator talking on the same wire: no change', po.codec.regs[8] == 0x90); po.chatter = 0; po.line_in = 1; po.run(600); po.chatter = 1; po.run(3000); check('   either way', po.codec.regs[8] == 0x81); check('the debug pins were only ever borrowed', not po.bad, po.bad)

if '7' in PARTS:
    print('7. as of 0.12.2: the FX menu, room as soon as a sound is deleted, and choosing sounds while it waits'); po = PO(rom); po.run(400); po.press(FX); po.run(200); a = look(po)['hold']; po.press(6); po.run(60); b = look(po)['hold']; picture(po, '6 fx'); po.release(6); po.run(60); c = look(po)['hold']; po.press(4); po.run(30); po.release(4); po.release(FX); po.run(60); h = look(po); check('FX by itself changes nothing; with a number, its menu, till FX is let go', (a, b, c, h['hold'], h['page']) == (0, 8, 8, 0, 0), (a, b, c, h['hold'], h['page']))
    po.press(FX); po.knobs[0] = 3300; po.run(150); a = look(po)['hold']; po.release(FX); check('   and turning a knob with it doesn\'t bring it up', a == 0)
    pick(po, 9); po.run(3000); po.press(RECORD); po.run(300); a = look(po)['left']; po.press(SOUND); po.run(20); po.release(SOUND); t = 0
    while look(po)['left'] in (a, 0) and t < 3000: po.run(50); t += 50
    h = look(po); n = len(was.blocks(was.sounds[8][2])) * 4096 / 23437.5; check('deleted, with record still held: there\'s room for that much more at once', t < 600 and abs(h['left'] / 10 - a / 10 - n) < .25, '%.1f s to %.1f, within %d ms; it was %.1f long' % (a / 10, h['left'] / 10, t, n)); po.release(RECORD); po.run(2500); i = Index(po.flash.d); check('   and it\'s saved', i.sounds[8][2] == 255 and i.sane() and i.audio(0) == was.audio(0) and po.report()[0] == 'ALL WELL')
    po = PO(rom); po.run(400); choose(po, source=3000); arm(po, 7); po.run(400); seen = []
    for k in (0, 8, 8, 2, 8):
        a = len(po.out); po.press(SOUND); po.press(k); po.run(250); seen.append((bool(np.array(po.out[a:]).any()), look(po)['input'] & 4)); po.release(k); po.run(10); po.release(SOUND); po.run(100); seen.append((True, look(po)['input'] & 4))
    check('sound + number while it waits: heard, but it goes on waiting', all(x == (True, 0) for x in seen), seen); pick_ = look(po)['slot']; a = len(po.out); po.tap(3); po.run(400); h = look(po); check('   then a number: it starts', pick_ == 8 and h['input'] & 4)
    n = len(po.out); po.press(SOUND); po.press(4); po.run(150); po.release(4); po.release(SOUND); po.run(50); check('sound + number while it records: chosen, in silence', look(po)['slot'] == 4 and not np.array(po.out[n + 300:]).any()); po.tap(6); po.run(300); out = np.array(po.out[a:], float)[:, 0]; stop(po); po.run(5000); i = Index(po.flash.d); got = decode(i.audio(6)); first = np.flatnonzero(abs(out) > 400)[0] / 2; mine = np.flatnonzero(abs(got) > 400)[0]
    check('what\'s recorded is just that, from its start', mine < 300 and like(got, np.concatenate([np.zeros(4000), out, np.zeros(9000)]), STD) > 25, 'begins %d samples in; %.0f dB' % (mine, like(got, np.concatenate([np.zeros(4000), out, np.zeros(9000)]), STD)))
    choose(po, source=3000); arm(po, 8); po.run(300); po.press(SOUND); po.press(0); po.run(120); po.release(SOUND); po.down -= {0}; po.down |= {9}; po.run(40); check('a number pressed just as that\'s let go starts it too', look(po)['input'] & 4); po.down = set(); po.run(100); stop(po); po.run(4000)
    arm(po, 8); po.run(200); po.press(SOUND); po.press(0); po.run(100); po.release(0); po.release(SOUND); po.tap(PLAY); po.run(500); check('and so does a pattern', look(po)['input'] & 4); po.tap(PLAY); stop(po); po.run(5000); check('all well', clean(po) and Index(po.flash.d).sane(), po.report()[7:10])
def quality(po, a=None, b=None):
    po.press(RECORD); po.run(60); po.tap(FX)
    if a is not None: settings(po, 0, a)
    if b is not None: settings(po, 1, b)
    h = look(po); po.tap(FX); po.release(RECORD); po.run(60); return h
def slices(po, v):
    po.press(BPM); po.tap(FX); po.knobs[0] = 2000; po.run(40); settings(po, 0, v); h = look(po); po.release(BPM); po.run(60); return h
even = lambda n: [((n * i // 16) + (i > 0), n * (i + 1) // 16) for i in range(16)]
if '8' in PARTS:
    print('8. drums cut evenly, or where the hits are'); po = PO(rom); po.run(400); ear = Ear(po); pick(po, 9); h = slices(po, 3500); check('bpm + FX, and the left knob: EVEN', h['ways'] & 1); h = quality(po, b=500); check('the record menu does not change it', look(po)['ways'] & 1)
    hits = lambda k: 12000 * np.exp(-(k % 9000) / 700) * np.sin(k * .3)
    for name, slot, source in (('the microphone', 12, None), ('the PO itself', 13, 3000)):
        if source: choose(po, source=source)
        ear.wave = None if source else hits; arm(po, slot, None if source else ear); po.run(200)
        if source: pick(po, 9); po.tap(0); po.run(300); po.tap(5); po.run(300); po.tap(2)
        po.run(1200); stop(po); po.run(5000); i = Index(po.flash.d); s = [i.sounds[drum(slot, n)] for n in range(1, 17)]; check('from %s: sixteen the same length' % name, s[0][2] != 255 and [(a, e) for a, e, f in s] == even(s[15][1]) and i.sane(), (s[0], s[15]))
    choose(po, source=1000); pick(po, 9); slices(po, 500); ear.wave = hits; arm(po, 14, ear); po.run(1700); stop(po); po.run(5000); i = Index(po.flash.d); s = [i.sounds[drum(14, n)] for n in range(1, 17)]; d = np.diff([a for a, e, f in s]); check('AUTO: where the hits are again', [(a, e) for a, e, f in s] != even(s[15][1]) and sum(abs(x / 4500 - round(x / 4500)) < .06 or abs(x / 2250 - round(x / 2250)) < .06 for x in d) >= 10, [round(x / 4500, 2) for x in d])
    check('nothing wrong', clean(po), po.report()[7:10])
if '9' in PARTS:
    print('9. how it was set, after the power\'s been off'); po = PO(rom); po.run(4000); n = len(po.flash.log); check('nothing\'s written till something\'s changed', n == 0); po.press(BPM); settings(po, 0, 2000); settings(po, 1, 1500); po.tap(5); po.release(BPM); po.run(100); a = look(po); lit = []
    for _ in range(80): po.run(50); lit.append(len(po.lit) if hasattr(po, 'lit') else 0)
    choose(po, source=3000, trigger=11, grade=HI); pick(po, 9); quality(po, b=3500); po.tap(3); po.run(300); settings(po, 0, 3000); settings(po, 1, 3000); po.tap(FX); settings(po, 0, 800); settings(po, 1, 2500); po.tap(PATTERN) if False else None; po.press(PATTERN); po.tap(4); po.release(PATTERN); po.run(100); po.press(RECORD); po.tap(BPM); po.release(RECORD); po.run(200); a = look(po); po.press(RECORD); po.run(60); ra = look(po); po.release(RECORD); po.run(4500); i = Index(po.flash.d); n = len(po.flash.log); check('it\'s saved by itself', n and i.sane()); po.run(5000); check('   once', len(po.flash.log) == n)
    q = PO(bytes(po.flash.d)); q.run(700); b = look(q); same = [k for k in ('slot', 'key', 'pattern', 'tempo', 'swing', 'volume', 'page', 'pitch', 'loudness', 'filter', 'resonance', 'chain_length') if a[k] != b[k]]; check('back as it was: sound, slice, pattern, tempo, swing, volume, page and the knobs', not same and b['swing'] and b['tempo'] != 96 and b['volume'] == 5, same or {k: b[k] for k in ('slot', 'key', 'pattern', 'tempo', 'swing', 'volume', 'pitch', 'filter')}); q.press(RECORD); q.run(60); rb = look(q); q.release(RECORD); check('   and the record menu: input, trigger and quality', ra['setup'] == rb['setup'] and ra['input'] & 17 == rb['input'] & 17, (ra['setup'], rb['setup'])); check('   and sync', 'SY1' in q.report()[5], q.report()[5]); n = len(q.flash.log); q.run(6000); check('starting up writes nothing', len(q.flash.log) == n == 0)
    pick(q, 1); q.run(100); h = look(q); check('the other sounds\' knobs are their own', (h['pitch'], h['filter']) == (13, 63)); q.press(PLAY); q.release(PLAY); q.run(200); q.press(BPM); settings(q, 0, 4000); q.release(BPM); q.run(3000); m = len(q.flash.log); check('while patterns play nothing\'s written', m == 0 or Index(q.flash.d).sane()); q.tap(PLAY); q.run(5000); r = PO(bytes(q.flash.d)); r.run(700); check('   but it is once they\'re stopped', look(r)['swing'] > 60 and look(r)['slot'] == 0, look(r)['swing'])
    log = q.flash.log; d = bytearray(po.flash.d); bad = 0
    for op, addr, data in log:
        apply_write(d, op, addr, data); k = Index(d); bad += not (k.block and all(k.audio(z) == i.audio(z) for z in range(136)))
    check('the power going at any point of that: every sound whole', not bad, len(log)); check('nothing wrong', not po.bad and not q.bad and not po.flash.bad and po.min_sp > 0x20008000 - 2300, 0x20008000 - po.min_sp)
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
