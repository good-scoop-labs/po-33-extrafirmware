"""Puts fast.c under emulator.py's PO, or ../firmware/emulate.py's, so that it's many times quicker and nothing else about it changes.
It needs gcc or clang, and builds itself when fast.c changes. SLOW=1 uses the Python one instead."""
import ctypes as C, hashlib, os, subprocess, tempfile
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))

class State(C.Structure):
    _fields_ = [(n, C.c_double) for n in 'now until idle instructions longest passed wait wait_at'.split()] + [('down', C.c_uint32), ('knobs', C.c_uint32 * 2), ('dout', C.c_uint32 * 6), ('min_sp', C.c_uint32), ('pc', C.c_uint32)] \
        + [(n, C.c_int32) for n in 'jack line_in chatter hold sees dma sel n op enabled limit count listening there busy_read stopped deep restarts watch'.split()] + [('addr', C.c_uint32), ('ops', C.c_uint32 * 256),
           ('on_time', C.c_double * 16), ('lit', C.c_double * 16), ('is_lit', C.c_int32 * 16), ('frames', C.c_uint32), ('room', C.c_uint32), ('out', C.POINTER(C.c_int16)), ('flash', C.c_void_p), ('data', C.c_uint8 * 4096), ('data_n', C.c_uint32)]
class Ask(C.Structure):
    _fields_ = [('screen_read', C.CFUNCTYPE(C.c_uint32, C.c_uint32, C.c_uint32)), ('screen_write', C.CFUNCTYPE(None, C.c_uint32, C.c_uint32)), ('codec', C.CFUNCTYPE(C.c_int, C.c_int, C.c_int)),
                ('flash_end', C.CFUNCTYPE(None)), ('problem', C.CFUNCTYPE(None, C.c_int)), ('hears', C.CFUNCTYPE(None, C.c_int, C.c_int, C.POINTER(C.c_int32)))]
WHAT = ['lost a byte from the memory chip', 'read a byte that was not there', 'overfilled the transmitter', 'left and right will be swapped', 'touched the flash controller', 'kept the debug pins', 'a bad DMA descriptor', 'a bad DMA descriptor for input',
        'wrote to its own flash', 'an instruction the emulator has not got', 'read or wrote somewhere that is not there', 'went to sleep with something left on', 'went to sleep with nothing to wake it', 'read its own flash first as it woke']

def library():
    source = open(HERE + '/fast.c', 'rb').read(); to = '%s/po33-fast-%s.so' % (tempfile.gettempdir(), hashlib.md5(source).hexdigest()[:12])
    if not os.path.exists(to):
        part = '%s.%d' % (to, os.getpid())  # two tests may start at once
        subprocess.check_call([os.environ.get('CC', 'gcc'), '-O3', '-march=native', '-fwrapv', '-shared', '-fPIC', '-o', part, HERE + '/fast.c']); os.replace(part, to)
    lib = C.CDLL(to); P = C.c_void_p
    for f, r, a in (('po_new', P, [C.c_char_p, C.c_uint32, P, P]), ('po_free', None, [P]), ('po_ram', P, [P]), ('po_image', P, [P]), ('po_regs', P, [P]), ('po_core', P, [P]), ('po_flags', C.c_uint32, [P]), ('po_asleep', C.c_double, [P]), ('po_follow', None, [P, P, C.c_uint32]), ('po_run', None, [P, C.c_double])):
        getattr(lib, f).restype = r; getattr(lib, f).argtypes = a
    return lib

class Out:
    """What's gone out: a list of (left, right), but any slice of it is an array"""
    def __init__(s, po): s.po = po
    def __len__(s): return s.po.c.frames
    def __getitem__(s, i):
        n = s.po.c.frames; a = np.ctypeslib.as_array(s.po.c.out, (n, 2)) if n else np.zeros((0, 2), np.int16)
        return a[i].copy() if isinstance(i, slice) else (int(a[i][0]), int(a[i][1]))
class Regs:
    """What was last written to each, by its address"""
    def __init__(s, at): s.v = at
    def i(s, a): return (0x40000 if a >> 31 else 0) + ((a & 0xfffff) >> 2)
    def __getitem__(s, a): return int(s.v[s.i(a)])
    def __setitem__(s, a, v): s.v[s.i(a)] = v
    def get(s, a, otherwise=0): return int(s.v[s.i(a)])
class Memory:
    """As much of Unicorn as the tests use"""
    def __init__(s, po): s.po = po
    def at(s, a, n):
        if 0x20000000 <= a <= 0x20008000 - n: return s.po.ram, a - 0x20000000
        assert a <= 0x40000 - n, hex(a); return s.po.image, a
    def mem_read(s, a, n): m, o = s.at(a, n); return bytearray(m[o:o + n].tobytes())
    def mem_write(s, a, b): m, o = s.at(a, len(b)); m[o:o + len(b)] = np.frombuffer(bytes(b), np.uint8)
def silent(out): return 0, 0

def quick(Slow, image, flash_for, sees=2523):
    """The same class, on fast.c. `image` is the program as it was built; `flash_for` makes a memory chip of what PO() was given"""
    lib = library()
    class PO(Slow):
        def __init__(s, first=None, codec=None, **kw):
            s.flash = flash_for(first); s.codec = codec or Slow.CODEC(); s.flash.clock = lambda: s.c.now
            s.line_in = s.chatter = s.jack = 0; s.down = set(); s.bad = {}; s.knobs = [2000, 2000]; s.hears = silent; s.broke = None; s.stack = []
            f = dict(zip([n for n, _ in Ask._fields_], [s.kept(s.asked_screen), s.kept(lambda a, v: s.screen.write(a, v)), s.kept(s.asked_codec), s.kept(s.asked_flash), s.kept(lambda n: s.problem(WHAT[n])), s.kept(s.asked_line)]))
            s.ask = Ask(**{n: t(f[n]) for n, t in Ask._fields_}); s.d = s.flash.d; s.held = (C.c_uint8 * len(s.d)).from_buffer(s.d) if s.d is not None else None
            s.p = lib.po_new(bytes(image), len(image), C.addressof(s.held) if s.held is not None else None, C.addressof(s.ask)); s.c = C.cast(s.p, C.POINTER(State)).contents
            view = lambda at, n, t: np.ctypeslib.as_array(C.cast(at, C.POINTER(t)), (n,))
            s.ram = view(lib.po_ram(s.p), 0x8000, C.c_uint8); s.image = view(lib.po_image(s.p), 0x40000, C.c_uint8); s.R = Regs(view(lib.po_regs(s.p), 0x80000, C.c_uint32)); s.r = view(lib.po_core(s.p), 16, C.c_uint32)
            s.uc = Memory(s); s.out = Out(s); s.c.sees = sees; s.screen = Slow.SCREEN(s)
        def watch(s, a): s.c.watch = a; s.c.wait = s.c.passed = 0
        def waited(s):
            """The longest it went without coming by there, in ms, and when. Starts again"""
            r = s.c.wait / 48000, s.c.wait_at / 48e6; s.c.wait = 0; return r
        def __del__(s):
            if getattr(s, 'p', None): lib.po_free(s.p); s.p = None
        def kept(s, f):
            """What goes wrong in here can't go through C, so it's kept until it's back"""
            def g(*a):
                try: return f(*a)
                except BaseException as e: s.broke = s.broke or e; s.c.stopped = 1; return 0
            return g
        def asked_screen(s, a, v): return int(s.screen.read(a, v)) & 0xffffffff
        def asked_codec(s, c, d): s.codec.lines(c, d); return int(s.codec.hold)
        def asked_flash(s):
            f, c = s.flash, s.c; f.op = c.op; f.addr = c.addr; f.n = c.n; f.data = bytearray(c.data[:c.data_n]); f.end(); c.until = f.until; c.enabled = int(f.enabled)
        def asked_line(s, l, r, to):
            x = s.hears((l, r)); to[0] = max(-32768, min(32767, int(x[0]))); to[1] = max(-32768, min(32767, int(x[1])))
        now = property(lambda s: s.c.now, lambda s, v: setattr(s.c, 'now', v)); dma = property(lambda s: s.c.dma, lambda s, v: setattr(s.c, 'dma', v)); min_sp = property(lambda s: s.c.min_sp, lambda s, v: setattr(s.c, 'min_sp', v))
        dout = property(lambda s: s.c.dout); idle = property(lambda s: s.c.idle); instructions = property(lambda s: s.c.instructions); longest = property(lambda s: s.c.longest); pc = property(lambda s: s.c.pc); asleep = property(lambda s: lib.po_asleep(s.p) / 48e6)
        @property
        def on_time(s): return {k: v for k, v in enumerate(s.c.on_time) if v}
        @on_time.setter
        def on_time(s, v): assert not v; s.c.on_time = (C.c_double * 16)()
        def run(s, ms):
            c, f = s.c, s.flash
            c.down = sum(1 << k for k in s.down); c.knobs[0], c.knobs[1] = (int(k) for k in s.knobs); c.jack = int(s.jack); c.line_in = int(s.line_in); c.chatter = int(bool(s.chatter)); c.limit = f.limit; c.listening = s.hears is not silent; c.until = f.until; c.enabled = int(f.enabled)
            if f.d is not s.d: s.d = f.d; s.held = (C.c_uint8 * len(s.d)).from_buffer(s.d); c.flash = C.addressof(s.held); c.there = 1
            lib.po_run(s.p, c.now + ms * 48000)
            f.ops = {i: n for i, n in enumerate(c.ops) if n}; f.count = c.count
            if c.busy_read: f.bad.add('read while it was busy')
            if s.broke: e, s.broke = s.broke, None; c.stopped = 0; raise e
            assert not c.stopped, 'it stopped at %x: %s' % (c.pc, s.bad)
    PO.__name__ = 'PO'; return PO
