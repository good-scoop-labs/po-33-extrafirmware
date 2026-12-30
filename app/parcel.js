// ---- sending what's too big for messages: ../firmware/parcel.h. It goes in the PO's own flash, after the firmware, and the PO copies it to the memory chip ----
const TOP = 204 * 1024, PAGE = 2048, PARCEL = 0x4c435250, INDEXED = 1, MAP = 300, TAKE = 301, RING = [242, 254], RATES = { STD: 0, HI: 1, LO: 2 };
const ourImage = () => Uint8Array.from(atob(IMAGE), (c) => c.charCodeAt(0)), roundUp = (n, by) => Math.ceil(n / by) * by;
const tripHolds = () => Math.floor((TOP - roundUp(OURS.bytes ??= ourImage().length, PAGE) - PAGE) / BLOCK);
const bitIn = (bits, b) => bits[b >> 3] >> (b & 7) & 1;

// The firmware with a parcel after it. `blocks`: [{ to, data }]; `kept`: the CRCs of all that this and the trips before it write, by block
function packed(image, base, blocks, kept, index) {
  const at = roundUp(image.length, PAGE), all = index ? [...blocks, index] : blocks, bytes = PAGE + all.length * BLOCK, out = new Uint8Array(at + bytes).fill(255), v = new DataView(out.buffer, at);
  out.set(image); out.fill(0, at, at + PAGE); new DataView(out.buffer).setUint32(0x160, out.length, true); // so that it's all there by its own account
  v.setUint32(0, PARCEL, true); v.setUint32(4, bytes, true); v.setUint32(12, base, true); v.setUint32(16, index ? INDEXED : 0, true); v.setUint32(20, all.length, true);
  for (const [b, crc] of kept) { out[at + 24 + (b >> 3)] |= 1 << (b & 7); v.setUint32(120 + 4 * b, crc, true); }
  all.forEach((x, i) => { out[at + 56 + i] = x.to; out.set(x.data, at + PAGE + i * BLOCK); });
  v.setUint32(8, crc32(out.subarray(at + 12)), true);
  return out;
}

// The index to come after `now`'s. `of`: an index to go by for all but what's given. `sounds`: as Chip has them, 136 of them; `next`: by block
function indexAfter(now, ring, of, sounds, next, patternBlocks) {
  const x = of.slice(), v = new DataView(x.buffer), was = now.block(now.at), used = new Set(patternBlocks.filter((b) => b !== NOBODY)), name = (at, s) => [...s].forEach((c, i) => { x[at + i] = c.charCodeAt(0); }), is = (at, s) => [...s].every((c, i) => x[at + i] === c.charCodeAt(0));
  name(0, "!oiM"); v.setUint32(4, now.written + 1, true);
  if (!is(0xf00, "SMP1")) { x.fill(0, 0xf00, 0xf1c); name(0xf00, "SMP1"); }
  if (!is(0xf20, "SMP2")) { x.fill(0, 0xf20, 0xf48); name(0xf20, "SMP2"); }
  x.fill(0, 0xf04, 0xf16); x.fill(0, 0xf24, 0xf46); // which play backwards, and their qualities
  sounds.forEach((s, i) => {
    const o = 0x208 + 6 * i;
    if (!s) { x.set([0, 0, 0, 0, 0, NOBODY], o); return; }
    x.set([s.start & 255, s.start >> 8 & 255, s.start >> 16 & 15 | (s.end & 15) << 4, s.end >> 4 & 255, s.end >> 12 & 255, s.first], o);
    if (s.back) x[0xf04 + (i >> 3)] |= 1 << (i & 7);
    x[0xf24 + (i >> 2)] |= s.grade << 2 * (i & 3);
    for (let b = s.first; b !== NOBODY && !used.has(b); b = next[b]) used.add(b);
  });
  for (let b = 0; b < 256; b++) {
    const s = was[8 + b];
    x[8 + b] = used.has(b) ? 0xfe : b >= RING[0] && b <= RING[1] ? (b === ring ? 0xfc : b === now.at ? 0x7c : 0xfd) : s === 0xfe ? 0xff : s;
    x[0x108 + b] = used.has(b) && !patternBlocks.includes(b) ? next[b] : NOBODY;
  }
  x.set(patternBlocks, 0x5ba);
  return x;
}

// Which blocks may be used, the free ones first. `map` is from the PO: see DESK_MAP
function places(map) {
  const free = [], old = []; for (let b = 1; b < RING[0]; b++) if (bitIn(map.free, b)) free.push(b); else if (bitIn(map.old, b)) old.push(b);
  return [...free.slice(0, Math.max(0, free.length - map.leave)), ...old];
}
function nextRing(now, map) { for (let b = now.at, i = 0; i < 13; i++) { b = b === RING[1] ? RING[0] : b + 1; if (bitIn(map.free, b)) return b; } throw new Error("There's no room on the chip for its list of sounds."); }

// How many blocks there'll be once these slots are empty, and that's been saved
const roomWithout = (now, map, slots) => { const stays = new Set(now.slots.flatMap((_, s) => (slots.includes(s) ? [] : [...now.blocksOf(s)]))); return Math.max(0, places({ ...map, leave: 0 }).length - map.leave) + new Set(slots.flatMap((s) => [...now.blocksOf(s)]).filter((b) => !stays.has(b))).size; };

// New recordings in slots: [{ slot, codes, grade }]. What's to be written, or which slots have to be emptied first to make room
function planSounds(now, map, list) {
  const at = places(map), next = Uint8Array.from(now.next), sounds = now.sounds.map((s) => s && { ...s }), blocks = [], need = list.reduce((a, x) => a + Math.ceil(x.codes.length / BLOCK), 0), of = now.block(now.at).slice();
  if (need > at.length) {
    const going = list.map((x) => x.slot).filter((s) => now.blocksOf(s).size), room = roomWithout(now, map, going);
    if (need > room) { const rate = rateOf(list[0]), left = room * BLOCK / rate, over = (need - room) * BLOCK / rate; throw new Error(`That's about ${long(over)} too much: there's room for ${long(left)} at ${QUALITY[list[0].grade][0]} quality. Delete a sound, use a lower quality, or send less.`); }
    return { empty: going };
  }
  for (const { slot, codes, grade } of list) {
    const n = Math.ceil(codes.length / BLOCK), mine = at.splice(0, n);
    mine.forEach((b, i) => { const data = new Uint8Array(BLOCK).fill(255); data.set(codes.subarray(i * BLOCK, (i + 1) * BLOCK)); blocks.push({ to: b, data }); next[b] = i + 1 < n ? mine[i + 1] : NOBODY; });
    const end = codes.length - 1, make = (a, e) => ({ start: a, end: e, first: mine[0], back: 0, grade });
    if (slot < 8) sounds[slot] = make(0, end);
    else { const c = now.slots[slot].chops & 31 || 16; for (let i = 0; i < 16; i++) sounds[8 + 16 * (slot - 8) + i] = i < c ? make(Math.floor(end * i / c) + (i > 0 ? 1 : 0), Math.floor(end * (i + 1) / c)) : null; }
    if (String.fromCharCode(...of.subarray(0xfc8, 0xfcc)) === "SMP5" && (of[0xfd6 + 2 * slot] | of[0xfd7 + 2 * slot] << 8) !== 0xffff) of[0xfd6 + 2 * slot] = of[0xfd7 + 2 * slot] = 0; // its own tempo has to be found again
  }
  const ring = nextRing(now, map);
  return { blocks, index: { to: ring, data: indexAfter(now, ring, of, sounds, next, now.patternBlocks) } };
}

// Everything from a backup. What's on the chip already, block for block, stays where it is. `now` has all of its blocks. It may use those that are left for
// saving patterns too: once it's there, what the patterns before it had is free again
function planBackup(now, map, from) {
  const words = (b) => crc32(b), same = new Map(), taken = new Set(), to = new Map(), blocks = [], at = places({ ...map, leave: 0 }), wanted = new Set([...from.sounds.filter(Boolean).flatMap((s) => from.chain(s.first)), ...from.patternBlocks.filter((b) => b < 242)]);
  for (const b of now.used()) if (b < 242) same.set(words(now.block(b)), b);
  for (const b of wanted) { const here = same.get(words(from.block(b))); if (here !== undefined && !taken.has(here) && now.block(here).every((x, i) => x === from.block(b)[i])) { to.set(b, here); taken.add(here); } }
  const rest = [...wanted].filter((b) => !to.has(b));
  if (rest.length > at.length) { // without the ones that have nothing that's wanted, or if that's not enough, without any. But nothing goes unless it'll fit then
    const all = now.slots.map((_, s) => s).filter((s) => now.blocksOf(s).size), useless = all.filter((s) => ![...now.blocksOf(s)].some((b) => taken.has(b))), room = (slots) => roomWithout(now, { ...map, leave: 0 }, slots) + 8 - map.leave; // once that's saved, those of the patterns before are free too
    if (useless.length && rest.length <= room(useless)) return { empty: useless };
    if (!all.length || wanted.size - now.patternBlocks.filter((b) => taken.has(b)).length > room(all)) throw new Error("There isn't room for that backup, even with nothing else on the PO.");
    return { empty: all };
  }
  for (const b of rest) { const mine = at.shift(); to.set(b, mine); blocks.push({ to: mine, data: from.block(b).slice() }); }
  const next = new Uint8Array(256).fill(NOBODY); for (const s of from.sounds) if (s) for (const b of from.chain(s.first)) next[to.get(b)] = from.next[b] === NOBODY ? NOBODY : to.get(from.next[b]);
  const ring = nextRing(now, map);
  return { blocks, index: { to: ring, data: indexAfter(now, ring, from.block(from.at), from.sounds.map((s) => s && { ...s, first: to.get(s.first) }), next, from.patternBlocks.map((b) => (b < 242 ? to.get(b) : NOBODY))) } };
}

Desk.prototype.map = async function () {
  const before = await this.header(); await this.say(MAP); const h = await this.answer(before), got = await Desk.patient(() => this.link.readMemory(h.data, 64));
  if (h.state !== DESK.READY || crc32(got) !== h.crc[0]) throw new Error("The PO stopped answering. Try again.");
  return { free: got.subarray(0, 32), old: got.subarray(32), leave: h.blocks };
};
// The Integrator takes a file and writes it to the PO's flash, which starts it again
async function toFlash(io, bytes, tell) {
  const answer = await io.ask(`recv po.bin ${bytes.length}`, (l) => (/^(recv (ready|error)|parse error)/.test(l) ? l : undefined), 6000);
  if (answer !== "recv ready") throw new Error(`The Integrator wouldn't take the file: "${answer}".`);
  const got = await io.send(bytes, (l) => (/^recv (done|error)/.test(l) ? l : undefined), 40000);
  if (parseInt(got.match(/crc=0x([0-9a-f]+)/)?.[1], 16) !== crc32(bytes)) throw new Error("The file arrived damaged at the Integrator. Nothing on the PO was changed. Try again.");
  for (const khz of [500, 100]) { // slower, if that was too quick for it
    await io.speed(khz);
    const end = await io.ask("po flash", (l) => {
      const at = l.match(/^po flashing (\d+)\/(\d+)/);
      if (at) { tell(at[1] / at[2]); return undefined; }
      return /^po (flashed|error|absent|busy)/.test(l) ? l : undefined;
    }, 300000);
    if (end.startsWith("po flashed")) return;
    if (/busy/.test(end) && khz === 500) await pause(3000);
    if (khz === 100) throw Object.assign(new Error(`It didn't finish: "${end}". The PO won't start until it does, but nothing's broken: check the Integrator is sitting flat, and install again.`), { dead: true });
    tell(0);
  }
}
async function comesBack() { // it's starting
  link.desk = null; openTill = 0;
  for (let tries = 0; ; tries++) { await pause(300); try { return await Desk.find(link); } catch (e) { if (link.closed || tries > 40) throw e; } }
}

let delivering = false;
// From start to finish. `plan(now, map)` says what goes where, once the PO's been read. `before(now, desk)`, first of all, reads all that `plan` needs
async function deliver(plan, tell, before = null) {
  if (delivering) return; delivering = true;
  const khz = link.khz;
  try {
    let desk = await Desk.find(link), h, now, made;
    for (let tries = 0; ; tries++) {
      tell("Reading the PO…", 0); h = await desk.enter(); await readList(desk, h); now = chip;
      if (before) await (tries ? desk.blocks(now.used(), now) : before(now, desk)); // the second time what's left is here already
      made = plan(now, await desk.map());
      if (!made.empty) break;
      if (tries > 2) throw new Error("There isn't room for that on the PO.");
      tell("Making room…", 0); await desk.leave(); desk = await openDesk();
      if (!(await desk.sayAll(made.empty.map((s) => quick([first(EDIT.DELETE, s)]))))) throw new Error("The PO stopped answering. Try again.");
      await untilSaved(desk); openTill = 0;
    }
    const image = ourImage(), holds = tripHolds(), kept = new Map(), trips = []; let rest = made.blocks;
    do { const last = rest.length < holds; trips.push({ blocks: rest.slice(0, last ? holds - 1 : holds), last }); rest = last ? [] : rest.slice(holds); } while (!trips.at(-1).last);
    for (const [i, t] of trips.entries()) {
      const part = (p) => (i + p) / trips.length, where = trips.length > 1 ? `, trip ${i + 1} of ${trips.length}` : "";
      for (const b of t.blocks) kept.set(b.to, crc32(b.data));
      tell(`Sending${where}. Leave everything plugged in…`, part(0));
      await toFlash(link, packed(image, now.written, t.blocks, kept, t.last ? made.index : null), (p) => tell(`Sending${where}. Leave everything plugged in…`, part(.05 + .85 * p)));
      await link.speed(khz ?? 500); desk = await comesBack();
      tell(`The PO is putting it away${where}…`, part(.92));
      for (let tries = 0; ; tries++) {
        const at = await desk.enter();
        if (t.last && at.written === now.written + 1 && at.index === made.index.to) break; // it had finished, and then started again
        await desk.say(TAKE).catch(() => {});
        const end = await desk.answer(at, 60000);
        if (end.state === DESK.READY) break;
        if (tries > (end.state === DESK.WRONG ? 1 : 5)) throw new Error(end.state === DESK.KEY ? KEYED : "The PO couldn't put it on its memory chip. What was there before is still there. Try again.");
        await pause(1000); desk = await comesBack(); // a key was pressed, or it's lost its power for a moment: it goes on from where it was
      }
    }
    await desk.say(LEAVE).catch(() => {}); // and it starts again, with what's new
    tell("Checking…", .98); await pause(600); desk = await comesBack();
    h = await desk.enter(); if (h.index !== made.index.to || h.written !== now.written + 1) throw new Error("The PO didn't keep it. What was there before is still there. Try again.");
    const old = chip; await readList(desk, h); for (const b of made.blocks) chip.put(b.to, b.data);
    for (const s of chip.sounds) if (s) for (const b of chip.chain(s.first)) if (!chip.have.has(b) && now.have.has(b) && now === old) chip.put(b, now.block(b));
    live.recordings = h.recordings; await desk.leave(); undos = []; changed = 0; recheck = false; dirty.clear();
  } catch (e) {
    throw e.dead ? new Error("The Integrator couldn't finish writing to the PO, so the PO won't start for now. Nothing's broken, and your sounds are safe. Check that the Integrator is sitting flat, and then use the Install firmware tab.") : e;
  } finally { delivering = false; if (link && !link.closed) await link.speed(khz ?? 500).catch(() => {}); link && (link.desk = null); openTill = 0; }
}

// ---- sounds from files ----
function encode(x) { // the nearest of the PO's 8-bit codes
  const v = Math.min(32124, Math.round(Math.abs(x) * 32768)) + 132, e = Math.max(0, 31 - Math.clz32(v) - 7), m = Math.min(e << 4 | (v >> e + 3 & 15), 127), up = (c) => (132 + ((c & 15) << 3) << (c >> 4)) - 132;
  const c = m < 127 && Math.abs(up(m + 1) - (v - 132)) < Math.abs(up(m) - (v - 132)) ? m + 1 : m;
  return c === 0 ? 0 : x < 0 ? 255 - c : c;
}
async function convert(file, grade, loud) { // Chrome changes the rate as it decodes, with a proper filter
  let b; try { b = await new OfflineAudioContext(1, 1, QUALITY[grade][1]).decodeAudioData(await file.arrayBuffer()); } catch (e) { throw new Error(`${file.name} isn't a sound that this browser can open.`); }
  const x = new Float32Array(b.length); for (let c = 0; c < b.numberOfChannels; c++) { const d = b.getChannelData(c); for (let i = 0; i < x.length; i++) x[i] += d[i] / b.numberOfChannels; }
  let n = x.length, peak = 0; while (n > 64 && Math.abs(x[n - 1]) < 1 / 8192) n--; // silence at its end is only room
  for (let i = 0; i < n; i++) peak = Math.max(peak, Math.abs(x[i]));
  if (n < 64 || peak < 1 / 8192) throw new Error(`There's nothing to hear in ${file.name}.`);
  const gain = loud ? .97 / peak : peak > 1 ? 1 / peak : 1;
  return Uint8Array.from(x.subarray(0, n), (v) => encode(v * gain));
}
const staged = new Map(); let quality = 0, loud = true; // by slot: { file, codes }
async function stage(files, s) {
  if (!canEdit()) { notice(live ? "Connect to the PO first." : "Read the PO first. Sounds can't be put in a backup.", true); return; }
  notice(""); const bad = [];
  for (const f of files) { if (s > 15) { bad.push(`${f.name} was left out: there's no slot after 16.`); break; } try { staged.set(s, { file: f, codes: await convert(f, quality, loud) }); s++; } catch (e) { bad.push(e.message); } }
  if (bad.length) notice(bad.join(" "), true); fresh();
}
async function restage() { for (const [s, x] of staged) try { x.codes = await convert(x.file, quality, loud); } catch (e) { staged.delete(s); notice(e.message, true); } fresh(); }
function stagedBar() {
  const n = staged.size; if (!n) return [];
  const blocks = [...staged.values()].reduce((a, x) => a + Math.ceil(x.codes.length / BLOCK), 0), trips = Math.floor(blocks / tripHolds()) + 1, dl = el("dl"), over = [...staged.keys()].filter((s) => chip.blocksOf(s).size).map((s) => s + 1);
  dl.append(...choice("Quality", QUALITY.map(([q], i) => [{ STD: "Standard", HI: "High, twice the room", LO: "Low, half the room" }[q], i]), quality, (v) => { quality = v; restage(); }), ...tick("Level", "Make each one as loud as it can be", loud, (v) => { loud = !!v; restage(); }));
  return [el("h2", { textContent: `${n} sound${n > 1 ? "s" : ""} ready to send` }), dl, over.length ? el("p", { textContent: `This replaces what's in sound ${over.join(", ")}.` }) : "",
    el("p", { className: "soft", textContent: `${trips > 1 ? `It takes ${trips} trips. ` : ""}The PO stops, and starts again by itself. Leave everything plugged in till it's done.` }), el("div", { className: "row tight" }, button("Send to the PO", sendStaged, !canEdit(), "main"), button("Cancel", () => { staged.clear(); fresh(); }))];
}
const telling = (text, p) => { notice(text); progress(p); };
function sendStaged() {
  return busyWith(async () => {
    const list = [...staged].sort((a, b) => a[0] - b[0]).map(([slot, x]) => ({ slot, codes: x.codes, grade: quality })), from = performance.now();
    await onLink(() => deliver((now, map) => planSounds(now, map, list), telling));
    staged.clear(); slot = list[0].slot; slice = 0;
    const cut = list.filter((x) => x.slot > 7 && !(chip.slots[x.slot].chops ? chip.slots[x.slot].chops >> 5 : chip.even)).map((x) => ({ kind: "cut", words: [first(EDIT.CUT, x.slot)], reread: true, show() {} }));
    loading = false; if (cut.length) edit(...cut); loading = true;
    notice(`Done, in ${Math.round((performance.now() - from) / 1000)} s.${cut.length ? " The PO is finding the hits in the drums now." : ""}`);
  });
}
// ---- a whole backup ----
let putting = null; const count = (n, what) => `${n} ${what}${n === 1 ? "" : "s"}`;
function askToPut() { $("put").replaceChildren(...(putting ? [el("p", { textContent: `This replaces everything on the PO with what's in ${putting.name}: ${count(putting.slots.filter((_, s) => putting.blocksOf(s).size).length, "sound")}, ${count(putting.effects.filter((_, p) => putting.usesPattern(p)).length, "pattern")}, and all its settings. What's on the PO now is saved to your downloads first.` }), el("div", { className: "row" }, button("Replace everything", putBackup, !link || loading, "main"), button("Cancel", () => { putting = null; askToPut(); }))] : [])); }
function putBackup() {
  const from = putting; putting = null; askToPut();
  return busyWith(async () => {
    const t0 = performance.now(); staged.clear();
    await onLink(() => deliver((now, map) => planBackup(now, map, from), telling, async (now, desk) => { telling("Saving what's on the PO now…", 0); await desk.blocks(now.used(), now, (n, of) => progress(n / of)); keepBackup("before "); }));
    const wrong = differs(chip, from); if (wrong) throw new Error(`It went, but the ${wrong} didn't come out the same. What was there before is in your downloads.`);
    step = null; pattern = chip.chained[0]; notice(`Done, in ${Math.round((performance.now() - t0) / 1000)} s. The PO has everything from ${from.name}. What was on it before is in your downloads.`);
  });
}
// What isn't the same in two of them, wherever it is on each
function differs(a, b) {
  const list = (c) => c.sounds.map((s) => s && [s.start, s.end, s.back, s.grade]), all = (c) => Array.from({ length: 4096 }, (_, i) => { const x = c.cell(i >> 8, i >> 4 & 15, i & 15); return [x.word, x.note, x.less]; });
  if (JSON.stringify(list(a)) !== JSON.stringify(list(b))) return "sounds";
  for (let i = 0; i < 136; i++) if (a.sounds[i]) { const x = a.chain(a.sounds[i].first), y = b.chain(b.sounds[i].first); if (x.length !== y.length || x.some((k, n) => a.have.has(k) && crc32(a.block(k)) !== crc32(b.block(y[n])))) return "sounds"; }
  if (JSON.stringify(all(a)) !== JSON.stringify(all(b))) return "patterns";
  return JSON.stringify([a.slots.map(({ follows, ...s }) => s), a.effects, a.tempo, a.swing, a.chained]) === JSON.stringify([b.slots.map(({ follows, ...s }) => s), b.effects, b.tempo, b.swing, b.chained]) ? "" : "settings";
}
// Dropping files on a slot. Anywhere else nothing happens, rather than the page going away
for (const e of ["dragover", "drop"]) window.addEventListener(e, (ev) => { if (ev.dataTransfer?.types?.includes("Files")) ev.preventDefault(); });
const cardAt = (ev) => ev.target.closest?.("#slots .card");
$("slots").addEventListener("dragover", (ev) => { const c = cardAt(ev); for (const x of document.querySelectorAll("#slots .over")) if (x !== c) x.classList.remove("over"); c?.classList.add("over"); });
$("slots").addEventListener("dragleave", (ev) => cardAt(ev)?.classList.remove("over"));
$("slots").addEventListener("drop", (ev) => { const c = cardAt(ev); if (!c) return; c.classList.remove("over"); stage([...ev.dataTransfer.files], [...$("slots").children].indexOf(c)); });
$("sound-file").addEventListener("change", () => { const f = [...$("sound-file").files]; $("sound-file").value = ""; if (f.length) stage(f, slot); });
$("put-go").addEventListener("click", () => $("put-file").click());
$("put-file").addEventListener("change", async () => { const f = $("put-file").files[0]; $("put-file").value = ""; if (!f) return; try { putting = Object.assign(Chip.from(new Uint8Array(await f.arrayBuffer())), { name: f.name }); notice(""); } catch (e) { putting = null; notice(e.message, true); } askToPut(); });
window.addEventListener("beforeunload", (e) => { if (delivering) e.preventDefault(); });
