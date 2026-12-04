// Regression for the custom Editor's SDK 16 upload protocol (0x10/0x11/0x12).
//   node tools/editor-upload-test.mjs build/little-drummer.wasm
// Uploads a WAV into kit slot 0 and a MIDI file onto pad 1, then renders audio.
import fs from 'node:fs';

const wasmFile = process.argv[2] || 'build/little-drummer.wasm';
const fixtureDir = 'firmware/little-drummer/test-media';
const sr = 48000, block = 128, seconds = 2;

function instantiate() {
  let inst;
  const logs = [], files = new Map();
  inst = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(wasmFile)), { env: {
    vibe_host_log: (p, n) => logs.push(Buffer.from(inst.exports.memory.buffer, p, n).toString()),
    vibe_host_request: () => 0,
    vibe_host_store: (op, np, nl, dp, len) => {
      const name = Buffer.from(inst.exports.memory.buffer, np, nl).toString(), f = files.get(name);
      if (op === 0) { if (!f) return -1; const n = Math.min(len, f.length); new Uint8Array(inst.exports.memory.buffer, dp, n).set(f.subarray(0, n)); return n; }
      if (op === 1) { files.set(name, Buffer.from(new Uint8Array(inst.exports.memory.buffer, dp, len))); return 0; }
      if (op === 2) return f ? f.length : -1;
      if (op === 3) { files.delete(name); return 0; }
      if (op === 4) { const b = Buffer.from([...files.keys()].sort().map((k) => k + '\n').join('')); const n = Math.min(len, b.length); new Uint8Array(inst.exports.memory.buffer, dp, n).set(b.subarray(0, n)); return n; }
      if (op === 5) { if (!f) return -1; const off = new DataView(inst.exports.memory.buffer).getUint32(dp, true), n = Math.max(0, Math.min(len, f.length - off)); if (n) new Uint8Array(inst.exports.memory.buffer, dp, n).set(f.subarray(off, off + n)); return n; }
      return -1;
    }
  } });
  inst.exports.vibe_wasm_init(sr);
  return { e: inst.exports, logs };
}

function editor(e, bytes) {
  const inbox = new Uint8Array(e.memory.buffer, e.vibe_wasm_editor_inbox(), bytes.length);
  inbox.set(bytes);
  e.vibe_wasm_editor_data_in(bytes.length);
}

function le32(v) {
  const b = Buffer.alloc(4);
  b.writeUInt32LE(v >>> 0, 0);
  return b;
}

function readOut(e) {
  const p = e.vibe_wasm_editor_outbox(), dv = new DataView(e.memory.buffer);
  const n = dv.getUint32(p, true);
  const text = Buffer.from(new Uint8Array(e.memory.buffer, p + 4, n)).toString();
  dv.setUint32(p, 0, true);
  return text;
}

// 2.1 posts one JSON status object.  Scan for it so an old plain-text message
// or a concatenated waveform message can never break the regression.
function parseStatus(text) {
  let from = 0;
  for (;;) {
    const start = text.indexOf('{"page":"', from);
    if (start < 0) return null;
    let depth = 0, end = -1;
    for (let i = start; i < text.length; i++) {
      if (text[i] === '{') depth++;
      else if (text[i] === '}' && --depth === 0) { end = i; break; }
    }
    if (end < 0) return null;
    try { return JSON.parse(text.slice(start, end + 1)); }
    catch (_) { from = end + 1; }
  }
}

function upload(e, file, slot, kind, quiet) {
  const data = fs.readFileSync(file);
  const name = Buffer.from(file.replace(/^.*[\\/]/, '').replace(/[^A-Za-z0-9._-]/g, '_').slice(0, 40));
  const head = [slot & 255, kind & 255, name.length & 255];
  if (quiet !== undefined) head.push(quiet ? 1 : 0);   // new Editor: optional quiet flag before the name
  editor(e, Buffer.concat([Buffer.from([0x10]), le32(data.length), Buffer.from(head), name]));
  for (let off = 0; off < data.length; off += 2048) {
    editor(e, Buffer.concat([Buffer.from([0x11]), le32(off), data.subarray(off, off + 2048)]));
  }
  editor(e, Buffer.from([0x12]));
  editor(e, Buffer.from([0x20]));
  let text = '', parsed = null;
  for (let i = 0; i < 10; i++) {
    e.vibe_wasm_draw();
    const got = readOut(e);
    if (got) text = got;
    parsed = parseStatus(text) || parsed;
    for (let b = 0; b < 8; b++) e.vibe_wasm_audio(block, 0);  // let the audio flow ack the swap
  }
  return { bytes: data.length, status: (parsed && parsed.status) || text.split('\n')[0] };
}

function getStatus(e) {
  editor(e, Buffer.from([0x20]));
  let parsed = null;
  for (let i = 0; i < 4; i++) {
    e.vibe_wasm_draw();
    const got = readOut(e);
    if (got) parsed = parseStatus(got) || parsed;
  }
  return parsed;
}

function render(e, note) {
  const total = Math.ceil(seconds * sr / block);
  const L = new Float32Array(total * block), R = new Float32Array(total * block);
  if (note !== null && note !== undefined) e.vibe_wasm_event(9, note, 1, 0.94, 0);
  for (let b = 0; b < total; b++) {
    e.vibe_wasm_audio(block, 0);
    const io = new Float32Array(e.memory.buffer, e.vibe_wasm_io(), 256 * 3);
    L.set(io.subarray(256, 256 + block), b * block);
    R.set(io.subarray(512, 512 + block), b * block);
  }
  let peak = 0, nan = 0, sum = 0;
  for (let i = 0; i < L.length; i++) {
    if (!Number.isFinite(L[i]) || !Number.isFinite(R[i])) nan++;
    peak = Math.max(peak, Math.abs(L[i]), Math.abs(R[i]));
    sum += L[i] * L[i] + R[i] * R[i];
  }
  let hash = 2166136261;
  const a = new Uint32Array(L.buffer), c = new Uint32Array(R.buffer);
  for (let i = 0; i < a.length; i++) hash = Math.imul(hash ^ a[i], 16777619) >>> 0, hash = Math.imul(hash ^ c[i], 16777619) >>> 0;
  return { peak: +peak.toFixed(3), rms: +Math.sqrt(sum / (L.length * 2)).toFixed(4), nan, hash: hash.toString(16) };
}

const wav = instantiate();
const wavUpload = upload(wav.e, `${fixtureDir}/drumgizmo-shittykit/slot00-kick.wav`, 0, 1);
const wavStatus = getStatus(wav.e);
editor(wav.e, Buffer.from([0x67, 1])); // SAMPLE mode
editor(wav.e, Buffer.from([0x3B]));    // REHEARSE pad 12, mapped to sample slot 0
const wavAudio = render(wav.e, null);
editor(wav.e, Buffer.from([0x7D, 3]));    // switch all pads to DX6, retaining their presets
const dx6Status = getStatus(wav.e);
editor(wav.e, Buffer.from([0x3B]));    // the same REHEARSE action now plays DX6
const dx6Audio = render(wav.e, null);

const midi = instantiate();
const midiUpload = upload(midi.e, `${fixtureDir}/test-beat.mid`, 1, 2);
const midiAudio = render(midi.e, 36);
editor(midi.e, Buffer.from([0x41]));   // pad 2: the file just uploaded
editor(midi.e, Buffer.from([0x77, 1, 0])); // MIDI IMPORT -> pattern 1
const imported = getStatus(midi.e);
const importedSteps = imported && imported.seq ? String(imported.seq.steps || '') : '';
let importedHits = 0, sixteenths = 0;
for (let i = 0; i < importedSteps.length; i++) {
  if (importedSteps[i] !== '1') continue;
  importedHits++;
  if (i % 4 !== 0) sixteenths++;      // a beat edit writes only the first slot
}
const beatImport = importedSteps.length === 1024 && importedHits > 0 && sixteenths === 0;

const quiet = instantiate();
const quietUpload = upload(quiet.e, `${fixtureDir}/test-beat.mid`, 2, 2, true);

const out = { wav: { ...wavUpload, sampleName: wavStatus && wavStatus.samples ? wavStatus.samples[0] : '', ...wavAudio },
              dx6: { source: dx6Status ? dx6Status.source : -1,
                     bankSource: dx6Status && dx6Status.patches ? dx6Status.patches[0][0] : -1,
                     ...dx6Audio },
              midi: { ...midiUpload, ...midiAudio, importedHits, sixteenths, beatImport },
              quiet: quietUpload, logs: wav.logs };
console.log(JSON.stringify(out));
if (!/kit WAV loaded/.test(out.wav.status) || out.wav.peak < 0.05 || out.wav.nan) process.exitCode = 1;
if (out.wav.sampleName !== 'slot00-kick.wav') process.exitCode = 1;
if (out.dx6.source !== 3 || out.dx6.bankSource !== 3 ||
    out.dx6.peak < 0.05 || out.dx6.nan || out.dx6.hash === out.wav.hash) process.exitCode = 1;
if (!/beat loaded/.test(out.midi.status) || out.midi.nan) process.exitCode = 1;
if (!beatImport) process.exitCode = 1;
if (!/press pad to play/.test(out.quiet.status)) process.exitCode = 1;
