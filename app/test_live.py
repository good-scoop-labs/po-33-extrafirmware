#!/usr/bin/env python3
"""The screen app itself, as it's sent out: its own code in Node, on a made-up Integrator that answers a line at a time, reading what an emulated PO really has in
its memory. What it draws is compared with what view.c draws of the same. It needs Node, and gcc or clang. python3 test_live.py [the .html]. test_app.py is a fuller one, in Chrome, that has not been kept up since 0.12"""
import base64, ctypes, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); PAGE = sys.argv[1] if len(sys.argv) > 1 else HERE + '/screen_app.html'; sys.argv = sys.argv[:1]; sys.path.insert(0, HERE)
from emulator import *
ok = []
def check(what, passed, detail=''): ok.append(bool(passed)); print('%s  %s%s' % ('pass' if passed else 'FAIL', what, '  (%s)' % (detail,) if detail != '' else ''), flush=True)
JS = r'''
const fs = require("fs"), [page, plan] = process.argv.slice(2), looks = JSON.parse(fs.readFileSync(plan)), js = [...fs.readFileSync(page, "utf8").matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map((m) => m[1]).join("\n");
const parts = {}, part = (id) => parts[id] ??= { id, textContent: "", className: "", hidden: false, on: {}, addEventListener(e, f) { this.on[e] = f; }, setAttribute() {}, removeAttribute() {}, classList: { toggle() {} }, append() {}, replaceChildren() {}, getContext: () => ({ drawImage() {}, createImageData: (w, h) => ({ data: new Uint8ClampedArray(w * h * 4) }), putImageData() {} }) };
globalThis.document = { getElementById: part, querySelectorAll: () => [], fullscreenEnabled: false, addEventListener() {} }; globalThis.window = globalThis; globalThis.OffscreenCanvas = class { getContext() { return part("small").getContext(); } }; globalThis.location = { hash: "" }; globalThis.addEventListener = globalThis.scrollTo = () => {}; globalThis.requestAnimationFrame = (f) => setTimeout(f, 16);
const T = Uint32Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n >>> 0; }), crc = (b) => { let c = ~0; for (const x of b) c = T[(c ^ x) & 255] ^ (c >>> 8); return ~c >>> 0; };
let now = null, to, words = 0, asked = 0, khz = [], infos = 0; const say = (s) => to.enqueue(new TextEncoder().encode(s + "\r\n"));
const port = { async open() {}, async setSignals() {}, async close() {}, readable: new ReadableStream({ start(c) { to = c; } }), writable: new WritableStream({ write(bytes) {
  for (const line of new TextDecoder().decode(bytes).trim().split("\n")) setTimeout(() => {
    const m = line.match(/^poread 0x([0-9a-f]+) (\d+)$/);
    if (line === "po info") return say(infos++ < 2 ? "po busy: stop the PO first" : "po firmware app=groove version=sampler-test");
    if (/^poclock/.test(line)) { khz.push(+line.slice(8)); return say(+line.slice(8) > 1000 ? "parse error: too fast" : "po clock " + line.slice(8)); }
    if (!m) return say("parse error"); if (now === "busy") return say("poread busy: stop the PO first"); if (!now) return say("poread error: no answer");
    words += +m[2]; asked++; const at = parseInt(m[1], 16), n = m[2] * 4, b = now.subarray(at - 0x20000000, at - 0x20000000 + n);
    for (let i = 0; i < n; i += 32) say(`poread 0x${(at + i).toString(16)} ` + Array.from({ length: Math.min(8, (n - i) / 4) }, (_, k) => b.readUInt32LE(i + 4 * k).toString(16).padStart(8, "0")).join(" "));
    say(`poread done ${n / 4} crc=0x${crc(b).toString(16)}`);
  }, 3); } }) };
Object.defineProperty(globalThis, "navigator", { value: { serial: { requestPort: async () => port } }, configurable: true });
(async () => {
  const see = eval(js + ";(() => Buffer.from(frame).toString('base64'))"), out = []; now = Buffer.from(looks[0].view, "base64"); part("connect").on.click();
  for (const l of looks) { now = l.busy ? "busy" : l.view ? Buffer.from(l.view, "base64") : null; if (l.name === "resting") await new Promise((r) => setTimeout(r, 3400)); words = asked = 0; await new Promise((r) => setTimeout(r, l.ms ?? 900)); out.push({ words, asked, khz: [...khz], name: l.name, frame: see(), status: part("status").textContent }); }
  fs.writeFileSync(plan + ".seen", JSON.stringify(out)); process.exit(0);
})();
'''
d = tempfile.mkdtemp(); subprocess.check_call([os.environ.get('CC', 'gcc'), '-O1', '-shared', '-fPIC', '-o', d + '/view.so', HERE + '/../screen/view.c', HERE + '/../screen/draw.c']); lib = ctypes.CDLL(d + '/view.so')
def drawn(raw): lib.view_draw(raw); return bytes((ctypes.c_uint8 * 4125).in_dll(lib, 'screen_frame'))
looks = []; po = PO(make_chip())
def look(name, ms=None): raw = bytes(po.uc.mem_read(0x20000000, 208)); looks.append(dict(name=name, view=base64.b64encode(raw).decode(), **({'ms': ms} if ms else {})))
po.run(1300); po.tap(4); po.run(2500); look('the main screen', 2600); po.knobs[0] = 3000; po.run(200); look('a knob turned'); po.press(SOUND); po.press(FX); po.tap(1); po.run(60); look('muting'); po.knobs[0] = 1000; po.run(100); look('the scale menu'); po.release(FX); po.tap(BPM); po.run(60); look('about the sound'); po.release(SOUND); po.press(BPM); po.tap(FX); po.knobs[1] = 3600; po.run(100); look('the BPM menu'); po.release(BPM); po.press(SOUND); po.tap(8); po.release(SOUND); po.run(3000); look('another sound, and its wave', 1500); look('resting', 2000); po.press(SOUND); po.press(FX); po.knobs[1] = 1600; po.run(100); look('and then the chop menu', 400); po.release(FX); po.release(SOUND); po.run(1200); po.knobs[0] = 4090; po.run(100); look('a pitch that follows the tempo')
looks.append(dict(name='held up', view=None, busy=1, ms=2500)); looks.append(dict(name='held up', view=None, busy=1, ms=7000)); look('after it was held up', 2600); looks.append(dict(name='held up again', view=None, busy=1, ms=1500)); look('after it was held up twice', 2600); look('no more resting', 2000); po.run(302000); look('asleep'); looks.append(dict(name='no answer', view=None, ms=2500)); po.press(4); po.run(60); po.release(4); po.run(1500); look('woken', 2500); assert not po.bad, po.bad
open(d + '/plan.json', 'w').write(json.dumps(looks)); open(d + '/run.js', 'w').write(JS); r = subprocess.run(['node', d + '/run.js', PAGE, d + '/plan.json'], capture_output=True, text=True, timeout=60)
if r.returncode or not os.path.exists(d + '/plan.json.seen'): print(r.stderr[-2000:]); check('it runs', False); sys.exit(1)
seen = json.load(open(d + '/plan.json.seen')); before = None
for l, s in zip(looks, seen):
    if l['name'] == 'asleep': n = seen.index(s)
    raw = base64.b64decode(l['view']) if l['view'] else before; check('%s: exactly what the PO has' % l['name'] if l['view'] else '%s: the last picture stays' % l['name'], base64.b64decode(s['frame']) == drawn(raw), s['status']); before = raw
rest = next(s for s in seen if s['name'] == 'resting'); check('nothing happening: it only asks for one word at a time, so the Play light has next to nothing to show', rest['words'] == rest['asked'] and 5 < rest['asked'] < 30, (rest['asked'], rest['words'])); check('   and it says so', 'Resting' in rest['status'], rest['status']); check('an Integrator that will not go that fast: slower', seen[0]['khz'] == [2000, 500], seen[0]['khz']); check('it says that it is live', seen[0]['status'].startswith('Live from sampler-test'), seen[0]['status']); H = [s for s in seen if s['name'].startswith('held up')]; check('it thinks the PO is playing, as he saw on 2026-12-27: it waits, for as long as it takes', all('thinks the PO is playing' in s['status'] for s in H) and 'unplug' in H[1]['status'], H[1]['status']); check('   and then goes on, saying so', all(s['status'].startswith('Live') and 'Held up' in s['status'] for s in seen if s['name'].startswith('after it')), [s['status'] for s in seen if s['name'].startswith('after it')]); w = next(s for s in seen if s['name'] == 'no more resting'); check('   the second time, it looks all the time from then on', w['words'] > 5 * w['asked'], (w['asked'], w['words'])); check('and asleep, without giving up', 'turned itself off' in seen[n]['status'] and 'turned itself off' in seen[n + 1]['status'], seen[n + 1]['status']); check('and live again once a key is pressed', seen[n + 2]['status'].startswith('Live'), seen[n + 2]['status'])
print('\n%s' % ('ALL PASS' if all(ok) else 'SOMETHING FAILED')); sys.exit(not all(ok))
