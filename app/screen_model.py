"""The PO-33's own screen, for both emulators: the slow clock, the processor's screen controller, and the glass's 26 lines.
Whatever could hurt the glass or anything else on the board is a problem, as in the emulators' own checks:

  - a line switched on that isn't in one of the fours this glass uses. 4-11 are the memory chip's pins
  - one of the glass's own pins set to be anything but the screen's, or a light's pin left for the screen to drive
  - its drive switched on without its clock, or left on when that stops
  - a picture changed a piece at a time"""
CMU, RTC, LCD, GPIO = 0x400C8000, 0x40080000, 0x4008A000, 0x40006000
PINS = "F2 F3 F4 F5 E8 E9 E10 E11 E12 E13 E14 E15 A15 A0 A1 A2 A3 A4 A5 A6 B3 B4 B5 B6 F6 F7 F8 F9 D9 D10 D11 D12 B0 B1 B2 A7 A8 A9 A10 A11".split()
GLASS = {0, 1, 2, 3, 12, 13, 15, 17, *range(21, 33), *range(34, 40)}
FOURS = 0x3f9
COMMON = ['E4', 'E5', 'E6', 'E7', 'A12', 'A13', 'A14']  # and what makes its voltage

class Screen:
    def __init__(s, po, crystal=600):
        """`crystal`: how many ms until it's going, or None if it never does"""
        s.po = po; s.crystal = crystal; s.started = s.rc = None; s.cells = frozenset(); s.new = {}; s.history = []; s.stopped = None; s.on = False; s.gone = []; s.told = -1 << 40; s.slow = 9; s.restarts = 0
    def clock(s):
        """Whether the slow clock's going, by whichever's chosen"""
        r = s.po.R.get(CMU + 0x28, 0) & 3; now = s.po.now
        if s.stopped is not None and r == 2 and now >= s.stopped: return False
        return bool(r == 2 and s.ready() or r == 1 and s.rc is not None)
    def ready(s): return s.started is not None and s.crystal is not None and s.po.now - s.started > s.crystal * 48000
    def count(s):
        t = s.po.now if s.stopped is None or s.po.R.get(CMU + 0x28, 0) & 3 != 2 else min(s.po.now, s.stopped)
        return int(t * 32768 / 48e6) & 0xffffff if s.clock() or s.stopped is not None else 0
    def mode(s, pin):
        port, n = 'ABCDEF'.index(pin[0]), int(pin[1:]); r = s.po.R.get(GPIO + 0x24 * port + (4 if n < 8 else 8), 0)
        return r >> 4 * (n & 7) & 15, s.po.dout[port] >> n & 1
    def check(s):
        if not s.po.R.get(LCD + 8, 0): return
        for i, p in enumerate(PINS):
            if s.po.R[LCD + 8] >> i // 4 & 1:
                m, d = s.mode(p)
                if i in GLASS and (m or d): s.po.problem("a pin of the screen's, %s, is used for something else" % p)
                if i not in GLASS and not m: s.po.problem('the screen drives a pin that is not its own, ' + p)
        for p in COMMON:
            if s.mode(p) != (0, 0): s.po.problem("a pin of the screen's, %s, is used for something else" % p)
        if not s.clock() and (s.stopped is None or s.po.now - s.stopped > 2 * 48000000): s.po.problem('the screen is on without a clock')
    def read(s, a, v):
        if a == CMU + 0x2C: return v & ~0x200 | s.ready() << 9
        if a == RTC + 4: return s.count()
        if a == RTC + 0xFFC:  # not a real one: how many cycles until its alarm, if it's on
            if not s.clock() or not s.po.R.get(RTC + 0x1C, 0) & 4: return 0
            ticks = (s.po.R.get(RTC + 0x0C, 0) - s.count()) & 0xffffff; return int((ticks or 1 << 24) * 48e6 / 32768) + 1 if ticks < 1 << 22 else 0
        if a == LCD + 0x64: return 0 if s.clock() and s.po.now - s.told > s.slow * 48000 else 1
        return v
    def write(s, a, v):
        R = s.po.R
        if a == 0xE000ED0C:  # it's starting again: the screen's off, and the clocks, but the glass is still there
            s.started = s.rc = None; s.new = {}; s.on = False; s.cells = frozenset(); s.told = -1 << 40; s.po.codec.__init__(s.po.codec.there); s.restarts += 1; return
        if a == CMU + 0x20:
            if v & 0x100: s.started = s.po.now
            if v & 0x40: s.rc = s.po.now
        if a >> 12 == LCD >> 12:
            o = a - LCD; clocked = s.clock() and R.get(CMU + 0x58, 0) & 8
            if not clocked and o not in (8,): s.po.problem('the screen was told something without its clock')
            if o == 8:
                if not v: s.gone.append(s.po.now)
                if v & ~FOURS: s.po.problem("the screen was given the memory chip's lines")
                s.check()
            if o != 8 and o != 4 and o != 0x60 and s.po.now - s.told < s.slow * 48000 and R.get(LCD + 0x60, 0) != 1: s.po.problem('the screen was told something before it had taken in the last')
            if o == 0 or (o == 0x60 and not v): s.told = s.po.now  # it takes this many ms, at worst, to get there
            if o == 0:
                s.on = bool(v & 1)
                if v & 1 and (R.get(LCD + 4, 0) & 0x1f != 0xb or R.get(CMU + 0x7c, 0) & 8 == 0): s.po.problem('the screen is driven wrongly')
                s.check()
            if 0x40 <= o < 0x60:
                if R.get(LCD + 0x60, 0) != 1: s.po.problem('a picture was changed a piece at a time')
                n = (o - 0x40) // 4; s.new[n] = v
                for b in range(32):
                    if v >> b & 1 and b + 32 * (n > 3) not in GLASS: s.po.problem('a line the glass has not got')
            if o == 0x60 and v == 0:
                cells = frozenset((n & 3, b + 32 * (n > 3)) for n, w in s.new.items() for b in range(32) if w >> b & 1)
                if cells != s.cells: s.cells = cells; s.history.append((s.po.now / 48000, cells))
        if GPIO <= a < GPIO + 6 * 0x24 and (a - GPIO) % 0x24 in (4, 8): s.check()

DIGITS = [[(3, 24), (2, 24), (1, 24), (0, 24), (1, 1), (3, 1), (2, 1)], [(3, 26), (2, 26), (1, 26), (0, 26), (1, 0), (3, 0), (2, 0)], [(3, 27), (2, 27), (1, 27), (0, 27), (1, 28), (3, 28), (2, 28)]]
SHAPES = {0: ' ', 0x40: '-', 0x3f: '0', 0x06: '1', 0x5b: '2', 0x4f: '3', 0x66: '4', 0x6d: '5', 0x7d: '6', 0x07: '7', 0x7f: '8', 0x6f: '9', 0x77: 'A', 0x7c: 'b', 0x39: 'C', 0x58: 'c', 0x5e: 'd', 0x79: 'E', 0x71: 'F', 0x3d: 'G',
          0x76: 'H', 0x74: 'h', 0x04: 'i', 0x1e: 'J', 0x38: 'L', 0x54: 'n', 0x5c: 'o', 0x73: 'P', 0x50: 'r', 0x78: 't', 0x3e: 'U', 0x1c: 'u', 0x6e: 'y', 0x46: '-1'}
BARS = [(2, 22), (3, 22), (3, 23), (2, 23), (1, 23), (0, 23), (1, 34), (2, 34), (3, 34), (3, 35), (2, 35), (1, 35), (0, 35), (0, 36), (1, 36), (2, 36), (3, 36), (3, 37), (2, 37), (1, 37), (0, 37), (0, 21), (1, 21), (2, 21), (3, 21),
        (3, 39), (2, 39), (1, 39), (0, 39), (0, 38), (1, 38), (2, 38), (3, 38), (3, 32), (2, 32), (1, 32), (0, 32)]
PICTURES = {(0, 0): 'AM', (0, 28): 'PM', (3, 17): 'HIPHOP', (3, 15): 'DISCO', (2, 17): 'TENCHO', (3, 12): 'K', (2, 29): '.', (3, 29): 'O', (3, 25): '!', (3, 3): 'REC', (3, 2): 'PLAY', (1, 22): 'IN', (3, 31): 'OUT', (1, 13): 'left', (2, 13): 'up',
            (3, 13): 'right', (0, 12): 'winner1', (1, 2): 'winner2', (1, 12): 'boxer', (1, 25): 'kicker', (2, 25): 'glove', (0, 22): 'down1', (2, 31): 'down2', (0, 13): 'cheer1', (2, 2): 'cheer2', (2, 3): 'cheer3', (0, 17): 'oh', (0, 15): 'h', (1, 17): 'spiral',
            (0, 29): 'ground', (0, 25): 'dust', (1, 31): 'slide', (2, 12): 'head', (1, 29): 'face', (1, 3): 'hand', (0, 2): 'fist', (0, 31): 'bird', (1, 30): 'face2', (3, 30): '?', (2, 30): 'bubble', (0, 30): 'arrow'}
def digits(cells):
    """What the four digits say"""
    return ('1' if (0, 1) in cells else '') + ''.join(SHAPES.get(sum(1 << i for i, c in enumerate(d) if c in cells), '?') for d in DIGITS)
def bars(cells): return ''.join('|' if c in cells else '.' for c in BARS)
def pictures(cells): return {n for c, n in PICTURES.items() if c in cells}
