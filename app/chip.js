// ---- what's on a PO-33's memory chip: ../chip/LAYOUT.md ----
// 256 blocks of 4 KB. `have` is which of them have been read, since recordings are only fetched when they're wanted.
const BLOCK = 4096, BLOCKS = 256, NOBODY = 255, STD_RATE = 23437.5;
const EFFECTS = ["Loop 16", "Loop 12", "Loop short", "Loop shorter", "Unison", "Unison low", "Octave up", "Octave down", "Stutter 4", "Stutter 3", "Scratch", "Scratch fast", "6/8", "Retrigger", "Reverse", null];
const SCALES = [["Natural minor", [7, 8, 10, 11, 0, 2, 3, 5, -5, -4, -2, -1, -12, -10, -9, -7]], ["Major", [7, 9, 11, 12, 0, 2, 4, 5, -7, -5, -3, -1, -13, -12, -10, -8]],
  ["Minor pentatonic", [10, 12, 15, 17, 0, 3, 5, 7, -9, -7, -5, -2, -19, -17, -14, -12]], ["Major pentatonic", [9, 12, 14, 16, 0, 2, 4, 7, -10, -8, -5, -3, -20, -17, -15, -12]], ["Chromatic", [4, 5, 6, 7, 0, 1, 2, 3, -4, -3, -2, -1, -8, -7, -6, -5]]];
const QUALITY = [["STD", STD_RATE], ["HI", STD_RATE * 2], ["LO", STD_RATE / 2]];

class Chip {
  constructor(data) { this.data = new Uint8Array(BLOCK * (BLOCKS + 4)).fill(255); if (data) this.data.set(data); this.have = new Set(); this.peaks = new Map(); } // the last four are for patterns, if it has none yet
  static from(file) { // one that was saved: all of it, and perhaps what's written after it
    if (file.length < BLOCK * BLOCKS) throw new Error("That isn't a PO-33 backup: it's too short.");
    const chip = new Chip(file.slice(0, BLOCK * BLOCKS)); let about = null;
    if (file.length > BLOCK * BLOCKS) {
      const v = new DataView(file.buffer, file.byteOffset), end = file.length, text = (a, b) => new TextDecoder().decode(file.subarray(a, b));
      if (text(end - 8, end) !== "PO33BKUP" || v.getUint32(end - 12, true) !== end - 12 - BLOCK * BLOCKS) throw new Error("That isn't a PO-33 backup, or the end of it is missing.");
      about = JSON.parse(text(BLOCK * BLOCKS, end - 12));
      if (crc32(chip.data.subarray(0, BLOCK * BLOCKS)) !== about.crc) throw new Error("That backup is damaged: its checksum is wrong.");
    }
    let newest = -1, at = 0;
    for (let b = 242; b < 255; b++) if (Chip.isIndex(chip.block(b)) && u32(chip.block(b), 4) > newest) { newest = u32(chip.block(b), 4); at = b; }
    if (newest < 0) throw new Error("That isn't a PO-33 backup: it has no list of sounds in it.");
    for (let b = 0; b < BLOCKS; b++) chip.have.add(b);
    chip.read(at); chip.about = about;
    return chip;
  }
  save(more) { // everything that's in use, and what it is
    const whole = new Uint8Array(BLOCK * BLOCKS).fill(255);
    for (const b of this.used()) { if (!this.have.has(b)) throw new Error("It isn't all here yet."); whole.set(this.block(b), b * BLOCK); }
    const words = new TextEncoder().encode(JSON.stringify({ what: "PO-33 backup", ...more, crc: crc32(whole) })), out = new Uint8Array(whole.length + words.length + 12);
    out.set(whole); out.set(words, whole.length); new DataView(out.buffer).setUint32(out.length - 12, words.length, true); out.set(new TextEncoder().encode("PO33BKUP"), out.length - 8);
    return out;
  }
  static isIndex(b) { return b[0] === 0x21 && b[1] === 0x6f && b[2] === 0x69 && b[3] === 0x4d; } // "!oiM"
  block(b) { return this.data.subarray(b * BLOCK, (b + 1) * BLOCK); }
  put(b, bytes) { this.data.set(bytes, b * BLOCK); this.have.add(b); }
  chain(first) {
    const out = [];
    for (let b = first; b !== NOBODY; b = this.next[b]) { if (out.includes(b) || out.length > 241) throw new Error("The chip's list of sounds doesn't add up."); out.push(b); }
    return out;
  }
  // Everything but the sounds themselves and the notes
  read(at) {
    const b = this.block(at), name = (a) => String.fromCharCode(...b.subarray(a, a + 4)), bit = (a, i) => b[a + (i >> 3)] >> (i & 7) & 1;
    if (!Chip.isIndex(b)) throw new Error("The chip has no list of sounds.");
    this.at = at; this.next = b.slice(0x108, 0x208); this.written = u32(b, 4);
    const ours = name(0xf00) === "SMP1", graded = name(0xf20) === "SMP2", kept = name(0xf50) === "SMP3", more = name(0xfb0) === "SMP4", most = name(0xfc8) === "SMP5";
    this.sounds = Array.from({ length: 136 }, (_, i) => {
      const o = 0x208 + 6 * i, start = b[o] | b[o + 1] << 8 | (b[o + 2] & 15) << 16, end = b[o + 2] >> 4 | b[o + 3] << 4 | b[o + 4] << 12, first = b[o + 5];
      return first === NOBODY ? null : { start, end, first, back: ours ? bit(0xf04, i) : 0, grade: graded ? Math.min(b[0xf24 + (i >> 2)] >> (i & 3) * 2 & 3, 2) : 0 };
    });
    const of = (v, or) => (v === 255 ? or : v);
    this.slots = Array.from({ length: 16 }, (_, s) => {
      const own = 0xf50 + 32 + 4 * s, k = kept && b[own] >= 1 && b[own] < 32 && b[own + 1] < 64 && b[own + 2] < 64 && b[own + 3] < 64 ? own : 0, fine = more ? b[0xfb8 + s] << 24 >> 24 : 0, tempo = most ? b[0xfd6 + 2 * s] | b[0xfd7 + 2 * s] << 8 : 0xffff;
      return { pitch: k ? b[k] : 13, volume: k ? b[k + 1] : 32, filter: k ? b[k + 2] : 63, resonance: k ? b[k + 3] : 32, fine: Math.abs(fine) <= 5 ? fine : 0, gate: ours ? bit(0xf18, s) : 0, muted: more ? bit(0xfb4, s) : 0,
        key: kept ? Math.min(of(b[0xf50 + 16 + s], s < 8 ? 4 : 0), 15) : s < 8 ? 4 : 0, follows: tempo <= 2400 ? tempo : null, scale: s < 8 && most && b[0xfcc + s] < 5 ? b[0xfcc + s] : 0, chops: s >= 8 && most ? of(b[0xff6 + s - 8], 0) : 0 };
    });
    this.tempo = b[0x539]; this.swing = kept ? Math.min(of(b[0xf54], 0), 64) : 0; this.muting = most && b[0xffe] === 1 ? 1 : 0; this.volume = kept ? of(b[0xf55], 8) : null; this.even = kept && b[0xf58 + 4] === 1 ? 1 : 0; this.change = most && b[0xfd4] < 3 ? b[0xfd4] : 0;
    this.effects = Array.from({ length: 16 }, (_, p) => Array.from({ length: 16 }, (_, s) => b[0x53a + 8 * p + (s >> 1)] >> (s & 1 ? 0 : 4) & 15));
    this.patternBlocks = [...b.subarray(0x5ba, 0x5be)];
    if (this.patternBlocks.some((x) => x > 241)) { this.patternBlocks = [256, 257, 258, 259]; for (const x of this.patternBlocks) this.put(x, new Uint8Array(BLOCK)); }
    this.chained = [...b.subarray(0x5be, 0x5be + Math.max(1, Math.min(b[0x63e], 128)))].map((p) => p & 15);
    this.tenths = b.slice(0x700, 0xf00);
  }
  used() { return new Set([this.at, 255, ...this.patternBlocks, ...this.sounds.filter(Boolean).flatMap((s) => this.chain(s.first))].filter((b) => b < BLOCKS)); }
  slices(slot) { return slot < 8 ? [this.sounds[slot]] : this.sounds.slice(8 + 16 * (slot - 8), 24 + 16 * (slot - 8)); }
  blocksOf(slot) { return new Set(this.slices(slot).filter(Boolean).flatMap((s) => this.chain(s.first))); }
  extent(sound) { // how long its recording is: what's after the end was never written. If that hasn't been read, it's to the end of its last block
    const chain = this.chain(sound.first), last = this.block(chain.at(-1)); let n = chain.length * BLOCK;
    if (this.have.has(chain.at(-1))) for (let i = BLOCK - 1; i >= 0 && last[i] === 255; i--) n--;
    return Math.max(n, sound.end + 1);
  }
  hasAudio(slot) { return [...this.blocksOf(slot)].every((b) => this.have.has(b)); }
  // One pattern: for each step and sound, null or what's there. Lengths are in steps, or null for all of the sound
  pattern(p) {
    const word = (i) => { const at = 768 * p + i, b = this.block(this.patternBlocks[at >> 12]); return b[at & 4095]; }, notes = this.block(this.patternBlocks[3]);
    return Array.from({ length: 16 }, (_, step) => Array.from({ length: 16 }, (_, s) => {
      const o = 48 * step + 3 * s, w = word(o) | word(o + 1) << 8 | word(o + 2) << 16, note = notes[256 * p + 16 * step + s], high = note >> 4;
      if (!note && !w) return null;
      const two = this.tenths[128 * p + 8 * step + (s >> 1)], less = 15 - (s & 1 ? two & 15 : two >> 4), sized = s < 8 || !!(w & 32);
      const set = w ? { pitch: w & 31 || null, volume: w >> 6 & 63 || null, filter: w >> 12 & 63 || null, resonance: w >> 18 & 63 } : null;
      return { note: note ? note & 15 : null, length: note && sized ? (high === 15 ? null : high - (less >= 1 && less <= 9 ? less / 10 : 0)) : undefined, times: note && !sized ? high : undefined, set };
    }));
  }
  // One step of one, as it's stored: 24 bits of settings, the note, and how many tenths to take off its length
  cell(p, step, s) {
    const at = 768 * p + 48 * step + 3 * s, byte = (i) => this.block(this.patternBlocks[at + i >> 12])[at + i & 4095], note = this.block(this.patternBlocks[3])[256 * p + 16 * step + s], two = this.tenths[128 * p + 8 * step + (s >> 1)], less = 15 - (s & 1 ? two & 15 : two >> 4);
    return { word: byte(0) | byte(1) << 8 | byte(2) << 16, note, less: note && less >= 1 && less <= 9 && note >> 4 !== 15 ? less : 0 };
  }
  setCell(p, step, s, { word, note, less }) {
    const at = 768 * p + 48 * step + 3 * s, t = 128 * p + 8 * step + (s >> 1), v = 15 - less;
    for (let i = 0; i < 3; i++) this.block(this.patternBlocks[at + i >> 12])[at + i & 4095] = word >> 8 * i & 255;
    this.block(this.patternBlocks[3])[256 * p + 16 * step + s] = note; this.tenths[t] = s & 1 ? (this.tenths[t] & 0xf0) | v : (this.tenths[t] & 15) | v << 4;
  }
  emptySlot(s) { // and all that's set for it
    for (let i = s < 8 ? s : 8 + 16 * (s - 8), n = s < 8 ? 1 : 16; n--; i++) this.sounds[i] = null;
    Object.assign(this.slots[s], { pitch: 13, volume: 32, filter: 63, resonance: 32, fine: 0, gate: 0, muted: 0, key: s < 8 ? 4 : 0, follows: null, scale: 0, chops: 0 });
  }
  clearPattern(p) { for (let i = 0; i < 256; i++) this.setCell(p, i >> 4, i & 15, { word: 0, note: 0, less: 0 }); this.effects[p].fill(15); }
  copyPattern(p, to) { for (let i = 0; i < 256; i++) this.setCell(to, i >> 4, i & 15, this.cell(p, i >> 4, i & 15)); this.effects[to] = [...this.effects[p]]; }
  usesPattern(p) { return this.patternBlocks.every((b) => this.have.has(b)) && this.block(this.patternBlocks[3]).subarray(256 * p, 256 * p + 256).some(Boolean); }
  // A sound's samples, -32768 to 32767, the way it plays
  pcm(sound, whole = false) {
    const chain = this.chain(sound.first), from = whole ? 0 : sound.start, to = whole ? chain.length * BLOCK - 1 : Math.min(sound.end, chain.length * BLOCK - 1), out = new Int16Array(Math.max(0, to - from + 1));
    for (let i = from; i <= to; i++) {
      const c = this.data[chain[i >> 12] * BLOCK + (i & 4095)] << 24 >> 24, m = c < 0 ? -c - 1 : c, v = ((132 + ((m & 15) << 3)) << (m >> 4)) - 132;
      out[i - from] = c < 0 ? -v : v;
    }
    return sound.back && !whole ? out.reverse() : out;
  }
  // What a slot's drawn and played as: for a drum, from the start of its first slice to the end of its last, if they're all of one recording
  whole(slot) {
    const some = this.slices(slot).filter(Boolean);
    if (!some.length) return null;
    if (some.some((s) => s.first !== some[0].first)) return null;
    return { ...some[0], start: Math.min(...some.map((s) => s.start)), end: Math.max(...some.map((s) => s.end)), back: slot < 8 ? some[0].back : 0 };
  }
  // Which slots play the same recording
  shares(slot) { const mine = this.blocksOf(slot); return this.slots.map((_, i) => i).filter((i) => i !== slot && [...this.blocksOf(i)].some((b) => mine.has(b))); }
}
const rateOf = (sound) => QUALITY[sound.grade][1], secondsOf = (sound) => (sound.end - sound.start + 1) / rateOf(sound);

function wavOf(pcm, rate) {
  const out = new Uint8Array(44 + pcm.length * 2), v = new DataView(out.buffer), text = (at, s) => [...s].forEach((c, i) => v.setUint8(at + i, c.charCodeAt(0)));
  text(0, "RIFF"); v.setUint32(4, 36 + pcm.length * 2, true); text(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
  v.setUint32(24, Math.round(rate), true); v.setUint32(28, Math.round(rate) * 2, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true); text(36, "data"); v.setUint32(40, pcm.length * 2, true);
  for (let i = 0; i < pcm.length; i++) v.setInt16(44 + 2 * i, pcm[i], true);
  return out;
}
// A .zip with nothing squeezed, since sound hardly does
function zipOf(files) {
  const parts = [], list = []; let at = 0;
  for (const [name, bytes] of files) {
    const n = new TextEncoder().encode(name), head = new Uint8Array(30 + n.length), v = new DataView(head.buffer), crc = crc32(bytes);
    v.setUint32(0, 0x04034b50, true); v.setUint16(4, 20, true); v.setUint16(6, 0x800, true); v.setUint16(12, 0x5c21, true); v.setUint32(14, crc, true); v.setUint32(18, bytes.length, true); v.setUint32(22, bytes.length, true); v.setUint16(26, n.length, true); head.set(n, 30);
    const entry = new Uint8Array(46 + n.length), e = new DataView(entry.buffer);
    e.setUint32(0, 0x02014b50, true); e.setUint16(4, 20, true); entry.set(head.subarray(4, 30), 6); e.setUint32(42, at, true); entry.set(n, 46);
    parts.push(head, bytes); list.push(entry); at += head.length + bytes.length;
  }
  const size = list.reduce((a, b) => a + b.length, 0), end = new Uint8Array(22), v = new DataView(end.buffer);
  v.setUint32(0, 0x06054b50, true); v.setUint16(8, list.length, true); v.setUint16(10, list.length, true); v.setUint32(12, size, true); v.setUint32(16, at, true);
  return new Blob([...parts, ...list, end], { type: "application/zip" });
}
