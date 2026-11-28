# LITTLE DRUMMER

A 16-pad drum machine for VIBE FM (SDK 29). No setup is needed: a reduced DrumGizmo ShittyKit kit, a synth fallback and four factory beats play immediately. The custom Editor can also unpack a kit `.zip` straight into the 16 slots.

**1.2.1:** fixes a mixer bug that wrote only one output frame per active voice instead of a frame for every sample. It made the factory kit sound like a 375 Hz buzz with a rising envelope. Voices now render per sample, decay per sample, and hat choke groups work again. Loaded stereo WAVs also play at their correct rate instead of twice as fast.

## Two pad modes

- **BEAT** (default): each pad holds one beat. Press a pad to start/stop it; the beat triggers the loaded kit. Load a Standard MIDI File (`.mid` / `.midi`) from host media onto the selected pad. Pressing a pad also selects it.
- **DRUM**: pads, keyboard keys and incoming MIDI notes hit the kit directly. Press **F1** to switch modes.

The kit has 16 General MIDI drum slots (kick, snare, rim, clap, hats, toms, crash, ride, cowbell, shaker, percussion). Its factory sounds are one trimmed hit per slot from ShittyKit 1.2; there is also a synthesised voice for any slot without a sample. Load a mono/stereo 8/16/24-bit PCM or 32-bit float `.wav` from host media onto the selected kit slot to override it, or drop a kit `.zip` / loose `.wav` in the Editor. The slot number is the **KIT SLOT** parameter; the BEAT/KIT pages browse sources and files.

### Controls

| Control | Action |
| --- | --- |
| Pads 1–16 | BEAT: toggle that pad's beat. DRUM: hit the kit. |
| Keys / MIDI notes | Hit the kit (GM drum map). |
| F1 | BEAT / DRUM mode |
| F2 | Open the selected file (kit/beat page) or restore the selected pad's factory beat |
| F3 | Play the selected pad / hit its kit voice |
| F4 | Stop every beat |
| F5 | Save state |
| F6 | Next page |
| K1–K6 | SOUND · KIT · BEAT · FX · MIX · SEQ |
| A / B, DATA | Select the previous / next pad or list entry |
| ENTER | Open a file, or toggle the selected pad |
| HOME | Show what every control does |
| PLAY / STOP | Start all beats / stop all |

The display's tab row and pad grid are tappable; the optional Editor page adds pad buttons, a MIDI key strip, parameter cards and the kit upload zone. Everything stays playable without the Editor page.

## Upload a kit ZIP in the Editor

Use the **DROP A KIT .zip HERE** zone (or **KIT · load .wav / .zip**) in the custom Editor page. It accepts stored and deflated ZIPs, plus loose `.wav`, `.mid` and `.midi` files:

- `.wav` entries are mapped by filename to GM slots — kick, snare, rim, clap, closed/pedal/open hats, three toms, crash, ride, cowbell, shaker and percussion. One representative hit per instrument is used; unrecognised names fill the first free slots. Multichannel WAVs (such as DrumGizmo's eight mic channels) are decoded, downmixed to mono, peak-normalised, tail-faded and capped at two seconds before upload.
- `.mid` entries are loaded onto pads in filename order (`p1.mid` → pad 1, `beat-04.mid` → pad 4, otherwise the next free pad).
- The page streams the files to the firmware in 2 KB chunks (SDK 16); no host media folder or conversion step is needed. A loose `.wav` loads the current **KIT SLOT**.
- Limits: 512 MB per archive, 24 MB per ZIP entry, about 760 KB per uploaded sample. The full multi-gigabyte DrumGizmo archives are not practical here; extract or repack a small subset first. The embedded ShittyKit kit keeps playing until a slot is replaced.

## Build, test, install

From the repository root (Zig 0.13.0 on `PATH`):

```sh
sh tools/build.sh firmware/little-drummer
node tools/vibe-check.mjs build/little-drummer.wasm --manifest firmware/little-drummer/firmware.json --seconds 5
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest.json sdk/build/little-drummer-test
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-media.json sdk/build/little-drummer-test-media
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-builtin-kit.json sdk/build/ld-builtin-kit
node tools/editor-upload-test.mjs build/little-drummer.wasm
```

`wasmtest-builtin-kit.json` checks the embedded kit with no media at all: it switches to DRUM mode and strikes all 16 slots. The final 1.2.1 runs report: no-media peak `0.551`, RMS `0.0734`, hash `5cae6103`, `nan 0`, `draw_max_ms 1.07`; base `wasmtest.json` peak `0.586`, RMS `0.0784`, hash `d358a679`, `nan 0`, `draw_max_ms 0.93`; media `wasmtest-media.json` peak `0.825`, RMS `0.082`, hash `386bc4f7`, `nan 0`, 13 reads / 216 KB, `draw_max_ms 0.95`. `editor-upload-test.mjs` exercises the Editor's SDK 16 chunk protocol with a WAV kit hit and a MIDI beat: WAV `kit WAV loaded`, peak `0.554`, RMS `0.0807`; MIDI `beat loaded - pad is playing`, peak `0.586`, RMS `0.1129`; `nan 0` for both. `make_test_media.py` creates the tiny `.mid` / `.wav` files used by the media test. `make_icon.py` regenerates the 960 × 540 firmware icon. Drop `build/little-drummer.zip` onto the VIBE FM VST window to install it.

## Built-in DrumGizmo kit

`firmware/little-drummer/builtin_kit.h` is generated from **ShittyKit 1.2 by Sardonicus**, licensed [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), from the [DrumGizmo kit list](https://www.drumgizmo.org/wiki/doku.php?id=kits). Its 16 one-hit samples are initialised by `ld_kit_init()` as the factory kit before the audio flow starts; a media-loaded WAV still replaces the selected slot. No DrumGizmo binary is bundled, and credits travel in the generated header.

The packaging follows the useful FIZZY ORANGE example-package rule: use a **small subset**, **16-bit mono WAVs at 22.05 kHz**, **trim each hit**, keep the attribution, and let media override the built-in sounds. `tools/make_builtin_kit.py` applies that rule to the downloaded archive; it picks one close mic for drums and the overhead pair for cymbals, normalises each hit to a 0.88 peak with a 25 ms tail fade, and writes the C header. To regenerate it (needs `ffmpeg` and the archive in `downloads/`):

```sh
python tools/make_builtin_kit.py
sh tools/build.sh firmware/little-drummer
```

The full DrumGizmo archives stay in `downloads/` and are **not** bundled with the firmware zip. If these samples are used in a composition, credit **ShittyKit 1.2 by Sardonicus (CC BY 4.0)**.

## DrumGizmo media-load tests

Two kits from the DrumGizmo kit list were downloaded and tested with the WAV loader:

| Kit | Archive | MD5 | Licence |
| --- | --- | --- | --- |
| Sommerhack 2016 | [sommerhack-kit.zip](https://www.drumgizmo.org/kits/sommerhack-kit.zip) | `1b0378066e2b13c0572e08d583cbe813` | CC BY 4.0 |
| ShittyKit 1.2 | [ShittyKit1_2.zip](https://drumgizmo.org/kits/ShittyKit/ShittyKit1_2.zip) | `cbab008a3a4413c6e85b1439d36fe63f` | CC BY 4.0 |

The other listed kits are 2.4–5.6 GB each, so they were not downloaded. These test fixtures are separate from the embedded kit: `tools/extract_drumgizmo.py` writes float WAVs into `test-media/`, exercising the firmware's float-WAV path. From the repository root (with `ffmpeg` on `PATH`):

```sh
python tools/extract_drumgizmo.py sommerhack shittykit
python tools/make_drumgizmo_test_scripts.py
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-drumgizmo-sommerhack.json sdk/build/ld-dg-sommerhack
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-drumgizmo-shittykit.json sdk/build/ld-dg-shittykit
```

Both scenes stop the built-in beats, load every extracted sample onto its GM slot, switch to DRUM mode and strike each slot. Final 1.2.1 regression results: Sommerhack `nan 0`, peak `0.778`, RMS `0.0654`, hash `114be665`, 31 media reads / 286 KB, `draw_max_ms 0.93`; ShittyKit `nan 0`, peak `0.824`, RMS `0.0891`, hash `8c0272f3`, 203 media reads / 4.8 MB, `draw_max_ms 1.62`. ShittyKit was also run at 44.1 kHz and 96 kHz (`nan 0`, peaks `0.836` / `0.785`). A no-media control run with the same note hits has a different output hash, so the hits really are the loaded DrumGizmo samples and not the synth fallback. Credit Sommerhack 2016 and Sardonicus (ShittyKit) if these test samples are used in a composition.

## Design lineage

The palette, colour rack (tape saturation, bus comp, tone, phase, chorus, ping-pong echo, room reverb, stereo width) and page styling follow BAR-FLY, BAR-ROCK and FUNKY-TRAIN. DrumGizmo is the conceptual model for the 16 GM slots, velocity response and hat choke groups; no DrumGizmo binaries are bundled, only the reduced CC BY ShittyKit hit set described above. Audio runs in its own flow (`VIBE_PARALLEL_AUDIO`); media, storage, drawing and events never touch `vibe_on_audio`.
