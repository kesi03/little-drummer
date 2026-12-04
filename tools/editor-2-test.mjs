// Regression for LITTLE DRUMMER 2.1's JSON Editor protocol: patches, sequencer,
// loop upload, waveform, crop and loop playback.
//   node tools/editor-2-test.mjs build/little-drummer.wasm
import fs from 'node:fs';

const wasmFile = process.argv[2] || 'build/little-drummer.wasm';
const sr = 48000, block = 128;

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
  return { e: inst.exports, logs, files };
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
  const bytes = new Uint8Array(e.memory.buffer, p + 4, n);
  dv.setUint32(p, 0, true);
  if (!n) return null;
  if (bytes[0] === 0x57 && n === 10 + 128 * 4) return { wave: Buffer.from(bytes) };
  return { text: Buffer.from(bytes).toString() };
}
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
function pump(e, msgs, draws = 1, audioBlocks = 8) {
  for (let i = 0; i < draws; i++) {
    e.vibe_wasm_draw();
    const m = readOut(e);
    if (m) msgs.push(m);
    for (let b = 0; b < audioBlocks; b++) e.vibe_wasm_audio(block, 0);
  }
}
function requestStatus(e, msgs, draws = 2) {
  editor(e, Buffer.from([0x20]));
  pump(e, msgs, draws, 0);
  let last = null;
  for (const m of msgs) if (m.text) last = parseStatus(m.text) || last;
  return last;
}
function lastStatus(msgs) {
  let last = null;
  for (const m of msgs) if (m.text) last = parseStatus(m.text) || last;
  return last;
}
function lastWave(msgs) {
  let last = null;
  for (const m of msgs) if (m.wave) last = m.wave;
  return last;
}
function lastStatusText(msgs) {
  let last = '';
  for (const m of msgs) if (m.text && parseStatus(m.text)) last = m.text;
  return last;
}
function wavFixture(frames = 9600) {
  const dataBytes = frames * 2, out = Buffer.alloc(44 + dataBytes);
  out.write('RIFF', 0); out.writeUInt32LE(36 + dataBytes, 4);
  out.write('WAVE', 8); out.write('fmt ', 12);
  out.writeUInt32LE(16, 16); out.writeUInt16LE(1, 20); out.writeUInt16LE(1, 22);
  out.writeUInt32LE(sr, 24); out.writeUInt32LE(sr * 2, 28);
  out.writeUInt16LE(2, 32); out.writeUInt16LE(16, 34);
  out.write('data', 36); out.writeUInt32LE(dataBytes, 40);
  for (let i = 0; i < frames; i++) {
    const decay = 1 - i / frames;
    out.writeInt16LE(Math.round(14000 * Math.sin(2 * Math.PI * 220 * i / sr) * decay), 44 + i * 2);
  }
  return out;
}
function upload(e, msgs, data, slot, kind, name) {
  const bytes = Buffer.from(name);
  editor(e, Buffer.concat([Buffer.from([0x10]), le32(data.length),
    Buffer.from([slot & 255, kind & 255, bytes.length & 255, 1]), bytes]));
  for (let off = 0; off < data.length; off += 2048) {
    editor(e, Buffer.concat([Buffer.from([0x11]), le32(off), data.subarray(off, off + 2048)]));
  }
  editor(e, Buffer.from([0x12]));
  pump(e, msgs, 220, 4);
}
function noteOn(e, note, vel = 0.9) {
  e.vibe_wasm_event(9, note, 1, vel, 0);
  e.vibe_wasm_event(9, note, 0, 0, 0);
}
function padHit(e, pad, vel = 0.9) {
  e.vibe_wasm_event(1, pad, 1, vel, 0);
  e.vibe_wasm_event(1, pad, 0, 0, 0);
}
function render(e, seconds = 1) {
  const total = Math.ceil(seconds * sr / block);
  const L = new Float32Array(total * block), R = new Float32Array(total * block);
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
  return { peak: +peak.toFixed(3), rms: +Math.sqrt(sum / (L.length * 2)).toFixed(4), nan };
}
function sequenceLanePeak(enabled) {
  const e = instantiate().e;
  editor(e, Buffer.from([0x78, 0, 3, 0, 120])); // pattern 1, lane 4, beat 1
  e.vibe_wasm_event(10, 62, 0, enabled, 0);      // seq_lane_enable_4
  editor(e, Buffer.from([0x77, 0, 0]));          // start pattern 1
  let peak = 0;
  for (let b = 0; b < 16; b++) {
    e.vibe_wasm_audio(block, 0);
    const io = new Float32Array(e.memory.buffer, e.vibe_wasm_io(), 256 * 3);
    for (let i = 0; i < block; i++)
      peak = Math.max(peak, Math.abs(io[256 + i]), Math.abs(io[512 + i]));
  }
  return peak;
}

const ctx = instantiate(), e = ctx.e, msgs = [];
let s = requestStatus(e, msgs, 3);
const paramSet = (id, value) => e.vibe_wasm_event(10, id, 0, value, 0);
const modeNames = ['MIDI', 'SAMPLE', 'BEAT', 'SEQUENCER'];
const modeResults = [];
for (let mode = 0; mode < modeNames.length; mode++) {
  editor(e, Buffer.from([0x67, mode]));
  s = requestStatus(e, msgs, 3);
  modeResults.push(s ? String(s.mode) : '');
}
editor(e, Buffer.from([0x67, 0]));
s = requestStatus(e, msgs, 3);
// Per-pad lane choices and the sequencer rehearsal toggle map to real lanes.
editor(e, Buffer.from([0x67, 3]));
paramSet(2, 0);                               // select pad 1
paramSet(43, 3);                             // pad_lane_1 -> instrument lane 4
paramSet(62, 0);                             // seq_lane_enable_4 -> OFF
s = requestStatus(e, msgs, 3);
const mappedLane = s && s.pad_lanes ? Number(s.pad_lanes[0]) : 0;
const laneDisabled = s && s.lane_enabled ? Number(s.lane_enabled[3]) : -1;
paramSet(62, 1);
paramSet(43, 11);                            // restore pad 1's factory lane
editor(e, Buffer.from([0x67, 0]));
paramSet(2, 0);
const enabledLanePeak = sequenceLanePeak(1);
const disabledLanePeak = sequenceLanePeak(0);

const auditionContext = instantiate();
editor(auditionContext.e, Buffer.from([0x7B, 3, 112])); // audition sequencer lane 4
const auditionAudio = render(auditionContext.e, 0.2);
const auditionStatus = requestStatus(auditionContext.e, [], 3);
const auditionSteps = auditionStatus && auditionStatus.seq ? String(auditionStatus.seq.steps || '') : '';

const globalKitContext = instantiate();
editor(globalKitContext.e, Buffer.from([0x7D, 3])); // DX6 source for every kit slot
const globalKitStatus = requestStatus(globalKitContext.e, [], 3);
const globalKitApplied = !!globalKitStatus && Array.isArray(globalKitStatus.patches) &&
  globalKitStatus.patches.length === 16 &&
  globalKitStatus.patches.every((patch, i) => patch[0] === 3 && patch[1] === i);
editor(globalKitContext.e, Buffer.from([0x67, 1])); // SAMPLE mode
editor(globalKitContext.e, Buffer.from([0x30]));     // REHEARSE pad 1
const globalRehearseAudio = render(globalKitContext.e, 0.2);

// Pad -> patch target: a host slot choice must survive status polling, and a
// pad choice must retarget the bank to that pad's GM slot.
paramSet(3, 8);                       // kit_slot: slot 9
s = requestStatus(e, msgs, 3);
const explicitSlot = s ? Number(s.slot) : 0;
paramSet(15, 2);                      // pad_source: DX2
paramSet(16, 7);                      // pad_preset: 8
s = requestStatus(e, msgs, 3);
const bankStatus = s ? { source: Number(s.source), preset: Number(s.preset) } : {};
const explicitPatch = s && Array.isArray(s.patches) ? s.patches[8] : null;
paramSet(2, 11);                      // selected_pad 12 -> note 36 -> slot 1
s = requestStatus(e, msgs, 3);
const padFollowSlot = s ? Number(s.slot) : 0;
const padMappedSlot = s ? Number(s.pad_slot) : 0;
const padMappedNote = s ? Number(s.pad_note) : 0;

// Patch bank: DX6 preset on slot 4, then the three bank actions.
editor(e, Buffer.from([0x70, 3, 3, 5]));
s = requestStatus(e, msgs, 3);
const patch = s && Array.isArray(s.patches) ? s.patches[3] : null;
editor(e, Buffer.from([0x71, 1]));
const saveStatus = lastStatus((() => { pump(e, msgs, 2, 0); return msgs; })());
editor(e, Buffer.from([0x71, 2]));
pump(e, msgs, 2, 0);
editor(e, Buffer.from([0x71, 3]));
pump(e, msgs, 2, 0);

// Sequencer: beat cells, stopped + playing live record, rename, play, clear.
editor(e, Buffer.from([0x78, 0, 0, 0, 100]));
editor(e, Buffer.from([0x78, 0, 1, 2, 100]));
editor(e, Buffer.from([0x78, 1, 8, 15, 110]));
editor(e, Buffer.from([0x77, 4, 0, 1])); // arm live record
editor(e, Buffer.concat([Buffer.from([0x79, 0]), Buffer.from('TESTBEAT')]));
editor(e, Buffer.from([0x66]));         // open SEQ; arming survives the page change
noteOn(e, 36, 0.9);                     // stopped: note 36 -> lane 1, beat 16
padHit(e, 0, 0.9);                      // stopped: pad 1 -> note 49 -> lane 12, beat 16
s = requestStatus(e, msgs, 3);
const seqBits = s && s.seq ? String(s.seq.steps || '') : '';
const seqStep = seqBits.charAt(0);
const beatOnly = seqBits.slice(0, 4);
const secondBeat = seqBits.slice(1 * 64 + 2 * 4, 1 * 64 + 2 * 4 + 4);
const stoppedRec = seqBits.charAt(0 * 64 + 15 * 4) === '1' &&
                   seqBits.charAt(11 * 64 + 15 * 4) === '1';
const recStatus = s ? String(s.status || '') : '';
const seqName = s && s.seq ? String(s.seq.name || '') : '';
const seqArm = s && s.seq ? Number(s.seq.arm) : 0;
const seqBank = s && s.seq ? Number(s.seq.bank) : 0;
const seqLane = s && s.seq ? Number(s.seq.lane) : 0;
const seqBeat = s && s.seq ? Number(s.seq.beat) : 0;
editor(e, Buffer.from([0x77, 0, 0])); // play
s = requestStatus(e, msgs, 3);
const seqPlaying = s && s.seq ? Number(s.seq.playing) : 0;
const seqAudio = render(e, 0.7);
s = requestStatus(e, msgs, 3);
const liveBeat = Math.max(0, Math.min(15, Number(s && s.seq ? s.seq.position_beat : 1) - 1));
noteOn(e, 38, 0.8);                     // playing: note 38 -> lane 3 at the playhead
s = requestStatus(e, msgs, 3);
const liveRecBits = s && s.seq ? String(s.seq.steps || '') : '';
const liveRec = liveRecBits.charAt(2 * 64 + liveBeat * 4) === '1';
const statusBytes = lastStatusText(msgs).length;
editor(e, Buffer.from([0x77, 4, 0, 0])); // disarm
editor(e, Buffer.from([0x77, 0, 0])); // stop
editor(e, Buffer.from([0x77, 3, 0])); // clear
s = requestStatus(e, msgs, 3);
const seqCleared = s && s.seq ? String(s.seq.steps || '') : '';
editor(e, Buffer.from([0x79, 0, 32]));

// Mode-specific CLEAR removes only the selected pad's sequencer lane.
editor(e, Buffer.from([0x78, 0, 11, 0, 96]));
editor(e, Buffer.from([0x67, 3]));
editor(e, Buffer.from([0x7A, 0]));
s = requestStatus(e, msgs, 3);
const clearedPadLane = s && s.seq ? String(s.seq.steps || '').slice(11 * 64, 12 * 64) : '';
editor(e, Buffer.from([0x67, 0]));

// Loop deck: upload a WAV, fetch its waveform, crop it and play it.
upload(e, msgs, wavFixture(), 5, 3, 'editor-loop.wav');
s = requestStatus(e, msgs, 2);   // decode status precedes the publish ack
const loop = s && Array.isArray(s.loops) ? s.loops[5] : null;
editor(e, Buffer.from([0x74, 5]));
pump(e, msgs, 150, 2);   // bn_wave_step() scans one bucket per draw
const wave = lastWave(msgs);
const waveFrames = wave ? wave.readUInt32LE(2) : 0;
const waveNonZero = wave ? wave.subarray(10).some((v) => v !== 0) : false;
editor(e, Buffer.from([0x75, 5, ...le32(1000), ...le32(8000)]));
pump(e, msgs, 6, 4);      // let the audio flow ack the crop publish
s = requestStatus(e, msgs, 3);
const cropStatus = s ? String(s.status || '') : '';
editor(e, Buffer.from([0x76, 5]));
const loopAudio = render(e, 0.5);
editor(e, Buffer.from([0x22]));

const out = {
  patchBank: { explicitSlot, source: bankStatus.source, preset: bankStatus.preset,
               bankSrc: explicitPatch ? explicitPatch[0] : null,
               bankPreset: explicitPatch ? explicitPatch[1] : null,
               padFollowSlot, padMappedSlot, padMappedNote },
  patch: { src: patch ? patch[0] : null, preset: patch ? patch[1] : null, saveStatus: saveStatus ? saveStatus.status : '' },
  seq: { step: seqStep, beatOnly, secondBeat, stoppedRec, recStatus, liveBeat, liveRec,
         name: seqName, playing: seqPlaying, arm: seqArm, bank: seqBank,
         lane: seqLane, beat: seqBeat, statusBytes, ...seqAudio,
         cleared: seqCleared.length === 1024 && !seqCleared.includes('1'),
         clearedPadLane: clearedPadLane.length === 64 && !clearedPadLane.includes('1') },
  modes: modeResults,
  sequenceLaneToggle: { mappedLane, laneDisabled, enabledPeak: +enabledLanePeak.toFixed(3),
                        disabledPeak: +disabledLanePeak.toFixed(3) },
  audition: { peak: auditionAudio.peak, nan: auditionAudio.nan,
              patternUnchanged: auditionSteps.length === 1024 && !auditionSteps.includes('1') },
  globalKit: { appliedToAllPads: globalKitApplied },
  globalRehearse: { peak: globalRehearseAudio.peak, nan: globalRehearseAudio.nan },
  loop: { valid: loop ? loop[1] : 0, frames: loop ? loop[2] : 0, name: loop ? loop[0] : '',
          waveFrames, waveNonZero, cropStatus, ...loopAudio },
  logs: ctx.logs
};
console.log(JSON.stringify(out));

let ok = true;
if (explicitSlot !== 9 || bankStatus.source !== 2 || bankStatus.preset !== 7 ||
    !explicitPatch || explicitPatch[0] !== 2 || explicitPatch[1] !== 7 ||
    padFollowSlot !== 1 || padMappedSlot !== 1 || padMappedNote !== 36) ok = false;
if (modeResults.some((name, i) => name !== modeNames[i])) ok = false;
if (mappedLane !== 4 || laneDisabled !== 0 || enabledLanePeak < 0.05 ||
    disabledLanePeak > 0.001) ok = false;
if (auditionAudio.peak < 0.05 || auditionAudio.nan || !out.audition.patternUnchanged) ok = false;
if (!globalKitApplied) ok = false;
if (globalRehearseAudio.peak < 0.05 || globalRehearseAudio.nan) ok = false;
if (!patch || patch[0] !== 3 || patch[1] !== 5) ok = false;
if (!/patches saved/.test(out.patch.saveStatus)) ok = false;
if (seqStep !== '1' || beatOnly !== '1000' || secondBeat !== '1000' ||
    !stoppedRec || !/rec /.test(recStatus) || !liveRec ||
    seqName !== 'TESTBEAT' || seqPlaying !== 1 || seqArm !== 1 ||
    seqBank !== 2 || seqLane !== 12 || seqBeat !== 16 ||
    statusBytes > 4096 || seqAudio.nan) ok = false;
if (!out.seq.cleared || !out.seq.clearedPadLane) ok = false;
if (!loop || loop[1] !== 1 || loop[2] < 9000 || !wave || waveFrames < 9000 || !waveNonZero) ok = false;
if (!/loop cropped/.test(cropStatus) || loopAudio.nan || loopAudio.peak < 0.01) ok = false;
if (!ok) process.exitCode = 1;
