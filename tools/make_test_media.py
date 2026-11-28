#!/usr/bin/env python3
"""Generate the tiny .mid / .wav fixtures used by wasmtest-media.json.

Run from the repository root:  python tools/make_test_media.py
Writes firmware/little-drummer/test-media/{test-beat.mid,test-kick.wav}
"""

import math
import struct
import wave
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / 'firmware' / 'little-drummer' / 'test-media'


def vlq(n):
    out = [n & 0x7f]
    n >>= 7
    while n:
        out.append(0x80 | (n & 0x7f))
        n >>= 7
    return bytes(reversed(out))


def make_midi():
    tpq = 96
    ev = []
    # 120 BPM, 4/4.
    ev += [(0, b'\xff\x51\x03\x07\xa1\x20')]
    ev += [(0, b'\xff\x58\x04\x04\x02\x18\x08')]
    # One bar: kick, snare, closed hat, kick, open hat.
    for delta, note, vel, length in (
        (0, 36, 116, 12), (24, 38, 112, 10), (24, 42, 78, 4),
        (24, 36, 104, 12), (24, 46, 88, 8), (24, 42, 70, 4),
    ):
        ev.append((delta, bytes((0x99, note, vel))))
        ev.append((length, bytes((0x89, note, 0))))
    ev.append((0, b'\xff\x2f\x00'))
    track = bytearray()
    for delta, data in ev:
        track += vlq(delta) + data
    return (b'MThd' + struct.pack('>IHHH', 6, 0, 1, tpq) +
            b'MTrk' + struct.pack('>I', len(track)) + bytes(track))


def make_wav():
    rate, secs = 48000, 0.14
    n = int(rate * secs)
    pcm = bytearray()
    for i in range(n):
        t = i / rate
        env = math.exp(-t * 34.0)
        f = 62.0 + 100.0 * math.exp(-t * 22.0)
        s = math.sin(2 * math.pi * f * t) * env * 0.85
        s += math.sin(2 * math.pi * 137.0 * t) * math.exp(-t * 70.0) * 0.15
        pcm += struct.pack('<h', max(-32768, min(32767, int(s * 32767))))
    return (b'RIFF' + struct.pack('<I', 36 + len(pcm)) + b'WAVE' +
            b'fmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16) +
            b'data' + struct.pack('<I', len(pcm)) + bytes(pcm))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / 'test-beat.mid').write_bytes(make_midi())
    (OUT / 'test-kick.wav').write_bytes(make_wav())
    for p in sorted(OUT.iterdir()):
        print(f'wrote {p} ({p.stat().st_size} bytes)')


if __name__ == '__main__':
    main()
