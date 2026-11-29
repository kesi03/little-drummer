# Third-party notices - little-drummer

Version 2.0.0. Original work: Copyright (c) 2026 Kester Simm, licensed under Apache-2.0
(see `LICENSE`). The firmware zip contains this file and the Nuked OPL3 licence
and notice under `licenses/`; the vendored decoder headers carry their own
licence text in this repository.

| Component | Licence | Notice in this repository |
| --- | --- | --- |
| ShittyKit 1.2 by Sardonicus (DrumGizmo) | CC BY 4.0 | firmware/little-drummer/README.md and builtin_kit.h |
| VIBE FM SDK | Apache-2.0 | LICENSE and NOTICE |
| JetBrains Mono and Archivo font glyphs | SIL OFL 1.1 | LICENSE-FONTS |
| Nuked OPL3 v1.8 by Nuke.YKT | LGPL-2.1-or-later | firmware/little-drummer/LICENSE-Nuked-OPL3.txt and NOTICE-LD-OPL3.txt |
| BEAT-NICK loop decks (Apache-2.0 derivation) | Apache-2.0 | firmware/little-drummer/loops.h |
| minimp3 | CC0 | firmware/little-drummer/vendor/minimp3.h |
| dr_flac | Public domain / MIT-0 | firmware/little-drummer/vendor/dr_flac.h |
| miniz / tinfl | Unlicense | firmware/little-drummer/vendor/miniz.h and miniz_tinfl.c |
| `joakimeriksson/fm1-emu` patch-data inspiration (`EMU E.PNO`, algorithm 5) | MIT | firmware/little-drummer/README.md and ld_fm.c; Copyright 2026 Joakim Eriksson |

The VIBE FM SDK is Copyright 2026 Sven Trogus (zvenson), Apache-2.0. "VIBE FM"
is a trademark of Sven Trogus; see `sdk/NOTICE` for the trademark note. Display
font glyphs in the SDK are JetBrains Mono and Archivo, SIL Open Font License 1.1.

DX2 and DX6 are original work by the author, self-derived from the author's own
FUNKY-TRAIN (`synth.c`) and BAR-FLY (`fm.c`) firmwares, both Apache-2.0.
FUNKY-TRAIN and BAR-FLY list only the VIBE FM SDK as third-party code. The DX6
patch-data idea is credited to `joakimeriksson/fm1-emu` as above; no Dexed or
Yamaha code was copied. Dexed (`asb2m10/dexed`) is a separate GPL-3.0 project
with an Apache-2.0 msfa engine and is not included.

The `sounds` value in `fmhub.json` describes every sound carried by this
repository and firmware. No other recorded audio is bundled.
