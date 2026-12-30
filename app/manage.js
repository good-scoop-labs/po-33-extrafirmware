// ---- reading the chip through the PO: ../firmware/desk.h ----
const KNOCK = 12813, KNOCK_2 = 22284, LEAVE = 86399, DESK_MAGIC = 0x324b5344, DESK_WORDS = 13;
const DESK = { AWAY: 0, READY: 1, BUSY: 2, PLAYING: 3, SAVING: 4, CANNOT_SAVE: 5, KEY: 6, UNSTEADY: 7, WRONG: 11 };
const KEYED = "A key was pressed on the PO, so it stopped reading. Try again.";
class Desk {
  constructor(link, at) { this.link = link; this.at = at; }
  static async find(link) { return link.desk ??= await Desk.look(link); }
  static async look(link) { // the info block says where it is
    const at = u32(await Desk.patient(() => link.readMemory(0x178, 4)), 0);
    if (at < 0x20000000 || at >= 0x20008000) throw new Error(`This needs ${OURS.version} on the PO. Use the Install firmware tab first.`);
    const desk = new Desk(link, at);
    const { magic } = await desk.header();
    if (magic !== DESK_MAGIC) throw new Error(magic ? `This needs ${OURS.version} on the PO. Use the Install firmware tab first.` : "The PO isn't ready yet. Try again in a moment.");
    return desk;
  }
  // The Integrator won't do anything for a bar or so after it thinks the PO's stopped playing, and the odd read goes wrong
  static async patient(what) {
    for (let tries = 0, from = performance.now(); ;) {
      try { return await what(); } catch (e) {
        if (/disconnected/.test(e.message)) throw e;
        if (/ busy/.test(e.message)) { if (performance.now() - from > 12000) throw new Error("The Integrator thinks the PO is playing. Stop it, wait a few seconds, and try again."); await pause(500); continue; }
        if (++tries > 6) throw e;
        await pause(60);
      }
    }
  }
  async header() {
    const v = new DataView((await Desk.patient(() => this.link.readMemory(this.at, DESK_WORDS * 4))).buffer), w = (i) => v.getUint32(4 * i, true);
    return { magic: w(0), state: w(1), sequence: w(2), block: w(3), blocks: w(4), data: w(5), crc: [w(6), w(7)], index: w(8), written: w(9), recordings: w(10), ms: w(11), hands: w(12) };
  }
  static time(seconds) { return [seconds / 3600, seconds / 60 % 60, seconds % 60].map((v) => String(Math.floor(v)).padStart(2, "0")).join(":"); }
  // Several, as many at once as the Integrator can do. Whether they all went
  async sayAll(list) {
    for (let i = 0; i < list.length;) {
      const some = list.slice(i, i + this.link.depth).map(Desk.time); let said;
      try { said = await this.link.several(some.map((t) => `potime ${t}`), /^(potime |parse error)/, 15000); } catch (e) { if (this.link.closed) throw e; return false; }
      if (said.some((l) => / busy/.test(l))) { await this.say(list[i]); i++; continue; } // that waits till it isn't. If any of the rest went, they count once
      if (said.some((l, k) => !l.startsWith("potime set") || (/\d\d:\d\d:\d\d/.test(l) && !l.includes(some[k])))) return false;
      i += some.length;
    }
    return true;
  }
  say(seconds) { // the only thing the Integrator can write there is the time
    const time = Desk.time(seconds);
    return Desk.patient(async () => {
      const said = await this.link.ask(`potime ${time}`, (l) => (/^(potime |parse error)/.test(l) ? l : undefined), 15000);
      if (!said.startsWith("potime set")) throw new Error(`The Integrator said "${said}".`);
    });
  }
  async answer(before, ms = 0) {
    for (let tries = 0, from = performance.now(); ; tries++) {
      const h = await this.header();
      if (h.sequence !== before.sequence && h.state !== DESK.BUSY) return h;
      if (tries > 80 && performance.now() - from > ms) throw new Error("The PO didn't answer. Is it still on?");
      await pause(20);
    }
  }
  async enter() {
    for (let tries = 0; ; tries++) {
      const before = await this.header();
      await this.say(KNOCK); await this.say(KNOCK_2);
      const h = await this.answer(before);
      if (h.state === DESK.READY) return h;
      if (h.state === DESK.PLAYING) throw new Error("The PO is playing or recording. Stop it, then try again.");
      if (h.state === DESK.KEY) throw new Error("Let go of the PO's keys, then try again.");
      if (h.state !== DESK.SAVING || tries > 40) throw new Error(h.state === DESK.CANNOT_SAVE ? "The PO has changes it can't save. Check its batteries, then try again." : "The PO is still busy. Try again in a moment.");
      await pause(500);
    }
  }
  // These blocks, checked against what the PO made of them
  async blocks(want, to, tell = () => {}) {
    const list = [...want].filter((b) => !to.have.has(b)).sort((a, b) => a - b); let done = 0;
    for (let i = 0; i < list.length;) {
      const from = list[i];
      for (let tries = 0; ; tries++) {
        const before = await this.header();
        if (before.state === DESK.KEY) throw new Error(KEYED);
        if (before.state === DESK.AWAY) throw new Error("The PO stopped waiting. Try again.");
        await this.say(from);
        const h = await this.answer(before);
        if (h.state === DESK.KEY) throw new Error(KEYED);
        if (h.state === DESK.READY && h.block === from) {
          const got = [];
          for (let k = 0; k < h.blocks && list.includes(from + k); k++) {
            const bytes = await Desk.patient(() => this.link.readMemory(h.data + k * BLOCK, BLOCK, 8000));
            if (crc32(bytes) !== h.crc[k]) break; // it left, and something's playing from there now. The next look says so
            got.push(bytes);
          }
          if (got.length) { got.forEach((bytes, k) => to.put(from + k, bytes)); done += got.length; while (i < list.length && list[i] < from + got.length) i++; tell(done, list.length); break; }
        }
        if (tries > 4) throw new Error("The memory chip isn't reading steadily. Fresh batteries may help.");
      }
    }
  }
  async leave() { // and the time it's really, since that's what we've been changing
    await this.say(LEAVE);
    const now = new Date(); await this.say(now.getHours() * 3600 + now.getMinutes() * 60 + now.getSeconds());
  }
}

// The screen's the one that's talking to the Integrator, so it does these between looks
let job = null;
function onDesk(what) {
  if (!link) return Promise.reject(new Error("Connect to the PO first."));
  if (job) return Promise.reject(new Error("It's still busy with the last thing."));
  return new Promise((resolve, reject) => { job = { what, resolve, reject }; });
}
function onLink(what) { const p = onDesk(what); if (job) job.raw = true; return p; } // it does all its own talking
async function doJob() {
  const mine = job; openTill = 0; // it can't be listening for changes as well
  try {
    if (mine.raw) { const r = await mine.what(); job = null; mine.resolve(r); return; }
    const desk = await Desk.find(link), h = await desk.enter(); let result;
    try { result = await mine.what(desk, h); } finally { if (link && !link.closed) await desk.leave().catch(() => {}); }
    mine.resolve(result);
  } catch (e) { mine.reject(link && !link.closed ? e : new Error("The Integrator disconnected.")); }
  job = null;
}
function noJob() { todo = []; undos = []; changed = openTill = again = 0; recheck = false; saying(); job?.reject(new Error("The Integrator disconnected.")); job = null; }

// ---- what's being shown: the PO's, or a backup's ----
let chip = null, live = null, slot = 0, pattern = 0, step = null, loading = false, stale = false; // live: what the PO's header said as it was read
const notice = (text, bad = false) => { for (const e of document.querySelectorAll(".notice")) { e.textContent = text; e.classList.toggle("bad", bad); } };
const progress = (part) => { for (const e of document.querySelectorAll(".reading")) { e.hidden = part === null; e.value = part ?? 0; } };
async function busyWith(what) {
  if (loading) return;
  loading = true; fresh();
  try { await what(); } catch (e) { notice(e.message || String(e), true); }
  loading = false; progress(null); fresh();
}
// The list of sounds, and the patterns. What's been fetched of the sounds stays, unless something's been recorded since, or the PO's been started again:
// it counts its recordings from then, so the same count could be of others. `born` is when that was, and a time that's later is another start
async function readList(desk, h, tell) {
  const born = Date.now() - h.ms, old = chip && live && live.recordings === h.recordings && h.ms >= live.ms && born < live.born + 1000 ? chip : null, now = new Chip();
  await desk.blocks([h.index], now); now.read(h.index);
  await desk.blocks(now.patternBlocks.filter((b) => b < 242), now, tell);
  if (old) for (const s of now.sounds) if (s) for (const b of now.chain(s.first)) if (old.have.has(b) && !now.have.has(b)) now.put(b, old.block(b));
  if (!live) { pattern = now.chained[0]; step = null; }
  for (const c of todo) { chip = now; c.show(); } // made while it was being read, and still to be sent
  chip = now; live = { recordings: h.recordings, ms: h.ms, born, written: h.written, hands: h.hands }; stale = false;
}
const load = () => busyWith(async () => { notice("Reading the PO…"); await onDesk((desk, h) => readList(desk, h, (n, of) => progress(n / of))); changed = 0; recheck = false; notice(""); });
const loadAudio = (which) => busyWith(async () => {
  notice("Fetching the sound…");
  await onDesk(async (desk, h) => { if (h.written !== live.written) await readList(desk, h); await desk.blocks(chip.blocksOf(which), chip, (n, of) => progress(n / of)); });
  notice("");
});
function keepBackup(what) { // all of it's been read
  const d = new Date(), p = (n) => String(n).padStart(2, "0"), day = `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`;
  const bytes = chip.save({ made: d.toISOString(), by: OURS.version }), again = Chip.from(bytes); // as it'd be opened
  if (again.used().size !== chip.used().size) throw new Error("The backup didn't come out right. Try again.");
  keep(`PO-33 ${what}backup ${day} ${p(d.getHours())}${p(d.getMinutes())}.po33`, new Blob([bytes], { type: "application/octet-stream" }));
}
function backUp() {
  return busyWith(async () => {
    const from = performance.now(); notice("Reading everything. Leave the PO alone till it's done…");
    await onDesk(async (desk, h) => {
      await readList(desk, h);
      await desk.blocks(chip.used(), chip, (n, of) => { progress(n / of); const s = (performance.now() - from) / 1000; if (n > 8) notice(`Reading everything. Leave the PO alone till it's done. About ${Math.max(1, Math.round(s * (of - n) / n))} s to go…`); });
    });
    keepBackup("");
    notice(`Done, in ${Math.round((performance.now() - from) / 1000)} s. The backup is in your downloads. Everything on the PO is here to look at too.`);
  });
}
function keep(name, blob) {
  const url = URL.createObjectURL(blob), a = Object.assign(document.createElement("a"), { href: url, download: name });
  document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(url), 5000);
}
const two = (n) => String(n).padStart(2, "0"), nameOf = (s, slice) => two(s + 1) + (s < 8 || slice === undefined ? "" : "-" + two(slice + 1));
const keepWav = (s, slice) => { const sound = slice === undefined ? chip.whole(s) : chip.slices(s)[slice]; keep(`PO-33 ${nameOf(s, slice)}.wav`, new Blob([wavOf(chip.pcm(sound), rateOf(sound))], { type: "audio/wav" })); };
function keepAll() {
  const files = [];
  chip.slots.forEach((_, s) => chip.slices(s).forEach((sound, i) => { if (sound && [...chip.chain(sound.first)].every((b) => chip.have.has(b))) files.push([`${nameOf(s, s < 8 ? undefined : i)}.wav`, wavOf(chip.pcm(sound), rateOf(sound))]); }));
  keep("PO-33 sounds.zip", zipOf(files));
}

// ---- playing one here ----
let player = null, playing = null;
function silence() { try { playing?.stop(); } catch (e) { /* it's over */ } playing = null; }
function hear(sound) {
  silence(); player ??= new AudioContext(); player.resume();
  const pcm = chip.pcm(sound), b = player.createBuffer(1, Math.max(1, pcm.length), rateOf(sound)); b.copyToChannel(Float32Array.from(pcm, (v) => v / 32768), 0);
  playing = player.createBufferSource(); playing.buffer = b; playing.connect(player.destination); playing.start();
}

// ---- drawing it ----
const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids.filter((k) => k !== null && k !== undefined)); return e; };
const long = (s) => (s < 10 ? s.toFixed(2) : s.toFixed(1)) + " s";
const semis = (tenths) => (tenths > 0 ? "+" : "") + (tenths / 10).toFixed(1);
const filterText = (f) => (f === 63 ? "Off" : f < 32 ? `Low-pass ${32 - f}` : `High-pass ${f - 31}`);
function peaksOf(sound, whole, wide) { // the loudest of each column
  const key = [sound.first, whole ? "" : sound.start, whole ? "" : sound.end, wide].join(); if (chip.peaks.has(key)) return chip.peaks.get(key);
  const pcm = chip.pcm({ ...sound, back: 0 }, whole), each = pcm.length / wide, out = new Float32Array(wide);
  for (let x = 0; x < wide; x++) for (let i = Math.floor(x * each), e = Math.max(i + 1, Math.floor((x + 1) * each)), hop = Math.max(1, (e - i) >> 6); i < e && i < pcm.length; i += hop) out[x] = Math.max(out[x], Math.abs(pcm[i]) / 32768);
  if (chip.peaks.size > 200) chip.peaks.clear();
  chip.peaks.set(key, out); return out;
}
// Small: what plays. Large: all of the recording, with what plays solid, or the slice that's chosen
function drawWave(canvas, s, large) {
  const wide = canvas.width = Math.round((canvas.clientWidth || 200) * devicePixelRatio), tall = canvas.height = Math.round((canvas.clientHeight || 40) * devicePixelRatio), g = canvas.getContext("2d"), style = getComputedStyle(canvas), all = large ? chip.slices(s)[s < 8 ? 0 : slice] ?? chip.whole(s) : chip.whole(s);
  g.clearRect(0, 0, wide, tall); g.fillStyle = style.color;
  if (!all || !chip.hasAudio(s)) return;
  const peaks = peaksOf(all, large, wide), at = (n) => n / chip.extent(all) * wide, from = large ? at(all.start) : 0, to = large ? at(all.end + 1) : wide;
  for (let x = 0; x < wide; x++) { const h = Math.max(devicePixelRatio, peaks[x] * tall); g.globalAlpha = x >= from - 1 && x <= to ? 1 : .28; g.fillRect(x, (tall - h) / 2, 1, h); }
  g.globalAlpha = 1; g.fillStyle = style.borderColor;
  if (large) for (const c of chip.slices(s)) if (c && c.first === all.first) g.fillRect(Math.round(at(c.start)), 0, Math.max(1, devicePixelRatio), tall);
}
let slice = 0, deleting = -1; // slice: of the drum that's chosen
const keyed = (e, key) => { e.dataset.key = key; return e; };
function button(text, does, off = false, kind = "", key = text) { const b = keyed(el("button", { type: "button", textContent: text, className: kind, disabled: off }), key); b.addEventListener("click", does); return b; }
// What can be changed. They're all there for a backup too, but can't be moved
function slider(name, { min, max, by = 1, value, text, does, off = false, key = name }) {
  const out = el("output", { textContent: text(value) }), i = keyed(el("input", { type: "range", min, max, step: by, disabled: off || !canEdit() }), key); i.value = value; i.setAttribute("aria-label", name); i.setAttribute("aria-valuetext", text(value));
  let last = +i.value; const go = () => { if (+i.value !== last) { last = +i.value; does(last); } }; // as it moves, too
  i.addEventListener("input", () => { out.textContent = text(+i.value); go(); }); i.addEventListener("change", go);
  return [el("dt", { textContent: name }), el("dd", { className: "slide" }, i, out)];
}
function choice(name, options, value, does, key = name) { // [text, value]
  const g = el("div", { className: "choice" }); g.setAttribute("role", "group"); g.setAttribute("aria-label", name);
  for (const [text, v] of options) { const b = button(text, () => { if (v !== value) does(v); }, !canEdit(), "", key + text); b.setAttribute("aria-pressed", v === value); g.append(b); }
  return [el("dt", { textContent: name }), el("dd", {}, g)];
}
function pick(name, options, value, does, key = name) {
  const i = keyed(el("select", { disabled: !canEdit() }, ...options.map(([text, v]) => el("option", { value: v, textContent: text }))), key); i.value = value; i.setAttribute("aria-label", name); i.addEventListener("change", () => does(+i.value));
  return [el("dt", { textContent: name }), el("dd", {}, i)];
}
function tick(name, text, on, does, key = name) { const i = keyed(el("input", { type: "checkbox", checked: !!on, disabled: !canEdit() }), key); i.addEventListener("change", () => does(i.checked ? 1 : 0)); return [el("dt", { textContent: name }), el("dd", {}, el("label", {}, i, " " + text))]; }
const filterAt = (f) => (f === 63 ? 0 : f < 32 ? f - 32 : f - 31), filterOf = (x) => (x === 0 ? 63 : x < 0 ? x + 32 : x + 31), of63 = (v) => `${v} of 63`;

function soundCard(s) {
  const all = chip.slices(s).filter(Boolean), set = chip.slots[s], b = keyed(el("button", { type: "button", className: "card" + (all.length ? "" : " empty") }), `card${s}`);
  b.setAttribute("aria-pressed", s === slot); b.append(el("b", { textContent: s + 1 }));
  if (staged.has(s)) {
    b.classList.add("staged"); b.append(el("span", { className: "mini name", textContent: staged.get(s).file.name }), el("small", { textContent: `${long(staged.get(s).codes.length / QUALITY[quality][1])}, not sent yet` }));
  } else if (all.length) {
    const whole = chip.whole(s), seconds = whole ? secondsOf(whole) : all.reduce((a, x) => a + secondsOf(x), 0);
    b.append(chip.hasAudio(s) && whole ? el("canvas", { className: "mini" }) : el("span", { className: "mini" }), el("small", { textContent: long(seconds) + (s >= 8 ? `, ${all.length} slice${all.length > 1 ? "s" : ""}` : "") + (set.muted ? ", muted" : "") }));
  } else b.append(el("span", { className: "mini" }), el("small", { textContent: "Empty" }));
  b.addEventListener("click", () => { slot = s; slice = 0; deleting = -1; fresh(); });
  return b;
}
const row = (name, value) => [el("dt", { textContent: name }), el("dd", {}, value)];
function soundPanel() {
  const s = slot, set = chip.slots[s], all = chip.slices(s).filter(Boolean), head = el("div", { className: "row tight" }, el("h2", { textContent: `Sound ${s + 1}` })), out = [head];
  const whole = chip.whole(s), here = chip.hasAudio(s), dl = el("dl"), sound = (field) => (v) => edit(change.sound(s, field, v));
  if (live) head.append(button("Choose a file…", () => $("sound-file").click(), !canEdit()), ...(!all.length ? [] : deleting === s ? [button("Yes, delete it", () => { deleting = -1; edit(change.remove(s)); }, !canEdit(), "main", "delete"), button("Keep it", () => { deleting = -1; fresh(); })] : [button("Delete", () => { deleting = s; fresh(); }, !canEdit(), "", "delete")]));
  if (!all.length) out.push(el("p", { className: "soft", textContent: "Nothing's recorded here. Its settings are for whatever's recorded next." }));
  else {
    if (here) out.push(el("canvas", { className: "wave" }));
    const does = el("div", { className: "row tight" });
    if (!here) does.append(button("Get the sound itself", () => loadAudio(s), !link || loading, "main"), el("span", { className: "soft", textContent: `${chip.blocksOf(s).size * 4} KB` }));
    else if (whole) does.append(button("Play here", () => hear(whole)), button("Save as WAV", () => keepWav(s)));
    if (live) does.append(button("Play on the PO", () => edit(change.play(s, set.key)), !canEdit()));
    out.push(does);
  }
  const follows = set.follows !== null;
  dl.append(...slider("Pitch", { min: -12, max: 12, by: .1, value: ((set.pitch - 13) * 10 + set.fine) / 10, text: (v) => (follows ? "SYNC" : semis(Math.round(v * 10))), off: follows, does: (v) => sound("pitch")(Math.round(v * 10) + 120) }),
    ...tick("", `Follow the tempo${set.follows ? `. Its own is ${(set.follows / 10).toFixed(1)} BPM` : ""}`, follows, (on) => sound("pitch")(on ? FOLLOW : 120), "follow"),
    ...slider("Volume", { min: 1, max: 63, value: set.volume, text: of63, does: sound("volume") }),
    ...slider("Filter", { min: -31, max: 31, value: filterAt(set.filter), text: (x) => filterText(filterOf(x)), does: (x) => sound("filter")(filterOf(x)) }),
    ...slider("Resonance", { min: 0, max: 63, value: set.resonance, text: of63, does: sound("resonance") }),
    ...choice("Mode", [["Trigger", 0], ["Gate", 1]], set.gate, sound("gate")));
  if (s < 8) dl.append(...pick("Scale", SCALES.map(([name], i) => [name, i]), set.scale, sound("scale")));
  else {
    const n = set.chops ? set.chops & 31 : 16, even = set.chops ? set.chops >> 5 : chip.even;
    dl.append(...choice("Chops", [["Where the hits are", 0], ["Even", 1]], even, (v) => sound("chops")(n | v << 5)), ...pick("How many", Array.from({ length: 16 }, (_, i) => [String(i + 1), i + 1]), n, (v) => sound("chops")(v | even << 5)));
  }
  dl.append(...tick("Muted", "", set.muted, sound("muted")));
  out.push(dl);
  if (all.length) out.push(...partPanel(s, here));
  if (all.length) {
    const about = el("dl", { className: "facts" }), shared = chip.shares(s);
    about.append(...row("Length", whole ? long(secondsOf(whole)) : `${all.length} separate sounds`), ...row("Quality", [...new Set(all.map((x) => QUALITY[x.grade][0]))].join(" and ")));
    if (shared.length) about.append(...row("Same recording as", shared.map((x) => x + 1).join(", ")));
    out.push(about);
  }
  return out;
}
// Where a sound, or a slice, starts and ends, and which way it plays
function partPanel(s, here) {
  const out = [], drum = s >= 8, at = drum ? slice : 0, sound = chip.slices(s)[at];
  if (drum) {
    const g = el("div", { className: "slices" }); g.setAttribute("role", "group"); g.setAttribute("aria-label", "Slices");
    chip.slices(s).forEach((x, i) => { const b = button(i + 1, () => { slice = i; fresh(); }, !x, "", `slice${i}`); b.setAttribute("aria-pressed", i === slice); g.append(b); });
    out.push(el("h3", { textContent: "Slices" }), g);
    if (sound && here) out.push(el("div", { className: "row tight" }, button("Play slice here", () => hear(sound)), button("Save slice as WAV", () => keepWav(s, at)), live ? button("Play slice on the PO", () => edit(change.play(s, at)), !canEdit()) : null));
  }
  if (!sound) return out;
  const most = chip.extent(sound), rate = rateOf(sound), dl = el("dl"), secs = (n) => `${(n / rate).toFixed(2)} s`, put = (a, b, back) => edit(change.trim(s, at, a, b, back));
  dl.append(...slider("Start", { min: 0, max: most - 64, by: "any", value: sound.start, text: secs, does: (v) => put(Math.min(Math.round(v), sound.end - 63), sound.end, sound.back) }),
    ...slider("End", { min: 64, max: most, by: "any", value: sound.end + 1, text: secs, does: (v) => put(sound.start, Math.max(Math.round(v) - 1, sound.start + 63), sound.back) }),
    ...choice("Direction", [["Forwards", 0], ["Backwards", 1]], sound.back, (v) => put(sound.start, sound.end, v)));
  out.push(dl);
  return out;
}
function poPanel() {
  const dl = el("dl"), po = (field) => (v) => edit(change.po(field, v));
  dl.append(...slider("PO volume", { min: 1, max: 16, value: (chip.volume ?? 8) + 1, text: (v) => `${v} of 16`, does: (v) => po("volume")(v - 1) }), ...choice("Muting stops", [["The sound", 0], ["The trigger", 1]], chip.muting, po("muting")), ...choice("New drums are cut", [["Where the hits are", 0], ["Even", 1]], chip.even, po("even")));
  return [el("h2", { textContent: "All sounds" }), dl];
}

// ---- patterns ----
const pack = (w) => w.pitch | w.volume << 6 | w.filter << 12 | w.resonance << 18;
const LENGTHS = [...Array.from({ length: 40 }, (_, i) => i + 1), ...Array.from({ length: 20 }, (_, i) => 45 + 5 * i), 0]; // tenths of a step, as the PO's knob has them; 0 for all of the sound
const lengthOf = (c) => (c.note >> 4 === 15 ? 0 : (c.note >> 4) * 10 - c.less), lasting = (c, tenths) => { const n = tenths ? Math.ceil(tenths / 10) : 15; return { ...c, note: c.note & 15 | n << 4, less: tenths ? n * 10 - tenths : 0 }; };
const lengthName = (t) => (t ? `${t / 10} step${t === 10 ? "" : "s"}` : "To its end");
function newNote(s) { const set = chip.slots[s], sized = s >= 8 && set.gate; return { word: pack(set) | (sized ? 32 : 0), note: set.key | (s < 8 || sized ? 15 : 1) << 4, less: 0 }; } // as the PO makes them
function choose(i, s) { // a step of a sound, which gets a note if there isn't one
  step = [i, s]; if (canEdit() && s !== "fx" && !chip.cell(pattern, i, s).note) { edit(change.cell(pattern, i, s, newNote(s))); } else fresh();
}
function patternGrid() {
  const cells = chip.pattern(pattern), fx = chip.effects[pattern], table = el("table"), head = el("tr", {}, el("th", { textContent: "Sound", scope: "col" })), is = (i, s) => !!step && step[0] === i && step[1] === s;
  const cell = (i, s, text, label, kind, does) => { const b = button(text, does, false, "note " + kind, `at${i}-${s}`); b.setAttribute("aria-label", label); b.setAttribute("aria-pressed", is(i, s)); b.tabIndex = is(i, s) || (!step && i === 0 && s === 0) ? 0 : -1; return el("td", {}, b); };
  for (let i = 0; i < 16; i++) head.append(el("th", { textContent: i + 1, scope: "col" }));
  const line = el("tr", { className: "fx" }, el("th", { textContent: "Effect", scope: "row" }));
  for (let i = 0; i < 16; i++) { const e = EFFECTS[fx[i]]; line.append(cell(i, "fx", e ? fx[i] + 1 : "", `Effect on step ${i + 1}: ${e ?? "none"}`, e ? "effect" : "blank", () => { step = [i, "fx"]; fresh(); })); if (e) line.lastChild.firstChild.title = e; }
  table.append(el("thead", {}, head), el("tbody", {}, line));
  for (let s = 0; s < 16; s++) {
    const some = cells.some((c) => c[s]?.note !== null && c[s]), tr = el("tr", { className: some ? "" : "none" }, el("th", { textContent: s + 1, scope: "row" }));
    for (let i = 0; i < 16; i++) {
      const c = cells[i][s], what = !c ? "empty" : c.note === null ? "only settings" : `${s < 8 ? "key" : "slice"} ${c.note + 1}`;
      tr.append(cell(i, s, !c ? "" : c.note === null ? "·" : c.note + 1, `Sound ${s + 1}, step ${i + 1}: ${what}`, !c ? "blank" : c.note === null ? "only" : "", () => choose(i, s)));
    }
    table.tBodies[0].append(tr);
  }
  table.addEventListener("keydown", (e) => {
    const at = e.target.dataset?.key?.match(/^at(\d+)-(\w+)$/), by = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key]; if (!at) return;
    if ((e.key === "Delete" || e.key === "Backspace") && at[2] !== "fx") { e.preventDefault(); step = [+at[1], +at[2]]; removeNote(); return; }
    if (!by) return; e.preventDefault();
    const i = (+at[1] + by[0] + 16) % 16, r = ((at[2] === "fx" ? 0 : +at[2] + 1) + by[1] + 17) % 17; table.querySelector(`[data-key="at${i}-${r ? r - 1 : "fx"}"]`).focus();
  });
  return table;
}
function removeNote() { const [i, s] = step, c = chip.cell(pattern, i, s); if (c.note || c.word) edit(change.cell(pattern, i, s, { word: 0, note: 0, less: 0 })); }
function effectPick(i) { return pick("Effect", EFFECTS.map((e, k) => [e ? `${k + 1}. ${e}` : "None", k]), chip.effects[pattern][i], (e) => edit(change.effect(pattern, i, e))); }
function stepPanel() {
  if (!step) return [el("h2", { textContent: `Pattern ${pattern + 1}` }), el("p", { className: "soft", textContent: canEdit() ? "Click an empty step to add a note, or a note to change it. The top row is for effects." : "Click a note to see all about it." })];
  const [i, s] = step, dl = el("dl");
  if (s === "fx") { dl.append(...effectPick(i)); return [el("h2", { textContent: `Step ${i + 1}` }), dl]; }
  const c = chip.cell(pattern, i, s), set = chip.slots[s], put = (raw) => edit(change.cell(pattern, i, s, { ...c, ...raw })), title = el("h2", { textContent: `Sound ${s + 1}, step ${i + 1}` });
  if (!c.note && !c.word) { dl.append(...effectPick(i)); return [title, el("p", { className: "soft", textContent: "Nothing here." }), dl]; }
  // Any that's 0 is what it was before this step; but the PO gives notes all four
  const w = c.word, now = { pitch: w & 31 || set.pitch, volume: w >> 6 & 63 || set.volume, filter: w >> 12 & 63 || set.filter, resonance: w ? w >> 18 & 63 : set.resonance };
  const field = (name) => (v) => put({ word: c.note ? pack({ ...now, [name]: v }) | w & 32 : pack({ pitch: w & 31, volume: w >> 6 & 63, filter: w >> 12 & 63, resonance: now.resonance, [name]: v }) | w & 32 });
  if (c.note) {
    const scale = SCALES[set.scale][1], k = c.note & 15, sized = s < 8 || !!(w & 32);
    dl.append(...pick(s < 8 ? "Key" : "Slice", Array.from({ length: 16 }, (_, n) => [s < 8 ? `${n + 1} (${scale[n] > 0 ? "+" : ""}${scale[n]})` : String(n + 1), n]), k, (n) => put({ note: c.note & 0xf0 | n })));
    if (s >= 8) dl.append(...choice("Plays", [["A number of times", 0], ["For a length", 1]], sized ? 1 : 0, (v) => put(v ? { word: (w || pack(now)) | 32, note: k | 0xf0, less: 0 } : { word: w & ~32, note: k | 16, less: 0 })));
    if (sized) { const t = lengthOf(c), at = LENGTHS.reduce((a, x, n) => (Math.abs((x || 999) - (t || 999)) < Math.abs((LENGTHS[a] || 999) - (t || 999)) ? n : a), 0); let first = true; dl.append(...slider("Length", { min: 0, max: LENGTHS.length - 1, value: at, text: (n) => { const now = first || n === at ? t : LENGTHS[n]; first = false; return lengthName(now); }, does: (n) => put(lasting(c, LENGTHS[n])) })); }
    else { const n = c.note >> 4, all = [...new Set([1, 2, 3, 4, 6, 8, n])].sort((a, b) => a - b); dl.append(...pick("Times", all.map((x) => [String(x), x]), n, (x) => put({ note: k | x << 4 }))); }
  }
  dl.append(...slider("Pitch", { min: -12, max: 12, value: now.pitch - 13, text: (v) => (set.follows !== null ? "SYNC" : semis(v * 10 + set.fine)), off: set.follows !== null, does: (v) => field("pitch")(v + 13), key: "step pitch" }),
    ...slider("Volume", { min: 1, max: 63, value: now.volume, text: of63, does: field("volume"), key: "step volume" }), ...slider("Filter", { min: -31, max: 31, value: filterAt(now.filter), text: (x) => filterText(filterOf(x)), does: (x) => field("filter")(filterOf(x)), key: "step filter" }),
    ...slider("Resonance", { min: 0, max: 63, value: now.resonance, text: of63, does: field("resonance"), key: "step resonance" }), ...effectPick(i));
  return [title, c.note ? "" : el("p", { className: "soft", textContent: "No note, only settings, for whatever's sounding by then." }), dl, el("div", { className: "row tight" }, button("Remove", removeNote, !canEdit()), live ? button("Play on the PO", () => edit(change.play(s, c.note & 15)), !canEdit() || !c.note, "", "play step") : null)];
}
let clearing = -1, chainText = null;
function patternBar() {
  const used = chip.pattern(pattern).some((r) => r.some(Boolean)) || chip.effects[pattern].some((e) => e !== 15), off = !canEdit(), to = keyed(el("select", { disabled: off }, el("option", { value: "", textContent: "Copy to…" }), ...chip.effects.map((_, p) => p).filter((p) => p !== pattern).map((p) => el("option", { value: p, textContent: `${p + 1}${chip.usesPattern(p) ? " (replaces it)" : ""}` }))), "copy");
  to.setAttribute("aria-label", "Copy this pattern to"); to.addEventListener("change", () => { if (to.value !== "") edit(change.copy(pattern, +to.value)); });
  const clear = clearing === pattern ? [button(`Yes, clear pattern ${pattern + 1}`, () => { clearing = -1; step = null; edit(change.clear(pattern)); }, off, "main", "clear"), button("Keep it", () => { clearing = -1; fresh(); })] : [button("Clear", () => { clearing = pattern; fresh(); }, off || !used, "", "clear")];
  const only = chip.chained.length === 1 && chip.chained[0] === pattern;
  return [button(only ? "Chosen on the PO" : "Choose on the PO", () => edit(change.chain([pattern])), off || only, "", "choose"), to, ...clear];
}
function songPanel() {
  const dl = el("dl"), now = chip.chained.map((p) => p + 1).join(", "), chain = keyed(el("input", { type: "text", value: chainText ?? now, disabled: !canEdit(), autocomplete: "off" }), "chain"), said = el("span", { className: "soft" });
  chain.setAttribute("aria-label", "Chain"); chain.addEventListener("input", () => { chainText = chain.value; });
  const set = () => { const list = chain.value.split(/[\s,]+/).filter(Boolean).map(Number); if (!list.length || list.length > 128 || list.some((n) => !(n >= 1 && n <= 16 && n % 1 === 0))) { said.textContent = "Up to 128 numbers from 1 to 16, with commas between."; return; } chainText = null; if (list.join(", ") !== now) edit(change.chain(list.map((n) => n - 1))); else fresh(); };
  chain.addEventListener("keydown", (e) => { if (e.key === "Enter") set(); });
  dl.append(...slider("Tempo", { min: 60, max: 240, value: chip.tempo, text: (v) => `${v} BPM`, does: (v) => edit(change.po("tempo", v)) }), ...slider("Swing", { min: 0, max: 64, value: chip.swing, text: String, does: (v) => edit(change.po("swing", v)) }),
    ...pick("Next pattern", [["Starts at the end", 0], ["Starts at once, from step 1", 1], ["Starts at once, in place", 2]], chip.change, (v) => edit(change.po("change", v))), el("dt", { textContent: "Chain" }), el("dd", { className: "chain" }, chain, button("Set", set, !canEdit(), "", "set chain"), said));
  return [dl];
}
function fresh() {
  if (dragging) { late = true; return; }
  const has = !!chip, from = !has ? "" : live ? "From the PO" : `From the backup ${chip.name}, which can't be changed.${link ? " Press Read the PO to work on the PO." : ""}`, focus = document.activeElement?.dataset?.key, caret = focus === "chain" ? document.activeElement.selectionStart : null;
  for (const e of document.querySelectorAll(".from")) e.textContent = from + (live && stale && !changed ? ". It's changed since: read it again to see." : "");
  $("connect").classList.toggle("main", !link);
  for (const e of document.querySelectorAll(".again")) { e.textContent = has && live ? "Read it again" : "Read the PO"; e.disabled = !link || loading || !!todo.length; }
  for (const e of document.querySelectorAll(".undo")) { e.hidden = !live; e.disabled = !undos.length || !canEdit(); }
  for (const e of document.querySelectorAll(".needs")) e.hidden = !has;
  for (const e of document.querySelectorAll(".none")) if (e.tagName === "P") { e.hidden = has; e.textContent = link ? "Nothing's been read yet. Stop the PO if it's playing, then press Read the PO." : "Connect to the PO, or open a backup on the Backup tab."; }
  $("backup-go").disabled = !link || loading; $("put-go").disabled = !link || loading; if (putting) askToPut(); $("zip").disabled = !has || loading || ![...chip.slots.keys()].some((s) => chip.blocksOf(s).size && chip.hasAudio(s)); $("open").disabled = loading;
  if (!has) return;
  if (!$("sounds").hidden) { $("slots").replaceChildren(...chip.slots.map((_, s) => soundCard(s))); $("sound").replaceChildren(...soundPanel()); $("po").replaceChildren(...poPanel()); $("staged").replaceChildren(...stagedBar()); $("staged").hidden = !staged.size; $("how").hidden = !live; }
  if (!$("patterns").hidden) {
    $("which").replaceChildren(...chip.effects.map((_, p) => { const b = button(p + 1, () => { pattern = p; step = null; clearing = -1; fresh(); }, false, "pat" + (chip.usesPattern(p) ? "" : " empty"), `pat${p}`); b.setAttribute("aria-pressed", p === pattern); return b; }));
    $("bar").replaceChildren(...patternBar()); $("song").replaceChildren(...songPanel()); const across = $("grid").scrollLeft; $("grid").replaceChildren(patternGrid()); $("grid").scrollLeft = across; $("step").replaceChildren(...stepPanel());
  }
  if (focus) { const e = document.querySelector(`main:not([hidden]) [data-key="${CSS.escape(focus)}"]`); if (e && !e.disabled) { e.focus({ preventScroll: true }); if (caret !== null) e.setSelectionRange(caret, caret); } }
  waves();
}
function waves() { if (chip && !$("sounds").hidden) { document.querySelectorAll("#slots .card").forEach((c, s) => { const k = c.querySelector("canvas"); if (k) drawWave(k, s); }); const w = $("sound").querySelector("canvas"); if (w) drawWave(w, slot, true); } }
window.addEventListener("resize", waves);

for (const e of document.querySelectorAll(".again")) e.addEventListener("click", load);
for (const e of document.querySelectorAll(".undo")) e.addEventListener("click", undo);
$("backup-go").addEventListener("click", backUp); $("zip").addEventListener("click", keepAll); $("open").addEventListener("click", () => $("backup-file").click());
$("backup-file").addEventListener("change", async () => {
  const f = $("backup-file").files[0]; $("backup-file").value = "";
  if (!f || loading) return;
  await busyWith(async () => { const c = Chip.from(new Uint8Array(await f.arrayBuffer())); chip = Object.assign(c, { name: f.name }); live = null; staged.clear(); todo = []; undos = []; changed = 0; recheck = false; slice = 0; pattern = c.chained[0]; step = null; notice(`Opened ${f.name}. It's on the Sounds and Patterns tabs now. Nothing on the PO has changed.`); });
});
const BOOK = ["sounds", "patterns", "backup"];
function turnTo(page) { silence(); if (!loading) notice(""); if (BOOK.includes(page)) { fresh(); if (!chip && link && page !== "backup" && !loading) load(); } }
