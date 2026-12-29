// ---- changing things on the PO: ../firmware/desk.h, and edit() in main.c. The PO goes on working as it's changed ----
const KNOCK_3 = 14707, QUICK = 256, WORD = 14710, OPEN = 8, DONE = 9, FULL = 10, WRONG = 11;
const EDIT = { SOUND: 0, TRIM: 1, CELL: 2, EFFECT: 3, CLEAR: 4, COPY: 5, PO: 6, CHAIN: 7, PLAY: 8, NOTE: 9, LOCK: 10, DELETE: 11, CUT: 12 }, SOUND_FIELDS = ["pitch", "volume", "filter", "resonance", "gate", "muted", "scale", "chops"], PO_FIELDS = ["tempo", "swing", "volume", "muting", "even", "change"];
const FOLLOW = 1000, low = (v) => v & 0x7fff, first = (what, x) => what << 10 | x;
// What fits in one message: what, x's shift, how many x's, what goes with them, and from which value on, and how many. As `quick` in desk.c
const QUICKS = [[0, 4, 16, 1, 0, 64], [0, 4, 16, 2, 0, 64], [0, 4, 16, 3, 0, 64], [0, 4, 16, 0, 0, 241], [0, 4, 16, 0, 1000, 1], [0, 4, 16, 4, 0, 2], [0, 4, 16, 5, 0, 2], [0, 4, 8, 6, 0, 5], [0, 4, 8, 0x87, 0, 64], [3, 0, 256, 0, 0, 16], [4, 0, 16, 0, 0, 1], [5, 0, 256, 0, 0, 1],
  [6, 0, 1, 0, 60, 181], [6, 0, 1, 1, 0, 65], [6, 0, 1, 2, 0, 16], [6, 0, 1, 3, 0, 2], [6, 0, 1, 4, 0, 2], [6, 0, 1, 5, 0, 3], [7, 0, 1, 1, 0x1000, 16], [8, 0, 256, 0, 0, 1], [11, 0, 16, 0, 0, 1], [12, 0, 16, 0, 0, 1]];
function quick([w0, w1 = 0]) {
  let n = QUICK;
  for (const [what, shift, many, and, least, most] of QUICKS) {
    const x = ((w0 & 1023) - and) >> shift;
    if (w0 >> 10 === what && x >= 0 && x < many && first(what, x << shift | and) === w0 && w1 >= least && w1 < least + most) return n + x * most + w1 - least;
    n += many * most;
  }
  return null;
}

// Each change: the words that ask the PO for it, `kind`, `same` (a later one with the same one takes its place), what it does to what's shown, and how to take it back
const change = {
  sound(s, field, v) {
    const set = chip.slots[s], was = field === "pitch" ? (set.follows === null ? (set.pitch - 13) * 10 + set.fine + 120 : FOLLOW) : field === "chops" ? set.chops : set[field];
    return { kind: "sound", same: `sound ${s} ${field}`, words: [first(EDIT.SOUND, s << 4 | SOUND_FIELDS.indexOf(field)), v], back: field === "chops" ? null : () => change.sound(s, field, was), reread: field === "chops",
      show() { if (field === "pitch") { const t = v === FOLLOW ? 0 : v - 120, near = Math.floor((t + 5) / 10); set.pitch = 13 + near; set.fine = t - near * 10; set.follows = v === FOLLOW ? set.follows ?? 0 : null; } else set[field] = v; } };
  },
  trim(s, slice, start, end, back) {
    const i = s < 8 ? s : 8 + 16 * (s - 8) + slice, sound = chip.sounds[i], was = [sound.start, sound.end, sound.back];
    return { kind: "trim", same: `trim ${i}`, words: [first(EDIT.TRIM, s << 4 | slice), low(start), low(end), start >> 15 | end >> 15 << 5 | back << 10], back: () => change.trim(s, slice, ...was), show() { Object.assign(chip.sounds[i], { start, end, back }); } };
  },
  cell(p, step, s, raw) { // raw: { word, note, less }, just as they're stored
    const was = chip.cell(p, step, s);
    return { kind: "cell", touches: p, same: `cell ${p} ${step} ${s}`, from: was, back: () => change.cell(p, step, s, was), show() { chip.setCell(p, step, s, raw); }, choose(from) { return cellWords(p, step, s, from, raw); } };
  },
  effect(p, step, e) { const was = chip.effects[p][step]; return { kind: "effect", same: `effect ${p} ${step}`, words: [first(EDIT.EFFECT, p << 4 | step), e], back: () => change.effect(p, step, was), show() { chip.effects[p][step] = e; } }; },
  clear(p) { return { kind: "clear", touches: p, words: [first(EDIT.CLEAR, p)], show() { chip.clearPattern(p); } }; },
  copy(p, to) { return { kind: "copy", touches: to, words: [first(EDIT.COPY, p << 4 | to)], show() { chip.copyPattern(p, to); } }; },
  po(field, v) { const was = chip[field]; return { kind: "po", same: `po ${field}`, words: [first(EDIT.PO, PO_FIELDS.indexOf(field)), v], back: was === null ? null : () => change.po(field, was), show() { chip[field] = v; } }; },
  chain(list) {
    const was = chip.chained, all = [];
    for (let i = 0; i < list.length; i += 3) { const some = list.slice(i, i + 3); all.push([first(EDIT.CHAIN, i ? 0 : 1), some.reduce((a, p, k) => a | p << 4 * k, some.length << 12)]); }
    return { kind: "chain", same: "chain", all, back: () => change.chain(was), show() { chip.chained = list; } };
  },
  remove(s) { return { kind: "remove", words: [first(EDIT.DELETE, s)], show() { chip.emptySlot(s); } }; },
  play(s, key) { return { kind: "play", same: "play", words: [first(EDIT.PLAY, s << 4 | key)], quiet: true, show() {} }; },
};

// The fewest that do it, when what's there now is `from`: what the PO makes of a note, or of one setting, is in edit() in main.c
function cellWords(p, step, s, from, raw) {
  const same = (a) => a.word === raw.word && a.note === raw.note && a.less === raw.less, parts = (w) => [w & 31, w >> 6 & 63, w >> 12 & 63, w >> 18 & 63], word = ([a, b, c, d]) => a | b << 6 | c << 12 | d << 18, set = chip.slots[s], own = [set.pitch, set.volume, set.filter, set.resonance];
  const filled = (w) => (w ? parts(w).map((v, i) => (i < 3 ? v || own[i] : v)) : own), at = step << 4 | s;
  if (!stale) {
    const sized = raw.word & 32, note = raw.note ? { word: word(filled(from.note ? from.word : 0)) | sized, note: raw.note, less: raw.less } : { word: 0, note: 0, less: 0 };
    if (same(note)) return [first(EDIT.NOTE, p >> 3 << 9 | (sized ? 256 : 0) | at), (p & 7) << 12 | raw.less << 8 | raw.note];
    for (let f = 0; f < 4; f++) {
      const v = parts(raw.word)[f], now = from.note ? filled(from.word) : from.word ? parts(from.word) : [0, 0, 0, own[3]]; now[f] = v;
      if ((v || f === 3) && same({ ...from, word: word(now) | from.word & 32 })) return [first(EDIT.LOCK, f << 8 | at), p << 8 | v];
    }
  }
  return [first(EDIT.CELL, at), p << 8 | raw.note, low(raw.word), raw.word >> 15 | raw.less << 9];
}

let sending = false, todo = [], undos = [], openTill = 0, changed = 0, savedAt = 0, recheck = false, touchedAt = -1e9, checkAt = 0, gesture = 0, wake = null; // changed: when the last one went, until it's saved
const nap = (ms) => new Promise((r) => { wake = r; setTimeout(r, ms); });
const canEdit = () => !!(chip && live && link && !link.closed && !loading);
function edit(...list) {
  if (!canEdit()) return;
  const backs = [];
  for (const c of list) {
    if (c.back) backs.unshift({ same: c.same, back: c.back }); else if (c.kind !== "play") undos = [];
    // It takes the place of one like it that hasn't gone yet, but not past another kind, which may depend on it
    let k = todo.length - 1; while (k >= 0 && todo[k].kind === c.kind && todo[k].same !== c.same) k--;
    if (c.same && k >= 0 && todo[k].same === c.same) { if (c.from) c.from = todo[k].from; todo.splice(k, 1); }
    if (c.choose) c.words = c.choose(c.from);
    c.show(); todo.push(c);
  }
  const top = undos.at(-1), more = top && backs.length === 1 && top.list.length === 1 && top.list[0].same === backs[0].same && top.gesture === gesture && (dragging || performance.now() - top.at < 1500);
  if (more) top.at = performance.now(); else if (backs.length) undos.push({ list: backs, at: performance.now(), gesture });
  if (undos.length > 100) undos.shift();
  saying(); fresh(); wake?.();
}
function undo() {
  const u = undos.pop(); if (!u || !canEdit()) return;
  const kept = undos; undos = []; edit(...u.list.map((x) => x.back())); undos = kept; fresh();
}
function saying() { const text = todo.length || sending ? "Sending…" : changed ? "Saving…" : performance.now() - savedAt < 4000 ? "Saved on the PO." : ""; for (const e of document.querySelectorAll(".edits")) if (e.textContent !== text) e.textContent = text; }
let following = false; // the PO's playing

// It listens for 15 s after the last one. So that there's no wait for that, it's asked as soon as anything's touched
const wantsOpen = () => canEdit() && (page === "sounds" || page === "patterns") && performance.now() - touchedAt < 2000 && performance.now() > openTill && !changed && !todo.length;
async function openDesk() {
  const desk = await Desk.find(link);
  if (performance.now() < openTill) return desk;
  for (let tries = 0; ; tries++) {
    const before = await desk.header(); await desk.say(KNOCK); await desk.say(KNOCK_3); const h = await desk.answer(before);
    if (h.state === OPEN) { desk.turn = 0; desk.seen = h; openTill = performance.now() + 10000; return desk; }
    if (tries > 4) throw new Error("The PO isn't taking changes. Try again."); await pause(300);
  }
}
// As many as are waiting, one after another, and then one look at whether they were all made
let again = 0; // times that it's been sent again
// The PO has room for five changed patterns till it's saved them, so no more than that go at a time
const dirty = new Set();
async function untilSaved(desk) {
  for (const from = performance.now(); ;) {
    const h = await desk.header(); if (!h.crc[0]) break;
    if (performance.now() - from > 20000) throw new Error("The PO has changes that it can't save. Leave it alone for a moment. If that doesn't help, check its batteries.");
    await pause(100);
  }
  dirty.clear(); openTill = 0;
}
async function sendEdits() {
  const batch = []; sending = true;
  try {
    let desk = await openDesk(), count = 0; const codes = [], room = () => { const p = todo[0]?.touches; return p === undefined || dirty.has(p) || dirty.size < 5; };
    if (!room()) { await untilSaved(desk); desk = await openDesk(); }
    while (todo.length && codes.length < 24 && room()) {
      const c = todo.shift(); batch.push(c); if (c.touches !== undefined) dirty.add(c.touches);
      for (const words of c.all ?? [c.words]) { const q = quick(words); count++; if (q !== null) codes.push(q); else for (const w of words) { codes.push(WORD + desk.turn * 0x8000 + w); desk.turn ^= 1; } }
    }
    const well = await desk.sayAll(codes), h = await desk.header(), made = h.block - desk.seen.block, not = h.blocks - desk.seen.blocks;
    if (h.state === OPEN && well && !not && made >= count) { desk.seen = h; openTill = performance.now() + 10000; again = 0; }
    else { // All of them again: doing one twice makes no difference
      openTill = 0;
      if (++again > (not && h.state === WRONG ? 3 : 40)) throw new Error(h.state === WRONG ? "The PO wouldn't take that change." : h.state === FULL ? "Too many patterns are waiting to be saved. Leave the PO alone for a moment, then try again." : "The PO is recording, or still saving. Try again once it's done.");
      todo = [...batch, ...todo]; if (not && h.state === FULL) await untilSaved(desk); else await pause(not && h.state !== WRONG ? 500 : 50);
    }
    if (batch.some((c) => c.kind !== "play")) { changed = performance.now(); checkAt = changed + 3000; }
    recheck ||= batch.some((c) => c.reread);
  } catch (e) { // what's shown isn't so any more
    todo = []; undos = []; openTill = again = 0; dirty.clear(); changed ||= performance.now(); checkAt = 0; recheck = true;
    if (!link || link.closed) { sending = false; throw e; }
    notice(e.message || String(e), true);
  }
  sending = false; saying(); if (!todo.length) fresh();
}
// Whether it's saved them, and whether anything's been changed on the PO itself
let askedAt = 0;
const wantsSaved = () => changed && !recheck && !todo.length && performance.now() - Math.max(askedAt, changed) > 300;
async function askSaved() {
  askedAt = performance.now(); const desk = await openDesk(), h = await desk.header(), was = changed;
  if (!h.crc[0] && !todo.length && changed === was) { changed = 0; dirty.clear(); savedAt = performance.now(); live.written = h.written; saying(); setTimeout(saying, 4100); }
}
const settled = () => !dragging && performance.now() - touchedAt > 2500;
// After a drum's been cut again, or if anything went wrong, it's all read again once it's saved
const wantsCheck = () => recheck && changed && !todo.length && !following && settled() && performance.now() > checkAt;
async function check() {
  const quietly = changed;
  try {
    const desk = await Desk.find(link), h = await desk.enter();
    try { await readList(desk, h); } finally { if (link && !link.closed) await desk.leave().catch(() => {}); }
    if (changed === quietly) { changed = 0; recheck = false; savedAt = performance.now(); setTimeout(saying, 4100); }
    openTill = 0;
  } catch (e) { if (!link || link.closed) throw e; openTill = 0; checkAt = performance.now() + 5000; } // it's being played: later
  saying(); fresh();
}
let dragging = false;
for (const e of ["pointerdown", "keydown"]) document.addEventListener(e, () => { touchedAt = performance.now(); if (e === "pointerdown") { dragging = true; gesture++; } wake?.(); }, true);
for (const e of ["pointerup", "pointercancel"]) document.addEventListener(e, () => { touchedAt = performance.now(); dragging = false; if (late) { late = false; setTimeout(fresh); } }, true);
let late = false; // it was to be drawn again, but something was being dragged
