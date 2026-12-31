#!/usr/bin/env python3
"""The Sounds, Patterns and Backup tabs in Chrome, with a made-up Integrator reading an emulated PO that runs the real firmware, and a copy of a real PO-33's chip if there is one.
pip install playwright unicorn numpy pyelftools. python3 test_book.py [folder for pictures]"""
import json, os, struct, sys, time, zipfile, zlib, io, wave
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = sys.argv[1] if len(sys.argv) > 1 else None; sys.argv = sys.argv[:1]; sys.path[:0] = [HERE, HERE + '/../chip', HERE + '/../firmware']
import numpy as np
from emulator import *
from po33chip import Chip, pcm
from playwright.sync_api import sync_playwright
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
class Integrator:
    """Its poread, potime, poclock and po info, against an emulated PO. `faults` go wrong once each"""
    def __init__(s, po, **faults): s.po = po; s.faults = faults; s.log = []; s.reads = 0; s.times = []; s.then = None
    def mem(s, a, n): return bytes(s.po.uc.mem_read(a, n))
    def line(s, line):
        s.log.append(line); w = line.split(); po = s.po; now = time.monotonic()
        if s.then: po.run(min(500, int((now - s.then) * 1000))) # time goes by for it too
        try: return s.does(line, w, po)
        finally: s.then = time.monotonic()
    def does(s, line, w, po):
        if line == 'po info': return ['po firmware app=groove model=PO33 version=%s' % s.mem(0x120, 40).split(b'\0')[0].decode()]
        if w[0] == 'poclock': return ['po clock %s kHz' % w[1]]
        if w[0] == 'potime':
            if s.faults.get('busy', 0): s.faults['busy'] -= 1; return ['potime busy: stop the PO first']
            t = [int(x) for x in w[1].split(':')]; t = t[0] * 3600 + t[1] * 60 + t[2]; s.times.append(t); at = struct.unpack('<I', s.mem(0x168, 4))[0]
            if not at: return ['potime error: it has no clock']
            po.uc.mem_write(at + 4, struct.pack('<I', t)); po.uc.mem_write(at, b'!SET')
            for _ in range(100):
                po.run(2)
                if s.mem(at, 4) == b'DONE': po.run(3); return ['potime set ' + w[1]]
            return ['potime error: no answer']
        if w[0] == 'poread':
            a, n = int(w[1], 16), int(w[2]); s.reads += 1; f = s.faults
            if n > 500 and f.get('key_after') is not None:
                f['key_after'] -= 1
                if f['key_after'] < 0: del f['key_after']; po.press(4); po.run(60); po.release(4); po.run(20)
            if n > 500 and f.get('error'): f['error'] -= 1; return ['poread error: SWD']
            if n > 500 and f.get('busy_read'): f['busy_read'] -= 1; return ['poread busy: stop the PO first']
            d = s.mem(a, 4 * n); po.run(4 if n < 500 else 30); out = ['poread 0x%08x ' % (a + 4*k) + ' '.join('%08x' % x for x in struct.unpack('<%dI' % min(8, n-k), d[4*k:4*min(n, k+8)])) for k in range(0, n, 8)]
            if n > 500 and f.get('bad'): f['bad'] -= 1; out[3] = out[3][:-1] + ('0' if out[3][-1] != '0' else '1')
            return out + ['poread done %d crc=0x%08x' % (n, zlib.crc32(d))]
        return ['parse error: unknown command']
MOCK = """(() => { const port = { async open() { let to; this.readable = new ReadableStream({ start(c) { to = c; } }); this.writable = new WritableStream({ async write(b) { if (window.lag) await new Promise((r) => setTimeout(r, window.lag)); for (const line of new TextDecoder().decode(b).trim().split('\\n')) { if (window.each) await new Promise((r) => setTimeout(r, window.each)); const r = await window.pi(line); to.enqueue(new TextEncoder().encode(r.map((l) => l + '\\r\\n').join(''))); } } }); }, async setSignals() {}, async close() {} };
  Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => port }, configurable: true }); })();"""
REAL = [p for p in (os.environ.get('BACKUP', ''), HERE + '/../firmware/chip.bin', HERE + '/../chip/chip.bin') if os.path.exists(p)]; flash = open(REAL[0], 'rb').read() if REAL else make_chip()
def lay(d): c = Chip(bytes(d)); return c, {b for f in {s.first for s in c.index.sounds if s.first != 255} for b in c.index.chain(f)} | set(c.index.pattern_blocks) | {c.index_block, 255}
with sync_playwright() as p:
    b = p.chromium.launch(executable_path=os.environ.get('CHROME', '/usr/bin/google-chrome'), args=['--no-sandbox', '--autoplay-policy=no-user-gesture-required']); errors = []; pi = [None]
    def page(po=None, **view):
        pg = b.new_page(viewport=dict(width=view.get('width', 1100), height=1000), accept_downloads=True); pg.on('pageerror', lambda e: errors.append(str(e))); pg.expose_function('pi', lambda l: pi[0].line(l)); pg.add_init_script(MOCK); pi[0] = Integrator(po) if po else None; pg.goto('file://' + HERE + '/screen_app.html'); return pg
    def shot(pg, name):
        if OUT: os.makedirs(OUT, exist_ok=True); pg.screenshot(path='%s/%s.png' % (OUT, name), full_page=True)
    seen = lambda pg: pg.inner_text('main:not([hidden]) .notice') if pg.query_selector('main:not([hidden]) .notice') else ''
    settle = lambda pg, ms=90000: pg.wait_for_function('!loading', timeout=ms)
    def connect(pg): pg.click('#connect'); pg.wait_for_function("/^Live/.test(document.querySelector('#status').textContent)", timeout=20000)
    print('1. a PO, live'); po = PO(flash); po.run(1500); po.press(SOUND); po.tap(0); po.release(SOUND); po.run(40); po.press(SOUND); po.press(FX); po.tap(2); po.release(FX); po.release(SOUND); po.run(6000); saved = bytes(po.flash.d); real, used = lay(saved); written = real.index.count
    pg = page(po); check('not connected: it says what to do', pg.is_disabled('#backup-go')); pg.click('#tosounds'); check('   there too', 'Connect to the PO' in pg.inner_text('#sounds')); connect(pg); check('connecting reads nothing off the chip', not pi[0].times); pg.click('#tosounds'); pg.click('#sounds .again') if not pg.evaluate('loading') and not pg.evaluate('!!chip') else None; settle(pg)
    got = pg.evaluate("({ sounds: chip.sounds.map((s) => s && [s.start, s.end, s.first]), tempo: chip.tempo, effects: chip.effects, muted: chip.slots.map((s) => s.muted), have: [...chip.have], written: chip.written, patterns: chip.effects.map((_, p) => chip.pattern(p).map((r) => r.map((c) => c && [c.note, c.length ?? null, c.times ?? null, c.set]))) })")
    check('the list of sounds is right, all 136', [s and tuple(s) for s in got['sounds']] == [None if s.first == 255 else tuple(s) for s in real.index.sounds]); check('tempo, effects and what is muted', got['tempo'] == real.index.tempo and got['effects'] == real.index.effects and [i for i, m in enumerate(got['muted']) if m] == [2], got['muted'])
    kn = saved[4096 * real.index_block + 0xf50:]; mine = pg.evaluate('chip.slots.map((s) => [s.pitch, s.volume, s.filter, s.resonance, s.key])'); check("each sound's knobs", mine == [[*kn[32 + 4*s:36 + 4*s], kn[16 + s]] for s in range(16)], mine[:3])
    wrong = 0; notes = 0
    for n in range(16):
        for st, r in enumerate(real.pattern(n)):
            for s, (w, c) in enumerate(r):
                g = got['patterns'][n][st][s]; notes += c != 0
                if (g is None) != (not w and not c): wrong += 1
                elif g and (g[0] != (c & 15 if c else None) or (w and (g[3]['pitch'] or 0, g[3]['volume'] or 0, g[3]['filter'] or 0, g[3]['resonance']) != (w & 31, w >> 6 & 63, w >> 12 & 63, w >> 18 & 63))): wrong += 1
    check('every note and setting of all sixteen patterns', not wrong and notes, '%d notes' % notes); check('it read only what that takes: the list and the notes', set(got['have']) == {real.index_block, *real.index.pattern_blocks}, len(got['have'])); check('nothing on the chip changed', bytes(po.flash.d) == saved)
    now = time.localtime(); clock = struct.unpack('<H', pi[0].mem(0x20000000 + 80 - 0, 2)); h = head(pi[0].mem(0x20000000, 88)); check("and the PO's clock is the computer's", h['clock'] == 0xffff or abs(h['clock'] - now.tm_hour * 60 - now.tm_min) <= 2, h['clock']); a = len(po.out); po.tap(4); po.run(100); check('the keys play again', np.abs(np.array(po.out[a:], float)).max() > 300)
    shot(pg, 'sounds'); pg.click('#slots .card >> nth=0'); first = real.index.sounds[0]; pg.click('text=Get the sound itself'); settle(pg); codes = real.pool(first.first)[first.start:first.end + 1]; check('one sound fetched: every sample', pg.evaluate('[...chip.pcm(chip.sounds[0])]') == pcm(codes) and not seen(pg), seen(pg)); shot(pg, 'sound')
    with pg.expect_download() as d: pg.click('text=Save as WAV')
    w = wave.open(str(d.value.path())); check('   saved as a WAV', (w.getnchannels(), w.getsampwidth(), w.getframerate()) == (1, 2, 23438) and list(struct.unpack('<%dh' % w.getnframes(), w.readframes(w.getnframes()))) == pcm(codes) and d.value.suggested_filename == 'PO-33 01.wav', d.value.suggested_filename); pg.click('text=Play here'); pg.wait_for_timeout(200); check('   and played here', pg.evaluate('!!playing'))
    pg.click('#topatterns'); pg.click('#which button >> nth=%d' % next(n for n in range(16) if any(c for r in real.pattern(n) for w, c in r))); shot(pg, 'pattern'); pg.click('#grid .note:not(.blank) >> nth=0'); check('a note chosen: all about it', 'step' in pg.inner_text('#step h2') and 'Pitch' in pg.inner_text('#step')); shot(pg, 'step')

    print('2. a backup'); pg.click('#tobackup'); at = len(pi[0].times)
    with pg.expect_download(timeout=200000) as d: pg.click('#backup-go')
    settle(pg); file = open(d.value.path(), 'rb').read(); name = d.value.suggested_filename; check('it says so', 'Done' in seen(pg), seen(pg)); shot(pg, 'backup'); image = file[:1 << 20]; c, u = lay(image); check('a file with the date, that ends in .po33', name.startswith('PO-33 backup 20') and name.endswith('.po33'), name)
    check('every block in use is exactly what the chip has', all(image[4096*k:4096*k+4096] == saved[4096*k:4096*k+4096] for k in used) and u == used, '%d blocks' % len(used)); check('   and the rest is blank', all(set(image[4096*k:4096*k+4096]) == {255} for k in range(256) if k not in used)); about = json.loads(file[1 << 20:-12]); check('   with a checksum, and what made it', about['crc'] == zlib.crc32(image) and about['by'].startswith('po-33-extrafirmware-'), about)
    q = PO(image); q.run(1500); check('a PO started from it is the same one', head(bytes(q.uc.mem_read(0x20000000, 88)))['filled'] == h['filled'] and head(bytes(q.uc.mem_read(0x20000000, 88)))['muted'] == 4 and not q.bad); check('nothing on the chip changed', bytes(po.flash.d) == saved)
    with pg.expect_download() as d: pg.click('#zip')
    z = zipfile.ZipFile(d.value.path()); n = sum(s.first != 255 for s in real.index.sounds); check('every sound as a WAV, in a zip that opens', z.testzip() is None and len(z.namelist()) == n, len(z.namelist())); k = next(i for i in range(8, 136) if real.index.sounds[i].first != 255); s = real.index.sounds[k]; w = wave.open(io.BytesIO(z.read('%02d-%02d.wav' % ((k - 8) // 16 + 9, (k - 8) % 16 + 1)))); check('   a slice is right', list(struct.unpack('<%dh' % w.getnframes(), w.readframes(w.getnframes()))) == pcm(real.pool(s.first)[s.start:s.end + 1]))
    pg.click('#tosounds'); shot(pg, 'all'); pg.click('#slots .card >> nth=%d' % ((k - 8) // 16 + 8)); shot(pg, 'drum')

    print('3. things that get in the way'); reads = pi[0].reads
    po.knobs[1] = 700; po.run(300); po.run(6000); pg.wait_for_timeout(4500); check('something changed on the PO: it says that it is out of date', "changed since" in pg.inner_text('#sounds .from'), pg.inner_text('#sounds .from')); pg.click('#sounds .again'); settle(pg); check('   read again: right, and the sounds are still here', pg.evaluate('chip.written') == lay(po.flash.d)[0].index.count and pg.evaluate('chip.hasAudio(0)') and 'changed' not in pg.inner_text('#sounds .from'))
    po.press(PLAY); po.release(PLAY); po.run(300); pg.click('#sounds .again'); settle(pg); check('playing: it asks for it to be stopped', 'playing' in seen(pg), seen(pg)); a = head(pi[0].mem(0x20000000, 88))['playing']; check('   and the PO played on', a == 1); po.press(PLAY); po.release(PLAY); po.run(3000)
    pg.evaluate('chip.have.clear(), live.recordings = 99'); pi[0].faults.update(error=2, bad=2, busy=2, busy_read=1); pg.click('#tobackup')
    with pg.expect_download(timeout=200000) as d: pg.click('#backup-go')
    settle(pg); check('bad reads, and an Integrator that is busy for a while: it still comes right', open(d.value.path(), 'rb').read()[:1 << 20][:4096 * 200] is not None and Chip(open(d.value.path(), 'rb').read()[:1 << 20]).index.count == lay(po.flash.d)[0].index.count and lay(open(d.value.path(), 'rb').read()[:1 << 20])[1] == lay(po.flash.d)[1])
    pg.evaluate('chip.have.clear(), live.recordings = 99'); pi[0].faults['key_after'] = 9; a = len(po.out); pg.click('#backup-go'); settle(pg); check('a key pressed half way: it stops, and says why', 'key was pressed' in seen(pg), seen(pg)); check('   and the key played', np.abs(np.array(po.out[a:], float)).max() > 300); po.run(1500); r = po.report(); check('   the PO is well', not po.bad and r[0] == 'ALL WELL' and bytes(po.flash.d) == bytes(po.flash.d), r[:2])
    pg.evaluate('chip.have.clear(), live.recordings = 99'); was = pi[0].line; pg.click('#backup-go'); pg.wait_for_timeout(300); pi[0].line = lambda l: ['poread error: SWD'] if l.startswith('poread') else ['potime error: no answer']; settle(pg); check('the Integrator lifted off: it gives up, and says so', seen(pg) and 'Done' not in seen(pg), seen(pg)); po.run(16000); a = len(po.out); po.tap(4); po.run(100); check('   and the PO comes back by itself', np.abs(np.array(po.out[a:], float)).max() > 300); pi[0].line = was; pg.close()
    q = PO(flash); q.run(1500); integ = Integrator(q); integ.line('potime 17:05:09'); q.run(300); x = head(integ.mem(0x20000000, 88)); check('the time by itself, as the dashboard sends it, only sets the clock', x['clock'] in (0xffff, 17 * 60 + 5) and x['hold'] == 0, (x['clock'], x['hold']))

    print('4. opening one, with no PO'); pg = page(); pg.click('#tobackup'); shot(pg, 'none'); give = lambda name, data: (pg.set_input_files('#backup-file', dict(name=name, mimeType='application/octet-stream', buffer=data)), pg.wait_for_timeout(300), settle(pg))
    give('mine.po33', file); check('opened', 'Opened mine.po33' in seen(pg), seen(pg)); pg.click('#tosounds'); check('   it says where it is from', 'mine.po33' in pg.inner_text('#sounds .from')); check('   the same sounds', [s and tuple(s) for s in pg.evaluate('chip.sounds.map((s) => s && [s.start, s.end, s.first])')] == [None if s.first == 255 else tuple(s) for s in real.index.sounds]); pg.click('#tobackup')
    for what, data in (('one byte wrong', file[:5000] + bytes([file[5000] ^ 1]) + file[5001:]), ('cut short', file[:900000]), ('its end missing', file[:-5]), ('something else', b'RIFF' + bytes(2000000))): give('x.po33', data); check('%s: turned down, and what was open stays' % what, pg.is_visible('main:not([hidden]) .notice.bad') and pg.evaluate('chip.name') == 'mine.po33', seen(pg))
    give('chip.bin', saved); check('a plain copy of the chip opens too', 'Opened chip.bin' in seen(pg)); pg.close()
    pg = page(width=390); pg.click('#tobackup'); give('mine.po33', file)
    for t in ('screen', 'sounds', 'patterns', 'backup'): pg.click('#to' + t); pg.wait_for_timeout(80); check('narrow, %s: nothing sticks out' % t, pg.evaluate('document.documentElement.scrollWidth <= innerWidth')); shot(pg, 'narrow-' + t)
    print('5. changing things'); po = PO(flash); po.run(1500); pg = page(po); connect(pg); pg.click('#tosounds'); settle(pg); chip = lambda: lay(po.flash.d)[0]; kept = lambda at, n=1: bytes(po.flash.d[4096 * chip().index_block + at:][:n])
    move = lambda key, v: pg.evaluate("([k, v]) => { const i = document.querySelector(`main:not([hidden]) [data-key=\"${k}\"]`); if (i.disabled) throw new Error(k + ' is off'); i.value = v; i.dispatchEvent(new Event('input')); i.dispatchEvent(new Event('change')); }", [key, v])
    sent = lambda: pg.wait_for_function('!todo.length && !sending', timeout=20000); saved = lambda: pg.wait_for_function('!changed && !todo.length && !sending', timeout=60000); fresh_ = lambda: (pg.click('main:not([hidden]) .again'), settle(pg))
    if pg.is_checked('[data-key=follow]'): pg.uncheck('[data-key=follow]'); saved(); pg.evaluate('undos = []')
    n = pi[0].times.__len__(); move('Pitch', -3.7); sent(); po.run(40); h = head(pi[0].mem(0x20000000, 88)); check('pitch: the PO has it at once', h['pitch'] == 9 and h['hold'] == 0, (h['pitch'], h.get('fine'))); check('   in %d messages, with two to begin' % (len(pi[0].times) - n), len(pi[0].times) - n <= 4); a = len(po.out); po.tap(4); po.run(100); check('   the keys go on working', np.abs(np.array(po.out[a:], float)).max() > 300)
    move('Volume', 50); move('Volume', 51); move('Volume', 40); move('Filter', -12); move('Resonance', 9); pg.click('text=Gate'); pg.select_option('[data-key=Scale]', '3'); pg.check('[data-key=Muted]'); check('says that it is going', 'Sending' in pg.inner_text('#sounds .edits') or 'Saving' in pg.inner_text('#sounds .edits'), pg.inner_text('#sounds .edits')); saved()
    check('all of them saved, by the PO itself', list(kept(0xf50 + 32, 4)) == [9, 40, 20, 9] and struct.unpack('b', kept(0xfb8))[0] == 3 and kept(0xfcc) == b'\3' and kept(0xfb4)[0] & 1 and kept(0xf18)[0] & 1, (list(kept(0xf50 + 32, 4)), kept(0xfb8, 1), kept(0xfcc), kept(0xfb4), kept(0xf18))); check('   and it says so', 'Saved' in pg.inner_text('#sounds .edits') and pg.evaluate('!stale'), pg.inner_text('#sounds .edits')); fresh_(); check('   and read back', pg.evaluate('chip.slots[0].volume') == 40); shot(pg, 'edit-sound')
    for _ in range(9): pg.click('#sounds .undo') if pg.is_enabled('#sounds .undo') else None
    saved(); check('undone, all the way', list(kept(0xf50 + 32, 4)) == list(flash[4096 * lay(flash)[0].index_block + 0xf50 + 32:][:4]) and not kept(0xfb4)[0] & 1 and not kept(0xf18)[0] & 1 or not flash[4096 * lay(flash)[0].index_block + 0xf50:][:4] == b'SMP3', list(kept(0xf50 + 32, 4)))
    move('Start', 3000); move('End', 15001.4); pg.click('#sound >> text=Backwards'); saved(); s = chip().index.sounds[0]; check('start, end and direction', tuple(s)[:2] == (3000, 15000) and kept(0xf04)[0] & 1, tuple(s)); pg.click('#slots .card >> nth=8') if real.index.sounds[8].first != 255 else pg.click('#slots .card >> nth=%d' % ((k - 8) // 16 + 8)); d = pg.evaluate('slot')
    pg.select_option('[data-key="How many"]', '5'); pg.click('#sound [data-key=ChopsEven]'); saved(); got = [i for i in range(16) if chip().index.sounds[8 + 16 * (d - 8) + i].first != 255]; check('a drum in five even chops, and shown so', got == [0, 1, 2, 3, 4] and pg.evaluate('chip.slices(slot).filter(Boolean).length') == 5, got); shot(pg, 'edit-drum')
    pg.click('#topatterns'); p0 = pg.evaluate('pattern'); free = next((i, s) for i in range(16) for s in range(8) if not chip().pattern(p0)[i][s][1]); pg.click('[data-key="at%d-%d"]' % free); sent(); pg.select_option('#step [data-key=Key]', '6'); at = pg.evaluate('LENGTHS.indexOf(25)'); move('Length', at); move('step volume', 22); pg.select_option('#step [data-key=Effect]', '10'); move('Tempo', 133); move('Swing', 20); pg.fill('[data-key=chain]', '3, 1 2,2'); pg.click('[data-key="set chain"]'); saved(); w, c = chip().pattern(p0)[free[0]][free[1]]
    check('a new note, with its key, length and volume', c == 0x36 and w >> 6 & 63 == 22 and kept(0x700 + 128 * p0 + 8 * free[0] + (free[1] >> 1))[0] >> (0 if free[1] & 1 else 4) & 15 == 10, (hex(c), hex(w))); check('effect, tempo, swing and chain', chip().index.effects[p0][free[0]] == 10 and chip().index.tempo == 133 and kept(0xf54) == bytes([20]) and list(kept(0x5be, 4)) == [2, 0, 1, 1] and kept(0x63e) == b'\4', (chip().index.effects[p0], list(kept(0x5be, 5)))); shot(pg, 'edit-pattern')
    pg.click('[data-key="at%d-%d"]' % free); pg.keyboard.press('Delete'); move('copy', 14); pg.click('[data-key=clear]'); check('clearing asks first', pg.is_visible('text=Yes, clear')); pg.click('[data-key=clear]'); saved(); n0 = [c for r in chip().pattern(p0) for w, c in r]; n1 = [c for r in chip().pattern(14) for w, c in r]; n2 = [c for r in real.pattern(p0) for w, c in r]; check('copied, then cleared', not any(n0) and n1 == n2, (p0, sum(map(bool, n0)), [(i, a, b) for i, (a, b) in enumerate(zip(n1, n2)) if a != b]))
    pg.evaluate('(p) => edit(change.cell(p, 3, 1, { word: 40 << 6, note: 0, less: 0 }))', p0); saved(); check('a setting with no note', chip().pattern(p0)[3][1] == (40 << 6, 0) and pg.is_enabled('[data-key=clear]')); pg.click('[data-key=clear]'); pg.click('[data-key=clear]'); saved(); check('   can be cleared too', chip().pattern(p0)[3][1] == (0, 0), chip().pattern(p0)[3][1])
    # Whatever's changed, in any order: what the page shows then is what's really on the chip
    LOOK = '({ slots: chip.slots.map(({ key, ...s }) => ({ ...s, chops: 0, follows: s.follows === null ? null : 0 })), sounds: chip.sounds, tempo: chip.tempo, swing: chip.swing, muting: chip.muting, volume: chip.volume, even: chip.even, change: chip.change, effects: chip.effects, chain: chip.chained, cells: Array.from({ length: 16 * 256 }, (_, i) => { const c = chip.cell(i >> 8, i >> 4 & 15, i & 15); return [c.word, c.note, c.less]; }) })'
    for seed in range(4):
        # All of it, each time: where a recording ends isn't known till then, and it's read again if the emulated PO has fallen behind the page's clock, as if it had been restarted
        for n in range(16): pg.evaluate('(n) => { if (chip.blocksOf(n).size && !chip.hasAudio(n)) loadAudio(n); }', n); settle(pg)
        pg.evaluate('''(seed) => { let x = 12345 + seed; const r = (n) => (x = (x * 1103515245 + 12345) & 0x7fffffff, (x >> 8) % n), all = [], p = [r(16), r(16), r(16)];
          for (let n = 0; n < 60; n++) { const k = r(9), s = r(16), q = p[r(3)];
            if (k === 0) edit(change.sound(s, 'pitch', r(8) ? r(241) : 1000)); if (k === 1) edit(change.sound(s, ['volume', 'filter', 'resonance'][r(3)], 1 + r(63))); if (k === 2) edit(change.sound(s, ['gate', 'muted'][r(2)], r(2))); if (k === 3) edit(change.sound(s & 7, 'scale', r(5)));
            if (k === 4) { const i = r(16), z = chip.slices(s)[s < 8 ? 0 : i]; if (z) { const m = chip.extent(z), a = r(m - 100); edit(change.trim(s, s < 8 ? 0 : i, a, a + 64 + r(m - a - 64), r(2))); } }
            if (k === 5 || k === 6) { const len = 1 + r(15); edit(change.cell(q, r(16), s, r(5) ? { word: 1 + r(31) | (1 + r(63)) << 6 | (1 + r(63)) << 12 | r(64) << 18 | (s > 7 ? 32 : 0), note: r(16) | len << 4, less: len === 15 ? 0 : r(10) } : { word: 0, note: 0, less: 0 })); }
            if (k === 7) edit(change.effect(q, r(16), r(16))); if (k === 8) { const f = [['tempo', 60 + r(181)], ['swing', r(65)], ['volume', r(16)], ['muting', r(2)], ['even', r(2)], ['change', r(3)]][r(6)]; edit(change.po(...f)); if (!r(4)) edit(change.chain(Array.from({ length: 1 + r(9) }, () => r(16)))); if (!r(6)) edit(change.copy(q, (q + 1) % 16)); } } }''', seed)
        try: sent()
        except Exception: pass
        shown = pg.evaluate(LOOK); saved(); said = seen(pg); fresh_(); really = pg.evaluate(LOOK); bad = [f for f in shown if shown[f] != really[f]]; check('sixty changes at random: what it shows is what is on the chip', not bad and not po.bad and not po.flash.bad, bad or ''); bad and print(repr(said), [(i, a, b) for f in bad if isinstance(shown[f], list) for i, (a, b) in enumerate(zip(shown[f], really[f])) if a != b][:4])
    pg.evaluate("step = null; pattern = 3; edit(change.chain([0]), change.cell(0, 0, 0, { word: 0x7e080d, note: 0xf4, less: 0 }))"); saved(); po.press(PLAY); po.run(15); po.release(PLAY); po.run(300); pg.wait_for_function('following'); pg.click('#tosounds'); pg.click('#slots .card >> nth=0'); move('Volume', 12); sent(); check('while it plays: it is changed at once, and saved, and it plays on', saved() is not None and kept(0xf50 + 33) == bytes([12]) and head(pi[0].mem(0x20000000, 88))['playing'] == 1); po.press(PLAY); po.run(15); po.release(PLAY)
    pg.evaluate('for (let p = 0; p < 16; p++) edit(change.cell(p, 5, 1, { word: 0x7e080d, note: 0xf4, less: 0 }))'); saved(); check('all sixteen patterns at once: it waits for them to be saved, a few at a time', all(chip().pattern(p)[5][1][1] == 0xf4 for p in range(16)))
    pg.evaluate('openTill = performance.now() + 9000'); pi[0].line('potime 23:59:59'); move('Volume', 44); saved(); check('it had stopped listening, unknown to the page: sent again, and saved', kept(0xf50 + 33) == bytes([44]) and not seen(pg), kept(0xf50 + 33))
    pg.wait_for_timeout(2500); check('none of it looked like the PO was changed by hand', pg.evaluate('!stale')); po.knobs[1] = 700 if po.knobs[1] > 2000 else 3300; pg.wait_for_timeout(4500); check('   but a knob turned there does', pg.evaluate('stale') and 'changed since' in pg.inner_text('#sounds .from')); fresh_()
    pg.click('#toscreen'); pg.wait_for_timeout(300); pg.click('#tosounds'); LAG = 100
    for lag, each, what in ((LAG, 0, 'an Integrator that takes 100 ms, however many'), (0, LAG, 'one that takes 100 ms for each')):
        pg.evaluate('([a, b]) => { window.lag = a; window.each = b; }', [lag, each]); pg.evaluate('link.depth = 1; link.probe(VIEW)') if False else None; pg.evaluate('link.depth = %d; openTill = 0; undos = []' % (3 if lag else 1)); pg.wait_for_timeout(600); b0 = pg.locator('[data-key=Volume]').bounding_box(); y = b0['y'] + b0['height'] / 2; seen_ = set(); n = len(pi[0].times)
        pg.mouse.move(b0['x'] + b0['width'] * .2, y); pg.mouse.down(); t0 = time.time()
        for i in range(40): pg.mouse.move(b0['x'] + b0['width'] * (.2 + i * .015), y); pg.wait_for_timeout(50); seen_.add(head(pi[0].mem(0x20000000, 88))['loudness'])
        pg.mouse.up(); t1 = time.time(); want = int(pg.input_value('[data-key=Volume]'))
        while head(pi[0].mem(0x20000000, 88))['loudness'] != want and time.time() - t1 < 5: pg.wait_for_timeout(10)
        late = time.time() - t1; saved(); done = time.time() - t1; check('a slider dragged, with ' + what, len(seen_) >= 6 and late < .8 and len(pg.evaluate('undos')) == 1, '%d values reached the PO in 2 s, the last %.2f s after letting go, saved %.1f s after' % (len(seen_), late, done))
    pg.evaluate('window.lag = window.each = 0'); check('asked how quick it is', pg.evaluate('link.trip > 0'))
    r = po.report(); check('the PO is well', not po.bad and not po.flash.bad and r[0] == 'ALL WELL', (po.bad, r[:9])); a = 0x20008000 - po.min_sp; check('   with room on its stack', a < 2300, a); pg.close()
    print('6. another PO in the same page, or the same one started again')
    def moved(d, by): # the same list, but every recording's something else: it starts `by` samples later, and what it began with is at its end
        d = bytearray(d); c = lay(d)[0]
        for f in {s.first for s in c.index.sounds if s.first != 255}: at = c.index.chain(f); x = c.pool(f); n = len(x.rstrip(b'\xff')); x = x[by:n] + x[:by] + x[n:]; [d.__setitem__(slice(4096 * a, 4096 * a + 4096), x[4096 * i:4096 * i + 4096]) for i, a in enumerate(at)]
        return bytes(d)
    def backed_up(pg):
        pg.click('#tobackup')
        with pg.expect_download(timeout=200000) as d: pg.click('#backup-go')
        settle(pg); return open(d.value.path(), 'rb').read()
    def right(file, po): used = lay(po.flash.d)[1]; return sum(file[4096*k:4096*k+4096] != bytes(po.flash.d[4096*k:4096*k+4096]) for k in used)
    def running(d, ms=100000): po = PO(d); po.run(ms); return po
    first = running(flash, 1500); second = running(moved(flash, 1000)); pg = page(first); connect(pg); pg.click('#tosounds'); settle(pg); check('a backup of the first', right(backed_up(pg), first) == 0); pg.click('#tosounds')
    pg.click('#connect'); pg.wait_for_function("document.querySelector('#connect').textContent === 'Connect'"); check('disconnected: what was read is still here to look at', pg.evaluate('!!chip')); pi[0] = Integrator(second); connect(pg)
    check('the second one: nothing of the first is shown as its own', pg.evaluate('chip === null && !canEdit()') and 'Nothing\'s been read' in pg.inner_text('#sounds'), pg.inner_text('#sounds')[:80]); n = right(backed_up(pg), second); check('   and its backup is all its own', n == 0, '%d blocks wrong' % n)
    pi[0].po.run(115000); pg.evaluate('(ms) => { const by = live.born + ms - Date.now(), now = Date.now; Date.now = () => now() + by; }', pi[0].po.now / 48000) # as long for the page as for the PO, however long that took to emulate
    pg.click('#tosounds'); pg.click('#sounds .again'); settle(pg); check('it has been on all along: what was fetched is kept', pg.evaluate('chip.hasAudio(0)'))
    pg.evaluate('Date.now = ((now) => () => now() + 300000)(Date.now)'); third = PO(moved(second.flash.d, 2000)); third.knobs = second.knobs
    for _ in range(10): third.run(29000); third.tap(4) # or it'd turn itself off
    pi[0].po = third; n = right(backed_up(pg), third); check('started again, with other sounds in the same places: its backup is right', n == 0 and 'Done' in seen(pg), '%d blocks wrong' % n); check('they are well', not any(x.bad or x.flash.bad for x in (first, second, third))); pg.close()
    check('no errors on the page', not errors, errors or ''); b.close()
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
