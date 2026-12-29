#!/usr/bin/env python3
"""Runs sampler.bin itself on an emulated Cortex-M3, with models of the PO-33's timers, DMA, audio
chip, keys, lights and memory chip, and checks what comes out against the sounds in a real copy of a
memory chip. pip install unicorn pyelftools numpy

  python3 emulate.py chip.bin [folder for WAVs]"""
import struct, sys, os, zlib, wave
import numpy as np
from unicorn import *
from unicorn.arm_const import *
from elftools.elf.elffile import ELFFile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE + '/../chip', HERE + '/../app']
import po33chip, screen_model
FIRMWARE = os.environ.get('FIRMWARE', HERE + '/sampler')  # another of ours can be run instead
BIN = bytearray(open(FIRMWARE + '.bin', 'rb').read())
SYM = {s.name: s['st_value'] & ~1 for s in ELFFile(open(FIRMWARE + '.elf', 'rb')).get_section_by_name('.symtab').iter_symbols()}
ROM = open(sys.argv[1], 'rb').read()
GPIO, U0, U1, T1, DMA, CMU, ADC = 0x40006000, 0x4000C000, 0x4000C400, 0x40010400, 0x400C2000, 0x400C8000, 0x40002000
PA, PB, PC, PD, PE, PF = range(6)
ROWS = [(PC,0),(PA,5),(PB,3),(PB,15)]; COLS = [(PB,1),(PA,6),(PA,3),(PA,1)]
KEYS = [(PC,2),(PD,15),(PE,0),(PC,7),(PC,3),(PB,11),(PD,8),(PC,10),(PC,4),(PD,13),(PB,10),(PC,8),(PC,5),(PB,12),(PB,9),(PC,6),
        (PC,1),(PD,14),(PE,1),(PC,12),(PC,11),(PC,9),(PE,3)]
SOUND, PATTERN, BPM, PLAY = 16, 17, 18, 21
IMAGE = bytes(BIN)  # as it was built
TRAP = 0x0F000000
WFI = [i for i in range(0, len(BIN), 2) if BIN[i:i+2] == b'\x30\xbf']
for i in WFI: BIN[i:i+2] = b'\x00\xbf'

def apply_write(d, op, addr, data, part=None):
    """`part` of it, 0-1, if the power goes: bytes at random"""
    r = np.random.default_rng(addr + len(data)); keep = lambda n: np.ones(n, bool) if part is None else r.random(n) < part
    if op == 0x20: a = addr & ~4095; b = np.frombuffer(bytes(d[a:a+4096]), np.uint8).copy(); b[keep(4096)] = 255; d[a:a+4096] = b.tobytes()
    else:
        k = keep(len(data)); a = addr & ~255
        for i, v in enumerate(data):
            if k[i]: d[a + ((addr + i) & 255)] &= v

class Flash:
    """The SST26WF080B, byte by byte. Above `limit` MHz it misreads. `stuck` ones can't be unprotected."""
    def __init__(s, data, limit=99, stuck=False):
        s.d = bytearray(data) if data else None; s.limit = limit; s.stuck = stuck; s.clock = lambda: 0; s.until = 0; s.enabled = False; s.protected = True; s.log = []; s.bad = set(); s.ops = {}; s.sel = 0; s.n = 0; s.count = 0; s.awake = False
    def select(s, on):
        if s.sel and not on and s.d is not None and s.n: s.end()
        s.sel = on; s.n = 0
    def end(s):
        busy = s.clock() < s.until
        if s.op == 0x06: s.enabled = not busy
        elif s.op == 0x98 and s.enabled: s.protected = s.stuck; s.enabled = False
        elif s.op in (0x20, 0x02):
            if busy or not s.enabled or s.n < 4: s.bad.add('a write it would ignore')
            elif not s.protected:
                s.log.append((s.op, s.addr, bytes(s.data))); apply_write(s.d, *s.log[-1]); s.until = s.clock() + 48000 * (22 if s.op == 0x20 else 1.2)
            s.enabled = False
    def byte(s, v, mhz):
        if not s.sel or s.d is None: return 0xff
        n = s.n; s.n += 1
        if n == 0: s.op = v; s.ops[v] = s.ops.get(v, 0) + 1; s.addr = 0; return 0xff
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
        s.count += 1
        if mhz > s.limit and s.count % 97 == 0: out ^= 0x10
        return out

class Codec:
    """The audio chip's control lines, a clock edge at a time"""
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
                if s.state == 'addr':
                    ok = v >> 1 == 0x4a and not s.first; s.first = False; s.next = 'read' if v & 1 else 'reg'
                elif s.state == 'reg': s.reg = v & 127; s.next = 'data'
                elif s.state == 'data': s.regs[s.reg] = v; s.log.append((s.reg, v)); s.reg += 1; s.next = 'data'
                if ok: s.hold = 0
                else: s.state = None
            elif s.n == 9: s.n = 0; s.sh = 0; s.hold = 1; s.state = s.next if s.state != 'read' else None
            if s.state == 'read' and s.n < 8: s.hold = s.regs.get(s.reg, 0) >> (7 - s.n) & 1

class PO:
    CODEC, SCREEN = Codec, screen_model.Screen
    def __init__(s, flash=None, codec=None):
        s.flash = flash or Flash(ROM); s.codec = codec or Codec()
        s.flash.clock = lambda: s.now; s.now = 0; s.line_in = 0; s.chatter = 0; s.borrowed = 1 << 60; s.instructions = 0; s.dout = [0]*6; s.down = set(); s.jack = 0; s.bad = {}; s.out = []; s.R = {}
        s.screen = screen_model.Screen(s); s.t1 = None; s.t1if = 0; s.dma = 0; s.dmaif = 0; s.alt = 0; s.pos = s.rpos = 0; s.right = 1; s.hears = lambda out: (0, 0); s.next_frame = 0; s.pend = False; s.stack = []
        s.tx = []; s.rx = []; s.line_free = 0; s.lit = {}; s.longest = 0; s.on_time = {}; s.wfi = False; s.idle = 0; s.knobs = [2000, 2000]; s.min_sp = 0x20008000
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
        if port in (PA, PB, PC): s.lights()
    def lights(s):
        for r, (p, n) in enumerate(ROWS):
            for c, (q, m) in enumerate(COLS):
                on = s.dout[p] >> n & 1 and not s.dout[q] >> m & 1; k = r*4 + c
                if on and k not in s.lit: s.lit[k] = s.now
                if not on and k in s.lit:
                    t = (s.now - s.lit.pop(k)) / 48; s.longest = max(s.longest, t); s.on_time[k] = s.on_time.get(k, 0) + t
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
                if x & 0x0600FC00: return                        # in the middle of an IT block
                if vec == 14: s.pend = False
                sp = uc.reg_read(UC_ARM_REG_SP); s.stack.append((pri, [uc.reg_read(r) for r in s.REGS], s.pc, x, sp, s.now))
                uc.reg_write(UC_ARM_REG_SP, (sp - 32) & ~7); uc.reg_write(UC_ARM_REG_LR, TRAP | 1); s.min_sp = min(s.min_sp, sp - 32)
                s.pc = struct.unpack('<I', BIN[vec*4:vec*4+4])[0] & ~1; s.now += 12; return
    def run(s, ms):
        end = s.now + ms * 48000; uc = s.uc
        while s.now < end:
            s.devices(); s.interrupts(); s.returned = s.wfi = False; n = 60
            uc.emu_start(s.pc | 1, 0xFFFFFFFE, count=n); s.pc = uc.reg_read(UC_ARM_REG_PC) & ~1
            s.now += n * 1.25; s.instructions += n; s.min_sp = min(s.min_sp, uc.reg_read(UC_ARM_REG_SP))
            if s.returned:
                pri, regs, s.pc, x, sp, t = s.stack.pop()
                for r, v in zip(s.REGS, regs): uc.reg_write(r, v)
                uc.reg_write(UC_ARM_REG_SP, sp); uc.reg_write(UC_ARM_REG_XPSR, x)
            elif s.wfi:
                s.pc += 2; t = s.next_event()
                if t > s.now: s.idle += t - s.now; s.now = t
    def press(s, *keys): s.down |= set(keys); s.run(16)  # half as long as the quickest finger. The keys can wait 9 ms to be looked at
    def release(s, *keys): s.down -= set(keys); s.run(40)
    def tap(s, k): s.press(k); s.release(k)
    def stop(s): s.tap(PLAY); s.tap(PLAY)      # starts the patterns, which cuts everything else, and stops them
    def select(s, slot):
        s.press(SOUND); s.tap(slot - 1); s.release(SOUND)
        if not s.uc.mem_read(SYM['sequencer'], 1)[0]: s.stop()                     # it's played as it's chosen
    def report(s):
        addr, size = struct.unpack('<II', BIN[0x100+108:0x100+116]); r = bytes(s.uc.mem_read(addr, size))
        assert struct.unpack('<II', r[:8]) == (0x314b4f50, size) and zlib.crc32(r[12:]) == struct.unpack('<I', r[8:12])[0], 'the report fails its check'
        return [r[272+24*i:296+24*i].split(b'\0')[0].decode() for i in range(16)]
    def lit_during(s, ms):
        s.on_time = {}; s.run(ms); return {k + 1: round(v / ms, 1) for k, v in sorted(s.on_time.items())}  # us per ms

if not os.environ.get('SLOW'):
    import fast; PO = fast.quick(PO, IMAGE, lambda flash: flash or Flash(ROM))

chip = po33chip.Chip(ROM)
def step_for(semis): return round(2 ** (semis % 12 / 12) * 32768) * 2 ** (semis // 12 + 4) // 16
def expect(slot, key, frames=None):
    """What a slot and key should play, by the rules in voice.c, from the decoder's idea of the sound"""
    snd = chip.index.sounds[slot - 1 if slot < 9 else 8 + 16*(slot - 9) + key - 1]
    x = np.array(po33chip.pcm(chip.pool(snd.first)[snd.start:snd.end + 1]), dtype=np.int64); x = np.append(x, x[-1])
    semis = po33chip.SCALE[key - 1] if slot < 9 else 0
    step = step_for(semis); p = np.arange(int(((len(x) - 1) << 16) / step) + 2, dtype=np.int64) * step
    p = p[(p >> 16) < len(x) - 1]; i, f = p >> 16, p & 0xffff
    return x[i] + ((x[i+1] - x[i]) * (f >> 1) >> 15)
def compare(got, slot, key):
    """Where in the output the sound is, and whether it's exactly right"""
    want = expect(slot, key); nz = np.flatnonzero(got)
    if not len(nz): return 'silence'
    lead = np.flatnonzero(want)[0]; at = nz[0] - lead; n = min(len(want), len(got) - at)
    wrong = np.flatnonzero(got[at:at+n] != want[:n])
    return '%s: %d of %d samples%s' % ('exact' if not len(wrong) else 'DIFFERS at %d' % wrong[0], n, len(want), ', all of it' if n == len(want) else '')
def left(po, since): a = np.array(po.out[since:], dtype=np.int64); assert (a[:, 0] == a[:, 1]).all(), 'left and right differ'; return a[:, 0]
def save(name, x):
    if len(sys.argv) > 2:
        os.makedirs(sys.argv[2], exist_ok=True); w = wave.open('%s/%s.wav' % (sys.argv[2], name), 'wb'); w.setparams((1, 2, 46875, 0, 'NONE', '')); w.writeframes(np.asarray(x, dtype='<i2').tobytes()); w.close()
def health(po, what):
    print('   %s: problems %s; commands to the chip %s; longest a light was on %.0f us; stack used %d of %d' % (what, {**po.bad, **{b: 1 for b in po.flash.bad}} or 'none', {hex(k): v for k, v in po.flash.ops.items()}, po.longest, 0x20008000 - po.min_sp, 0x20008000 - SYM['__bss_end']))

if __name__ == '__main__':
    ok = []
    def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''))
    full = lambda r: r.startswith('exact') and r.endswith('all of it')

    print('1. starting up'); po = PO(); po.run(300); r = po.report()
    check('the report', r[0] == 'ALL WELL' and r[2] == 'MEMORY BF2658 AT 6MHZ', '; '.join(r[1:6]))
    a = len(po.out); po.press(SOUND); l = po.lit_during(20); po.release(SOUND)
    have = {i + 1 for i in range(16) if any(s.first != 255 for s in (chip.index.sounds[i:i+1] if i < 8 else chip.index.sounds[8+16*(i-8):24+16*(i-8)]))}
    check('holding sound lights the slots with sounds', set(l) == have, sorted(l))
    check('and nothing plays', not left(po, a).any())

    print('2. a whole recording at its own pitch, and an octave down')
    po.select(1)
    for key in (5, 13):
        n = len(expect(1, key)); a = len(po.out); po.tap(key - 1); po.run(n / 46.875 + 30); x = left(po, a); c = compare(x, 1, key); save('slot 1 key %d' % key, x)
        check('slot 1 key %d' % key, full(c), c); check('then silence', not x[-300:].any())

    print('3. drums: each slice'); po.select(9); x = []
    for key in range(1, 17):
        if chip.index.sounds[8 + key - 1].first == 255: continue
        n = len(expect(9, key)); a = len(po.out); po.tap(key - 1); po.run(max(0, n / 46.875 - 40) + 30); y = left(po, a); c = compare(y, 9, key); x.append(y); check('slot 9 key %d' % key, full(c), c)
    save('slot 9', np.concatenate(x))

    print('4. four voices at the highest pitch, 11 semitones up'); a = len(po.out)
    for s in (1, 2, 3, 5): po.uc.mem_write(SYM['slot'], struct.pack('<I', s - 1)); po.run(35); po.tap(3)  # chosen without a sound
    x = left(po, a); po.run(300); save('four voices', left(po, a)); sounding = [po.lit_during(5)]
    want = np.zeros(len(left(po, a)) + 400000, dtype=np.int64); x = left(po, a); best = None
    # each voice's start is found from the mix so far: a new voice changes it
    at = 0; good = True
    for s in (1, 2, 3, 5):
        w = expect(s, 4); d = np.flatnonzero(x != np.clip(want[:len(x)], -32768, 32767)); lead = np.flatnonzero(w)[0]; at = d[0] - lead; want[at:at+len(w)] += w
    d = np.flatnonzero(x != np.clip(want[:len(x)], -32768, 32767)); check('the mix is exactly the four added together', not len(d), '%d samples, %d at full scale' % (len(x), (abs(x) >= 32767).sum()))
    a = len(po.out); po.select(9); po.tap(0); check('a drum is refused while four melodic slots play', struct.unpack('<II', po.uc.mem_read(SYM['voices'], 8))[1] == 1)
    po.stop(); po.run(1500); r = po.report(); x = left(po, a); i = np.flatnonzero(x)[-1]
    check('play, twice, stops everything', not x[-20000:].any()); check('without a click', abs(np.diff(x[i-2000:])).max() < 6000, 'biggest step %d' % abs(np.diff(x[i-1200:])).max())
    check('never late, no gaps', r[7] == 'LATE 0 RESTARTS 0' and r[8] == 'GAPS 0 TARDY 0', '%s; %s' % (r[8], r[9])); health(po, 'so far')

    print('5. volume, and the line-out jack'); po.press(BPM); po.tap(11); l = po.lit_during(20); po.release(BPM)
    check('bpm + 12', po.codec.regs[0x20] == po.codec.regs[0x21] == 0x0c and set(l) == set(range(1, 13)), 'speaker register %02x' % po.codec.regs[0x20])
    po.jack = 1; po.run(30); check('a brief contact does nothing', po.codec.regs[4] == 0xfa); po.jack = 0; po.run(5); po.jack = 1; po.run(80)
    check('plugged in: headphones on, speaker off', po.codec.regs[4] == 0xaf and po.codec.regs[0xf] == 0x02 and po.codec.regs[0x20] == 0x04); m = [v for r_, v in po.codec.log if r_ in (4, 15)][-3:]; check('muted while it changes', m == [0xf2, 0xaf, 0x02])
    po.jack = 0; po.run(80); check('unplugged: back to the speaker at step 5', po.codec.regs[4] == 0xfa and po.codec.regs[0x20] == 0xf0)

    print('6. the sound stream stopping'); po.dma = 0; po.run(20); po.select(1); a = len(po.out); po.tap(4); po.run(400); c = compare(left(po, a), 1, 5); check('it starts again', c.startswith('exact'), c)
    po.stop(); po.run(1200); check('and is counted', 'RESTARTS 1' in po.report()[7], po.report()[7]); health(po, 'whole run'); ok.append(not po.bad and set(po.flash.ops) <= {0xab, 0x9f, 3, 5, 6, 0x98, 0x20, 2})

    print('7. a memory chip that misreads above 4 MHz'); po = PO(Flash(ROM, limit=4)); po.run(400); r = po.report(); check('is read more slowly', r[2] == 'MEMORY BF2658 AT 3MHZ', r[2])
    a = len(po.out)
    for s in (1, 2, 3, 5): po.uc.mem_write(SYM['slot'], struct.pack('<I', s - 1)); po.run(35); po.tap(3)  # chosen without a sound
    po.run(300); po.stop(); po.run(1200); r = po.report(); print('      four voices at the highest pitch at that speed: %s; %s; problems %s' % (r[8], r[7], po.bad or 'none')); ok.append(not po.bad)
    print('8. things missing'); po = PO(Flash(None)); po.run(400); check('no memory chip', po.report()[0] == 'NO SOUNDS ON THE CHIP' and set(po.lit_during(600)) == {1}, po.report()[2]); po.tap(4); po.run(100); check('keys then do nothing', not left(po, 0).any() and not po.bad, po.bad or '')
    po = PO(Flash(bytes([255]) * (1 << 20))); po.run(400); check('a blank memory chip', po.report()[0] == 'NO SOUNDS ON THE CHIP'); po.tap(4); check('keys then do nothing', not left(po, 0).any())
    po = PO(codec=Codec(False)); po.run(400); check('no audio chip', po.report()[0] == 'NO AUDIO CHIP' and set(po.lit_during(600)) == {1, 2}); health(po, 'last')
    print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
