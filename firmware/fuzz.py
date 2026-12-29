#!/usr/bin/env python3
"""Presses keys and turns knobs at random, plugs things in and out, and makes noises, then checks that it's all still right: nothing misused, no sound late, the chip as
it should be, and a PO started from that chip the same as the one that wrote it. Every run is decided by its seed, so one that fails can be done again.
  python3 fuzz.py [seconds of PO time] [seed] ...       TRACE=1 says every press. CHIP=file begins with a copy of a real one, as seeds from 100 on do anyway
if there's one at ../chip/chip.bin. **Do that after any change to main.c**: the made-up chips' sounds are too short to find everything"""
import zlib, os, sys, random
HERE = os.path.dirname(os.path.abspath(__file__)); ARGS = sys.argv[1:]; sys.argv = sys.argv[:1]; sys.path.insert(0, HERE)
source = open(HERE + '/test_sounds.py').read(); exec(source[:source.index("print('1. copying')")])
import loops, ctypes, subprocess
from screen_model import digits
SO = '/tmp/libview-fuzz-%d.so' % os.getpid(); subprocess.check_call(['gcc', '-O1', '-shared', '-fPIC', '-o', SO, HERE + '/../screen/view.c', HERE + '/../screen/draw.c']); lib = ctypes.CDLL(SO); os.remove(SO)
MODS = [SOUND, PATTERN, BPM, RECORD, FX, WRITE]; NAME = {SOUND: 'SOUND', PATTERN: 'PATTERN', BPM: 'BPM', RECORD: 'RECORD', FX: 'FX', PLAY: 'PLAY', WRITE: 'WRITE'}
LIMITS = dict(slot=15, key=15, pattern=15, hold=16, turned=13, tempo=255, swing=64, volume=15, trouble=3, page=3, saved=2, message=20, pitch=31, loudness=63, filter=63, resonance=63, held_note=255, wave_ready=120, level=100, gate=1, back=1, held_sized=1, held_length=140, clock=1439, info=4, scale=4, ways=29, chops=112, muting=1)
from elftools.elf.elffile import ELFFile
VOICES_AT = next(x['st_value'] for x in ELFFile(open(HERE + '/sampler.elf', 'rb')).get_section_by_name('.symtab').iter_symbols() if x.name == 'voices')
class Trouble(Exception): pass
class Run:
    def __init__(s, seed, chip=None):
        s.seed = seed; s.r = random.Random(seed); s.log = []; s.po = PO(chip or (open(os.environ['CHIP'], 'rb').read() if 'CHIP' in os.environ else s.chip())); s.noise = 0; s.k = 0; s.pulse = 0; s.was = (0, 0); s.po.hears = s.hear; s.po.run(1400)
    def chip(s):
        c = make_chip()
        if s.r.random() < .7: 
            c = loops.on_chip(c, 1, loops.make('boom', s.r.choice((80, 100, 128)), 2)); i = Index(c); use = i.used() | set(i.patterns); d = bytearray(c)
            for b in range(242):  # what was there is nobody's now, which it wouldn't be on a real one
                if d[i.block*4096 + 8 + b] == 0xfe and b not in use: d[i.block*4096 + 8 + b] = d[i.block*4096 + 0x108 + b] = 0xff; d[b*4096:b*4096+4096] = b'\xff' * 4096
            c = bytes(d)
        return c
    def hear(s, out):
        s.k += 1
        if s.pulse: return (30000 if s.k % s.pulse < 234 else 0, s.noise * ((s.k * 7) % 200 - 100) // 100)
        x = s.noise * ((s.k * 13) % 256 - 128) // 128 if s.k % 9000 < 3000 else 3; return (x, x)
    def do(s, *a):
        s.log.append((round(s.po.now / 48000), a))
        if os.environ.get('TRACE'): print(s.log[-1], flush=True)
    def late(s): return struct.unpack('<II', s.po.uc.mem_read(VOICES_AT + 8, 8))[::-1]
    def look(s): return look(s.po)
    def wait(s, ms):
        s.po.run(ms); h = s.look(); t = s.late()
        if t != s.was: s.do('TARDY and GAPS', t, {n: h[n] for n in ('pattern', 'step', 'playing', 'effect', 'sounding', 'hold', 'slot', 'message', 'saved')}, sorted(s.po.down)); s.was = t
        bad = s.po.bad or s.po.flash.bad
        if bad: raise Trouble('hardware misused: %s' % (bad,))
        if s.po.broke: raise s.po.broke
        for n, most in LIMITS.items():
            if h[n] > most and not (n == 'clock' and h[n] == 0xffff) and not (n == 'pattern' and h['hold'] == 9) and not (n == 'level' and h['hold'] == 9): raise Trouble('the view has %s %s' % (n, h[n]))
        raw = bytes(s.po.uc.mem_read(0x20000000, 208)); lib.view_draw(raw)
    def visit(s):
        """A computer comes to read the chip, whatever's going on (desk.h)"""
        po = s.po; word = lambda a, n=1: struct.unpack('<%dI' % n, po.uc.mem_read(a, 4 * n)); clock, desk = word(0x168)[0], word(0x178)[0]
        def say(t):
            n = word(desk, 3)[2]; po.uc.mem_write(clock + 4, struct.pack('<I', t)); po.uc.mem_write(clock, b'!SET')
            for _ in range(60):
                if po.uc.mem_read(clock, 4) == b'DONE' and (t == 12813 or word(desk, 3)[2] != n): return word(desk, 8)
                s.wait(10)
            if s.look()['hold'] == 9: return None # it's sending or waiting for a backup, and listens to nothing else
            raise Trouble('the desk did not answer %d: %s' % (t, word(desk, 8)))
        d = say(12813) and say(22284)
        if not d: return
        s.do('visited', d[1])
        if d[1] != 1: return
        for _ in range(s.r.randrange(6)):
            if s.r.random() < .1: k = s.r.randrange(23); s.do('tap', k + 1); po.down = {k}; s.wait(40); po.down = set()
            if word(desk, 2)[1] == 6: return
            b = s.r.randrange(256); d = say(b); got = bytes(po.uc.mem_read(d[5], 4096 * d[4]))
            if d[1] != 1 or d[3] != b or got != bytes(po.flash.d[4096*b:4096*(b+d[4])]): raise Trouble('block %d came out wrong: %s' % (b, d))
        if s.r.random() < .8: say(86399)
    def tinker(s):
        """Changes from the app, sense or not, whatever's going on"""
        po, r = s.po, s.r; word = lambda a, n=1: struct.unpack('<%dI' % n, po.uc.mem_read(a, 4 * n)); clock, desk = word(0x168)[0], word(0x178)[0]
        def say(t, answer=0):
            n = word(desk, 3)[2]; po.uc.mem_write(clock + 4, struct.pack('<I', t)); po.uc.mem_write(clock, b'!SET')
            for _ in range(400):
                po.run(1)
                if po.uc.mem_read(clock, 4) == b'DONE' and (not answer or word(desk, 3)[2] != n): return word(desk, 3)[1]
            if s.look()['hold'] == 9: raise StopIteration
            raise Trouble('no answer to %d: %s' % (t, word(desk, 8)))
        try: say(12813); say(14707, 1); got = []; turn = 0
        except StopIteration: return
        for _ in range(r.randrange(1, 12)):
            w = r.choice((lambda: (r.randrange(256) & ~8, r.choice((r.randrange(64), r.randrange(241), 1000, r.randrange(18), r.randrange(2)))), lambda: (1 << 10 | r.randrange(256), r.randrange(20000), r.randrange(32768), r.randrange(2048)),
                          lambda: (2 << 10 | r.randrange(256), r.randrange(4096), r.randrange(32768), r.randrange(512) | r.randrange(11) << 9), lambda: (3 << 10 | r.randrange(256), r.randrange(17)), lambda: (r.choice((4, 4, 5)) << 10 | r.randrange(16) | r.randrange(16) * 16 * (r.random() < .5),),
                          lambda: (6 << 10 | r.randrange(6), r.choice((r.randrange(3), r.randrange(16), r.randrange(60, 241)))), lambda: (7 << 10 | r.randrange(2), r.randrange(1 << 14)), lambda: (8 << 10 | r.randrange(256),), lambda: (9 << 10 | r.randrange(1024), r.randrange(8) << 12 | (r.randrange(10) << 8 | r.randrange(16) | r.randrange(1, 16) << 4) * (r.random() < .8)), lambda: (10 << 10 | r.randrange(1024), r.randrange(17) << 8 | r.randrange(65))))()
            if r.random() < .5: got.append(say(256 + r.randrange(12501), 1)); continue
            for x in w[:-1]: say(14710 + turn * 32768 + x); turn ^= 1
            got.append(say(14710 + turn * 32768 + w[-1], 1)); turn ^= 1
        s.do('tinkered', got)
        if r.random() < .5: say(86399)
    def step(s):
        r = s.r; x = r.random(); po = s.po
        if x < .16 and po.down: k = r.choice(sorted(po.down)); s.do('let go', NAME.get(k, k + 1)); po.down = po.down - {k}
        elif x < .30: k = r.choice(MODS); s.do('press', NAME[k]); po.down = po.down | {k}
        elif x < .62: k = r.randrange(16); s.do('tap', k + 1); po.down = po.down | {k}; s.wait(r.choice((12, 20, 40, 90, 300))); po.down = po.down - {k}
        elif x < .69: s.do('tap PLAY'); po.down = po.down | {PLAY}; s.wait(r.choice((14, 40, 100))); po.down = po.down - {PLAY}
        elif x < .76: k = r.choice(MODS); s.do('tap', NAME[k]); po.down = po.down | {k}; s.wait(r.choice((14, 40, 120))); po.down = po.down - {k}
        elif x < .88: i = r.randrange(2); v = r.choice((0, 4095, r.randrange(4096))); s.do('knob', 'AB'[i], v); po.knobs[i] = v
        elif x < .90: s.do('let go of all'); po.down = set()
        elif x < .908: po.line_in ^= 1; s.do('line in', po.line_in)
        elif x < .92: s.visit()
        elif x < .94: s.tinker()
        elif x < .947: po.jack ^= 1; s.do('line out', po.jack)
        elif x < .955: s.noise = r.choice((0, 0, 300, 4000, 32000)); s.pulse = r.choice((0, 0, 0, 9000, 11719, 15000)); s.do('noise', s.noise, 'pulses', s.pulse)
        else: s.do('wait'); s.wait(r.choice((200, 700, 1300)))
        if len(po.down) > 5: s.do('let go of all'); po.down = set()
        s.wait(r.choice((9, 15, 30, 60, 150)))
    def cut(s):
        """If the power went now: it still starts, with all of what was saved last"""
        d = bytes(s.po.flash.d); s.do('power cut, on a copy'); b = PO(d); b.run(900); h = look(b)
        if h['trouble'] or b.bad: raise Trouble('after a power cut: %s %s' % (h['trouble'], b.bad))
        b.run(9000); x, y = Index(d), Index(b.flash.d)
        if x.sounds != y.sounds or [x.notes(p) for p in range(16)] != [y.notes(p) for p in range(16)]: raise Trouble('after a power cut, something had changed')
    def settle(s):
        """Everything stopped and saved"""
        po = s.po; s.do('settle'); po.down = set(); s.noise = s.pulse = 0; s.wait(300)
        for _ in range(12):
            h = s.look()
            if h['hold'] == 9 or (h['input'] & 6): po.tap(RECORD); s.wait(400)
            elif h['playing']: po.tap(PLAY); s.wait(300)
            else: break
        else: raise Trouble('it would not stop: %s' % h)
        for _ in range(100): # 17.7 s at a quarter of its speed
            if not s.look()['sounding']: break
            s.wait(1000)
        s.wait(2000); n = 0
        while len(po.flash.log) != n: n = len(po.flash.log); s.wait(5000)
        h = s.look(); r = po.report()
        if h['trouble'] or h['saved'] == 1 or 'UNSAVED' in r[14]: raise Trouble('not saved: %s %s' % (h['trouble'], r[14]))
        if not Index(po.flash.d).sane(): raise Trouble('the index and the blocks do not agree')
        if h['playing'] or h['sounding']: raise Trouble('something is still sounding')
        return r
    SAME = [f for f in FIELDS if f not in ('before', 'after', 'wave_id', 'wave_ready', 'clock', 'saved', 'head', 'message', 'turned', 'sample_tempo', 'editing', 'volts', 'level', 'peak', 'setup', 'input', 'left', 'effect')]
    def twin(s):
        """One started from what's on the chip now is the same, whatever's asked of both"""
        a = s.po; b = PO(bytes(a.flash.d)); b.line_in = a.line_in; b.jack = a.jack; b.knobs = list(a.knobs); b.run(1500)
        if s.look()['editing']: a.tap(WRITE)
        seen = []
        def same(what):
            x, y = look(a), look(b); d = {f: (x[f], y[f]) for f in s.SAME if x[f] != y[f] and not (f in ('key', 'same') or (x['slot'] > 7 and f in ('from_', 'to', 'length', 'start', 'back'))) and not (f in ('from_', 'to') and not x['length']) and not (f == 'tempo' and a.report()[11].startswith('HEARD'))}
            if d: raise Trouble('after a restart, %s: %s' % (what, d))
        [p.tap(PLAY) for p in (a, b) for _ in range(2)]; [p.run(1200) for p in (a, b)]; same('as it starts')
        for p in range(16):
            for po in (a, b): po.press(PATTERN); po.tap(p); po.release(PATTERN); po.run(60)
            same('pattern %d' % (p + 1))
        for k in range(16):
            for po in (a, b): po.press(SOUND); po.tap(k); po.release(SOUND); po.tap(PLAY); po.tap(PLAY); po.run(1000)
            same('sound %d' % (k + 1))
REAL = HERE + '/../chip/chip.bin'
def go(seed, long):
    s = Run(seed, open(REAL, 'rb').read() if seed >= 100 and 'CHIP' not in os.environ and os.path.exists(REAL) else None); since = s.po.now; gaps = 0
    try:
        while s.po.now < long * 48e6:
            for _ in range(s.r.choice((60, 150, 300))):
                s.step()
                if s.r.random() < .02: s.cut()
            r = s.settle(); late = r[7] != 'LATE 0 RESTARTS 0'
            if late: raise Trouble('sound was late: ' + r[7])
            gaps = r[8]; s.visit(); s.tinker(); s.settle(); s.visit(); s.settle()
            if s.r.random() < .5: s.twin(); s.settle()
        return 'pass  seed %d: %d presses in %d s. %s, stack %d' % (seed, len(s.log), s.po.now / 48e6, gaps, 0x20008000 - s.po.min_sp)
    except Exception as e:
        where = '/tmp/fuzz-%d.txt' % seed; open(where, 'w').write('\n'.join(map(str, s.log))); return 'FAIL  seed %d at %.1f s: %s: %s\n        %s' % (seed, s.po.now / 48e6, type(e).__name__, str(e)[:500], '  '.join('%s %s' % (t, ' '.join(map(str, a))) for t, a in s.log[-14:]))
if __name__ == '__main__':
    long = float(ARGS[0]) if ARGS else 120; bad = 0
    for seed in map(int, ARGS[1:] or [1]): t = go(seed, long); bad += t[0] == 'F'; print(t, flush=True)
    sys.exit(bad > 0)
