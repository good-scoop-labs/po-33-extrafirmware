#!/usr/bin/env python3
"""Sounds dropped on a slot, and whole backups, sent to an emulated PO that runs the real firmware, through a made-up Integrator that installs what it's given.
pip install playwright unicorn numpy pyelftools. python3 test_send.py [folder for pictures]"""
import base64, io, os, struct, sys, time, wave, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = sys.argv[1] if len(sys.argv) > 1 else None; PARTS = os.environ.get('PARTS', '123456')
source = open(HERE + '/test_book.py').read(); arg = sys.argv; sys.argv = sys.argv[:1]; exec(source[:source.index('MOCK = ')]); OUT = arg[1] if len(arg) > 1 else None
MOCK = """(() => { const port = { async open() { let to; this.readable = new ReadableStream({ start(c) { to = c; } }); this.writable = new WritableStream({ async write(b) { let s = ''; for (const x of b) s += String.fromCharCode(x); const r = await window.pi(btoa(s)); if (r.length) to.enqueue(new TextEncoder().encode(r.map((l) => l + '\\\\r\\\\n').join(''))); } }); }, async setSignals() {}, async close() {} };
  Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => port }, configurable: true }); })();""".replace('\\\\', '\\')
REALCHIP = open(os.environ.get('BACKUP') or next((p for p in (HERE + '/../firmware/chip.bin', HERE + '/../chip/chip.bin') if os.path.exists(p)), ''), 'rb').read()
def lay(d): c = Chip(bytes(d)); return c, {b for f in {s.first for s in c.index.sounds if s.first != 255} for b in c.index.chain(f)} | set(c.index.pattern_blocks) | {c.index_block, 255}
class Installer(Integrator):
    """And it installs: another PO, with that in its flash, and the same memory chip"""
    def __init__(s, po, **faults): super().__init__(po, **faults); s.need = 0; s.got = b''; s.file = None; s.flashed = []; s.after = []
    def write(s, raw):
        if s.need:
            s.got += raw; s.need -= len(raw)
            if s.need <= 0: s.need = 0; s.file = s.got; return ['recv done crc=0x%08x' % zlib.crc32(s.got)]
            return []
        out = []
        for line in raw.decode().strip().split('\n'): out += s.line(line)
        return out
    def does(s, line, w, po):
        if s.faults.get('dead'): return [w[0] + ' error: no answer']
        if w[0] == 'recv': s.need = int(w[2]); s.got = b''; return ['recv ready']
        if line == 'po flash':
            n = (len(s.file) + 2047) // 2048
            if s.faults.get('flash'): s.faults['flash'] -= 1; return ['po flashing 1/%d' % n, 'po error: page 1 did not verify']
            f = s.file; assert f[:0x160] == IMAGE[:0x160] and f[0x164:len(IMAGE)] == IMAGE[0x164:] and len(f) <= 204 * 1024; s.flashed.append(len(f)); s.start(bytes(po.flash.d)); return ['po flashing %d/%d' % (i + 1, n) for i in range(n)] + ['po flashed %d bytes' % len(f)]
        if w[0] == 'potime' and s.faults.get('cut') is not None: # the batteries come out while it's being put away
            t = [int(x) for x in w[1].split(':')]
            if t == [0, 5, 1]:
                r = super().does(line, w, po); ms = s.faults.pop('cut'); po.run(ms); s.start(bytes(po.flash.d)); return r
        return super().does(line, w, po)
    def start(s, d, plain=False):
        k = s.po.knobs; s.po = PO(d); s.po.knobs = k; n = len(IMAGE)
        if s.file and not plain: x = np.frombuffer(s.file, np.uint8); s.po.image[n:len(x)] = x[n:]
        s.po.run(300)
def sound(seconds, hz, rate=44100, level=.5, channels=1, bits=16, rng=np.random.default_rng(4)):
    t = np.arange(int(seconds * rate)) / rate; x = level * np.sin(2 * np.pi * hz * t) * np.minimum(1, 20 * (seconds - t)); f = io.BytesIO(); w = wave.open(f, 'wb'); w.setnchannels(channels); w.setsampwidth(2); w.setframerate(rate); w.writeframes(np.repeat((x * 32767).astype('<i2'), channels).tobytes()); w.close(); return f.getvalue()
def tone(x, hz, rate): n = np.arange(len(x)); return 2 * abs(np.dot(x, np.exp(-2j * np.pi * hz / rate * n))) / len(x)
def played(d, slot, slice=0): c = Chip(bytes(d)); s = c.index.sounds[slot if slot < 8 else 8 + 16 * (slot - 8) + slice]; return None if s.first == 255 else np.array(pcm(c.index and c.pool(s.first)[s.start:s.end + 1]), float)
kept = lambda d, at, n=1: bytes(d[4096 * Chip(bytes(d)).index_block + at:][:n])
sums = lambda d: {i: (len(x), zlib.crc32(x.tobytes())) for i in range(136) for x in [played(d, i if i < 8 else 8 + (i - 8) // 16, (i - 8) % 16 if i >= 8 else 0)] if x is not None}
with sync_playwright() as p:
    b = p.chromium.launch(executable_path=os.environ.get('CHROME', '/usr/bin/google-chrome'), args=['--no-sandbox']); errors = []; pi = [None]
    def page(d, **faults):
        po = PO(d); po.run(1500); pi[0] = Installer(po, **faults); pg = b.new_page(viewport=dict(width=1100, height=1000), accept_downloads=True); pg.on('pageerror', lambda e: errors.append(str(e))); pg.expose_function('pi', lambda l: pi[0].write(base64.b64decode(l))); pg.add_init_script(MOCK); pg.goto('file://' + HERE + '/screen_app.html')
        pg.click('#connect'); pg.wait_for_function("/^Live/.test(document.querySelector('#status').textContent)", timeout=20000); pg.click('#tosounds'); settle(pg); return pg
    shot = lambda pg, name: OUT and (os.makedirs(OUT, exist_ok=True), pg.screenshot(path='%s/%s.png' % (OUT, name), full_page=True))
    seen = lambda pg: pg.inner_text('main:not([hidden]) .notice'); settle = lambda pg, ms=200000: pg.wait_for_function('!loading && !todo.length && !sending && !changed', timeout=ms)
    def drop(pg, slot, files):
        pg.evaluate("""([slot, files]) => { const t = new DataTransfer(); for (const [name, s] of files) t.items.add(new File([Uint8Array.from(atob(s), (c) => c.charCodeAt(0))], name)); const c = document.querySelectorAll('#slots .card')[slot]; for (const e of ['dragover', 'drop']) c.dispatchEvent(new DragEvent(e, { dataTransfer: t, bubbles: true, cancelable: true })); }""", [slot, [(n, base64.b64encode(x).decode()) for n, x in files]]); pg.wait_for_timeout(500)
    def send(pg): pg.click('text=Send to the PO'); pg.wait_for_function('loading'); settle(pg)
    now = lambda: bytes(pi[0].po.flash.d); chosen = lambda pg, i: pg.click('#slots .card >> nth=%d' % i)
    well = lambda: not pi[0].po.bad and not pi[0].po.flash.bad

    if '1' in PARTS:
        print('1. one sound'); was = sums(REALCHIP); pg = page(REALCHIP); shot(pg, 'send-before'); empty = next(i for i in range(8) if i not in was); drop(pg, empty, [('kick drum.wav', sound(.8, 440))]); check('dropped: it waits to be sent', 'kick drum.wav' in pg.inner_text('#slots') and 'not sent yet' in pg.inner_text('#slots') and not pi[0].flashed); shot(pg, 'send-staged')
        codes = bytes(pg.evaluate('[...staged.values()][0].codes')); x = np.array(pcm(codes), float); check('changed to the PO\'s own kind: the right length, pitch and loudness', abs(len(x) - .8 * 23437.5) < 60 and abs(tone(x[2000:12000], 440, 23437.5) / (.97 * 32768) - 1) < .02, (len(x), round(tone(x[2000:12000], 440, 23437.5)))); r = x[2000:12000] - 0; n = np.arange(len(r)); fit = 2 * np.dot(r, np.exp(-2j * np.pi * 440 / 23437.5 * n)) / len(r); noise = r - np.real(fit * np.exp(2j * np.pi * 440 / 23437.5 * n)); check('   and clean', 10 * np.log10((r ** 2).mean() / (noise ** 2).mean()) > 34, '%.1f dB' % (10 * np.log10((r ** 2).mean() / (noise ** 2).mean())))
        t0 = time.time(); send(pg); check('sent', 'Done' in seen(pg), seen(pg)); d = now(); check('it is there, every sample', played(d, empty) is not None and (played(d, empty) == x).all()); got = sums(d); check('and all that was there still is', {k: v for k, v in got.items() if k != empty} == was); check('patterns too', all(Chip(d).pattern(p) == Chip(REALCHIP).pattern(p) for p in range(16)) and kept(d, 0x700, 2048) == kept(REALCHIP, 0x700, 2048)); check('in one trip', len(pi[0].flashed) == 1, pi[0].flashed); shot(pg, 'send-done')
        a = len(pi[0].po.out); po = pi[0].po; po.press(SOUND); po.press(empty); po.run(300); po.release(empty); po.release(SOUND); check('the PO plays it', abs(tone(np.array(po.out[a + 3000:a + 12000], float)[:, 0], 440, 46875)) > 1500); check('and is well', well() and po.report()[0] == 'ALL WELL', po.report()[:9]); c = head(pi[0].mem(0x20000000, 88))['clock']; lt = time.localtime(); check('its clock is right', c == 0xffff or abs(c - lt.tm_hour * 60 - lt.tm_min) <= 2, c)
        chosen(pg, empty); pg.click('[data-key=delete]'); pg.click('[data-key=delete]'); settle(pg); check('deleted again', empty not in sums(now()) and sums(now()) == was); pg.close()

    if '2' in PARTS:
        print('2. several, of every kind'); pg = page(REALCHIP); files = [('a.wav', sound(.3, 300, 48000, .1, 2)), ('b.wav', sound(1.1, 700, 22050, .9)), ('c.wav', sound(.05, 2000, 96000, .02))]; drop(pg, 5, files); drop(pg, 13, [('d.wav', sound(.9, 500))]); check('three on 6, and one on 14: 6, 7, 8 and 14', sorted(pg.evaluate('[...staged.keys()]')) == [5, 6, 7, 13]); drop(pg, 15, [('e.wav', files[0][1]), ('f.wav', files[0][1])]); check('more than there are slots: it says so', 'f.wav' in seen(pg), seen(pg))
        drop(pg, 3, [('not a sound.txt', b'hello')]); check('something that is not a sound: it says so', "isn't a sound" in seen(pg), seen(pg)); drop(pg, 3, [('silence.wav', sound(1, 100, level=0))]); check('silence: it says so', 'nothing to hear' in seen(pg)); check('   and the others wait still', pg.evaluate('staged.size') == 5)
        pg.click('text=Low, half the room'); pg.wait_for_timeout(600); send(pg); d = now(); check('sent, at LO', 'Done' in seen(pg) and all(kept(d, 0xf24 + (i >> 2))[0] >> 2 * (i & 3) & 3 == 2 for i in (5, 6, 7)), seen(pg)); check('the right pitches', all(tone(played(d, s)[100:500], hz, 11718.75) > 12000 for s, hz in ((5, 300), (6, 700), (7, 2000))), [round(tone(played(d, s)[100:500], hz, 11718.75)) for s, hz in ((5, 300), (6, 700), (7, 2000))]); s = [Chip(d).index.sounds[8 + 16 * 5 + i] for i in range(16)]; check('the drum is in sixteen', all(x.first != 255 for x in s) and s[0].start == 0 and all(a.end < b_.start or a.end + 1 == b_.start for a, b_ in zip(s, s[1:])), [x.start for x in s][:4]); check('well', well()); pg.close()

    if '3' in PARTS:
        print('3. more than one trip'); pg = page(REALCHIP); drop(pg, 6, [('long.wav', sound(4.2, 333))]) ; check('it says how many', '2 trips' in pg.inner_text('#staged'), pg.inner_text('#staged')[-200:].replace('\n', ' ')); codes = bytes(pg.evaluate('[...staged.values()][0].codes')); send(pg)
        fits = 'Done' in seen(pg); check('sent, or it says that there is no room', fits or 'too much' in seen(pg), seen(pg)); 
        if fits: d = now(); check('every sample of it', (played(d, 6) == np.array(pcm(codes), float)).all() and len(pi[0].flashed) == 2, pi[0].flashed); check('and what was there', {k: v for k, v in sums(d).items() if k != 6} == {k: v for k, v in sums(REALCHIP).items() if k != 6})
        pg.close(); blank = make_chip(); pg = page(blank); drop(pg, 2, [('long.wav', sound(12.5, 333))]); codes = bytes(pg.evaluate('[...staged.values()][0].codes')); send(pg); d = now(); check('12.5 s, over a sound that was there', 'Done' in seen(pg) and (played(d, 2) == np.array(pcm(codes), float)).all(), (seen(pg), len(pi[0].flashed))); check('and the rest', {k: v for k, v in sums(d).items() if k != 2} == {k: v for k, v in sums(blank).items() if k != 2}); check('well', well())
        full = d; drop(pg, 2, [('longer.wav', sound(30, 444))]); codes = bytes(pg.evaluate('[...staged.values()][0].codes')); send(pg); d = now(); check('30 s in the place of that, when there is only room without it', 'Done' in seen(pg) and played(d, 2) is not None and len(played(d, 2)) == len(codes) and (played(d, 2) == np.array(pcm(codes), float)).all(), (seen(pg), len(pi[0].flashed))); check('and the rest still', {k: v for k, v in sums(d).items() if k != 2} == {k: v for k, v in sums(blank).items() if k != 2}); before = sums(d)
        drop(pg, 5, [('too long.wav', sound(20, 444))]); send(pg); check('more than there is room for: it says how much, and nothing changes', 'too much' in seen(pg) and sums(now()) == before and pg.evaluate('staged.size') == 1, seen(pg)); pg.close()

    if '4' in PARTS:
        print('4. trouble'); wav = [('x.wav', sound(1, 440))]; was = sums(REALCHIP); empty = next(i for i in range(8) if i not in was)
        pg = page(REALCHIP, flash=1); drop(pg, empty, wav); send(pg); check('it did not install the first time: slower', 'Done' in seen(pg) and empty in sums(now()), seen(pg)); pg.close()
        pg = page(REALCHIP, flash=9); drop(pg, empty, wav); send(pg); check('nor at all: it says what to do', 'Install firmware tab' in seen(pg) and sums(now()) == was and pg.evaluate('staged.size') == 1, seen(pg)); pg.close()
        for cut in (3, 40, 90, 170, 260, 330, 380, 400, 420, 450): 
            pg = page(REALCHIP, cut=cut); drop(pg, empty, wav); send(pg); got = sums(now()); rest = {k: v for k, v in got.items() if k != empty}; again = 'Done' in seen(pg); check('the power goes %d ms into putting it away: what was there is, and it carries on by itself' % cut, rest == was and empty in got and again and len(pi[0].flashed) == 1 and well(), seen(pg))
            pg.close()
        pg = page(REALCHIP); po = pi[0].po; po.press(PLAY); po.run(15); po.release(PLAY); po.run(200); drop(pg, empty, wav); send(pg); check('playing: it asks for it to be stopped, and nothing is installed', 'Stop it' in seen(pg) and not pi[0].flashed and pg.evaluate('staged.size') == 1, seen(pg)); po.press(PLAY); po.run(15); po.release(PLAY); po.run(1500); send(pg); check('   and then it works', 'Done' in seen(pg), seen(pg)); pg.close()

    if '5' in PARTS:
        print('5. a whole backup'); other = PO(make_chip()); other.run(1500); other.knobs[0] = 900; other.run(3500); other = bytes(other.flash.d)
        for name, on, backup in (('his chip, onto a made-up one', other, REALCHIP), ('the other way', REALCHIP, other), ('the same one', REALCHIP, REALCHIP)):
            c, used = lay(backup); body = bytes(b''.join(backup[4096*k:4096*k+4096] if k in used else b'\xff' * 4096 for k in range(256))); t = b'{"what":"PO-33 backup","crc":%d}' % zlib.crc32(body); file = body + t + struct.pack('<I', len(t)) + b'PO33BKUP'; pg = page(on); pg.click('#tobackup'); pg.set_input_files('#put-file', dict(name='mine.po33', mimeType='application/octet-stream', buffer=file)); pg.wait_for_timeout(400); check('%s: it asks first' % name, 'replaces everything' in pg.inner_text('#put') and not pi[0].flashed, pg.inner_text('#put')[:140]); shot(pg, 'put-ask')
            with pg.expect_download(timeout=200000) as dl: pg.click('text=Replace everything')
            settle(pg, 400000); saved = open(dl.value.path(), 'rb').read(); check('   what was there is saved first', dl.value.suggested_filename.startswith('PO-33 before backup') and sums(saved[:1 << 20]) == sums(on), dl.value.suggested_filename); d = now(); check('   done', 'Done' in seen(pg), (seen(pg), pi[0].flashed)); check('   every sound, pattern and setting', sums(d) == sums(backup) and all(Chip(d).pattern(p) == Chip(backup).pattern(p) for p in range(16)) and all(kept(d, a, n) == kept(backup, a, n) for a, n in ((0x539, 129), (0x5be, 129), (0x641, 16), (0x700, 2048), (0xf50 + 4, 1), (0xf50 + 32, 64)))); po = pi[0].po; po.run(3000); check('   the PO is well', well() and po.report()[0] == 'ALL WELL', po.report()[:4]); shot(pg, 'put-done')
            po.tap(3); po.run(200); n = Chip(now()).index.count; po.knobs[1] = 500 if po.knobs[1] > 2000 else 3500; po.run(4000); check('   and goes on saving', Chip(now()).index.count > n and sums(now()) == sums(backup)); pg.close()

    if '6' in PARTS:
        print('6. backups of a PO that is full, or nearly'); rng = np.random.default_rng(8)
        def full(n, tempo): # eight sounds, of n blocks in all, and patterns of its own
            d = bytearray(b'\xff' * (1 << 20)); like = make_chip(); x = bytearray(like[250 * 4096:251 * 4096]); used = [1 + i for i in range(n + 4)]; at = 0; x[8:0x108] = b'\xff' * 256; x[0x108:0x208] = b'\xff' * 256; x[0x208:0x538] = b'\xff' * 816; x[8 + 242:8 + 255] = b'\xfd' * 13; x[8 + 250] = 0xfc; x[0x539] = tempo
            for i in range(8):
                mine = used[at:at + n // 8 + (i < n % 8)]; at += len(mine); x[0x208 + 6 * i:0x20e + 6 * i] = ((len(mine) * 4096 - 1) << 20 | mine[0] << 40).to_bytes(6, 'little')
                for a, b_ in zip(mine, mine[1:] + [255]): x[8 + a] = 0xfe; x[0x108 + a] = b_; d[4096 * a:4096 * a + 4096] = rng.integers(1, 255, 4096, np.uint8).tobytes()
            for i, a in enumerate(used[n:]): x[8 + a] = 0xfe; x[0x5ba + i] = a; d[4096 * a:4096 * a + 4096] = like[4096 * (200 + i):4096 * (201 + i)]
            d[4096 * used[n + 3] + 3] = 0x34; d[4096 * used[n] + 9:4096 * used[n] + 12] = bytes([13, 8, tempo]); d[4096 * used[n + 1] + 5] = d[4096 * used[n + 2] + 5] = 1; d[250 * 4096:251 * 4096] = x; return bytes(d)
        def put(pg, d):
            c, used = lay(d); body = b''.join(d[4096*k:4096*k+4096] if k in used else b'\xff' * 4096 for k in range(256)); t = b'{"crc":%d}' % zlib.crc32(body); pg.click('#tobackup'); pg.set_input_files('#put-file', dict(name='full.po33', mimeType='application/octet-stream', buffer=body + t + struct.pack('<I', len(t)) + b'PO33BKUP'))
            with pg.expect_download(timeout=200000): pg.click('#put >> text=Replace everything')
            settle(pg, 900000)
        pg = page(make_chip()); was = sums(make_chip()); x = full(236, 90); put(pg, x); check('more than fits: it says so, and nothing is deleted', "isn't room" in seen(pg) and sums(now()) == was and not pi[0].flashed, (seen(pg), len(sums(now())))); check('   nor is anything else changed', all(Chip(now()).pattern(p) == Chip(make_chip()).pattern(p) for p in range(16)))
        x = full(230, 91); put(pg, x); check('all that a PO lets you record: it goes back, onto another PO', 'Done' in seen(pg) and sums(now()) == sums(x) and all(Chip(now()).pattern(p) == Chip(x).pattern(p) for p in range(16)), (seen(pg), len(pi[0].flashed)))
        y = full(229, 92); put(pg, y); check('and another, over that one', 'Done' in seen(pg) and sums(now()) == sums(y) and all(Chip(now()).pattern(p) == Chip(y).pattern(p) for p in range(16)), seen(pg)); check('well', well())
        pg.click('#topatterns'); settle(pg)
        for p in range(3): pg.evaluate('(p) => { for (let q = p; q < 16; q += 3) edit(change.cell(q, p, 3, { word: 0x7e080d, note: 0xf4, less: 0 })); }', p); settle(pg)
        q = PO(now()); q.run(1500); check('patterns can still be saved on it, and the sounds are safe', all(Chip(now()).pattern(p)[p % 3][3][1] == 0xf4 for p in range(16)) and sums(now()) == sums(y) and q.report()[0] == 'ALL WELL' and well(), q.report()[:4]); pg.close()
        pg = page(full(236, 93)); was = sums(now()); drop(pg, 2, [('same.wav', sound(4.6, 300))]); pg.wait_for_timeout(500); send(pg); check('a sound in the place of one as long, on a PO with nothing to spare', 'Done' in seen(pg) and {k: v for k, v in sums(now()).items() if k != 2} == {k: v for k, v in was.items() if k != 2} and played(now(), 2) is not None, (seen(pg), sorted(sums(now())))); check('well', well()); pg.close()
    check('no errors on the page', not errors, errors or ''); b.close()
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
