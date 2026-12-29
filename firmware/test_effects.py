#!/usr/bin/env python3
"""The sixteen effects: sampler.bin on an emulated Cortex-M3, compared with what stock was measured to do (EFFECTS_MEASURED.md).
  python3 test_effects.py [folder for .wav files to listen to]"""
import os, struct, sys, wave, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + '/../app')
from emulator import *
PARTS = os.environ.get('PARTS', '123456'); OUT = sys.argv[1] if len(sys.argv) > 1 else None; RATE = 46875
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
NAMES = ['loop 16', 'loop 12', 'loop short', 'loop shorter', 'unison', 'unison low', 'octave up', 'octave down', 'stutter 4', 'stutter 3', 'scratch', 'scratch fast', '6-8', 'retrigger', 'reverse', 'none']
def chip(notes, effects=None, tempo=120):
    """notes: {step: [(slot, byte)]}. Slot 1 is a long steady 440Hz, slot 2 a rising sweep, slot 3 short clicks of different pitch by key, 9 slices that each have
    their own pitch and last .82 of a step at 120 BPM, and 10 the same but 1.43"""
    d = bytearray(make_chip()); ix = 250 * 4096; t = np.arange(23437 * 4) / 23437.5; b = 60; state = d[ix+8:ix+264]; nxt = d[ix+264:ix+520]
    def put(slot, x, cuts=None): # 24 is slot 10's first slice
        nonlocal b
        c = encode(x); n = -(-len(c) // 4096); f = b; d[b*4096:b*4096+len(c)] = c.tobytes()
        for i in range(n): state[b] = 0xfe; nxt[b] = b + 1 if i < n - 1 else 255; b += 1
        for i, (a, e) in enumerate(cuts or [(0, len(c) - 1)]): d[ix+520+6*(slot+i):ix+526+6*(slot+i)] = (a | e << 20 | f << 40).to_bytes(6, 'little')
    put(0, 9000 * np.sin(2*np.pi*440*t)); put(1, 9000 * np.sin(2*np.pi*(200*t + 150*t*t))); put(2, 9000 * np.sin(2*np.pi*1000*t[:1200]) * np.linspace(1, 0, 1200))
    put(8, np.concatenate([9000 * np.sin(2*np.pi*(300 + 100*i)*t[:2400]) * np.linspace(1, .05, 2400) for i in range(16)]), [(2400*i, 2400*i + 2399) for i in range(16)])
    put(24, np.concatenate([9000 * np.sin(2*np.pi*(300 + 100*i)*t[:4200]) * np.linspace(1, .3, 4200) for i in range(16)]), [(4200*i, 4200*i + 4199) for i in range(16)])
    d[ix+8:ix+264] = state; d[ix+264:ix+520] = nxt; s = bytearray(768); n = bytearray(256); w = (13 | 32 << 6 | 63 << 12 | 32 << 18).to_bytes(3, 'little')
    for st, l in notes.items():
        for slot, v in l: n[16*st+slot] = v; s[48*st+3*slot:48*st+3*slot+3] = w
    d[200*4096:200*4096+768] = s; d[203*4096:203*4096+256] = n; d[ix+0x539] = tempo; d[ix+0x5be] = 0; d[ix+0x63e] = 1
    e = effects or [15]*16; d[ix+0x53a:ix+0x542] = bytes(e[2*i] << 4 | e[2*i+1] for i in range(8)); return bytes(d)
worst = {'late': 0, 'gaps': 0, 'busy': 0}
def play(rom, ms, live=None, name=None):
    """What comes out from the first note on, in samples from the start of step 1. live: [(ms, function of po)]"""
    po = PO(rom); po.run(400); a = len(po.out); po.press(PLAY); at = po.now; po.down.discard(PLAY); done = 0
    for t, f in live or []: po.run(t - done); done = t; f(po)
    po.run(ms - done); x = np.array(po.out[a:], dtype=float)[:, 0]; po.tap(PLAY); po.run(1100); r = po.report(); worst['late'] = max(worst['late'], int(r[7].split()[1])); worst['gaps'] = max(worst['gaps'], int(r[8].split()[1]))
    worst.setdefault('tardy', 0); worst['tardy'] = max(worst['tardy'], int(r[8].split()[3])); worst['po'] = po
    if po.bad or po.flash.bad: check('hardware', False, (po.bad, po.flash.bad))
    s = np.flatnonzero(abs(x) > 0)[0] if x.any() else 0; x = x[s - 1:]
    if OUT and name:
        os.makedirs(OUT, exist_ok=True); w = wave.open('%s/%s.wav' % (OUT, name), 'wb'); w.setparams((1, 2, RATE, 0, 'NONE', '')); w.writeframes(np.clip(x * 2, -32768, 32767).astype('<i2').tobytes()); w.close()
    return x, r
def pitch(x):
    w = np.hanning(len(x)); f = abs(np.fft.rfft(x * w, 1 << 18)); return np.argmax(f) * RATE / (1 << 18)
def same(a, b): n = min(len(a), len(b)); a, b = a[:n], b[:n]; return float(np.corrcoef(a, b)[0, 1])
S = RATE * 15 // 120                                                 # a step at 120 BPM, near enough: 5859.375
L = RATE * 15 / 120
at = lambda steps: int(round(steps * L))
eff = lambda e, *steps: [e if i in steps else 15 for i in range(16)]
sweep = {0: [(1, 0xf4)]}; dry, _ = play(chip(sweep), 2300, name='0 dry sweep')

hold = {0: [(0, 0xf4)]}; hits = {s: [(8, 0x10 | s)] for s in range(16)}; stepped, _ = play(chip(hits), 2300, name='0 dry steps'); long_ = {s: [(9, 0x10 | s)] for s in range(16)}
tone = lambda x, s, n=.25: pitch(x[at(s)+150:at(s + n)]); which = lambda x, s, n=.25: int(round((tone(x, s, n) - 300) / 100))
if '1' in PARTS:
    print('1. loops: a rising sound, so that where it is can be told')
    for e, period, times in ((0, 1, 4), (1, 4/3, 3), (2, .5, 4), (3, 1/3, 8)):
        x, r = play(chip(sweep, eff(e, 4, 5, 6, 7)), 2300, name='%d %s' % (e + 1, NAMES[e])); good = []; count = int(round(4 / period))
        for k in range(count):
            base = 4 + k // times * period; a = at(4 + k * period) + 200; n = at(period) - 400; good.append(same(x[a:a+n], dry[at(base)+200:at(base)+200+n]))
        end = 4 + (count - 1) // times * period + period; after = max(same(x[at(8)+300:at(14)], dry[at(end)+300+l:at(14 - 8 + end)+l]) for l in range(-12, 13)); before = same(x[:at(4)-50], dry[:at(4)-50])
        check('%s: each time round is the same piece, %d times, then the next piece' % (NAMES[e], times), min(good) > .97 and before > .9999, 'worst likeness %.4f of %d' % (min(good), len(good))); check('   then it goes on from where it had got to', after > .97, '%.5f' % after)
    base = [tone(stepped, s) for s in range(16)]; check('sixteen different slices, dry', all(abs(b - (300 + 100*i)) < 12 for i, b in enumerate(base)))
    def seq(e, places, n=.25, steps=(4, 5, 6, 7), notes=long_): x, _ = play(chip(notes, eff(e, *steps)), 2300); return [which(x, s, n) for s in places]
    g = seq(0, range(3, 10)); check('loop 16 on notes that last longer than it: 5 5 5 5, then 9', g == [3, 4, 4, 4, 4, 8, 9], [s + 1 for s in g])
    g = seq(1, [4 + k * 4/3 for k in range(3)] + [8]); check('loop 12: 5 three times, then 9', g == [4] * 3 + [8], [s + 1 for s in g])
    g = seq(2, [4 + k / 2 for k in range(8)] + [8]); check('loop short: 5 four times, then 7', g == [4] * 4 + [6] * 4 + [8], [s + 1 for s in g])
    g = seq(3, [4 + k / 3 for k in range(12)] + [8], .2); check('loop shorter: 5 eight times, then more of it, since step 7 is before that', g == [4] * 12 + [8], [s + 1 for s in g])
    g = seq(0, range(3, 10), notes=hits); check('loop 16 on notes that are over by then: they don\'t come back, so the song\'s next ones are heard', g == [3, 4, 5, 6, 7, 8, 9], [s + 1 for s in g])
    x, _ = play(chip({0: [(2, 0xf4)]}, eff(0, 0, 1, 2, 3)), 1500); check('a sound that\'s over before it repeats is heard once', abs(x[50:at(.2)]).max() > 5000 and abs(x[at(.6):at(4)]).max() < 5)
    both = {4: [(9, 0x14)], 5: [(8, 0x1c)]}; x, _ = play(chip(both, eff(0, 4, 5, 6, 7)), 2300); bins = lambda y, hz: abs(np.fft.rfft(y * np.hanning(len(y)), 1 << 17))[int(hz * (1 << 17) / RATE) - 60:int(hz * (1 << 17) / RATE) + 60].max() / len(y); g = [[round(bins(x[at(s)+150:at(s + .5)], hz)) for hz in (700, 1500)] for s in range(5)] # it starts with step 5
    check('a new note in a slot that\'s silent is heard once, and cut when the piece comes round', min(a for a, b in g[:4]) > 1500 and g[1][1] > 1000 and max(g[0][1], g[2][1], g[3][1]) < 20, g)

if '2' in PARTS:
    print('2. pitch')
    x, _ = play(chip(hold, eff(6, 4, 5, 6, 7)), 2300, name='7 octave up'); check('octave up', abs(pitch(x[at(6.5):at(7.9)]) - 880) < 4 and abs(pitch(x[at(1):at(3.9)]) - 440) < 2 and abs(pitch(x[at(10.5):at(13)]) - 440) < 2, '%.1f Hz, back to %.1f' % (pitch(x[at(6.5):at(7.9)]), pitch(x[at(10.5):at(13)])))
    up = [pitch(x[at(4) + int(RATE * m / 1000) - 700:at(4) + int(RATE * m / 1000) + 700]) for m in (64, 128, 192, 300)]; check('by an even glide of 256ms, in semitones', all(abs(u - w) < .02 * w for u, w in zip(up, (523, 622, 740, 880))), ' '.join('%.0f' % u for u in up)); quick = pitch(x[at(8) + 900:at(8) + 3000]); check('   and back at once', abs(quick - 440) < 5, '%.1f Hz from 19ms on' % quick)
    x, _ = play(chip(hold, eff(7, 4, 5, 6, 7)), 2300, name='8 octave down'); check('octave down', abs(pitch(x[at(6.5):at(7.9)]) - 220) < 3 and abs(pitch(x[at(10.5):at(13)]) - 440) < 2, '%.1f Hz' % pitch(x[at(6.5):at(7.9)]))
    x, _ = play(chip(hold, [15] * 4 + [6] * 4 + [7] * 4 + [15] * 4), 2300); m = [pitch(x[at(8) + int(RATE * k / 1000) - 700:at(8) + int(RATE * k / 1000) + 700]) for k in (40, 130, 300)]; check('straight from up to down: it glides from its own pitch, as measured on stock', 360 < m[0] < 445 and abs(m[1] - 309) < 15 and m[2] < 230, ' '.join('%.0f' % k for k in m))
    for e, cents in ((4, (-28, -10, 8, 25)), (5, (-1200, -10, 8))):
        x, _ = play(chip(hold, [e] * 16, tempo=60), 3900, name='%d %s' % (e + 1, NAMES[e])); y = x[2000:int(3.5 * RATE)]; f = abs(np.fft.rfft(y * np.hanning(len(y)), 1 << 20)); hz = np.fft.rfftfreq(1 << 20, 1 / RATE); near = lambda c, w=.8: f[abs(hz - 440 * 2**(c/1200)) < w].max()
        floor = np.median(f[(hz > 380) & (hz < 500)]); lines = [near(c, 6 if c < -1000 else .9) / f.max() for c in cents]; apart = [near(c, .3) / f.max() for c in (-60, 60)]
        check('%s: a layer at each of %s cents' % (NAMES[e], cents), min(lines) > .25 and max(apart) < .12, ' '.join('%.2f' % l for l in lines) + '; elsewhere %.2f' % max(apart)); check('   about as loud as before', .5 < np.sqrt(np.mean(y**2)) / 6360 < 1.5, '%.2f' % (np.sqrt(np.mean(y**2)) / 6360))
    x, _ = play(chip({0: [(0, 0xf4)], 4: [(8, 0x10), (9, 0x18)]}, [4] * 16), 1500); f = abs(np.fft.rfft(x[at(4)+200:at(4.7)] * np.hanning(at(4.7) - at(4) - 200), 1 << 17)); near = lambda hz: f[int((hz - 30) * (1 << 17) / RATE):int((hz + 30) * (1 << 17) / RATE)].max()
    check('unison is one sound at a time: a new note stops the rest, and of two at once the last slot\'s wins', near(440) < .02 * near(1100) and near(300) < .02 * near(1100) and abs(x[at(6):]).max() < 5, '440 %.4f, 300 %.4f of 1100Hz' % (near(440) / near(1100), near(300) / near(1100)))

if '3' in PARTS:
    print('3. stutters, scratches and reverse')
    for e, k in ((8, 1), (9, 4/3)):
        x, _ = play(chip(hold, eff(e, 4, 5, 6, 7)), 2300, name='%d %s' % (e + 1, NAMES[e])); on = [abs(x[at(4+i*k)+150:at(4+(i+.5)*k)-10]).max() for i in range(int(4/k))]; off = [abs(x[at(4+(i+.5)*k)+150:at(4+(i+1)*k)-10]).max() for i in range(int(4/k))]
        check('%s: on for half of each piece' % NAMES[e], min(on) > 8000 and max(off) < 3 and abs(x[at(8)+90:at(9)]).max() > 8000)
        check('   the sound underneath doesn\'t stop', same(x[at(8)+100:at(12)], play(chip(hold), 2300)[0][at(8)+100:at(12)]) > .9999)
    x, _ = play(chip(hold, eff(9, 6, 7, 8, 9)), 2300); lit = lambda a, b: abs(x[at(a)+100:at(b)-10]).max(); check('stutter 3 from the middle of a beat keeps to the beat\'s own thirds', lit(6, 6.66) < 3 or lit(6.1, 6.6) < 3, '%.0f then %.0f' % (lit(6.1, 6.6), lit(6.7, 7.3))); check('   ', lit(6.7, 7.3) > 8000 and lit(7.36, 7.98) < 3 and lit(8.05, 8.6) > 8000)
    clicks = {0: [(1, 0xf4)]}
    x, _ = play(chip(clicks, eff(14, 8, 9, 10, 11)), 2300, name='15 reverse'); y = x[at(8)+100:at(12)-100]; z = dry[at(4)+100:at(8)-100][::-1]; lag = max(range(-150, 150, 1), key=lambda l: same(y[200+l:200+l+15000], z[200:15200])); check('reverse: what was just heard, backwards', same(y[200+lag:200+lag+15000], z[200:15200]) > .98, 'likeness %.4f' % same(y[200+lag:200+lag+15000], z[200:15200]))
    z = dry[at(4)+100:at(7)]; lag = max(range(-150, 150), key=lambda l: same(x[at(12)+200+l:at(12)+l+10000], dry[at(4)+200:at(4)+10000])); check('   and on again from there', same(x[at(12)+200+lag:at(12)+lag+10000], dry[at(4)+200:at(4)+10000]) > .98)
    x, _ = play(chip(clicks, eff(14, 4, 5, 6, 7, 8, 9)), 2300); check('   back past the start, it ends, and doesn\'t come back', abs(x[at(8)+200:at(15)]).max() < 3)
    x, _ = play(chip({0: [(8, 0x13)]}, eff(14, 0)), 800); y = x[:4700]; one = stepped[at(3):at(3)+4790][::-1]; lag = max(range(0, 90), key=lambda l: same(y[:4000], one[l:l+4000])); check('   a note under it starts from its end', same(y[:4000], one[lag:lag+4000]) > .98, '%.4f' % same(y[:4000], one[lag:lag+4000]))
    J = 1300 # the most it jumps on as it turns back, in output samples
    def back_from(y, src): # how like `src` backwards y is, wherever in it it starts, within a jump
        z = src[::-1]; return max((same(y[200:-200], z[200 + l:200 + l + len(y) - 400]), l) for l in range(0, len(src) - len(y), 1))
    for e, cycle, name in ((10, 2, 'scratch'), (11, 1, 'scratch fast')):
        half = cycle / 2
        x, _ = play(chip(sweep, eff(e, 8, 9, 10, 11)), 2300, name='%d %s, a sound that was playing' % (e + 1, NAMES[e])); there = [max(same(x[at(8 + cycle*k)+120+l:at(8 + cycle*k + half)-20+l], dry[at(8)+120:at(8 + half)-20]) for l in range(-8, 9)) for k in range(int(4 / cycle))]
        check('%s: forwards at its own speed, each time from the same place' % name, min(there) > .98, ' '.join('%.3f' % k for k in there)); src = dry[at(8):at(8 + half) + J + 60]; back = [back_from(x[at(8 + cycle*k + half):at(8 + cycle*(k + 1))], src) for k in range(int(4 / cycle))]
        check('   and back at its own speed', min(b[0] for b in back) > .97, ' '.join('%.3f' % b[0] for b in back)); a = max(range(-60, J + 60), key=lambda l: same(x[at(12)+200:at(12)+4000], dry[at(8)+200+l:at(8)+4000+l])); check('   then it goes on from there', same(x[at(12)+200:at(14)], dry[at(8)+200+a:at(10)+a]) > .98, '%d samples on from where it began' % a)
        x, _ = play(chip(hits, [e] * 16), 2300, name='%d %s' % (e + 1, NAMES[e])); g = [which(x, cycle * k + .05, .2) for k in range(int(12 / cycle))]; check('   notes that come while it\'s got one aren\'t played', g == [0] * len(g), [s + 1 for s in g])
    x, _ = play(chip(hits, eff(10, 0, 1, 2)), 2300); check('stopped at the end of a stroke forwards: the next step plays on', [which(x, s) for s in (0, 2, 3, 4)] == [0, 0, 3, 4]); x, _ = play(chip({0: [(1, 0xf4)]}, eff(10, 0, 1)), 1500); check('stopped just as it gets back to the sound\'s start: that\'s the end of it', abs(x[at(2)+900:]).max() < 5)
    x, _ = play(chip({0: [(0, 0xf4)], 2: [(8, 0x18)]}, eff(10, 1, 2, 3, 4)), 1500); check('from an even step it goes back first; a sound that gets to its start is over, and the next note is heard', abs(x[at(1)+100:at(1.8)]).max() > 7000 and abs(which(x, 2) - 8) < 1, which(x, 2) + 1)
    for f, db, heard in ((1, -7.26, .205), (2, -.36, .99)):
        S6 = RATE * 15 / 60; n = {0: [(1, 0xf4)]}; d, _ = play(chip(n, tempo=60), 2600); w, _ = play(chip(n, eff(10, *range(f, f + 4)), tempo=60), 2600); d, w = (z[int(f*S6):int((f+4)*S6)] for z in (d, w)); m = len(d) // 235; rms = lambda z: np.sqrt((z[:m*235].reshape(m, 235)**2).mean(1)); a, b = 10*np.log10((w**2).sum() / (d**2).sum()), (rms(w) > .1 * rms(d)).mean()
        check('scratch from step %d at 60 BPM, as measured on another stock PO-33' % (f + 1), abs(b - heard) < .06, '%.3f of it heard; stock %.3f' % (b, heard))

if '4' in PARTS:
    print('4. the ones that move notes'); x, _ = play(chip(hits, [12] * 16), 2300, name='13 6-8'); seq = [which(x, b * 4 + j * 4/3) for b in range(4) for j in range(3)]; check('6/8: the first three of each beat, in thirds', seq == [b * 4 + j for b in range(4) for j in range(3)], [s + 1 for s in seq])
    x, _ = play(chip(hits, eff(13, *range(6, 14))), 2300, name='14 retrigger'); seq = [which(x, s) for s in range(16)]; check('retrigger from step 7: back to 1, and round six steps', seq == [0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 0, 1, 14, 15], [s + 1 for s in seq])
    x, _ = play(chip(hits, eff(13, *range(4, 16))), 2300); seq = [which(x, s) for s in range(16)]; check('   from step 5: 1 2 3 4', seq == [0, 1, 2, 3] * 4, [s + 1 for s in seq]); x, _ = play(chip(hits, [13] * 16), 1500); seq = [which(x, s) for s in range(10)]; check('   from step 1: only that', seq == [0] * 10, [s + 1 for s in seq])
    x, _ = play(chip(hits, [13] * 6 + [15] * 4 + [13] * 6), 4900); seq = [which(x, s) for s in range(26, 38)]; check('   from step 11 and over the bar line', seq == [0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5], [s + 1 for s in seq])

if '5' in PARTS:
    print('5. by hand')
    def down(*k): return lambda po: po.down.update(k)
    def up_(*k): return lambda po: po.down.difference_update(k)
    x, _ = play(chip(long_), 2300, [(560, down(FX, 0)), (1060, up_(FX, 0))]); got = [which(x, s) for s in range(12)]; check('fx and 1 held from the middle of step 5 to the middle of step 9: it goes by whole steps', got == [0, 1, 2, 3, 4, 5, 5, 5, 5, 9, 10, 11], [s + 1 for s in got])
    x, _ = play(chip(hold), 2300, [(530, down(FX, 8)), (590, up_(FX, 8))]); off = [s for s in range(12) if abs(x[at(s + .55):at(s + .95)]).max() < 3]; check('fx and 9 tapped between two steps: the next step gets it', off == [5], [s + 1 for s in off])
    rom = chip(hits); po = PO(rom); po.run(400); po.tap(WRITE); po.press(PLAY); po.release(PLAY); po.run(500); po.press(FX); po.press(8); po.run(380); h = head(bytes(po.uc.mem_read(0x20000000, 88))); po.release(8); po.release(FX); po.run(100); h2 = head(bytes(po.uc.mem_read(0x20000000, 88)))
    check('with write on, it\'s put on the steps it passes', h['effect'] == 8 and h['hold'] == 8 and 3 <= bin(h2['effects']).count('1') <= 5, format(h2['effects'], '016b')[::-1]); po.tap(PLAY); po.run(3500); ix = po.flash.d[251*4096:252*4096]; kept = [ix[0x53a + i//2] >> (0 if i & 1 else 4) & 15 for i in range(16)]
    check('and saved, in stock\'s place and form', [k == 8 for k in kept] == [bool(h2['effects'] >> i & 1) for i in range(16)] and all(k in (8, 15) for k in kept) and ix[0x542:0x5ba] == rom[250*4096+0x542:250*4096+0x5ba], kept)
    po = PO(bytes(po.flash.d)); po.run(400); h = head(bytes(po.uc.mem_read(0x20000000, 88))); check('still there after a restart', h['effects'] == h2['effects']); po.tap(WRITE); po.press(PLAY); po.release(PLAY); po.run(50); po.press(FX); po.press(15); po.run(2100); po.release(15); po.release(FX); h = head(bytes(po.uc.mem_read(0x20000000, 88))); check('fx and 16 takes them all off', h['effects'] == 0)

if '6' in PARTS:
    print('6. everything at once'); busy = {s: [(k, 0xf0 | (s + k) % 16) for k in (0, 1)] + [(8, 0x40 | s), (2, 0xf0)] for s in range(16)}; base_slots = worst.copy(); most = {}
    for e in range(16):
        worst.update(late=0, gaps=0, tardy=0); x, r = play(chip(busy, [e] * 16, tempo=240), 700); u = worst['po']; most[e] = (worst['late'], worst['gaps'], worst['tardy'])
    check('four voices at 240 BPM, every effect: never late', not any(m[0] for m in most.values()), {NAMES[e]: m for e, m in most.items() if any(m)} or '')
    mixed = [0, 14, 3, 10, 5, 7, 1, 8, 6, 2, 11, 4, 12, 9, 13, 15]; worst.update(late=0, gaps=0, tardy=0); x, r = play(chip(busy, mixed, tempo=240), 2000, name='all mixed'); check('a different one on every step', worst['late'] == 0 and r[0] == 'ALL WELL', r[6:9])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
