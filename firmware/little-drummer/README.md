# LITTLE DRUMMER 2.1.1

A 16-pad drum machine for VIBE FM (SDK 29, protocol 7). It starts silent and ready to play: a reduced DrumGizmo ShittyKit kit, a synth fallback, four factory MIDI beats and sixteen BEAT-NICK loop decks are built in. Choose one global pad mode: MIDI, SAMPLE, BEAT or SEQUENCER. In the Editor, each pad row shows its MIDI note and mode-specific file or lane, with REHEARSE / LOAD / CLEAR actions when available. The custom Editor also adds sound-source presets, a loop waveform editor with note learn and crop, and a 16-pattern beat sequencer. The firmware stays fully playable without the Editor.

## What is new in 2.1.1

- **Pad → patch workflow.** Selecting a pad (Editor click, touch, pad button or parameter) now targets that pad's General MIDI kit slot. `KIT SLOT`, `KIT SOUND` and `PRESET` follow the target, so choosing a slot in the Editor's combo no longer snaps back on the next status poll.
- **Patch readout.** The Editor patch card shows `PAD n · MIDI note → kit voice · SLOT n name · SOURCE · PRESET n · patch name`; the patch grid shows each slot's source, preset number and name. Source / Preset always edit the currently targeted slot.
- **Four pad modes.** F1 cycles MIDI → SAMPLE → BEAT → SEQUENCER. The Editor selects the same global mode and shows 16 mode-aware pads; SEQUENCER pads choose an instrument lane and toggle that lane's rehearsal on or off.

The 2.1.0 beat grid, live REC, MIDI file import and all audio behaviour are unchanged.

## What is new in 2.1.0

- **Beat-first sequencer.** The SEQ page and custom Editor show four bars as 16 beat columns, with 16 kit lanes split into two pages of eight. MIDI import quantises notes to beats, and beat edits export back to the pad as quarter-note hits.
- **REC live recording.** On SEQ, `REC` arms pad/key/MIDI notes: pads still play the kit and select their lane, while armed notes write the current playhead beat while playing or the selected beat while stopped.
- **One hit per visible cell.** The compatible `ld-seq-v1` grid still stores 64 sixteenth slots, but a beat edit writes one slot and clears the other three; older patterns display as their loudest hit in each beat.

Earlier 2.0.0 features, all retained:

- **Pad modes.** Mode changes stop beats, the sequencer and loop decks so the next press starts cleanly.
- **FM and OPL3 drum presets.** Every kit slot can play `SAMPLE`, `SYNTH`, `DX2`, `DX6` or `OPL3`, with 16 factory presets per source. DX2 is a compact 2-op engine; DX6 is a six-operator DX7-style engine with patch ideas credited to `fm1-emu`; OPL3 uses hand-written YMF262 recipes. Keys, pads, MIDI beats and the sequencer all go through the same patch bank and sound the same.
- **Patch persistence.** **F5** / a DAW save writes `little-drummer-state`, `ld-patches-v1` and `ld-seq-v1` to `vibe_store` and restores them at startup. The Editor can export a shareable `patches.ldp` file (`LDP1` format, CRC-checked, layout-tagged) into `VIBE FM/little-drummer/` and reload the newest `.ldp` from host media.
- **BEAT-NICK loops.** 16 stereo decks (about 5.3 s each at 48 kHz) decode WAV, MP3, FLAC, AIFF and REX from host media or Editor uploads. Pads or learned notes toggle decks; a different deck waits for the running loop end, just like the 1.3.2 MIDI-beat handoff. DAW sync can be OFF, BEAT or BAR.
- **Loop editor.** The Editor shows a 128-bucket stereo waveform, drag-in/drag-out crop markers, TRIM SILENCE, destructive crop, per-pad note learn, clear and play/stop.
- **16-pattern sequencer.** Four bars, 16 kit lanes and MIDI import / export on the 480 × 320 display and in the Editor. 2.1 edits beats; the compatible `ld-seq-v1` file still holds the original sixteenth slots. Sequencer hits use the selected kit slot's patch.
- **JSON Editor protocol.** `0x20` now returns one compact JSON status object (under the SDK's 4096-byte outbox). Old plain-text status parsing is gone; see **Editor protocol** below.

Release history: **1.3.2** introduced beat-pad queueing at the loop end; **1.3.1** made one beat play at a time and added tick-0 notes plus DAW tempo; **1.3.0** added package manifests. Those behaviours are preserved.

## Modes and controls

| Control | MIDI (default) | SAMPLE | BEAT | SEQUENCER |
| --- | --- | --- | --- | --- |
| Pads 1–16 | Toggle that pad's MIDI beat; another pad queues at the loop end | Hit that pad's kit voice | Toggle that pad's loop deck; another deck queues at the loop end | Select its instrument lane; toggle rehearsal to enable / mute that lane |
| Keys / MIDI notes | Trigger the MIDI-mapped pad | Hit the kit | Toggle the deck assigned to that note | Hit the kit; with REC on the SEQ page, write its lane and beat |
| F1 | Next mode | Next mode | Next mode | Next mode |
| F2 | Open the selected file / restore the selected factory beat | Open the selected file | Open the selected loop file | Export the pattern to the pad |
| F3 | Play the selected pad | Hit the selected kit voice | Learn a note for the selected pad | Play / stop the pattern |
| F4 | Stop all beats | Stop all voices | Clear the selected deck | Import the pad's MIDI file |
| F5 | Save state, patches and patterns | Save | Save | Save |
| F6 | Next page | Next page | Next page | Next page |
| K1–K6 | SOUND · KIT · BEAT · LOOP · FX · SEQ | same | same | same |
| A / B, DATA | Previous / next pad, slot or list entry | same | same | Previous / next lane bank or beat |
| ENTER | Open a file or toggle a pad | hit the pad | toggle the deck | toggle the selected beat |
| PLAY / STOP | Play selected beat / stop all | play selected hit / stop all | play selected deck / stop all | play / stop the pattern |
| REC | Play the selected pad | Play the selected pad | Play the selected pad | Arm / disarm live beat recording |
| HOME | Show what every control does | same | same | same |

The display's tab row, pad grid, kit/beat list and sequencer beat cells are tappable. Encoders 1–4 always show the four values printed above them on the open page; `vibe_led_ring` mirrors them. HOME tapped shows the controls, HOME again or RETURN closes the overview, and the host owns HOME-held / SHIFT+HOME.

Only one beat or loop plays at a time. Pressing a different stopped pad queues it; the running source finishes its loop, then the queued one starts at frame/tick zero. The queued pad flashes violet and the SOUND page shows `NEXT: PAD n`. Pressing the queued pad again cancels, and pressing the running pad stops immediately. Explicit starts (F3 / PLAY / autoplay) and mode changes cut straight to the chosen source.

**Tempo:** with **Tempo source = DAW** (default), the host or MIDI clock's BPM drives beats, loops with BEAT/BAR sync and the sequencer. With **FILE**, each MIDI beat uses its own tempo meta event; factory beats and files without one use the **TEMPO** knob.

## Kit slots and sound sources

The kit has 16 General MIDI drum slots: kick, kick 2, snare, rim, clap, closed/pedal/open hats, three toms, crash, ride, cowbell, shaker and percussion. Each slot has one editable patch:

| Source | Meaning |
| --- | --- |
| `SAMPLE` | The WAV loaded onto that slot, or the built-in ShittyKit hit |
| `SYNTH` | The SDK's synthesised fallback voice |
| `DX2` | Two-operator FM (16 percussive presets) |
| `DX6` | Six-operator DX7-style FM (16 percussive presets) |
| `OPL3` | YMF262 recipes with 18-channel allocation (16 percussive presets) |

Load a mono/stereo 8/16/24-bit PCM or 32-bit float `.wav` from host media onto the selected kit slot, or drop a kit package in the Editor. Editor WAV conversion downmixes, peak-normalises, tail-fades and caps kit samples at two seconds. The KIT page browses sources and files; `KIT SLOT`, `KIT SOUND` and `PRESET` are the four values on that page. Selecting a pad targets its GM slot, so the pad → source → preset workflow works on the device and in the Editor without a separate assignment step.

### Patch persistence

- `little-drummer-state` — parameter/UI state.
- `ld-patches-v1` — the 16-slot patch bank.
- `ld-seq-v1` — pattern names, beat cells (stored as compatible sixteenth slots), tempos and swing.

All three are written on **F5** / `VIBE_EV_SAVE` and loaded in `vibe_on_init`. Missing or incompatible files are ignored; the factory kit plays instead.

`patches.ldp` has a 24-byte header (`LDP1`, version 1, payload length, layout tag, CRC-32, reserved) followed by the raw 16-slot bank. The layout tag prevents a bank from a different FM struct layout being misread. RELOAD scans `<source>/VIBE FM/little-drummer/` for `*.ldp` and imports the file with the newest mtime; EXPORT writes `patches.ldp` into the first writable source. Media calls are a small per-draw state machine and honour `VIBE_MEDIA_PENDING`.

## BEAT-NICK loop decks

Each pad is also a loop deck. Decoding is incremental in the control flow and publishing uses an audio-flow acknowledge, so no sample buffer is ever changed while it is being read. Loops hold up to `BN_LOOP_FRAMES` (256000 stereo int16 frames, about 5.3 s at 48 kHz); source uploads and extracted ZIP entries are capped at 4 MB / 2 MB respectively.

Supported formats come from the BEAT-NICK port: WAV (8/16/24/32-bit PCM and float), MP3, FLAC, AIFF and REX/rex2/rx2. Loop ZIPs can carry a manifest mapping files to `loop1`…`loop16` / `pad1`…`pad16`; without one, filenames with a number choose the deck and the rest fill free decks in order. `LOOP SYNC` chooses OFF (free running), BEAT or BAR for queued decks when the host clock supplies a grid.

The Editor waveform uses 128 buckets, each four `int8_t` values (L min, L max, R min, R max scaled by 1/128). Drag the IN/OUT markers, use TRIM SILENCE, then APPLY CROP. Crop is destructive and staged through the same publish handshake as a fresh load. LEARN NOTE captures the next pad, key or MIDI note for the selected deck; `255` cancels learn.

## Sequencer

Each of the 16 patterns holds 16 lanes (kit slots) × 16 quarter-note beats, drawn as four bars. The on-disk format is unchanged: one lane still has 64 sixteenth slots, so old `ld-seq-v1` files load. A visible beat reads the loudest of its four slots; writing it keeps a single hit on the first slot and clears the other three. MIDI import quantises to beats and export writes one note per beat, so files stay interchangeable.

On the device, the SEQ page shows four bar headings, 16 beat columns and eight lanes at a time. Tap a lane name to select it, tap a beat cell to toggle it, or use `PATTERN`, `LANE`, `BEAT` and `VELOCITY` as that page's four encoder values. `A` / `B` or DATA changes lane/beat selection; the status line shows `BANK 1/2` or `BANK 2/2`.

- **F4** on the SEQ page or Editor **MIDI IMPORT** parses the selected pad's MIDI beat into the current pattern (notes quantised to beats, mapped to kit lanes).
- **F3** or Editor **PLAY** starts/stops the pattern at the TEMPO knob or DAW BPM.
- **F2** on the SEQ page or Editor **EXPORT TO PAD** writes the pattern back as a MIDI beat on the selected pad, so MIDI and sequencer stay interchangeable.
- **REC** on the SEQ page, or Editor **REC OFF / REC ON**, arms live recording. While playing, a pad, key or MIDI note writes its kit lane at the current beat; while stopped, it writes the selected beat. On SEQ, pads still sound the kit and select their lane. Changing mode or page disarms REC.
- **CLEAR** or Editor **CLEAR** empties the current pattern. Names are up to 15 characters.

Sequencer notes call the same `audio_trigger()` as pads and MIDI, so a DX6 kick in the sequencer sounds exactly like a DX6 kick from the keyboard.

## Packages and kit/MIDI uploads

A package is a ZIP with a `manifest.json` at its root. `"type": "midi"` maps files to pads, `"type": "kit"` maps WAVs to GM slots, and `"type": "loop"` maps audio files to decks. Without a manifest, a ZIP containing only `.mid` files is a MIDI package, one containing only `.wav` files is a kit package, and audio with loop filenames is treated as a loop package when uploaded from the LOOP editor.

```json
{
  "type": "midi",
  "name": "60s-beat A",
  "pads": { "pad1": "60s-beat-A.mid" }
}
```

Keys may be `pad1`…`pad16`, `1`…`16` or `A`…`P`; kit packages use `slot1`…`slot16`; loop packages use `loop1`…`loop16`. A manifest with a map loads only the files it names. Stored ZIPs load straight from host media (VIBE card / USB stick, emulator Media folder or plugin media folder), including ZIPs dropped on the host window. Deflated ZIPs need the Editor, which inflates them before streaming files to the firmware. Loading a package stops playback; press a pad to start.

Editor limits: 512 MB per archive, 24 MB per ZIP entry, 4 MB per uploaded loop and 2 MB extracted, about 384 KB per converted kit sample, and 32 MB for a media-folder ZIP with up to 32 stored entries. The Editor streams files to the firmware in 2 KB chunks (SDK 16).

`tools/make_midi_packages.py` (in the **midi-2-reason-drummer** project) builds 176 genre-variation MIDI ZIPs; `python tools/make_midi_packages.py --genre-packs` also builds one ZIP per genre with variations A–H on pads 1–8.

```powershell
python tools/make_midi_packages.py --genre-packs
python tools/make_example_packages.py --clean
```

Point the emulator/plugin Media folder at `midi-2-reason-drummer/midi/genres/variations/packages` for the genre packs, or at `examples/packages` for the 16-pad example packs.

## Editor protocol

The page in `editor/` is firmware-owned and talks only through `window.vibe`. It polls status with `0x20` every ~700 ms and parses a JSON object. Important fields:

```json
{
  "page": "LOOP", "mode": "BEAT", "pad": 6, "slot": 4,
  "source": 3, "preset": 5, "pad_note": 44, "pad_slot": 7,
  "status": "loop cropped", "learn": 0,
  "queued": 0, "beats": ["FOUR FLOOR", "..."], "positions": [0, "..."],
  "playing": [0, "..."],
  "patches": [[0, 0, "KICK"], "[src,preset,name] × 16"],
  "loops": [["editor-loop.wav", 1, 9600, 48000, 0, 41], "[name,valid,frames,rate,playing,note] × 16"],
  "crop": [1000, 8000],
  "seq": { "pattern": 1, "name": "TESTBEAT", "playing": 0, "arm": 0,
           "position": 0, "position_beat": 1, "lane": 1, "bank": 1,
           "step": 1, "beat": 1, "velocity": 100, "steps": "0100..." },
  "meter": [0.42, 0.39]
}
```

`slot`, `source` and `preset` describe the targeted patch bank slot; `pad_note` / `pad_slot` describe the selected pad's own GM mapping so the Editor can show the pad → kit voice path. `patches` and `loops` are flat arrays; `seq.steps` is a 1024-character ASCII bit string (16 lanes × 64 stored sixteenths, lane-major) to fit the 4096-byte SDK outbox. The Editor shows 16 beat columns by OR-ing each group of four bits; `position` stays 0…63 and `position_beat` / `beat` are 1…16. Waveform data arrives separately as `[0x57][slot][frames:4][rate:4][512 int8 bytes]`.

Commands (single-byte unless noted):

| Byte | Meaning |
| --- | --- |
| `0x20` | Post JSON status |
| `0x21` | Save all (`F5`) |
| `0x22` / `0x23` | Stop everything |
| `0x60` | Cycle MIDI / SAMPLE / BEAT / SEQUENCER |
| `0x61` / `0x62` | Next / previous page |
| `0x63`–`0x66` | Open KIT / BEAT / LOOP / SEQ page |
| `0x67 [mode]` | Select MIDI `0`, SAMPLE `1`, BEAT `2` or SEQUENCER `3` |
| `0x70 [slot,src,preset]` | Set one slot's sound source and factory preset |
| `0x71 [1\|2\|3]` | Save bank / export `patches.ldp` / reload media |
| `0x72 [slot]` | Clear a loop deck |
| `0x73 [slot\|255]` | Learn a note for a deck / cancel |
| `0x74 [slot]` | Request its waveform |
| `0x75 [slot,start:4,end:4]` | Crop a deck |
| `0x76 [slot]` | Toggle a loop deck |
| `0x77 [op,pattern]` | `1` import, `2` export, `3` clear, otherwise play/stop |
| `0x77 [4,pattern,1\|0]` | Arm / disarm live beat recording (no fourth byte toggles) |
| `0x78 [pattern,lane,beat,vel]` | Write one beat (first stored slot, others cleared) |
| `0x79 [pattern,name...]` | Name a pattern |
| `0x7A [pad]` | Clear the selected pad's content in the current mode |

Upload framing: `[0x10][len:4][slot][kind][nameLen][flags][name]`, then `[0x11][offset:4][data]` chunks of at most 2048 bytes, then `[0x12]` to commit. `kind` is `1` kit WAV, `2` MIDI beat, `3` loop audio; `flags & 1` suppresses autoplay for ZIP-derived files.

## Build, test, install

From the repository root (Zig 0.13.0 on `PATH`):

```sh
sh tools/build.sh firmware/little-drummer
node tools/vibe-check.mjs build/little-drummer.wasm --manifest firmware/little-drummer/firmware.json --seconds 5
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest.json sdk/build/little-drummer-test
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-queue.json sdk/build/little-drummer-queue
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-media.json sdk/build/little-drummer-test-media
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-builtin-kit.json sdk/build/ld-builtin-kit
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-zip-packages.json sdk/build/ld-zip-packages
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-tempo-daw.json sdk/build/ld-tempo-daw
node tools/editor-upload-test.mjs build/little-drummer.wasm
node tools/editor-2-test.mjs build/little-drummer.wasm
```

On Windows, if `python3` resolves to the Microsoft Store alias, `build.sh` still writes the wasm, JSON, icon and `.editor/` folder but exits before zipping. Repack with:

```powershell
New-Item -ItemType Directory -Force build/licenses | Out-Null
Copy-Item firmware/little-drummer/LICENSE-Nuked-OPL3.txt,firmware/little-drummer/NOTICE-LD-OPL3.txt build/licenses
Copy-Item THIRD-PARTY-NOTICES.md build/
Compress-Archive -Path build/little-drummer.wasm,build/little-drummer.json,build/little-drummer.png,build/little-drummer.editor,build/licenses,build/THIRD-PARTY-NOTICES.md -DestinationPath build/little-drummer.zip -CompressionLevel Optimal
```

`tools/vibe-check.mjs` needs `HOME` set on Windows: `$env:HOME = 'C:\Users\keste'` before the command. `make_test_media.py` creates the small `.mid` / `.wav` fixtures; `make_icon.py` regenerates the 960 × 540 icon. Drop `build/little-drummer.zip` onto the VIBE FM VST window to install.

### 2.1.1 validation record

| Check | Result |
| --- | --- |
| `vibe-check` (stage 1, 5 s) | **PASSED** — 2 flows, parallel audio, valid 2.1.1 manifest/icon/Editor/help, no NaN, start without an over-budget block (longest 54 %), robust to 5 s random events |
| `wasmtest.json` | peak `0.758`, RMS `0.2674`, `nan 0`, hash `f1487391`, `draw_max_ms 1.59` — 2.1.0 audio unchanged |
| `wasmtest-queue.json` | peak `0.585`, RMS `0.0877`, `nan 0`, hash `35320516`, `draw_max_ms 1.77` — 1.3.2 handoff unchanged |
| `wasmtest-media.json` | peak `0.783`, RMS `0.0583`, `nan 0`, hash `2bc8c649`, 13 reads / 215868 bytes, `draw_max_ms 1.64` |
| `wasmtest-builtin-kit.json` | peak `0.551`, RMS `0.0734`, `nan 0`, hash `5cae6103`, `draw_max_ms 1.68` |
| `wasmtest-zip-packages.json` | peak `0.565`, RMS `0.0689`, `nan 0`, hash `4bbe9460`, 13 reads / 1846 bytes, `draw_max_ms 2.34` |
| `wasmtest-tempo-daw.json` | peak `0.538`, RMS `0.0667`, `nan 0`, hash `d4c24cf6`, 7 reads / 923 bytes, `draw_max_ms 2.62` |
| `editor-2-test.mjs` | Slot combo survives polling (`slot 9`), Source/Preset from bank (`DX2` / preset 8), pad 12 follows to slot 1 / note 36; beat-only cells, stopped/playing REC, loop waveform/crop/playback; `statusBytes 2449` < 4096 |
| `editor-upload-test.mjs` | WAV `kit WAV loaded` peak `0.552`; MIDI `beat loaded - pad is playing` peak `0.546`; MIDI IMPORT produced 6 beat hits, 0 stray sixteenths; `nan 0` |

Final 2.1.1 artifact: `build/little-drummer.wasm` 2443048 bytes; `build/little-drummer.zip` 1431223 bytes.

### 2.1.0 validation record

| Check | Result |
| --- | --- |
| `vibe-check` (stage 1, 5 s) | **PASSED** — 2 flows, parallel audio, no audio-path logging/storage, valid 2.1.0 manifest/icon/Editor/help, no NaN, robust to 5 s random events |
| `wasmtest.json` | peak `0.758`, RMS `0.2674`, `nan 0`, hash `f1487391`, `draw_max_ms 2.18` — unchanged from 2.0.0; F1 still cycles into LOOP and this script plays a factory deck there |
| `wasmtest-queue.json` | peak `0.585`, RMS `0.0877`, `nan 0`, hash `35320516`, `draw_max_ms 2.03` — exactly the 1.3.2 handoff baseline (queue at 0.5 s, takeover at 2.14 s, cancel, immediate stop) |
| `wasmtest-media.json` | peak `0.783`, RMS `0.0583`, `nan 0`, hash `2bc8c649`, 13 reads / 215868 bytes, `draw_max_ms 1.91` |
| `wasmtest-builtin-kit.json` | peak `0.551`, RMS `0.0734`, `nan 0`, hash `5cae6103`, `draw_max_ms 1.38` |
| `wasmtest-zip-packages.json` | peak `0.565`, RMS `0.0689`, `nan 0`, hash `4bbe9460`, 13 reads / 1846 bytes, `draw_max_ms 1.80` |
| `wasmtest-tempo-daw.json` | peak `0.538`, RMS `0.0667`, `nan 0`, hash `d4c24cf6`, 7 reads / 923 bytes, `draw_max_ms 1.49` |
| `editor-upload-test.mjs` | WAV `kit WAV loaded` peak `0.552`; MIDI `beat loaded - pad is playing` peak `0.546`; quiet `beat loaded - press pad to play`; MIDI IMPORT produced 6 beat hits, 0 stray sixteenths; `nan 0` |
| `editor-2-test.mjs` | DX6 patch saved; beat-only cells; stopped note/pad REC and playing-note REC; arm/bank/lane/beat status (`statusBytes 2421` < 4096); loop upload → waveform 9600 frames with signal → crop → loop playback peak `0.470`, `nan 0` |

2.1.0 artifact at release: `build/little-drummer.wasm` 2440055 bytes; `build/little-drummer.zip` 1430371 bytes.

## Built-in DrumGizmo kit

`firmware/little-drummer/builtin_kit.h` is generated from **ShittyKit 1.2 by Sardonicus**, licensed [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), from the [DrumGizmo kit list](https://www.drumgizmo.org/wiki/doku.php?id=kits). Its 16 trimmed one-hit samples are installed by `ld_kit_init()` before the audio flow starts; media or patch changes override them. No DrumGizmo binary is bundled. To regenerate (needs `ffmpeg` and the archive in `downloads/`):

```sh
python tools/make_builtin_kit.py
sh tools/build.sh firmware/little-drummer
```

Two kits from the DrumGizmo list were tested with the WAV loader:

| Kit | Archive | MD5 | Licence |
| --- | --- | --- | --- |
| Sommerhack 2016 | [sommerhack-kit.zip](https://www.drumgizmo.org/kits/sommerhack-kit.zip) | `1b0378066e2b13c0572e08d583cbe813` | CC BY 4.0 |
| ShittyKit 1.2 | [ShittyKit1_2.zip](https://drumgizmo.org/kits/ShittyKit/ShittyKit1_2.zip) | `cbab008a3a4413c6e85b1439d36fe63f` | CC BY 4.0 |

`tools/extract_drumgizmo.py` writes float WAVs into `test-media/`; `tools/make_drumgizmo_test_scripts.py` generates the two wasmtest scripts. Earlier 1.2.1 results: Sommerhack `nan 0`, peak `0.778`, RMS `0.0654`, hash `114be665`, 31 reads / 286 KB; ShittyKit `nan 0`, peak `0.824`, RMS `0.0891`, hash `8c0272f3`, 203 reads / 4.8 MB; ShittyKit also passed at 44.1 kHz and 96 kHz. Credit the kit authors if these test samples are used in a composition.

## Licences and attribution

- The firmware, patch bank, sequencer, DX2/DX6 engine and OPL3 wrapper are **Apache-2.0**, Copyright 2026 Kester Simm. The VIBE FM SDK is Apache-2.0, Copyright 2026 Sven Trogus.
- **DX2** is original work by the author, self-derived from the 2-op FM voice in `funky-train/firmware/funky-train/synth.c` (FUNKY-TRAIN, Apache-2.0). FUNKY-TRAIN's third-party notices list only the VIBE FM SDK, so no third-party DX2 code is involved.
- **DX6** is original work by the author, self-derived from the six-operator engine in `bar-fly/firmware/bar-fly/fm.c` (BAR-FLY, Apache-2.0). Its DX7-style patch ideas follow the `EMU E.PNO` / algorithm 5 recipe credited by BAR-FLY to `joakimeriksson/fm1-emu` (MIT, Copyright 2026 Joakim Eriksson). That is patch-data inspiration, not copied code: no Dexed or Yamaha source was used. Dexed (`asb2m10/dexed`) is a separate GPL-3.0 project with an Apache-2.0 msfa engine, and none of it is present here.
- **Nuked OPL3 1.8** (`opl3.c` / `opl3.h`) is Copyright 2013–2020 Nuke.YKT and licensed **LGPL-2.1-or-later**. The full text is `LICENSE-Nuked-OPL3.txt` and the porting/attribution record is `NOTICE-LD-OPL3.txt`.
- BEAT-NICK loop code is an Apache-2.0 derivation; vendored decoders keep their own licences: minimp3 **CC0**, dr_flac **public domain / MIT-0**, miniz **Unlicense** (see `vendor/` and the file headers).
- ShittyKit 1.2 samples are **CC BY 4.0**. The palette, colour rack (tape saturation, bus comp, phase, chorus, ping-pong echo, room reverb, stereo width) and page styling follow BAR-FLY, BAR-ROCK and FUNKY-TRAIN.

Audio runs in its own flow (`VIBE_PARALLEL_AUDIO`); media, storage, drawing and events never touch `vibe_on_audio`.
