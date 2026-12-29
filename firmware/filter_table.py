#!/usr/bin/env python3
"""Writes filter_table.h: tan(pi f / 46875) for each filter setting, in 1/2^28ths, and the damping (1/Q)
for each resonance, in 1/2^16ths.

Measured on a stock PO-33 (libpo's PO33_CONTROLS.md), at resonance 0: these fit all 18 published
levels within 0.04dB.
    16: low-pass, 1009.5Hz, Q 1.5     32: high-pass, 58.5Hz, Q 1.5     47: high-pass, 846.6Hz, Q 1.5
The rest is a guess: 0.2568 octaves a step, as from 32 to 47; faster below 16, since 1 was measured to
be nearly shut; and a Q of 12 at full resonance. 63 is off."""
import math
def hz(q):
    if q >= 32: return 58.5 * 2 ** (0.2568 * (q - 32))
    return 1009.5 * 2 ** ((0.2568 if q > 16 else 0.355) * (q - 16))
if __name__ == '__main__':
    g = [round(math.tan(math.pi * hz(q) / 46875) * 2 ** 28) for q in range(63)]
    k = [round(2 ** 16 / (1.5 * 8 ** (r / 63))) for r in range(64)]
    row = lambda v: ''.join(('\n  ' if i % 8 == 0 else ' ') + '%d,' % x for i, x in enumerate(v))
    open('filter_table.h', 'w').write('/* Written by filter_table.py */\nstatic const uint32_t filter_g[63] = {%s\n};\nstatic const uint32_t filter_damping[64] = {%s\n};\n' % (row(g), row(k)))
