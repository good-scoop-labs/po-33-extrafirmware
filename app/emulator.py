"""The PO-33 for test_app.py: sampler.bin on an emulated Cortex-M3, as ../firmware/emulate.py has it (which checks
the sound, against a real copy of a memory chip), and a made-up memory chip so that none is needed."""
import struct, sys, os, zlib
import numpy as np
import screen_model
from unicorn import *
from unicorn.arm_const import *
FIRMWARE = os.path.dirname(os.path.abspath(__file__)) + '/../firmware/sampler'
BIN = bytearray(open(FIRMWARE + '.bin', 'rb').read())
GPIO, U0, U1, T1, DMA, CMU, ADC = 0x40006000, 0x4000C000, 0x4000C400, 0x40010400, 0x400C2000, 0x400C8000, 0x40002000
PA, PB, PC, PD, PE, PF = range(6)
ROWS = [(PC,0),(PA,5),(PB,3),(PB,15)]; COLS = [(PB,1),(PA,6),(PA,3),(PA,1)]
KEYS = [(PC,2),(PD,15),(PE,0),(PC,7),(PC,3),(PB,11),(PD,8),(PC,10),(PC,4),(PD,13),(PB,10),(PC,8),(PC,5),(PB,12),(PB,9),(PC,6),
        (PC,1),(PD,14),(PE,1),(PC,12),(PC,11),(PC,9),(PE,3)]
SOUND, PATTERN, BPM, RECORD, FX, PLAY, WRITE = 16, 17, 18, 19, 20, 21, 22
IMAGE = bytes(BIN)  # as it was built
TRAP = 0x0F000000
WFI = [i for i in range(0, len(BIN), 2) if BIN[i:i+2] == b'\x30\xbf']
for i in WFI: BIN[i:i+2] = b'\x00\xbf'
def apply_write(d, op, addr, data):
    if op == 0x20: a = addr & ~4095; d[a:a+4096] = b'\xff' * 4096
    else:
        a = addr & ~255
        for i, v in enumerate(data): d[a + ((addr + i) & 255)] &= v
class Flash:
    def __init__(s, data): s.d = bytearray(data); s.limit = 99; s.clock = lambda: 0; s.until = 0; s.enabled = False; s.protected = True; s.log = []; s.bad = set(); s.ops = {}; s.sel = 0; s.n = 0; s.count = 0
    def select(s, on):
        if s.sel and not on and s.n: s.end()
        s.sel = on; s.n = 0
    def end(s):
        busy = s.clock() < s.until
        if s.op == 0x06: s.enabled = not busy
        elif s.op == 0x98 and s.enabled: s.protected = False; s.enabled = False
        elif s.op in (0x20, 0x02):
            if busy or not s.enabled or s.n < 4: s.bad.add('a write it would ignore')
            elif not s.protected:
                s.log.append((s.op, s.addr, bytes(s.data))); apply_write(s.d, *s.log[-1]); s.until = s.clock() + 48000 * (22 if s.op == 0x20 else 1.2)
            s.enabled = False
    def byte(s, v, mhz):
        if not s.sel: return 0xff
        n = s.n; s.n += 1
        if n == 0: s.op = v; s.ops[v] = s.ops.get(v, 0) + 1; s.addr = 0; s.data = bytearray(); return 0xff
        out = 0xff
        if s.op == 0x9f: out = (0xbf, 0x26, 0x58)[(n - 1) % 3]
        if s.op == 3:
            if n < 4: s.addr = s.addr << 8 | v
            else: out = s.d[(s.addr + n - 4) % len(s.d)]
            if s.clock() < s.until: s.bad.add('read while it was busy'); out = 0x55
        if s.op == 5: out = (s.clock() < s.until) * 0x81 | s.enabled * 2
        if s.op in (0x20, 0x02):
            if n == 1: s.data = bytearray()
            if n < 4: s.addr = s.addr << 8 | v
            else: s.data.append(v)
        return out
class Codec:
    def __init__(s, there=True): s.there = there; s.regs = {1: 0xe3}; s.log = []; s.state = None; s.hold = 1; s.first = True; s.pd = (1, 1)
    def lines(s, c, d):
        pc, pd = s.pd; s.pd = (c, d)
        if not s.there: return
        if pc and c and pd and not d: s.state = 'addr'; s.n = 0; s.sh = 0; s.hold = 1; return
        if pc and c and d and not pd: s.state = None; s.hold = 1; return
        if s.state is None: return
        if c and not pc:
            if s.n < 8 and s.state != 'read': s.sh = s.sh << 1 | d
            s.n += 1
        if pc and not c:
            if s.n == 8:
                if s.state == 'read': s.hold = 1; return
                v = s.sh & 255; ok = True
                if s.state == 'addr': ok = v >> 1 == 0x4a and not s.first; s.first = False; s.next = 'read' if v & 1 else 'reg'
                elif s.state == 'reg': s.reg = v & 127; s.next = 'data'
                elif s.state == 'data': s.regs[s.reg] = v; s.log.append((s.reg, v)); s.reg += 1; s.next = 'data'
                if ok: s.hold = 0
                else: s.state = None
            elif s.n == 9: s.n = 0; s.sh = 0; s.hold = 1; s.state = s.next if s.state != 'read' else None
            if s.state == 'read' and s.n < 8: s.hold = s.regs.get(s.reg, 0) >> (7 - s.n) & 1
class PO:
    CODEC, SCREEN = Codec, screen_model.Screen
    def __init__(s, rom, codec=None):
        s.flash = Flash(rom); s.codec = codec or Codec()
        s.flash.clock = lambda: s.now; s.now = 0; s.line_in = 0; s.chatter = 0; s.borrowed = 1 << 60; s.dout = [0]*6; s.down = set(); s.jack = 0; s.bad = {}; s.out = []; s.R = {}
        s.screen = screen_model.Screen(s); s.t1 = None; s.t1if = 0; s.dma = 0; s.dmaif = 0; s.alt = 0; s.pos = s.rpos = 0; s.right = 1; s.hears = lambda out: (0, 0); s.next_frame = 0; s.pend = False; s.stack = []
        s.tx = []; s.rx = []; s.line_free = 0; s.wfi = False; s.knobs = [2000, 2000]; s.min_sp = 0x20008000
        uc = s.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(0, 0x40000); uc.mem_write(0, bytes(BIN)); uc.mem_map(0x20000000, 0x8000); uc.mem_write(0x20000000, b'\xa5' * 0x8000)
        uc.mem_map(0x40000000, 0x100000); uc.mem_map(0xE0000000, 0x100000); uc.mem_map(TRAP, 0x1000); uc.mem_write(TRAP, b'\x00\xbf' * 2048)
        for b, e in ((0x40000000, 0x400FFFFF), (0xE0000000, 0xE00FFFFF)):
            uc.hook_add(UC_HOOK_MEM_READ, s.rd, begin=b, end=e); uc.hook_add(UC_HOOK_MEM_WRITE, s.wr, begin=b, end=e)
        uc.hook_add(UC_HOOK_MEM_WRITE, lambda *a: s.problem('wrote to its own flash'), begin=0, end=0x3FFFF)
        uc.hook_add(UC_HOOK_CODE, s.trap, begin=TRAP, end=TRAP + 16)
        for w in WFI: uc.hook_add(UC_HOOK_CODE, s.sleep, begin=w, end=w)
        sp, pc = struct.unpack('<II', BIN[:8]); uc.reg_write(UC_ARM_REG_SP, sp); s.pc = pc
    def problem(s, what): s.bad[what] = s.bad.get(what, 0) + 1
    def trap(s, uc, *_): s.returned = True; uc.emu_stop()
    def sleep(s, uc, *_): s.wfi = True; uc.emu_stop()
    def pins(s, port, new):
        old = s.dout[port]; s.dout[port] = new; ch = old ^ new
        if port == PE and ch & 1 << 13: s.flash.select(not new >> 13 & 1)
        if port == PD and ch & 0xC0: s.codec.lines(new >> 7 & 1, new >> 6 & 1)
    def rd(s, uc, typ, a, size, val, _):
        s.now += 6; v = s.R.get(a, 0)
        if a == 0xE0001004: v = s.now
        elif GPIO <= a < GPIO + 6*0x24 and (a - GPIO) % 0x24 == 0x1C:
            p = (a - GPIO) // 0x24; v = s.dout[p] | sum(1 << n for q, n in KEYS if q == p)
            if not s.dout[PC] >> 14 & 1:
                for k in s.down:
                    if KEYS[k][0] == p: v &= ~(1 << KEYS[k][1])
            if p == PD and not s.codec.hold: v &= ~0x40
            if p == PC: v = v & 0x7fff | s.jack << 15
            if p == PF: v = (s.line_in if s.R.get(GPIO + 0x24 * PF + 4) else 1) << 1 if not s.chatter else 2 * (hash((s.now, 'bit')) >> 7 & 1)
        elif a == U0 + 0x10:
            while s.tx and s.tx[0][0] <= s.now: s.rx.append(s.tx.pop(0)[1])
            if len(s.rx) > 2: s.problem('lost a byte from the memory chip'); del s.rx[2:]
            v = (len(s.tx) < 2) << 6 | bool(s.rx) << 7
        elif a in (U0 + 0x18, U0 + 0x1C): v = s.rx.pop(0) if s.rx else s.problem('read a byte that was not there') or 0
        elif a == U1 + 0x10: v = 0x80 | s.right << 11
        elif a == U1 + 0x18: s.right ^= 1
        elif a == T1 + 0x10: v = s.t1if
        elif a == DMA + 0x028: v = s.dma
        elif a == CMU + 0x2C: v = s.screen.read(a, 0xffffffff)
        elif a >> 12 in (0x40080, 0x4008A): v = s.screen.read(a, v)
        elif a == ADC + 0x08: v = 1 << 16
        elif a == ADC + 0x24: v = {4: s.knobs[1], 5: s.knobs[0]}.get(s.R.get(ADC + 0x0C, 0) >> 8 & 15, 2523)
        elif a == DMA + 0x030: v = s.alt
        elif a == DMA + 0x1000: v = s.dmaif
        uc.mem_write(a, struct.pack('<I', int(v) & 0xffffffff))
    def wr(s, uc, typ, a, size, val, _):
        s.now += 4; val &= 0xffffffff
        if GPIO <= a < GPIO + 6*0x24:
            p, r = divmod(a - GPIO, 0x24)
            if p == PF:  # the line-in jack's switch is on one: it may be an input, with interrupts off, for a moment
                if r != 4 or val not in (0, 0x10) or (val and not uc.reg_read(UC_ARM_REG_PRIMASK) & 1) or (not val and s.now - s.borrowed > 480): s.problem('kept the debug pins')
                s.borrowed = s.now if val else 1 << 60
            if r == 0x10: s.pins(p, s.dout[p] | val)
            elif r == 0x14: s.pins(p, s.dout[p] & ~val)
            elif r == 0x0C: s.pins(p, val)
            else: s.R[a] = val
            if r in (4, 8, 0xC, 0x10, 0x14): s.screen.write(a, val)
            return
        s.R[a] = s.R.get(a, 0) | val if a == 0xE000E100 else val
        if a >> 12 in (0x400C8, 0x4008A): s.screen.write(a, val)
        if a == U0 + 0x34:
            div = s.R[U0 + 0x14] // 256; mhz = 48 / (2 * (div + 1)); start = max(s.now, s.line_free); s.line_free = start + 48 / mhz * 8
            s.tx.append((s.line_free, s.flash.byte(val & 255, mhz)))
            if len(s.tx) > 2: s.problem('overfilled the transmitter')
        elif a == T1 + 0x04 and val & 1: s.t1 = s.now
        elif a == T1 + 0x18: s.t1if &= ~val
        elif a == DMA + 0x028:
            s.dma |= val
            if val & 1: s.pos = 0; s.next_frame = s.now + 1024; s.right = 1
            if val & 2: s.rpos = 0; s.problem('left and right will be swapped') if s.right else None
        elif a == DMA + 0x02C: s.dma &= ~val
        elif a == DMA + 0x030: s.alt |= val
        elif a == DMA + 0x034: s.alt &= ~val
        elif a == DMA + 0x1008: s.dmaif &= ~val
        elif a == 0xE000ED04 and val & 1 << 28: s.pend = True
        elif a >> 12 == 0x400C0 : s.problem('touched the flash controller at %x' % a) if a != 0x400C0004 else None
    def devices(s):
        if s.t1 is not None:
            top = s.R[T1 + 0x1C] + 1
            while s.now - s.t1 >= top: s.t1 += top; s.t1if |= 1; s.cc = [0, 0]
            for i, at in enumerate((16*48, 42*48)):
                if s.now - s.t1 >= at and not getattr(s, 'cc', [1, 1])[i]: s.cc[i] = 1; s.t1if |= 16 << i
        while s.dma & 1 and s.now >= s.next_frame:
            base = s.R[DMA + 0x008] + (256 if s.alt & 1 else 0); src, dst, ctl = struct.unpack('<III', s.uc.mem_read(base, 12))
            if ctl & 7 != 3 or dst != U1 + 0x3C or ctl >> 4 & 0x3ff != 127: s.problem('a bad DMA descriptor'); s.dma = 0; break
            s.out.append(struct.unpack('<hh', s.uc.mem_read(src - 254 + s.pos * 4, 4))); s.pos += 1; s.next_frame += 1024
            if s.pos == 64:
                s.pos = 0; s.uc.mem_write(base + 8, struct.pack('<I', ctl & ~0x3ff7)); s.alt ^= 1; s.dmaif |= 1
                if struct.unpack('<I', s.uc.mem_read(s.R[DMA + 0x008] + (256 if s.alt & 1 else 0) + 8, 4))[0] & 7 == 0: s.dma &= ~1
            if s.dma & 2: s.listen(s.hears(s.out[-1]))
    def listen(s, frame):
        """A frame arriving, through DMA channel 1"""
        base = s.R[DMA + 0x008] + 16 + (256 if s.alt & 2 else 0); src, dst, ctl = struct.unpack('<III', s.uc.mem_read(base, 12))
        if ctl & 7 != 3 or src != U1 + 0x24 or ctl >> 4 & 0x3ff != 127: s.problem('a bad DMA descriptor for input'); s.dma &= ~2; return
        s.uc.mem_write(dst - 254 + s.rpos * 4, struct.pack('<hh', *(max(-32768, min(32767, int(v))) for v in frame))); s.rpos += 1
        if s.rpos == 64: s.rpos = 0; s.uc.mem_write(base + 8, struct.pack('<I', ctl & ~0x3ff7)); s.alt ^= 2; s.dmaif |= 2
    def next_event(s):
        t = []
        if s.t1 is not None: t += [s.t1 + x for i, x in enumerate((768, 2016)) if not getattr(s, 'cc', [1, 1])[i]] + [s.t1 + 12000]
        if s.dma & 1: t.append(s.next_frame + 1024 * (63 - s.pos))
        return min(t)
    REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R12, UC_ARM_REG_LR]
    def interrupts(s):
        uc = s.uc; en = s.R.get(0xE000E100, 0)
        want = [(0, 16 + 0, bool(s.dmaif & s.R.get(DMA + 0x100C, 0)) and en & 1), (1, 16 + 12, bool(s.t1if & s.R.get(T1 + 0x0C, 0)) and en >> 12 & 1), (2, 14, s.pend)]
        for pri, vec, on in want:
            if on and not (s.stack and s.stack[-1][0] <= pri):
                if uc.reg_read(UC_ARM_REG_PRIMASK) & 1: return
                x = uc.reg_read(UC_ARM_REG_XPSR)
                if x & 0x0600FC00: return
                if vec == 14: s.pend = False
                sp = uc.reg_read(UC_ARM_REG_SP); s.stack.append((pri, [uc.reg_read(r) for r in s.REGS], s.pc, x, sp, s.now))
                uc.reg_write(UC_ARM_REG_SP, (sp - 32) & ~7); uc.reg_write(UC_ARM_REG_LR, TRAP | 1); s.min_sp = min(s.min_sp, sp - 32)
                s.pc = struct.unpack('<I', BIN[vec*4:vec*4+4])[0] & ~1; s.now += 12; return
    def run(s, ms):
        end = s.now + ms * 48000; uc = s.uc
        while s.now < end:
            s.devices(); s.interrupts(); s.returned = s.wfi = False; n = 60
            uc.emu_start(s.pc | 1, 0xFFFFFFFE, count=n); s.pc = uc.reg_read(UC_ARM_REG_PC) & ~1
            s.now += n * 1.25; s.min_sp = min(s.min_sp, uc.reg_read(UC_ARM_REG_SP))
            if s.returned:
                pri, regs, s.pc, x, sp, t = s.stack.pop()
                for r, v in zip(s.REGS, regs): uc.reg_write(r, v)
                uc.reg_write(UC_ARM_REG_SP, sp); uc.reg_write(UC_ARM_REG_XPSR, x)
            elif s.wfi:
                s.pc += 2; t = s.next_event()
                if t > s.now: s.now = t
    def press(s, *keys): s.down |= set(keys); s.run(16)  # half as long as the quickest finger. The keys can wait 9 ms to be looked at
    def release(s, *keys): s.down -= set(keys); s.run(40)
    def tap(s, k): s.press(k); s.release(k)
    def report(s):
        addr, size = struct.unpack('<II', BIN[0x100+108:0x100+116]); r = bytes(s.uc.mem_read(addr, size))
        assert struct.unpack('<II', r[:8]) == (0x314b4f50, size) and zlib.crc32(r[12:]) == struct.unpack('<I', r[8:12])[0], 'the report fails its check'
        return [r[272+24*i:296+24*i].split(b'\0')[0].decode() for i in range(16)]

if not os.environ.get('SLOW'):
    import fast; PO = fast.quick(PO, IMAGE, lambda rom: Flash(rom))

def encode(x):
    """Signed 8-bit mu-law"""
    x = np.asarray(x).astype(int); out = np.zeros(len(x), np.uint8)
    for i, v in enumerate(x.tolist()):
        m = min(abs(v), 32124) + 132; e = max(0, m.bit_length() - 8); c = e << 4 | (m >> (e + 3) & 15); out[i] = (-c - 1 if v < 0 else c) & 255
    return out
def make_chip():
    """A made-up memory chip in stock's layout: slots 1-5, drums on 9 (one recording, 16 slices), three patterns"""
    d = bytearray(b'\xff' * (1 << 20)); t = np.arange(24000) / 23437.5; rng = np.random.default_rng(3); sounds = [(0xfffff, 0xfffff, 255)] * 136; nxt = [255] * 256; state = [0xff] * 256; b = 0
    def put(x):
        nonlocal b
        c = encode(x); n = -(-len(c) // 4096); first = b
        d[b*4096:b*4096 + len(c)] = c.tobytes()
        for i in range(n): state[b] = 0xfe; nxt[b] = b + 1 if i < n - 1 else 255; b += 1
        return first, len(c)
    for s, (hz, dec) in enumerate(((220, 3), (110, 5), (330, 2), (440, 8), (165, 1))):
        x = 20000 * np.exp(-dec * t) * np.sin(2*np.pi*hz*t) * (0.6 + 0.4*np.sin(2*np.pi*5*t)); f, n = put(x[:20000 + 700*s]); sounds[s] = (0, n - 1, f)
    x = np.concatenate([25000 * np.exp(-np.arange(1500 + 90*i) / (150 + 60*(i % 4))) * (rng.uniform(-1, 1, 1500 + 90*i) if i % 2 else np.sin(np.arange(1500 + 90*i) * .02 * (1 + i % 3))) for i in range(16)]); f, n = put(x); at = 0
    for i in range(16): sounds[8 + i] = (at, at + 1499 + 90*i, f); at += 1500 + 90*i
    blocks = [200, 201, 202, 203]; settings = bytearray(16384 - 4096); notes = bytearray(4096)
    def step(p, st, slot, note, pitch=13, vol=32, fil=63, res=32):
        w = pitch | vol << 6 | fil << 12 | res << 18; settings[768*p + 48*st + 3*slot:768*p + 48*st + 3*slot + 3] = w.to_bytes(3, 'little'); notes[256*p + 16*st + slot] = note
    for p in (0, 1, 4):
        for st in (0, 4, 8, 12): step(p, st, 8, 0x10 | st // 4)
        for st in (2, 6, 10, 14, 15): step(p, st, 8, 0x25)
        for st, k in ((0, 4), (3, 6), (6, 0), (10, 4), (12, 13)): step(p, st, 0, 0x30 | k)
        step(p, 0, 4, 0xf4, 13, 28, 20, 40)
    d[200*4096:203*4096] = settings; d[203*4096:204*4096] = notes
    for x in blocks: state[x] = 0xfe
    for x in range(242, 255): state[x] = 0xfd
    state[250] = 0xfc; ix = bytearray(b'\xff' * 4096); ix[0:8] = b'!oiM' + struct.pack('<I', 7); ix[8:0x108] = bytes(state); ix[0x108:0x208] = bytes(nxt)
    for i, (a, e, f) in enumerate(sounds): ix[0x208 + 6*i:0x20e + 6*i] = (a | e << 20 | f << 40).to_bytes(6, 'little')
    ix[0x538] = 0; ix[0x539] = 96; ix[0x5ba:0x5be] = bytes(blocks); ix[0x5be:0x5c1] = bytes([0, 1, 4]); ix[0x63e] = 3
    d[250*4096:251*4096] = ix; return bytes(d)
FIELDS = 'before magic slot key pattern step playing editing hold turned tempo swing volume trouble chain_at chain_length page saved notes same sounding filled used volts head pitch loudness filter resonance length held_step held_note from_ to wave_id wave_ready effect message start effects copy_to copy_slice level peak input setup left so_far gate back held_sized held_length muted sample_tempo clock fine info scale ways chops muting after'.split()
def head(raw):
    """All 88 bytes of it, or what there was of it before 0.17"""
    return dict(zip(FIELDS, struct.unpack('<II 16B 5H 2B 4B I 6B 2B I H 2B 4B 2H 4B 3H b 5B I', raw[:88].ljust(88, b'\0'))))
