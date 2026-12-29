"""Made-up loops whose tempo's known, for test_glass.py, as stock stores sounds"""
import numpy as np
SR = 23437.5; R = np.random.default_rng(5)
def codes(x):
    x = np.clip(x * 32767, -32635, 32635).astype(int); s = x < 0; m = np.abs(x) + 132; e = np.floor(np.log2(m)).astype(int) - 7; q = e << 4 | (m >> (e + 3)) & 15
    return np.where(s, -q - 1, q).astype(np.int8).tobytes()
env = lambda n, d: np.exp(-np.arange(n) / SR / d)
def kick(): n = int(.25 * SR); t = np.arange(n) / SR; return np.sin(2 * np.pi * (50 * t + 8 * (1 - np.exp(-t * 30)))) * env(n, .08)
def snare(): n = int(.2 * SR); return R.normal(0, .35, n) * env(n, .05)
def hat(): n = int(.05 * SR); return np.diff(R.normal(0, .3, n), prepend=0) * env(n, .015)
KINDS = dict(boom=('k......k..k.....', '....s.......s...', 'h.h.h.h.h.h.h.h.'), house=('k...k...k...k...', '....s.......s...', 'h.hhh.hhh.hhh.hh'))
def make(name, bpm, bars):
    st = 15 / bpm * SR; n = int(round(bars * 16 * st)); x = np.zeros(n + 9000)
    for i in range(bars * 16):
        for row, hit in zip(KINDS[name], (kick, snare, hat)):
            if row[i % 16] != '.': y = hit(); at = int(i * st); x[at:at + len(y)] += y[:len(x) - at]
    return x[:n] / np.abs(x).max() * .9
def one_hit(): x = np.zeros(50000); y = kick(); x[:len(y)] = y; return x * .9
def on_chip(rom, slot, x):
    """In place of that sound: a new recording, in blocks that nothing has"""
    d = bytearray(rom); i = max((b for b in range(242, 255) if d[b*4096:b*4096+4] == b'!oiM'), key=lambda b: d[b*4096+4]) * 4096; c = codes(x); n = (len(c) + 4095) // 4096
    free = [b for b in range(256) if b < 190 and d[i+8+b] == 0xff and d[i+0x108+b] == 0xff and d[b*4096:b*4096+4096] == b'\xff' * 4096][:n]; assert len(free) == n, (len(free), n)
    for k, b in enumerate(free): d[b*4096:b*4096+4096] = c[4096*k:4096*k+4096].ljust(4096, b'\xff'); d[i+8+b] = 0xfe; d[i+0x108+b] = free[k+1] if k + 1 < n else 0xff
    if slot <= 8: d[i+0x208+6*(slot-1):i+0x20e+6*(slot-1)] = (0 | (len(c) - 1) << 20 | free[0] << 40).to_bytes(6, 'little')
    else:
        for s in range(16): q = i + 0x208 + 6 * (8 + 16 * (slot - 9) + s); d[q:q+6] = (len(c) * s // 16 | (len(c) * (s + 1) // 16 - 1) << 20 | free[0] << 40).to_bytes(6, 'little')
    return bytes(d)
