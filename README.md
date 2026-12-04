# LITTLE DRUMMER

**A sixteen-pad drum machine for VIBE FM** — MIDI beats, kit samples, audio loops and a 16-lane sequencer, all in one
firmware. It starts silent and ready to play: a trimmed DrumGizmo ShittyKit kit, a synth fallback, four factory MIDI
beats and sixteen BEAT-NICK loop decks are built in.

![LITTLE DRUMMER – the pad page](screenshots/pads.png)

The same `.wasm` runs as a **VST3 / AU / CLAP plugin** through VIBE FM VST, in the **browser** (Playground or emulator),
and natively on **VIBE FM hardware**. Built with the VIBE FM SDK 29 (protocol 7).

---

## Four ways to play

Pick one global pad mode — **F1** cycles MIDI → SAMPLE → BEAT → SEQUENCER, and the Editor selects the same mode.

| Mode | What the pads do | What the keys do |
| --- | --- | --- |
| **MIDI** *(default)* | Toggle that pad's Standard MIDI File beat. Another pad queues at the loop end. | Trigger the MIDI-mapped pad |
| **SAMPLE** | Hit that pad's kit voice — a fast, live drum kit | Hit the kit |
| **BEAT** | Toggle that pad's audio loop deck. Another deck queues at the loop end. | Toggle the deck assigned to that note |
| **SEQUENCER** | Select their instrument lane and toggle that lane's rehearsal on / off | Hit the kit; with REC armed, write the lane and beat |

Mode changes stop every beat, loop and pattern so the next press starts cleanly. Only one beat or loop plays at a time:
pressing a different stopped pad **queues** it, the running source finishes its loop, and the queued one starts at tick /
frame zero. The queued pad flashes violet and SOUND shows `NEXT: PAD n`. Press the queued pad again to cancel, or press
the running pad to stop immediately.

## Sounds

The kit has sixteen General MIDI drum slots: kick, kick 2, snare, rim, clap, closed / pedal / open hats, three toms,
crash, ride, cowbell, shaker and percussion. Each slot has one editable patch, and every sound path — keys, pads, MIDI
beats, loops and sequencer — goes through the same patch bank, so a DX6 kick sounds identical wherever it is played.

| Source | Sound |
| --- | --- |
| `SAMPLE` | A WAV loaded into that slot, or the built-in ShittyKit hit |
| `SYNTH` | The SDK's synthesised fallback voice |
| `DX2` | Two-operator FM with 16 percussive presets |
| `DX6` | Six-operator DX7-style FM with 16 percussive presets |
| `OPL3` | YMF262 recipes (Nuked OPL3) with 18-channel allocation and 16 percussive presets |

Load a mono or stereo 8 / 16 / 24-bit PCM or 32-bit float `.wav` onto the selected slot, or drop a kit package in the
Editor. Editor WAV conversion downmixes, peak-normalises, tail-fades and caps kit samples at two seconds. Selecting a pad
targets its GM slot, so the pad → source → preset workflow works on the device and in the Editor without a separate
assignment step.

## Beats and loops

- **MIDI beats** — one Standard MIDI File per pad, with its own note data and tempo. With **Tempo source = DAW** (the
  default), the host or MIDI clock drives MIDI beats, the sequencer and synced loops. With **FILE**, each beat follows its
  own tempo meta event; factory beats and files without one use the **TEMPO** knob.
- **Loop decks** — BEAT-NICK stereo decks of up to `BN_LOOP_FRAMES` (256,000 frames, about 5.3 s at 48 kHz). WAV, MP3,
  FLAC, AIFF and REX / rex2 / rx2 are decoded incrementally in the control flow and published with an audio-flow
  handshake, so no buffer changes while it is being read. Pads or learned notes toggle decks; **LOOP SYNC** is OFF, BEAT
  or BAR, with BEAT / BAR locking a queued deck to the host clock's grid.
- **Loop editor** — a 128-bucket stereo waveform in the Editor, with draggable IN / OUT markers, TRIM SILENCE,
  destructive APPLY CROP, per-pad LEARN NOTE, clear and play / stop.

### Tempo and feel

| Control | What it does |
| --- | --- |
| **Tempo source** | `DAW` follows the host / MIDI clock; `FILE` uses the MIDI beat's own tempo meta event |
| **TEMPO** | 40–240 BPM for MIDI beats and sequencer patterns when the host supplies no clock |
| **SWING** | Shuffles the off-beat sixteenths of MIDI beats and the sequencer |
| **HUMANIZE** | Small, deterministic velocity variations for MIDI beats |

## Sequencer

Sixteen patterns, each four bars long: **16 quarter-note beats × 16 kit lanes**, drawn as a grid on the 480 × 320 display
and in the Editor. Lanes are shown as two pages of eight.

- **F4 / MIDI IMPORT** parses the selected pad's MIDI beat into the current pattern, quantised to beats and mapped to kit
  lanes.
- **F3 / PLAY** starts and stops the pattern at the TEMPO knob or the DAW BPM.
- **F2 / EXPORT TO PAD** writes the pattern back as a MIDI beat on the selected pad, so MIDI files and sequencer patterns
  stay interchangeable.
- **REC** arms live recording. While playing, a pad, key or MIDI note writes its kit lane at the current beat; while
  stopped, it writes the selected beat. On the SEQ page the pads still sound the kit and select their lane. Changing
  mode or page disarms REC.
- **Editor CLEAR** empties the current pattern. Pattern names are up to 15 characters.

The on-disk format (`ld-seq-v1`) still stores 64 sixteenth slots per lane, so patterns from older versions load. A
visible beat reads the loudest of its four stored slots; writing a beat keeps one hit on the first slot and clears the
other three.

![The beat sequencer](screenshots/sequencer-1.png)

![Sequencer lanes and beats](screenshots/sequencer-2.png)

## FX and mix

A small colour rack from the BAR-FLY / BAR-ROCK / FUNKY-TRAIN family:

| Page | Values |
| --- | --- |
| **FX** | Tape drive, bus compressor, brightness and stereo width |
| **MIX** | Master volume, kit level, room reverb and ping-pong echo |

## Pages and controls

The six keys right of ENTER open **SOUND · KIT · BEAT · LOOP · FX · SEQ**; **F6** cycles on through MIX and back. The
four encoders always edit the four values printed above the soft keys, and their LED rings mirror those values. SOUND is
the start page — RETURN comes back to it.

| Control | Action |
| --- | --- |
| **SOUND** | Volume, pad mode, selected pad and tempo — the playing page |
| **KIT** | Kit slot, sound source, preset and kit level; browse sources and files |
| **BEAT** | Selected pad, tempo, swing and humanize; open MIDI files and factory beats |
| **LOOP** | Selected pad, loop level, rate and sync; open loop files and learn notes |
| **FX** | Tape drive, bus compressor, brightness and width |
| **SEQ** | Pattern, lane, beat and velocity; play, import, export and record |
| **F1** | Next pad mode (MIDI / SAMPLE / BEAT / SEQUENCER) |
| **F2** | Load the selected file / restore a factory beat; on SEQ, export the pattern to the pad |
| **F3** | Play the selected source; on LOOP, learn a note |
| **F4** | Stop everything; on LOOP, clear the deck; on SEQ, import the pad's MIDI file |
| **F5** | Save state, patch bank and patterns |
| **F6** | Next page |
| **A / B, DATA** | Previous / next pad, slot, list entry or pattern bank |
| **ENTER** | Open a file, toggle a pad or toggle a beat |
| **PLAY / STOP** | Play or stop the selected source and stop everything |
| **REC** | Play the selected pad; on SEQ, arm / disarm live beat recording |
| **HOME** | Show what every control does; HOME again or RETURN closes the overview |

**Touch:** the tab row, pad grid, kit / beat lists and sequencer beat cells are tappable. Every control on the display is
also reachable with **DATA + ENTER** (FOCUS), so the whole instrument can be played from the smallest controller.

## The Editor

An own Editor page in [`firmware/little-drummer/editor/`](firmware/little-drummer/editor/) replaces the plugin's generic
cards. It shows sixteen mode-aware pads — four per row — with each pad's MIDI note and mode-specific file or lane, plus
REHEARSE / LOAD / CLEAR actions when available. It also adds:

- patch and sound-source selection, with a readout of `PAD n · MIDI note → kit voice · SLOT n name · SOURCE · PRESET n`;
- loop waveform editing with note learn and destructive crop;
- the 16-pattern beat sequencer, MIDI import / export and live REC;
- WAV / MIDI / loop / ZIP uploads, and a shareable `patches.ldp` patch bank.

Everything in the Editor is an extra: the firmware stays fully playable on the device without it.

## Packages

A package is a ZIP with an optional `manifest.json` at its root:

```json
{
  "type": "midi",
  "name": "60s-beat A",
  "pads": { "pad1": "60s-beat-A.mid" }
}
```

| Type | Maps |
| --- | --- |
| `midi` | `.mid` files to pads (`pad1`…`pad16`, `1`…`16` or `A`…`P`) |
| `kit` | WAV files to GM slots (`slot1`…`slot16`) |
| `loop` | audio files to loop decks (`loop1`…`loop16`) |

Without a manifest, a ZIP containing only `.mid` files is a MIDI package, one containing only `.wav` files is a kit
package, and audio with loop filenames is treated as a loop package when uploaded from the LOOP editor. Stored ZIPs load
straight from host media, including ZIPs dropped on the plugin window; deflated ZIPs are inflated by the Editor. Loading a
package stops playback — press a pad to start.

Example genre packages (house, hip-hop, trap, afrobeat, salsa and more) are in [`examples/packages`](examples/packages).

## Install

1. Download `little-drummer.zip` from the [Releases](../../releases) page, or build it yourself (below).
2. Drop the `.zip` onto the **VIBE FM VST** window in your DAW. It installs and replaces any older version.
3. Play it from the pads, your MIDI keyboard or the DAW. All parameters are automatable and save with the project.

To try it without a DAW, open the [Playground](https://play.thefirmwarehub.com/) and drop the `.wasm` onto the device, or
run the emulator locally.

## Build and test

You need **Zig 0.13.0** on your `PATH`, and Node.js 18+ for the checks. Python 3 is used by the packaging script.

```sh
# build, package licences and run vibe-check
sh scripts/build.sh
```

The result is `build/little-drummer.wasm` and `build/little-drummer.zip`.

Build and check step by step:

```sh
sh tools/build.sh firmware/little-drummer
node tools/vibe-check.mjs build/little-drummer.wasm --manifest firmware/little-drummer/firmware.json --seconds 5
python scripts/package.py
```

Scripted performance tests write audio, screenshots and hashes:

```sh
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest.json out/
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-queue.json out/queue/
node tools/wasmtest.mjs build/little-drummer.wasm firmware/little-drummer/wasmtest-media.json out/media/
node tools/editor-2-test.mjs build/little-drummer.wasm
node tools/editor-upload-test.mjs build/little-drummer.wasm
```

On Windows, run the scripts in Git Bash or WSL. If Zig reports a missing `HOME`, set it first:
`$env:HOME = $env:USERPROFILE`.

## Project layout

```
firmware/little-drummer/   the firmware: C sources, firmware.json, icon, editor/
  main.c                   pages, params, events, drawing, Editor bridge
  kit.c                    GM kit slots, samples, patch routing
  patches.c                patch bank and patches.ldp
  seq.c beats.c            sequencer and MIDI beat playback
  loops.c factory.c        BEAT-NICK loop decks and factory loops
  ld_fm.c ld_opl3.c        DX2 / DX6 FM and Nuked OPL3 voices
  fx.c                     tape, comp, tone, chorus, reverb, echo
  editor/                  the custom Editor page (HTML / CSS / JS)
  builtin_kit.h            embedded DrumGizmo ShittyKit one-hits
tools/                     SDK build, check, emulator and test tools
examples/packages/         example MIDI beat packages
screenshots/               pictures used in this README
```

The firmware's own [README](firmware/little-drummer/README.md) has the detailed release notes, the JSON Editor protocol,
the package and upload formats and the validation record.

## Saves

`F5` (or a DAW save) writes three files to VIBE FM storage, restored at startup:

| File | Contents |
| --- | --- |
| `little-drummer-state` | Parameters and UI state |
| `ld-patches-v1` | The sixteen-slot patch bank |
| `ld-seq-v1` | Pattern names, beat cells, tempos and swing |

`patches.ldp` is the portable, CRC-checked patch bank; the Editor can export it to
`VIBE FM/little-drummer/` and reload the newest `.ldp` from host media. In the plugin these files live inside the DAW
project, per instance.

## Licences and credits

- **LITTLE DRUMMER** — Apache-2.0, Copyright 2026 Kester Simm. See [LICENSE](LICENSE).
- **VIBE FM SDK** — Apache-2.0, Copyright 2026 Sven Trogus.
- **Nuked OPL3 1.8** — LGPL-2.1-or-later, Copyright 2013–2020 Nuke.YKT. Full text in
  [`LICENSE-Nuked-OPL3.txt`](firmware/little-drummer/LICENSE-Nuked-OPL3.txt).
- **BEAT-NICK loop code** — Apache-2.0 derivation; vendored decoders keep their own licences (minimp3 CC0, dr_flac
  public domain / MIT-0, miniz Unlicense).
- **ShittyKit 1.2** by Sardonicus (DrumGizmo) — CC BY 4.0; sixteen trimmed one-hits are embedded. No DrumGizmo binary is
  bundled.
- DX2, DX6 and the OPL3 wrapper are original work by the author; DX6 patch ideas follow the `EMU E.PNO` / algorithm 5
  recipe credited by BAR-FLY to `joakimeriksson/fm1-emu` (MIT).
- The colour rack and page styling follow BAR-FLY, BAR-ROCK and FUNKY-TRAIN.

The full attribution record is in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). Audio runs in its own flow
(`VIBE_PARALLEL_AUDIO`); media, storage, drawing and events never touch `vibe_on_audio`.

## Links

- [One-page control sheet](little-drummer.cheat.html)
- [VIBE FM Lab](https://thefirmwarehub.com/lab/) and [The Firmware Hub](https://thefirmwarehub.com/)
- [Report an issue](../../issues)

*Built with the VIBE FM SDK. "VIBE FM" is a trademark of its owner.*
