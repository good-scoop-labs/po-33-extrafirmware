#!/usr/bin/env python3
"""The install page in Chrome, with a made-up Integrator and PO that do what the real ones' commands say. Nothing here has touched a real one.
pip install playwright. python3 test_install.py [folder for pictures]"""
import base64, os, re, struct, sys, time, zlib
from playwright.sync_api import sync_playwright
HERE = os.path.dirname(os.path.abspath(__file__)); OUT = sys.argv[1] if len(sys.argv) > 1 else None
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
IMAGE = open(HERE + '/../firmware/sampler.bin', 'rb').read(); VERSION = IMAGE[0x120:0x148].split(b'\0')[0].decode()
class PO:
    def __init__(s, locked=True, flash=None, **faults):
        s.locked = locked; s.flash = flash; s.faults = faults; s.log = []; s.kept = None; s.need = 0; s.got = b''; s.pressed = True; s.stuck = faults.get('stuck', 0); s.khz = 100; s.erased = 0
    def info(s):
        f = s.flash
        if s.locked: return 'po error: locked'
        if not f or f[0x100:0x104] != b'POFW': return 'po firmware unknown'
        t = lambda a, n: f[a:a+n].split(b'\0')[0].decode()
        return 'po firmware app=%s model=%s version=%s image_bytes=%d data_top_bytes=%d built=%s' % (t(0x108, 16), t(0x118, 8), t(0x120, 40), *struct.unpack('<II', f[0x160:0x168]), t(0x148, 24))
    def write(s, raw):
        out = []
        if s.need:
            s.got += raw; s.need -= len(raw)
            if s.need <= 0: s.need = 0; s.kept = s.got; out.append('recv done crc=0x%08x' % (zlib.crc32(s.got) ^ (1 if s.faults.pop('spoilt', 0) else 0)))
            return out
        for line in raw.decode().strip().split('\n'): out += s.line(line)
        return out
    def line(s, line):
        s.log.append(line); w = line.split()
        if s.faults.get('old') and w[0] == 'po': return ['parse error: unknown command']
        if line == 'po status':
            if s.faults.get('state'): return [s.faults['state']]
            if s.locked or s.stuck: s.stuck -= not s.locked; return ['po locked idcode=0x2ba01477']
            return ['po unlocked idcode=0x2ba01477 family=74 part=890 flash_kb=%d ram_kb=32 unique=0x1' % s.faults.get('kb', 256)]
        if line == 'po info': return [s.info()]
        if w[0] == 'poclock': s.khz = int(w[1]); return ['po clock %d kHz' % s.khz]
        if line == 'po unlock':
            if not s.locked: return ['po unlock: already unlocked']
            if not s.pressed: return ['po confirm: press NONSTOP', 'po unlock cancelled']
            s.locked = False; s.flash = None; s.erased += 1; return ['po confirm: press NONSTOP', 'po unlock done']
        if w[0] == 'recv': s.need = int(w[2]); s.got = b''; return ['recv ready']
        if line == 'po flash':
            if s.locked: return ['po error: locked']
            n = (len(s.kept) + 2047) // 2048; bad = s.faults.get('fails', ())
            if s.khz in bad: s.flash = None; return ['po flashing 1/%d' % n, 'po error: page 1 did not verify']
            if s.faults.get('slow'): time.sleep(1)
            s.flash = s.kept; return ['po flashing %d/%d' % (i + 1, n) for i in range(n)] + ['po flashed %d bytes' % len(s.kept)]
        if w[0] == 'poread': return ['poread error: none here']
        return ['parse error: unknown command']
po = None
MOCK = """(() => { let open = false; const port = { async open() { if (open) throw new Error('open already'); open = true; let to; this.readable = new ReadableStream({ start(c) { to = c; } });
  this.writable = new WritableStream({ async write(b) { let s = ''; for (const x of b) s += String.fromCharCode(x); const r = await window.pi(btoa(s)); if (r.length) to.enqueue(new TextEncoder().encode(r.map((l) => l + '\\r\\n').join(''))); } }); }, async setSignals() {}, async close() { open = false; } };
  Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => port }, configurable: true }); })();"""
with sync_playwright() as p:
    b = p.chromium.launch(executable_path=os.environ.get('CHROME', '/usr/bin/google-chrome'), args=['--no-sandbox']); errors = []
    def page(device, **view):
        global po
        po = device; pg = b.new_page(viewport=dict(width=1000, height=1080, **view)); pg.on('pageerror', lambda e: errors.append(str(e))); pg.expose_function('pi', lambda s: po.write(base64.b64decode(s))); pg.add_init_script(MOCK); pg.goto('file://' + HERE + '/screen_app.html'); return pg
    def shot(pg, name):
        if OUT: os.makedirs(OUT, exist_ok=True); pg.screenshot(path='%s/%s.png' % (OUT, name), full_page=True)
    text = lambda pg, i: pg.inner_text('#' + i)
    def settled(pg): pg.wait_for_function("!document.querySelector('#check').disabled", timeout=60000)
    def look(pg): pg.click('#check'); settled(pg)
    def run(pg): pg.click('#go'); pg.wait_for_timeout(50); settled(pg)
    pg = page(PO()); shot(pg, 'screen'); box = lambda i: pg.locator('#' + i).bounding_box(); check('there is a tab for it, beside the others', abs(box('toinstall')['y'] - box('tobackup')['y']) < 2 and 0 <= box('toinstall')['x'] - box('tobackup')['x'] - box('tobackup')['width'] < 30)
    pg.click('#toinstall'); check('it goes to a page of its own', pg.is_visible('#install') and not pg.is_visible('#screen')); check('nothing can be installed before the PO is looked at', pg.is_disabled('#go')); shot(pg, 'install')
    pg.go_back(); check("the browser's own Back goes back", pg.is_visible('#screen') and not pg.is_visible('#install')); pg.click('#toinstall')
    print('1. a new PO'); look(pg); check('it says what it is, and what installing does', 'original firmware' in text(pg, 'found') and pg.is_visible('#erases') and 'for good' in text(pg, 'erases')); check('and waits for a yes', pg.is_disabled('#go') and text(pg, 'go') == 'Erase and install'); shot(pg, 'new'); check('only looked so far', po.log == ['po status'], po.log)
    pg.check('#sure'); po.pressed = False; run(pg); check('NONSTOP not pressed: nothing changed', po.locked and not po.erased and 'Nothing was changed' in text(pg, 'did'), text(pg, 'did')); check('it has to be said again', pg.is_disabled('#go'))
    po.pressed = True; look(pg); pg.check('#sure'); run(pg); check('pressed: erased once, then installed, every byte of it', po.erased == 1 and po.flash == IMAGE, text(pg, 'did')); check('it says so', text(pg, 'did') == 'Done. The PO is running %s.' % VERSION); check('and leaves the line slow again', po.khz == 100); shot(pg, 'done')
    pg.click('#watch'); pg.wait_for_timeout(400); check("then the PO's screen", pg.is_visible('#screen') and any(l.startswith('poread') for l in po.log))
    pg = page(PO(False, slow=1)); pg.click('#toinstall'); look(pg); pg.click('#go'); pg.wait_for_timeout(200); pg.go_back(); pg.wait_for_timeout(100); check("Back, half way through: it stays, and goes on", pg.is_visible('#install')); settled(pg); check('   to the end', po.flash == IMAGE); pg.click('#toscreen'); check('   and then the button works', pg.is_visible('#screen'))
    print('2. one with custom firmware'); pg = page(PO(False, IMAGE.replace(VERSION.encode(), b'sampler-0.15'.ljust(len(VERSION), b'\0')))); pg.click('#toinstall'); look(pg); check('it says which, with no warning about erasing', '0.15' in text(pg, 'found') and not pg.is_visible('#erases')); run(pg); check('installed over it', po.flash == IMAGE and 'po unlock' not in po.log)
    pg = page(PO(False)); pg.click('#toinstall'); look(pg); run(pg); check('a blank one, as after an install that was cut off', po.flash == IMAGE, text(pg, 'did'))
    print('3. a file of your own'); own = bytearray(IMAGE + bytes(400)); own[0x120:0x148] = b'mine-1'.ljust(40, b'\0'); own[0x160:0x164] = struct.pack('<I', len(own)); own = bytes(own); pg = page(PO()); pg.click('#toinstall'); look(pg)
    give = lambda data, name='x.bin': (pg.set_input_files('#file', dict(name=name, mimeType='application/octet-stream', buffer=data)), pg.wait_for_timeout(150))
    give(own, 'mine.bin'); check('it says what it is', 'mine.bin: mine-1' in text(pg, 'othername') and pg.is_checked('#other')); pg.check('#sure'); run(pg); check('onto a new PO', po.flash == own and 'mine-1' in text(pg, 'did'), text(pg, 'did'))
    for name, data, word in (('cut short', IMAGE[:90000], "isn't all there"), ("another model's", IMAGE[:0x118] + b'PO24\0\0\0\0' + IMAGE[0x120:], 'PO-24'), ('a picture', b'\x89PNG' + bytes(range(256)) * 40, "isn't firmware"), ('too big', IMAGE + bytes(200000), '256 KB'), ('empty', b'', 'too small')):
        give(data); check('%s: refused, and it goes back to its own' % name, word in text(pg, 'did') and pg.is_checked('#ours'), text(pg, 'did'))
    bare = IMAGE[:0x100] + bytes(128) + IMAGE[0x180:]; give(bare, 'bare.bin'); check("one that doesn't say what it is: it says to be sure", 'be sure' in text(pg, 'othername')); po.locked = False; look(pg); run(pg); check('   but it can be', po.flash == bare and text(pg, 'did').startswith('Done'))
    print('4. trouble')
    for name, device, word in (('no PO', PO(state='po absent'), 'No PO is answering'), ('playing', PO(state='po busy'), 'playing'), ('an old Integrator', PO(old=1), 'too old'), ('a smaller PO', PO(False, kb=128), "isn't a PO-33"), ('a PO-24', PO(False, IMAGE[:0x118] + b'PO24\0\0\0\0' + IMAGE[0x120:]), 'PO-24')):
        pg = page(device); pg.click('#toinstall'); look(pg); check('%s: it says so, and nothing can be installed' % name, word in text(pg, 'found') and pg.is_disabled('#go'), text(pg, 'found'))
    pg = page(PO(False, spoilt=1)); pg.click('#toinstall'); look(pg); run(pg); check('the file spoilt on the way to the Integrator: the PO is left alone', 'po flash' not in po.log and 'damaged' in text(pg, 'did')); look(pg); run(pg); check('   and again, well', po.flash == IMAGE)
    pg = page(PO(False, fails=(500,))); pg.click('#toinstall'); look(pg); run(pg); check('too quick for it: slower, by itself', po.flash == IMAGE and po.log.count('po flash') == 2, text(pg, 'did'))
    pg = page(PO(fails=(500, 100))); pg.click('#toinstall'); look(pg); pg.check('#sure'); run(pg); check('a bad connection: it says that it can be done again', "won't start until it does" in text(pg, 'did') and pg.is_disabled('#go')); po.faults = {}; look(pg); check('   it is erased by then, so there is no more to warn about', not pg.is_visible('#erases')); run(pg); check('   and it can', po.flash == IMAGE)
    pg = page(PO(stuck=2)); pg.click('#toinstall'); look(pg); pg.check('#sure'); run(pg); check('it goes on looking locked for a while: it waits', po.flash == IMAGE and po.erased == 1, text(pg, 'did'))
    pg = page(PO(stuck=99)); pg.click('#toinstall'); look(pg); pg.check('#sure'); run(pg); check('or for good: take the batteries out', 'batteries out' in text(pg, 'did'), text(pg, 'did'))
    ph = b.new_page(viewport=dict(width=390, height=800)); ph.add_init_script("delete Navigator.prototype.serial"); ph.goto('file://' + HERE + '/screen_app.html#install'); ph.wait_for_timeout(300); check('on a phone: it says to use a computer, and fits', 'computer' in ph.inner_text('#found') and ph.is_disabled('#check') and ph.evaluate('document.documentElement.scrollWidth') <= 390); shot(ph, 'phone')
    check('no errors on the page', not errors, errors or ''); b.close()
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
