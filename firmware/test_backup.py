#!/usr/bin/env python3
"""Backups, sent and received: backup.c and store.c themselves, built for this computer with host/, on made-up memory chips and
a copy of a real one. Stock's side of it is written apart from backup.c, here, from ../chip/BACKUP.md. If DECODER is the path
of Daniel Pradilla's po33_decode.py (MIT, tested by him on Teenage Engineering's own sound packs) what's sent goes through that too.
  python3 test_backup.py [chip.bin] [parts]        pip install numpy scipy"""
import ctypes, os, struct, subprocess, sys, importlib.util
from binascii import crc_hqx
import numpy as np, scipy.signal as sg
HERE = os.path.dirname(os.path.abspath(__file__)); CHIP = sys.argv[1] if len(sys.argv) > 1 else None; PARTS = sys.argv[2] if len(sys.argv) > 2 else '1234567'
TO = '/tmp/po33host_%d' % os.getpid(); lib = ctypes.CDLL(subprocess.check_output([HERE + '/host/build.sh', TO], text=True).strip()); CH = (ctypes.c_uint8 * (1 << 20)).in_dll(lib, 'chip'); lib.host_receive.argtypes = [ctypes.c_void_p, ctypes.c_long, ctypes.c_long]; lib.host_send.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_long]
G = lambda n, t=ctypes.c_int: t.in_dll(lib, n); BAD = {0: 'still waiting', 1: 'going', 2: 'finishing', 3: 'done', 4: 'bad signal', 5: 'no room', 6: 'chip', 7: 'too long', 8: 'cancelled'}
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
def load(d): ctypes.memmove(CH, bytes(d), 1 << 20); G('stop_after', ctypes.c_long).value = -1; G('writes', ctypes.c_long).value = 0; return lib.host_open()
def receive(x, cancel=0): x = np.ascontiguousarray(np.clip(np.round(x), -32768, 32767).astype(np.int16)); r = lib.host_receive(x.ctypes.data, len(x), cancel); return r & 255, r >> 8
def send(mode=1, swing=0, secs=330): x = np.zeros((int(secs * 46875), 2), np.int16); r = lib.host_send(mode, swing, x.ctypes.data, len(x)); return r, x[:G('out_n', ctypes.c_long).value]
now = lambda: bytes(CH)

# ---- what's on a chip, apart from store.c: see ../chip/LAYOUT.md ----
class Index:
    def __init__(s, d):
        c = {b: struct.unpack('<I', d[b*4096+4:b*4096+8])[0] for b in range(242, 255) if d[b*4096:b*4096+4] == b'!oiM'}; good = [b for b in c if len(c) == 1 or c[b] - 1 in c.values()]; s.block = max(good, key=c.get); s.count = c[s.block]
        x = s.x = bytes(d[s.block*4096:s.block*4096+4096]); s.state = x[8:264]; s.next = x[264:520]; s.d = bytes(d); s.sounds = []
        for i in range(136): v = int.from_bytes(x[520+6*i:526+6*i], 'little'); s.sounds.append((v & 0xfffff, v >> 20 & 0xfffff, v >> 40))
        s.tempo = x[0x539]; s.fx = [x[0x53a+8*p:0x542+8*p] for p in range(16)]; s.pat = list(x[0x5ba:0x5be]); s.chain = x[0x5be:0x5be+x[0x63e]]; s.kept = x[0x641:0x651]
        s.back = int.from_bytes(x[0xf04:0xf18], 'little') if x[0xf00:0xf04] == b'SMP1' else 0; s.gates = int.from_bytes(x[0xf18:0xf1c], 'little') if x[0xf00:0xf04] == b'SMP1' else 0
        s.grade = [int.from_bytes(x[0xf24+i//16*4:0xf28+i//16*4], 'little') >> 2*(i % 16) & 3 if x[0xf20:0xf24] == b'SMP2' else 0 for i in range(136)]; s.mine = x[0xf50:0xfb0]
    def blocks(s, f):
        r = []
        while f != 255: assert f not in r, 'a loop'; r.append(f); f = s.next[f]
        return r
    def pool(s, i): return b''.join(s.d[b*4096:b*4096+4096] for b in s.blocks(s.sounds[i][2]))
    def audio(s, i): a, e, f = s.sounds[i]; return s.pool(i)[a:e+1] if f != 255 else None
    def pattern(s, p):
        if s.pat[3] == 255: return bytes(1024)
        w = b''.join(s.d[b*4096:b*4096+4096] for b in s.pat[:3]); return w[768*p:768*p+768] + s.d[s.pat[3]*4096+256*p:s.pat[3]*4096+256*p+256]
    def tenths(s, p): return s.x[0x700+128*p:0x780+128*p]
    def sane(s):
        use = [b for f in {f for _, _, f in s.sounds if f != 255} for b in s.blocks(f)] + [b for b in s.pat if b != 255]
        return len(use) == len(set(use)) and all((s.state[b] == 0xfe) == (b in use) for b in range(255)) and s.state[s.block] == 0xfc and s.block not in use
same_music = lambda a, b: all(a.audio(i) == b.audio(i) for i in range(136)) and all(a.pattern(p) == b.pattern(p) for p in range(16)) and a.fx == b.fx and a.tempo == b.tempo and a.chain == b.chain
same_ours = lambda a, b: a.back == b.back and a.gates == b.gates and a.grade == b.grade and all(a.tenths(p) == b.tenths(p) for p in range(16)) and a.mine == b.mine

# ---- stock's side ----
PRE = bytes(i & 255 for i in range(4092)) + b'\x4d\xb8\x16\x5d'
def wire(packets, damage=None):
    out = bytearray(PRE); s = 0x1d0f
    for tag, p in packets:
        body = struct.pack('<HB', tag, len(p)) + p
        for raw in body: out.append((raw + s) & 255); s = crc_hqx(bytes([raw]), s)
        for raw in struct.pack('<H', s): out.append((raw + s) & 255); s = crc_hqx(bytes([raw]), s)
    if damage: out[damage] ^= 4
    return bytes(out)
def modulate(w, rate=48000, off=0., lead=.3, amp=.6):
    """As a PO does: on each side a symbol's one turn in one of four phases, fading into the next from .6 to .9"""
    b = np.frombuffer(w + bytes(64), np.uint8).astype(int); n = np.stack([b & 15, b >> 4], 1).ravel(); T = 1 / (7812.5 * (1 + off)); k = np.arange(int(len(n) * T * rate)); t = k / rate / T; s = t.astype(int); f = t - s; mix = np.clip((f - .6) / .3, 0, 1); r = []
    for d in (n >> 2, n & 3): ph = np.concatenate([[0], np.cumsum(d) % 4, [0]]); a = lambda q: np.sin(2*np.pi*(f + q/4)); r.append(amp * 32767 * ((1 - mix) * a(ph[s]) + mix * a(ph[s + 1])))
    z = np.zeros((int(lead * rate), 2)); return np.concatenate([z, np.stack(r, 1), z])
def to_po(x, rate, gain=1., noise=0., seed=1, high=None, low=None):
    """Into the PO's line in, at its own rate, through whatever's between"""
    if high: x = sg.lfilter(*sg.butter(1, high, 'high', fs=rate), x, 0)
    if low: x = sg.lfilter(*sg.butter(2, low, 'low', fs=rate), x, 0)
    if rate != 46875: g = np.gcd(rate, 46875); x = sg.resample_poly(x, 46875 // g, rate // g, axis=0)
    return x * gain + np.random.default_rng(seed).normal(0, noise, x.shape)
template = lambda i: (147 * i + 42) & 255
def stock_packets(ix, swing=11):
    """What a stock PO-33 with this on it would send"""
    yield 0x985b, b''; yield 0x7d5c, bytes(template(i) for i in range(255)); yield 0x7d5c, ix.chain.ljust(128, b'\0') + bytes([len(ix.chain), ix.tempo, swing]) + bytes(v if v < 16 else 0 for v in ix.kept) + bytes(template(i + 256) for i in range(147, 255))
    for p in range(16):
        yield 0xa041, bytes([p]); r = ix.pattern(p) + ix.fx[p]
        for i in range(0, 1032, 255): yield 0xc498, r[i:i+255]
    first = {}
    for i, (a, e, f) in enumerate(ix.sounds):
        yield 0x68b5, bytes([i])
        if f == 255: continue
        own = f not in first; first.setdefault(f, i); head = struct.pack('<IIB', a, e, first[f]); d = ix.pool(i) if own else b''
        if not own: yield 0xef78, head
        for b in range(0, len(d), 4096):
            r = (head if b == 0 else b'') + d[b:b+4096]
            for j in range(0, len(r), 255): yield 0xef78, r[j:j+255]
    yield 0x826f, b''
def decode(x):
    """Reads what we sent, at 46875 a second: the packets of each part. It needn't follow anything, since the clock's its own"""
    parts = []; on = np.flatnonzero(np.abs(x).max(1) > 1000); cuts = np.flatnonzero(np.diff(on) > 2000); starts = [on[0]] + [on[c + 1] for c in cuts]; ends = [on[c] for c in cuts] + [on[-1]]
    for a, e in zip(starts, ends):
        y = x[max(a - 1, 0):e + 1].astype(float); best = None
        for o in range(6):
            z = y[o:]; m = len(z) // 6; z = z[:m*6].reshape(m, 6, 2); c = z[:, 0] + z[:, 1] * .5 - z[:, 2] * .5 - z[:, 3]; s = (z[:, 1] + z[:, 2]) * .8660254 * 5 / 3; ph = np.arctan2(c, s) / (np.pi / 2); err = np.abs(ph - np.round(ph))[:4000].mean()
            if best is None or err < best[0]: best = err, np.round(ph).astype(int) & 3
        d = np.diff(best[1], axis=0) & 3; n = (d[:, 0] << 2 | d[:, 1]).astype(np.uint8); w = None
        for k in range(12):
            q = n[k:]; q = q[:len(q) // 2 * 2]; b = (q[0::2] | q[1::2] << 4).tobytes(); at = b.find(PRE[-1000:])
            if at >= 0: w = b[at + 1000:]; break
        assert w is not None, 'no start signal'
        s = 0x1d0f; i = 0; P = []
        def take(n):
            nonlocal s, i
            r = bytearray()
            for c in w[i:i+n]: v = (c - s) & 255; s = crc_hqx(bytes([v]), s); r.append(v)
            i += n; return bytes(r)
        while True:
            h = take(3); tag, l = struct.unpack('<HB', h); p = take(l); want = s; assert take(2) == struct.pack('<H', want), 'checksum'; P.append((tag, p))
            if tag == 0x826f: break
        parts.append(P)
    return parts
def objects(P):
    sel = None; pats, snds = {}, {}
    for t, p in P:
        if t == 0xa041: sel = pats.setdefault(p[0], bytearray())
        elif t == 0x68b5: sel = snds.setdefault(p[0], bytearray())
        elif t in (0xc498, 0xef78): sel += p
    return pats, snds, [p for t, p in P if t == 0x7d5c]

sys.path.insert(0, HERE + '/../app')
def small_chip():
    from emulator import make_chip
    d = bytearray(make_chip()); a = 250 * 4096; d[a+0x641:a+0x651] = bytes(range(16)); return bytes(d)
def with_ours(d):
    """Some of everything that stock hasn't got"""
    d = bytearray(d); a = 250 * 4096; d[a+0xf00:a+0xf1c] = b'SMP1' + (5 | 1 << 12).to_bytes(20, 'little') + (0x101).to_bytes(4, 'little'); g = 1 << 2 | 2 << 4; d[a+0xf20:a+0xf48] = b'SMP2' + g.to_bytes(4, 'little') + bytes(32)
    mine = bytearray(b'\xff' * 96); mine[0:14] = struct.pack('<I10B', 0x33504d53, 21, 6, 8, 0, 1, 2, 9, 2, 1, 0); mine[16:32] = bytes(range(16)); d[a+0xf50:a+0xfb0] = mine
    for st, note in ((3, 0x35), (7, 0xf2), (9, 0x11)): d[203*4096 + 256*4 + 16*st + 9] = note; q = 200*4096 + 768*4 + 48*st + 27; d[q:q+3] = (13 | 32 | 32 << 6 | 63 << 12 | 32 << 18).to_bytes(3, 'little')
    d[a+0x700+128*4+8*3+4] = 0xfb; return bytes(d)
def unmu(b): c = np.frombuffer(bytes(b), np.int8).astype(int); m = np.where(c < 0, -c - 1, c); return np.where(c < 0, -1., 1.) * (((132 + ((m & 15) << 3)) << (m >> 4)) - 132)

if '1' in PARTS:
    print('1. sending, for stock to read')
    for name, rom, mode in [('a made-up chip', small_chip(), 1), ('one with everything of ours', with_ours(small_chip()), 1), ('the same, for stock', with_ours(small_chip()), 2)] + ([('the real one', open(CHIP, 'rb').read(), 1)] if CHIP else []):
        load(rom); ix = Index(rom); r, x = send(mode, 21); P = decode(x); pats, snds, sets = objects(P[0]); want = list(stock_packets(ix, 21)); print('   %s: %.0f s, %d packets' % (name, len(x) / 46875, len(P[0])))
        if name in ('a made-up chip', 'the real one'): check('exactly what a stock PO-33 would send', r == 3 and P[0] == want and not G('bad').value, next((i for i, (a, b) in enumerate(zip(P[0], want)) if a != b), len(want)))
        else: check('its shape is right', r == 3 and len(pats) == 16 and len(snds) == 136 and all(len(v) == 1032 for v in pats.values()) and sets == [p for t, p in want if t == 0x7d5c] and [t for t, _ in P[0]][:100] == [t for t, _ in want][:100])
        check('   %s' % ('ours after it, once that\'s over' if mode == 1 else 'and nothing after it'), len(P) == (2 if mode == 1 else 1), [len(p) for p in P])
        if 'ours' in name or mode == 2: n = [pats[4][768 + 16*s + 9] for s in (3, 7, 9)]; check('   lengths of drum notes are single hits, to stock', n == [0x15, 0x12, 0x11], [hex(v) for v in n])
        if mode == 2:
            check('   no marks of ours in the settings', not any(pats[p][48*s + 3*n] & 32 for p in range(16) for s in range(16) for n in range(16)))
            for i, up, what in ((1, 2, 'HI'), (2, .5, 'LO')):
                a, e, src = struct.unpack('<IIB', snds[i][:9]); y = unmu(snds[i][9:])[a:e+1]; o = unmu(ix.audio(i)); z = o[::2] if up == 2 else np.repeat(o, 2); m = min(len(y), len(z)) - 200; f = lambda q: np.argmax(abs(np.fft.rfft(q[:m] * np.hanning(m), 1 << 17))) / (1 << 17); g = np.corrcoef(y[:m], z[:m])[0, 1]; h = np.argmax(abs(np.fft.rfft(o * np.hanning(len(o)), 1 << 17))) / (1 << 17)
                check('   a %s sound is as long and as high as it was, at stock\'s rate' % what, abs(len(y) - len(o) / up) <= 2 and abs(f(y) / h / up - 1) < .01 and g > .97 and len(snds[i]) % 4096 == 9, '%d for %d; like it %.4f' % (len(y), len(o), g))
        if os.environ.get('DECODER'):
            spec = importlib.util.spec_from_file_location('po33_decode', os.environ['DECODER']); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); import wave, tempfile
            q = tempfile.mktemp('.wav'); y = sg.resample_poly(np.r_[np.zeros((9000, 2)), x.astype(float), np.zeros((9000, 2))], 128, 125, axis=0); w = wave.open(q, 'wb'); w.setparams((2, 2, 48000, 0, 'NONE', '')); w.writeframes(np.clip(y, -32768, 32767).astype('<i2').tobytes()); w.close()
            pk, _, _ = m.parse_packets(m.demodulate(m.Path(q))[0]); m.collect_objects(pk); os.remove(q); check('   Daniel Pradilla\'s decoder reads the same, as a 48 kHz recording', pk == P[0], len(pk))

if '2' in PARTS:
    print('2. receiving from stock, over an older chip'); small = small_chip(); s = Index(small); w = wire(stock_packets(s, 11)); old = with_ours(small)
    for what, rate, off, kw in (('as clean as can be', 46875, 0, {}), ('a 48 kHz recording', 48000, 0, {}), ('44.1 kHz, quiet', 44100, 0, dict(gain=.03, noise=20)), ('a clock 300 parts in a million fast', 48000, 3e-4, {}), ('and as much slow', 44100, -3e-4, {}), ('hiss 26 dB down', 48000, 5e-5, dict(noise=700)), ('a cheap cable: 60 Hz to 14 kHz', 48000, -5e-5, dict(high=60, low=14000, noise=100)), ('far too loud', 48000, 2e-5, dict(gain=2.6)), ('left and right the wrong way round', 48000, 0, dict(swap=1)), ('upside down', 48000, 0, dict(gain=-1)), ('stretched by 0.2%', 48000, 2e-3, {})):
        kw = dict(kw); swap = kw.pop('swap', 0); x = to_po(modulate(w, rate, off), rate, **kw); x = np.clip(x[:, ::-1] if swap else x, -32768, 32767); load(old); r, fresh = receive(x); i = Index(now())
        check(what, r == 3 and fresh and same_music(i, s) and i.sane() and not G('bad').value and not (i.back or i.gates or any(i.grade)) and i.mine[:5] == b'SMP3\x0b' and i.kept == s.kept, BAD.get(r, r))

if '3' in PARTS:
    print('3. ours to ours'); rom = with_ours(small_chip()); o = Index(rom); load(rom); r, x = send(1, 21); load(small_chip()); r, f = receive(np.r_[np.zeros((5000, 2)), x]); i = Index(now()); check('everything comes back, stock\'s part and ours', r == 3 and same_music(i, o) and same_ours(i, o) and i.sane(), (BAD.get(r, r), same_music(i, o), same_ours(i, o)))
    y = sg.resample_poly(x.astype(float), 32007, 32000, axis=0); load(small_chip()); r, f = receive(np.r_[np.zeros((5000, 2)), y + np.random.default_rng(2).normal(0, 300, y.shape)]); i = Index(now()); check('   through a cable with its own clock and hiss', r == 3 and same_music(i, o) and same_ours(i, o), BAD.get(r, r))
    e = np.flatnonzero(np.abs(x).max(1) > 1000); gap = e[np.flatnonzero(np.diff(e) > 2000)[0]] + 3000; load(small_chip()); r, f = receive(np.r_[np.zeros((5000, 2)), x[:gap]]); i = Index(now()); check('   only the first part of it: as from stock', r == 3 and all(i.audio(k) == o.audio(k) for k in range(136)) and not any(i.grade) and not i.back, BAD.get(r, r))
    z = x.copy(); z[gap + 61500:gap + 61600] = 0; load(small_chip()); r, f = receive(np.r_[np.zeros((5000, 2)), z]); i = Index(now()); check('   ours damaged: stock\'s part is still kept', r == 3 and all(i.audio(k) == o.audio(k) for k in range(136)) and not any(i.grade) and i.sane(), BAD.get(r, r))
    lib.host_save(99, 2); lib.host_save(98, 9); i = Index(now()); check('   and saving goes on as before', i.tempo == 98 and i.sane())

def full_chip(blocks, sounds, seed=5):
    """A backup of a full PO: this many blocks of recordings, in so many sounds, and every pattern with something in it"""
    rng = np.random.default_rng(seed); P = [(0x985b, b''), (0x7d5c, bytes(template(i) for i in range(255))), (0x7d5c, bytes(range(16)).ljust(128, b'\0') + bytes([16, 133, 7]) + bytes(16) + bytes(template(i + 256) for i in range(147, 255)))]; pats = []; data = {}
    for p in range(16):
        r = rng.integers(0, 256, 1032).astype(np.uint8).tobytes(); pats.append(r); P.append((0xa041, bytes([p]))); P += [(0xc498, r[i:i+255]) for i in range(0, 1032, 255)]
    each = [blocks // sounds + (k < blocks % sounds) for k in range(sounds)]; own = [i for i in range(8)] + [8 + 16 * i for i in range(8)]
    for i in range(136):
        P.append((0x68b5, bytes([i])))
        if i in own[:sounds]:
            n = each[own.index(i)] * 4096; d = rng.integers(0, 256, n).astype(np.uint8).tobytes(); data[i] = d; r = struct.pack('<IIB', 5, n - 7, i)
            for b in range(0, n, 4096): q = (r if b == 0 else b'') + d[b:b+4096]; P += [(0xef78, q[j:j+255]) for j in range(0, len(q), 255)]
    return P + [(0x826f, b'')], pats, data
if '4' in PARTS:
    print('4. as much as a stock PO-33 holds: 241 blocks, over a chip that\'s full too'); old = open(CHIP, 'rb').read() if CHIP else small_chip()
    P, pats, data = full_chip(241, 16); load(old); r, f = receive(to_po(modulate(wire(P), 48000, 4e-5), 48000)); i = Index(now()); right = lambda i, data: all(i.pool(k) == d for k, d in data.items()) and all(i.sounds[k][2] == 255 for k in range(136) if k not in data)
    check('it all fits, and it\'s all there', r == 3 and right(i, data) and all(i.pattern(p) + i.fx[p] == pats[p] for p in range(16)) and i.sane() and not G('bad').value, BAD.get(r, r))
    good = True
    for k in range(20): good &= lib.host_save(80 + k, k % 16) == 1; j = Index(now()); good &= j.sane() and right(j, data) and j.tempo == 80 + k
    check('twenty saves after that, all well', good, 'index at %d' % Index(now()).block); full = now(); r, x = send(1, 7); Q = decode(x)[0]; p2, s2, _ = objects(Q); check('and sent back as it came', r == 3 and all(bytes(s2[k])[9:] == d for k, d in data.items()) and len(x) / 46875 < 275, '%.0f s' % (len(x) / 46875))
    P, pats, data = full_chip(236, 3, 6); load(full); r, f = receive(to_po(modulate(wire(P), 46875), 46875)); i = Index(now()); check('another over that', r == 3 and right(i, data) and i.sane(), BAD.get(r, r))
    P, pats, data = full_chip(252, 4, 7); load(old); r, f = receive(to_po(modulate(wire(P), 46875), 46875)); i = Index(now()); check('more than there\'s room for: says so, and what did fit is whole', r == 5 and i.sane() and all(i.sounds[k][2] == 255 or i.pool(k) == d for k, d in data.items()) and sum(i.sounds[k][2] != 255 for k in data) == 3, BAD.get(r, r)); good = lib.host_save(77, 1); check('   and it goes on working', good == 1 and Index(now()).sane())

if '5' in PARTS:
    print('5. when it goes wrong'); s = Index(small_chip()); w = wire(stock_packets(s)); rom = with_ours(small_chip()); o = Index(rom); rng = np.random.default_rng(4); x = to_po(modulate(w), 48000)
    for what, y, want in (('nothing at all', np.zeros((46875 * 6, 2)), 0), ('music, or something like it', np.cumsum(rng.normal(0, 900, (46875 * 6, 2)), 0) % 40000 - 20000, 0), ('a steady tone on the same note', np.stack([15000 * np.sin(np.arange(46875 * 6) * 2 * np.pi / 6)] * 2, 1), 0), ('it stops half way', x[:len(x) // 2], 4), ('one bit wrong', to_po(modulate(wire(stock_packets(s), 60000)), 48000), 4), ('a click in it', np.r_[x[:300000], x[300003:]], 4), ('only the left side', x * [1, 0], 0)):
        load(rom); r, f = receive(y); same = Index(now()).x == o.x and all(now()[b*4096:b*4096+4096] == rom[b*4096:b*4096+4096] for b in range(256) if o.state[b] in (0xfe, 0xfc, 0x7c)); check('%s: nothing\'s changed' % what, same and not f and r == want, BAD.get(r, r))
    load(rom); r, f = receive(x, len(x) // 3); check('a key pressed: nothing\'s changed', r == 8 and Index(now()).x == o.x); r, f = receive(x); check('   and it can be tried again', r == 3 and same_music(Index(now()), s))
    old = open(CHIP, 'rb').read() if CHIP else None
    if old: P, pats, data = full_chip(200, 8, 8); y = to_po(modulate(wire(P), 46875), 46875); load(old); r, f = receive(y[:int(len(y) * .7)]); i = Index(now()); kept = [k for k in data if i.sounds[k][2] != 255]; check('it had to make room, and then it stopped: what came is kept, whole', r == 4 and f and i.sane() and kept and all(i.pool(k) == data[k] for k in kept) and all(i.pattern(p) + i.fx[p] == pats[p] for p in range(16)), '%d of 8 sounds' % len(kept))

if '6' in PARTS:
    print('6. the power going, all through receiving'); s = Index(small_chip()); w = wire(stock_packets(s)); x = to_po(modulate(w, 46875), 46875); rom = with_ours(small_chip()); o = Index(rom); load(rom); receive(x); n = G('writes', ctypes.c_long).value; seen = {}; bad = []
    for k in list(range(0, n, max(1, n // 40))) + list(range(n - 18, n + 1)):
        load(rom); G('stop_after', ctypes.c_long).value = k; receive(x); i = Index(now()); which = 'old' if same_music(i, o) and same_ours(i, o) else 'new' if same_music(i, s) else 'NEITHER'; seen[which] = seen.get(which, 0) + 1
        if which == 'NEITHER' or not i.sane(): bad.append((k, which, i.sane()))
    check('always all of the old or all of the new', not bad and len(seen) == 2, (n, seen, bad[:3]))
if '7' in PARTS:
    print('7. the whole firmware, on an emulated PO, by its keys: one sends, down a cable, to another'); from emulator import *
    def tiny(d, keep):
        d = bytearray(d); a = 250 * 4096
        for k in range(136):
            if k not in keep: d[a+0x208+6*k:a+0x20e+6*k] = b'\xff' * 6
        ix = Index(d); use = {b for k in keep for b in ix.blocks(ix.sounds[k][2])} | set(ix.pat)
        for b in range(242):
            d[a+8+b] = 0xfe if b in use else 0xff
            if b not in use: d[a+0x108+b] = 0xff; d[b*4096:b*4096+4096] = b'\xff' * 4096
        return bytes(d)
    look = lambda po: head(bytes(po.uc.mem_read(0x20000000, 88)))
    shot = lambda po, name: open('%s/%s.view' % (os.environ['VIEWS'], name), 'wb').write(bytes(po.uc.mem_read(0x20000000, 208))) if 'VIEWS' in os.environ else 0
    a = tiny(with_ours(small_chip()), (0, 1)); b = tiny(small_chip(), (3,)); one = PO(a); one.run(500); h = look(one); check('it starts as it was set: swing, sound, volume', (h['swing'], h['slot'], h['volume']) == (21, 8, 6), (h['swing'], h['slot'], h['volume'])); one.press(WRITE, SOUND); one.tap(PLAY); one.release(WRITE, SOUND); one.run(100); h = look(one); check('nothing in line out: says so, and carries on', h['message'] == 17 and h['hold'] != 9, (h['message'], h['hold'])); one.jack = 1; one.run(1200)
    one.press(WRITE); one.press(SOUND); one.tap(PLAY); one.release(WRITE, SOUND); one.run(200); h = look(one); check('write + sound + play: it sends', h['hold'] == 9 and (h['copy_to'], h['copy_slice']) == (1, 1), (h['copy_to'], h['copy_slice'], h['left'])); n = len(one.out) - 12000; one.run(3000); shot(one, 'sending')
    while look(one)['copy_slice'] == 1 and len(one.out) < 46875 * 60: one.run(250)
    x = np.array(one.out[max(n, 0):], np.int16); h = look(one); P = decode(x); want = list(stock_packets(Index(a), 21)); check('done, and it was what stock would send, but for our marks', h['copy_slice'] == 3 and [t for t, _ in P[0]] == [t for t, _ in want] and sum(p != q for (_, p), (_, q) in zip(P[0], want)) <= 4 and len(P) == 2, (h['copy_slice'], [len(p) for p in P])); check('   nothing written', not one.flash.log and not one.bad); one.tap(3); one.run(300); check('   a key: back to normal, and it plays', look(one)['hold'] == 0 and (one.press(SOUND), one.press(0), one.run(100), look(one)['sounding'], one.release(0), one.release(SOUND))[3] == 1); r = one.report(); check('   on time', r[7].startswith('LATE 0'), r[7:10]); check('   stack', one.min_sp > 0x20008000 - 2300, 0x20008000 - one.min_sp)
    two = PO(b); at = [None]; k = [0]
    def hears(o):
        if at[0] is None or two.codec.regs.get(8) != 0x81: return 0, 0
        k[0] += 1; i = k[0]; return (int(x[i][0]) // 2, int(x[i][1]) // 2) if i < len(x) else (0, 0)
    two.hears = hears; two.run(500); two.press(WRITE); two.press(SOUND); two.tap(RECORD); two.release(WRITE, SOUND); two.run(200); h = look(two); check('write + sound + record on the other: waiting', (h['hold'], h['copy_to'], h['copy_slice']) == (9, 3, 0), (h['hold'], h['copy_to'], h['copy_slice'])); at[0] = 1; seen = set()
    while look(two)['copy_slice'] < 3 and len(two.out) < 46875 * 60: two.run(250); seen.add(look(two)['level']); shot(two, 'loading')
    h = look(two); shot(two, 'done'); i, o = Index(two.flash.d), Index(a); check('it all came, and it\'s all right', h['copy_slice'] == 3 and same_music(i, o) and same_ours(i, o) and i.sane() and not two.flash.bad and not two.bad, (h['copy_slice'], two.flash.bad, two.bad)); check('   it said how far it had got', len(seen) > 4, sorted(seen)); two.tap(3); two.run(400); h = look(two); check('   a key: it\'s the other one now, settings and all', (h['hold'], h['swing'], h['slot'], h['volume'], h['tempo']) == (0, 21, 8, 6, 96), (h['hold'], h['swing'], h['slot'], h['volume'], h['tempo'])); two.press(SOUND); two.press(0); two.run(150); check('   and its sounds play', look(two)['sounding'] == 1); two.release(0); two.release(SOUND); check('   stack', two.min_sp > 0x20008000 - 2300, 0x20008000 - two.min_sp); r = two.report(); check('   on time', r[7].startswith('LATE 0'), r[7:10])
    n = len(two.flash.log); two.press(WRITE); two.press(SOUND); two.tap(RECORD); two.release(WRITE, SOUND); two.run(900); h = look(two); shot(two, 'waiting'); j = Index(two.flash.d); was = h['copy_slice'], h['hold']; two.tap(5); two.run(100); h = look(two); shot(two, 'stopped'); check('asked for by mistake: a key stops it', was == (0, 9) and h['copy_slice'] == 8 and Index(two.flash.d).x == j.x and same_music(j, o), (was, h['copy_slice'])); two.tap(5); two.run(300); check('   and another goes back', look(two)['hold'] == 0)
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
