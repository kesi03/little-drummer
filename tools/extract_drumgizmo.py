#!/usr/bin/env python3
"""Extract representative DrumGizmo samples for LITTLE DRUMMER media tests.

The downloaded kits are kept in downloads/ (not bundled with the firmware).
This tool copies a few CC-BY samples into the firmware's test-media folder,
normalises them to a safe peak and keeps them as 32-bit float WAVs so the
firmware's float-WAV loader is exercised too.

Sommerhack is already stereo float. ShittyKit stores eight mono microphone
channels in each 24-bit WAV; the mapping below selects a close mic (channels
1-4) or the overhead pair (5-6) and trims the long files to a useful hit.

Usage: python tools/extract_drumgizmo.py sommerhack shittykit
"""

import array
import os
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOWNLOADS = os.path.join(ROOT, "downloads")
TEST_MEDIA = os.path.join(ROOT, "firmware", "little-drummer", "test-media")
TARGET_PEAK = 0.82

# Destination filename -> (path inside archive, channels, seconds).
# Channels are zero-based; a tuple means stereo, an int means mono.
SAMPLES = "ShittyKit/Instruments/Samples/"
KITS = {
    "sommerhack": {
        "zip": "sommerhack-kit.zip",
        "dir": "drumgizmo-sommerhack",
        "samples": {
            "slot04-clap.wav": ("sommerhack-kit/clap/samples/1-clap.wav", None, 0),
            "slot05-snap.wav": ("sommerhack-kit/snap/samples/19-snap.wav", None, 0),
            "slot06-camera.wav": ("sommerhack-kit/camera/samples/1-camera.wav", None, 0),
            "slot07-glass.wav": ("sommerhack-kit/glass/samples/2-glass.wav", None, 0),
            "slot11-cup.wav": ("sommerhack-kit/cup/samples/14-cup.wav", None, 0),
            "slot12-mug.wav": ("sommerhack-kit/mug/samples/37-mug.wav", None, 0),
            "slot13-chair.wav": ("sommerhack-kit/chair/samples/15-chair.wav", None, 0),
            "slot14-log.wav": ("sommerhack-kit/log/samples/3-log.wav", None, 0),
        },
    },
    "shittykit": {
        "zip": "ShittyKit1_2.zip",
        "dir": "drumgizmo-shittykit",
        "samples": {
            "slot00-kick.wav": (SAMPLES + "Kick-005.wav", 0, 1.2),
            "slot02-snare.wav": (SAMPLES + "Sn-R-005.wav", 1, 1.2),
            "slot03-rim.wav": (SAMPLES + "Rim-005.wav", 1, 0.8),
            "slot05-hat-closed.wav": (SAMPLES + "HH-CL-005.wav", (4, 5), 1.2),
            "slot06-hat-pedal.wav": (SAMPLES + "HH-PED-003.wav", (4, 5), 1.0),
            "slot07-hat-open.wav": (SAMPLES + "HH-OL-005.wav", (4, 5), 1.5),
            "slot08-tom-low.wav": (SAMPLES + "Floor-R-005.wav", 3, 1.2),
            "slot09-tom-mid.wav": (SAMPLES + "Tom-R-005.wav", 2, 1.0),
            "slot10-tom-hi.wav": (SAMPLES + "Tom-L-005.wav", 2, 1.0),
            "slot11-crash.wav": (SAMPLES + "CR16-005.wav", (4, 5), 1.8),
            "slot12-ride.wav": (SAMPLES + "Ride-005.wav", (4, 5), 1.8),
            "slot15-perc.wav": (SAMPLES + "Bell-004.wav", (4, 5), 1.0),
        },
    },
}


def wav_float_data(data):
    """Return the interleaved float32 data chunk and its channel count."""
    p = 12
    channels = 0
    while p + 8 <= len(data):
        cid = data[p:p + 4]
        length = struct.unpack_from("<I", data, p + 4)[0]
        body = p + 8
        if cid == b"fmt ":
            tag, channels, _, _, _, bits = struct.unpack_from("<HHIIHH", data, body)
            if tag != 3 or bits != 32:
                raise ValueError(f"expected 32-bit float WAV, got tag={tag} bits={bits}")
        elif cid == b"data":
            return data[body:body + length], channels
        p = body + length + (length & 1)
    raise ValueError("no data chunk")


def peak(data):
    arr = array.array("f")
    arr.frombytes(data)
    return max((abs(x) for x in arr), default=0.0) or 1.0


def channel_filter(channels):
    """Build an ffmpeg pan filter for one mono channel or a stereo pair."""
    if isinstance(channels, int):
        return f"pan=mono|c0=c{channels}"
    a, b = channels
    return f"pan=stereo|c0=c{a}|c1=c{b}"


def extract(kit_name):
    kit = KITS[kit_name]
    archive = os.path.join(DOWNLOADS, kit["zip"])
    outdir = os.path.join(TEST_MEDIA, kit["dir"])
    os.makedirs(outdir, exist_ok=True)
    with zipfile.ZipFile(archive) as zf:
        for dest, (src, channels, seconds) in kit["samples"].items():
            original = zf.read(src)
            tmp_in = tempfile.NamedTemporaryFile(suffix=".wav", delete=False)
            tmp_raw = tempfile.NamedTemporaryFile(suffix=".f32", delete=False)
            try:
                tmp_in.write(original)
                tmp_in.close()
                tmp_raw.close()

                # Decode the selected mic channels (and optional trim) to raw floats.
                decode = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", tmp_in.name]
                if channels is not None:
                    decode += ["-af", channel_filter(channels)]
                if seconds:
                    decode += ["-t", str(seconds)]
                decode += ["-f", "f32le", "-acodec", "pcm_f32le", tmp_raw.name]
                subprocess.run(decode, check=True)

                with open(tmp_raw.name, "rb") as f:
                    raw = f.read()
                gain = TARGET_PEAK / peak(raw)

                out = os.path.join(outdir, dest)
                nch = 2 if isinstance(channels, tuple) else 1
                rate = 44100
                subprocess.run(
                    ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                     "-f", "f32le", "-ar", str(rate), "-ac", str(nch), "-i", tmp_raw.name,
                     "-af", f"volume={gain:.6f}", "-c:a", "pcm_f32le", out],
                    check=True,
                )
                print(f"{kit_name}: {src} -> {os.path.relpath(out, ROOT)} (gain {gain:.3f})")
            finally:
                for p in (tmp_in.name, tmp_raw.name):
                    if os.path.exists(p):
                        os.unlink(p)


if __name__ == "__main__":
    names = sys.argv[1:] or list(KITS)
    for name in names:
        if name not in KITS:
            raise SystemExit(f"unknown kit: {name} (have {', '.join(KITS)})")
        extract(name)
