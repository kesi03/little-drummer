# LITTLE DRUMMER

A 16-pad drum machine for VIBE FM (SDK 29). No setup is needed: a reduced DrumGizmo ShittyKit kit, a synth fallback and four factory beats play immediately. The custom Editor can also unpack a kit `.zip` straight into the 16 slots.

**1.3.2:** pressing another BEAT pad now queues it instead of cutting the running beat: the current beat plays to the end of its loop, then the queued pad starts from tick 0. The queued pad lights violet; pressing it again cancels the queue, and pressing the playing pad still stops it.

**1.3.1:** only one beat pad plays at a time; loading a ZIP stops playback and leaves every pad stopped so you choose what to play. MIDI notes on tick 0 now fire when a beat starts and at each loop. Tempo follows the DAW when one is available, otherwise each MIDI file's own tempo is used (factory beats and files with no tempo use the TEMPO knob).

**1.3.0:** adds package manifests so the firmware can tell a MIDI package (files mapped to pads) from a drum-kit package (WAVs mapped to GM slots). Stored ZIPs load straight from the host Media folder, from a window drop, or from the Editor; 176 ready-made genre-variation MIDI packages are generated in the midi-2-reason-drummer project.

**1.2.1:** fixes a mixer bug that wrote only one output frame per active voice instead of a frame for every sample. It made the factory kit sound like a 375 Hz buzz with a rising envelope. Voices now render per sample, decay per sample, and hat choke groups work again. Loaded stereo WAVs also play at their correct rate instead of twice as fast.

## Two pad modes

- **BEAT** (default): each pad holds one beat. Press a pad to start/stop it; the beat triggers the loaded kit. Pressing a different pad queues it until the running beat finishes its loop, then it takes over from the top. Load a Standard MIDI File (`.mid` / `.midi`) from host media onto the selected pad. Pressing a pad also selects it.
- **DRUM**: pads, keyboard keys and incoming MIDI notes hit the kit directly. Press **F1** to switch modes.

The kit has 16 General MIDI drum slots (kick, snare, rim, clap, hats, toms, crash, ride, cowbell, shaker, percussion). Its factory sounds are one trimmed hit per slot from ShittyKit 1.2; there is also a synthesised voice for any slot without a sample. Load a mono/stereo 8/16/24-bit PCM or 32-bit float `.wav` from host media onto the selected kit slot to override it, or drop a kit `.zip` / loose `.wav` in the Editor. The slot number is the **KIT SLOT** parameter; the BEAT/KIT pages browse sources and files.

### Controls

| Control | Action |
| --- | --- |
| Pads 1–16 | BEAT: toggle that pad's beat (a different pad waits for the loop end). DRUM: hit the kit. |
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
| PLAY / STOP | Play the selected beat / stop all |

Only one beat plays at once. Pressing a stopped pad queues it while the current beat runs to the end of its loop; the pad grid marks the one waiting with a violet frame and dim violet LED, and the SOUND page shows `NEXT: PAD n`. Press that pad again to cancel, or press the playing pad to stop immediately. F3 / PLAY and autoplay are explicit starts and cut straight to the chosen pad. ZIP loads never auto-play — after a package loads, press a pad or PLAY to hear it.

**Tempo:** with **Tempo source = DAW** (the default), the host's BPM takes over whenever a DAW or MIDI clock supplies one. With **FILE**, each loaded MIDI file plays at the tempo in its own tempo meta event; factory beats and files without one use the **TEMPO** knob.

The display's tab row and pad grid are tappable; the optional Editor page adds pad buttons, a MIDI key strip, parameter cards and the kit upload zone. Everything stays playable without the Editor page.

## Packages: kit ZIPs and MIDI ZIPs

A package is a ZIP with a `manifest.json` at its root. `"type": "midi"` means its files land on pads; `"type": "kit"` means they land in GM kit slots. Without a manifest, a ZIP containing only `.mid` files is treated as a MIDI package and one containing only `.wav` files as a kit package. A mixed ZIP keeps the old behaviour.

```json
{
  "type": "midi",
  "name": "60s-beat A",
  "genre": "60s-beat",
  "letter": "A",
  "pads": { "pad1": "60s-beat-A.mid" }
}
```

Keys can be `pad1`…`pad16` (or `1`…`16`, or `A`…`P`). Kit packages use `slot1`…`slot16` in the same way. A manifest with a map loads only the files it names. The browser in the firmware shows `.zip` entries with a `Z` marker; open one from the KIT or BEAT page and the package loads. Loading a ZIP stops all beats and leaves the pads stopped — press a pad or PLAY to hear a beat. Stored ZIPs are read directly from host media (the VIBE's card / USB stick, the emulator's Media folder or the plugin's media folder), including ZIPs dropped onto the host window. Deflated ZIPs need the Editor page, which inflates them before streaming the files to the firmware.

The custom Editor page's **DROP A PACKAGE HERE** zone (or **KIT · load kit ZIP** / **BEAT · load MIDI ZIP**) accepts stored and deflated ZIPs, plus loose `.wav`, `.mid` and `.midi` files:

- `.wav` entries are mapped by filename to GM slots — kick, snare, rim, clap, closed/pedal/open hats, three toms, crash, ride, cowbell, shaker and percussion. One representative hit per instrument is used; unrecognised names fill the first free slots. Multichannel WAVs (such as DrumGizmo's eight mic channels) are decoded, downmixed to mono, peak-normalised, tail-faded and capped at two seconds before upload.
- `.mid` entries are loaded onto pads in filename order (`p1.mid` → pad 1, `beat-04.mid` → pad 4, otherwise the next free pad) unless the manifest maps them.
- The page streams the files to the firmware in 2 KB chunks (SDK 16); no host media folder or conversion step is needed. A loose `.wav` loads the current **KIT SLOT**.
- Limits: 512 MB per archive, 24 MB per ZIP entry, about 760 KB per uploaded sample, 32 MB for a media-folder ZIP with up to 32 stored entries. The full multi-gigabyte DrumGizmo archives are not practical here; extract or repack a small subset first. The embedded ShittyKit kit keeps playing until a slot is replaced.

### The 176 genre variation packages

`tools/make_midi_packages.py` in the **midi-2-reason-drummer** project turns the 22 genres × 8 variations into stored MIDI ZIPs. Each `<genre>-<letter>.zip` contains one variation and a manifest that maps it to pad 1; adding `--genre-packs` also writes one `<genre>.zip` per genre with variations A–H mapped to pads 1–8.

```powershell
python tools/make_midi_packages.py --genre-packs
```

Point the emulator's Media folder (or the plugin's media folder) at
`midi-2-reason-drummer/midi/genres/variations/packages`, open the BEAT page and load a package. To fill all 16 pads, edit a genre manifest and add `pad9`…`pad16` entries for another genre's variations.

### The 16-pad example packages

`tools/make_example_packages.py` rebuilds `examples/packages` from the 38 genre folders in `C:\Users\keste\Documents\midi` (each holding `A.mid` … `P.mid`). Every `<genre>.zip` is stored, timestamped 1980-01-01, and maps its 16 MIDI files to pads 1–16. Use `--source` to point at another folder and `--clean` to replace old ZIPs first:

```powershell
python tools/make_example_packages.py --clean
```

## Build, test, install

From the repository root (Zig 0.13.0 on `PATH`):

```sh
sh tools/build.sh firmware/little-drummer
node tools/vibe-check.mjs build/little-drummer.wasm --manifest firmware/little-drummer/firmware.json --seconds 5
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest.json sdk/build/little-drummer-test
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-media.json sdk/build/little-drummer-test-media
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-builtin-kit.json sdk/build/ld-builtin-kit
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-zip-packages.json sdk/build/ld-zip-packages
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-tempo-daw.json sdk/build/ld-tempo-daw
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-queue.json sdk/build/ld-queue
node tools/editor-upload-test.mjs build/little-drummer.wasm
```

`wasmtest-builtin-kit.json` checks the embedded kit with no media at all: it switches to DRUM mode and strikes all 16 slots. The 1.3.1 runs reported: no-media peak `0.551`, RMS `0.0734`, hash `5cae6103`, `nan 0`, `draw_max_ms 4.02`; base `wasmtest.json` peak `0.588`, RMS `0.083`, hash `3d0350e3`, `nan 0`, `draw_max_ms 1.43`; media `wasmtest-media.json` peak `0.829`, RMS `0.0874`, hash `20c2f76b`, `nan 0`, 13 reads / 216 KB, `draw_max_ms 3.40`. `wasmtest-zip-packages.json` loads a MIDI package and a kit package from the Media folder, confirms the loads leave the pads stopped, then plays one pad at a time: peak `0.566`, RMS `0.0758`, hash `2e0b718b`, `nan 0`, 13 reads / 1846 bytes, `draw_max_ms 2.56`. `wasmtest-tempo-daw.json` checks the DAW tempo path: peak `0.538`, RMS `0.0667`, hash `d4c24cf6`, `nan 0`, `draw_max_ms 1.34`. `wasmtest-queue.json` checks the new handoff: pad 2 is queued at 0.5 s while pad 1 keeps playing, takes over at 2.14 s (the loop end), a second press cancels the queue, and pressing the running pad stops it; peak `0.585`, RMS `0.0877`, `nan 0`, `draw_max_ms 0.98`. `editor-upload-test.mjs` exercises the Editor's SDK 16 chunk protocol with a WAV kit hit, a loose MIDI beat and a quiet ZIP-derived MIDI upload: WAV `kit WAV loaded`, peak `0.554`, RMS `0.0807`, hash `4b06ee70`; MIDI `beat loaded - pad is playing`, peak `0.533`, RMS `0.1009`, hash `f09553d2`; quiet `beat loaded - press pad to play`; `nan 0` for the rendered runs. `vibe-check` passes stage 1 at 1.3.2, including no logging or storage calls in the audio path. `make_test_media.py` creates the tiny `.mid` / `.wav` files used by the media test. `make_icon.py` regenerates the 960 × 540 firmware icon. Drop `build/little-drummer.zip` onto the VIBE FM VST window to install it.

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
