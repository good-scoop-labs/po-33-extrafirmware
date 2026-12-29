#!/usr/bin/env python3
"""Reads a copy of a PO-33's sample memory chip: what's on it, and its sounds as
WAV files. LAYOUT.md has the format.

  python3 po33chip.py chip.bin            what's there, and whether it all adds up
  python3 po33chip.py chip.bin folder     and save the sounds in a new folder"""
import collections, os, struct, sys

BLOCK, BLOCKS, NONE = 4096, 256, 0xff
RATE = 23438  # really 23437.5
SCALE = [7, 8, 10, 11, 0, 2, 3, 5, -5, -4, -2, -1, -12, -10, -9, -7]  # semitones, melodic keys 1-16

Sound = collections.namedtuple('Sound', 'start end first')


class Index:
    """One of the copies of the index, in blocks 242 to 254; the higher count is current."""

    def __init__(self, block):
        assert block[:4] == b'!oiM', 'not an index block'
        self.count = struct.unpack('<I', block[4:8])[0]
        self.state = block[0x008:0x108]
        self.next = block[0x108:0x208]
        self.sounds = []
        for i in range(136):
            v = int.from_bytes(block[0x208 + 6 * i:0x20e + 6 * i], 'little')
            self.sounds.append(Sound(v & 0xfffff, v >> 20 & 0xfffff, v >> 40))
        self.unknown, self.tempo = block[0x538], block[0x539]
        self.effects = [[block[0x53a + 8 * p + s // 2] >> (0 if s & 1 else 4) & 15 for s in range(16)] for p in range(16)]
        self.pattern_blocks = list(block[0x5ba:0x5be])
        self.rest = block[0x5be:0x654]

    def chain(self, first):
        out = []
        while first != NONE:
            assert first not in out, 'a loop in the block list'
            out.append(first)
            first = self.next[first]
        return out


class Chip:
    def __init__(self, data):
        assert len(data) == BLOCK * BLOCKS, 'a copy is 1048576 bytes'
        self.data = data
        copies = []
        for b in range(242, 255):
            try:
                copies.append((Index(self.block(b)), b))
            except AssertionError:
                pass
        assert copies, 'no index found'
        self.copies = sorted(copies, key=lambda c: c[0].count)
        self.index, self.index_block = self.copies[-1]

    def block(self, b):
        return self.data[b * BLOCK:(b + 1) * BLOCK]

    def pool(self, first):
        return b''.join(self.block(b) for b in self.index.chain(first))

    def pattern(self, p):
        """16 steps of 16 (parameter word, note byte)."""
        words = b''.join(self.block(b) for b in self.index.pattern_blocks[:3])[768 * p:768 * (p + 1)]
        notes = self.block(self.index.pattern_blocks[3])[256 * p:256 * (p + 1)]
        return [[(int.from_bytes(words[48 * s + 3 * n:48 * s + 3 * n + 3], 'little'), notes[16 * s + n]) for n in range(16)]
                for s in range(16)]


def pcm(codes):
    """Signed 8-bit mu-law, as in PO-33 backups"""
    out = []
    for c in codes:
        q = c - 256 if c > 127 else c
        m = -q - 1 if q < 0 else q
        v = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132
        out.append(-v if q < 0 else v)
    return out


def wav(path, codes):
    body = struct.pack('<%dh' % len(codes), *pcm(codes))
    with open(path, 'xb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + len(body)) + b'WAVEfmt ' +
                struct.pack('<IHHIIHH', 16, 1, 1, RATE, 2 * RATE, 2, 16) + b'data' + struct.pack('<I', len(body)) + body)


def main():
    chip = Chip(open(sys.argv[1], 'rb').read())
    ix = chip.index
    print('index: block %d, written %d times; tempo %d' % (chip.index_block, ix.count, ix.tempo))
    owners = {}
    for i, s in enumerate(ix.sounds):
        if s.first != NONE:
            owners.setdefault(s.first, i)
    name = lambda i: 'slot %d' % (i + 1) if i < 8 else 'slot %d slice %d' % ((i - 8) // 16 + 9, (i - 8) % 16 + 1)
    used = {255, *ix.pattern_blocks} | {b for i, b in chip.copies} | {b for i, _ in chip.copies for b in i.pattern_blocks}
    for first, i in owners.items():
        chain = ix.chain(first)
        assert not used & set(chain), 'two sounds share a block'
        used |= set(chain)
        ends = [s.end for s in ix.sounds if s.first == first]
        pool = chip.pool(first)
        print('recording at block %3d: %3d blocks, %6d samples, %5.2f s; furthest end %6d (%d spare); peak %d; first used by %s' % (
            first, len(chain), len(pool), len(pool) / 23437.5, max(ends), len(pool) - max(ends), max(map(abs, pcm(pool[:max(ends) + 1]))), name(i)))
    for slot in range(16):
        r = ix.sounds[slot:slot + 1] if slot < 8 else ix.sounds[8 + 16 * (slot - 8):24 + 16 * (slot - 8)]
        live = [s for s in r if s.first != NONE]
        if live:
            print('slot %2d: %s' % (slot + 1, ', '.join('%d-%d@%d' % s for s in live)))
    stray = [b for b in range(BLOCKS) if b not in used and any(x != 255 for x in chip.block(b))]
    blank = [b for b in used if all(x == 255 for x in chip.block(b))]
    print('blocks with data that nothing refers to: %s; blocks in use but blank: %s; %d in use' % (stray or 'none', blank or 'none', len(used)))
    for p in range(16):
        notes = [(s + 1, n + 1, w, c) for s, row in enumerate(chip.pattern(p)) for n, (w, c) in enumerate(row) if c]
        locks = sum(1 for row in chip.pattern(p) for w, c in row if w and not c)
        if notes or locks or any(e != 15 for e in ix.effects[p]):
            print('pattern %2d: %d notes, %d steps with only settings, effects %s' % (p + 1, len(notes), locks, ''.join('%X' % e for e in ix.effects[p])))
            for n in sorted({x[1] for x in notes}):
                print('    slot %2d: ' % n + ' '.join('%d:%02X/%06X' % (s, c, w) for s, m, w, c in notes if m == n))
    print('rest of the index:', ix.rest.hex(' ', 8))
    if len(sys.argv) > 2:
        out = sys.argv[2]
        os.makedirs(out)
        for i, s in enumerate(ix.sounds):
            if s.first == NONE or s.end <= s.start:
                continue
            path = 'slot %02d.wav' % (i + 1) if i < 8 else 'slot %02d slice %02d.wav' % ((i - 8) // 16 + 9, (i - 8) % 16 + 1)
            wav(os.path.join(out, path), chip.pool(s.first)[s.start:s.end + 1])
        for first, i in owners.items():
            if i >= 8:
                wav(os.path.join(out, 'slot %02d whole recording.wav' % ((i - 8) // 16 + 9)), chip.pool(first)[:max(s.end for s in ix.sounds if s.first == first) + 1])
        print('saved', len(os.listdir(out)), 'files')


if __name__ == '__main__':
    main()
