#!/usr/bin/env python3
"""Generate the scripted wasmtest scenes for the DrumGizmo-derived sample folders.

Usage: python tools/make_drumgizmo_test_scripts.py
"""

import json
import os

from extract_drumgizmo import KITS

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW = os.path.join(ROOT, "firmware", "little-drummer")

# GM drum note for each kit slot used by the extracted samples.
SLOT_NOTE = {
    0: 36, 2: 38, 3: 37, 4: 39, 5: 42, 6: 44, 7: 46, 8: 45,
    9: 47, 10: 50, 11: 49, 12: 51, 13: 56, 14: 54, 15: 60,
}


def step(t, ev=None, shot=None):
    s = {"t": round(t, 2)}
    if ev is not None:
        s["ev"] = ev
    if shot is not None:
        s["shot"] = shot
    return s


def scene(kit_name, kit):
    files = sorted(kit["samples"])
    steps = [
        step(0.02, shot="01-start"),
        step(0.20, [3, 22, 1, 0]),       # STOP: factory beats quiet for this test
        step(0.25, [3, 22, 0, 0]),
        step(0.30, [3, 11, 1, 0]),       # K2: KIT page
        step(0.35, [3, 11, 0, 0]),
    ]
    t = 0.60
    for i, name in enumerate(files):
        slot = int(name[4:6])
        # SDK 13/29: tap the list row to select it, then ENTER to load.
        y = 140 + i * 22
        steps += [
            step(t, [10, 3, 0, slot]),             # KIT SLOT parameter
            step(t + 0.05, [16, 0, 1, y * 512 + 200]),
            step(t + 0.10, [3, 9, 1, 0]),          # ENTER down
            step(t + 0.15, [3, 9, 0, 0]),          # ENTER up
        ]
        t += 0.70

    steps.append(step(t + 0.05, shot="02-samples-loaded"))
    steps += [
        step(t + 0.20, [3, 0, 1, 0]),              # F1: DRUM mode
        step(t + 0.25, [3, 0, 0, 0]),
    ]
    hit_t = t + 0.50
    for name in files:
        slot = int(name[4:6])
        note = SLOT_NOTE[slot]
        steps += [
            step(hit_t, [9, note, 1, 0.94]),
            step(hit_t + 0.05, [9, note, 0, 0]),
        ]
        hit_t += 0.45

    steps += [
        step(hit_t + 0.20, shot=f"03-{kit_name}-kit-played"),
        step(hit_t + 0.50, [3, 22, 1, 0]),
        step(hit_t + 0.55, [3, 22, 0, 0]),
        step(hit_t + 0.80, shot="04-final"),
    ]
    return {
        "seconds": round(hit_t + 1.0, 2),
        "float": True,
        "media": {"dg": {"dir": f"test-media/{kit['dir']}", "usb": True}},
        "media_pending": 1,
        "steps": steps,
    }


if __name__ == "__main__":
    for name, kit in KITS.items():
        out = os.path.join(FW, f"wasmtest-drumgizmo-{name}.json")
        with open(out, "w", encoding="utf-8") as f:
            json.dump(scene(name, kit), f, indent=2)
            f.write("\n")
        print(out)
