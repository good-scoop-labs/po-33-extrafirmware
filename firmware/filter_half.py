#!/usr/bin/env python3
"""Prints the filter that recorder.c halves the rate with: every other weight, from the middle out, in 1/32768ths."""
import numpy as np, scipy.signal as sig
h = sig.firwin(31, .5, window=('kaiser', 6.5)); w = np.round(h[16::2] * 32768).astype(int); print(list(w), 'sum', 2 * w.sum() + 16384)
f, r = sig.freqz(np.concatenate([[0 if i % 2 else 0 for i in range(0)], h]), worN=4096, fs=46875)
for x in (8000, 9000, 10000, 13500, 14500): print(x, round(20 * np.log10(abs(r[np.argmin(abs(f - x))])), 1), 'dB')
