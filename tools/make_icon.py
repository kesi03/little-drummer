#!/usr/bin/env python3
"""Draw the LITTLE DRUMMER icon as a 960x540 PNG using only the Python stdlib.

Run from the repository root:  python tools/make_icon.py
Writes firmware/little-drummer/icon.png
"""

import struct
import zlib
from pathlib import Path

W, H = 960, 540
SS = 2
SW, SH = W * SS, H * SS

BG = (16, 12, 20)
PANEL = (29, 20, 40)
PANEL2 = (42, 27, 57)
ORANGE = (255, 159, 28)
GOLD = (242, 193, 78)
CREAM = (255, 240, 208)
AVO = (143, 164, 75)
VIOLET = (185, 135, 255)
BLUE = (70, 182, 255)
RED = (224, 74, 74)
MUTED = (160, 141, 181)


def blank():
    px = bytearray(SW * SH * 3)
    for y in range(SH):
        t = y / SH
        base = (BG[0] + int(10 * t), BG[1] + int(5 * t), BG[2] + int(12 * t))
        o = y * SW * 3
        px[o:o + SW * 3] = bytes(base) * SW
    return px


def put(px, x, y, color):
    if 0 <= x < SW and 0 <= y < SH:
        o = (y * SW + x) * 3
        px[o:o + 3] = bytes(color)


def rect(px, x, y, w, h, color):
    for yy in range(max(0, int(y * SS)), min(SH, int((y + h) * SS))):
        o = yy * SW * 3
        for xx in range(max(0, int(x * SS)), min(SW, int((x + w) * SS))):
            put(px, xx, yy, color)


def roundrect(px, x, y, w, h, r, color):
    x, y, w, h, r = (v * SS for v in (x, y, w, h, r))
    for yy in range(max(0, int(y)), min(SH, int(y + h))):
        for xx in range(max(0, int(x)), min(SW, int(x + w))):
            dx = max(x + r - xx, 0, xx - (x + w - r))
            dy = max(y + r - yy, 0, yy - (y + h - r))
            if dx * dx + dy * dy <= r * r:
                put(px, xx, yy, color)


def circle(px, cx, cy, r, color):
    cx, cy, r = cx * SS, cy * SS, r * SS
    for yy in range(max(0, int(cy - r)), min(SH, int(cy + r + 1))):
        dy = yy - cy
        for xx in range(max(0, int(cx - r)), min(SW, int(cx + r + 1))):
            dx = xx - cx
            if dx * dx + dy * dy <= r * r:
                put(px, xx, yy, color)


def ring(px, cx, cy, r, thick, color):
    cx, cy, r, thick = cx * SS, cy * SS, r * SS, thick * SS
    lo, hi = (r - thick) ** 2, (r + thick) ** 2
    for yy in range(max(0, int(cy - r - thick)), min(SH, int(cy + r + thick + 1))):
        dy = yy - cy
        for xx in range(max(0, int(cx - r - thick)), min(SW, int(cx + r + thick + 1))):
            dx = xx - cx
            if lo <= dx * dx + dy * dy <= hi:
                put(px, xx, yy, color)


def line(px, x0, y0, x1, y1, width, color):
    x0, y0, x1, y1 = x0 * SS, y0 * SS, x1 * SS, y1 * SS
    w = width * SS
    dx, dy = x1 - x0, y1 - y0
    ln2 = dx * dx + dy * dy
    for yy in range(max(0, int(min(y0, y1) - w - 2)), min(SH, int(max(y0, y1) + w + 3))):
        for xx in range(max(0, int(min(x0, x1) - w - 2)), min(SW, int(max(x0, x1) + w + 3))):
            t = 0.0 if ln2 == 0 else max(0.0, min(1.0, ((xx - x0) * dx + (yy - y0) * dy) / ln2))
            qx, qy = x0 + t * dx, y0 + t * dy
            if (xx - qx) ** 2 + (yy - qy) ** 2 <= w * w:
                put(px, xx, yy, color)


def downsample(px):
    out = bytearray(W * H * 3)
    n = SS * SS
    for y in range(H):
        for x in range(W):
            r = g = b = 0
            for yy in range(SS):
                row = (y * SS + yy) * SW
                for xx in range(SS):
                    o = (row + x * SS + xx) * 3
                    r += px[o]; g += px[o + 1]; b += px[o + 2]
            o = (y * W + x) * 3
            out[o] = r // n; out[o + 1] = g // n; out[o + 2] = b // n
    return out


def png(rows):
    raw = b''.join(b'\x00' + bytes(row) for row in rows)

    def chunk(tag, data):
        return (struct.pack('>I', len(data)) + tag + data +
                struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff))

    return (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    px = blank()

    # House stripes and a soft violet halo.
    rect(px, 0, 0, W, 12, ORANGE)
    rect(px, 0, H - 12, W, 12, ORANGE)
    rect(px, 0, 76, W, 4, PANEL2)
    rect(px, 0, H - 88, W, 4, PANEL2)
    ring(px, 352, 270, 214, 3, PANEL2)
    ring(px, 352, 270, 190, 2, (64, 42, 84))
    ring(px, 352, 270, 166, 2, (48, 32, 64))

    # The big kick: concentric gold / orange drum, dark head, one cream dot.
    circle(px, 352, 270, 146, GOLD)
    circle(px, 352, 270, 132, ORANGE)
    circle(px, 352, 270, 108, BG)
    circle(px, 352, 270, 92, PANEL2)
    circle(px, 352, 270, 68, PANEL)
    circle(px, 352, 270, 14, CREAM)

    # Drumsticks crossing behind the pads.
    line(px, 128, 452, 690, 108, 9, GOLD)
    line(px, 128, 452, 690, 108, 4, CREAM)
    line(px, 156, 112, 700, 448, 9, GOLD)
    line(px, 156, 112, 700, 448, 4, CREAM)

    # 4 x 4 pad grid: the instrument's face, readable at tile size.
    colors = [ORANGE, GOLD, BLUE, VIOLET,
              AVO, BLUE, BLUE, VIOLET,
              VIOLET, GOLD, GOLD, RED,
              ORANGE, ORANGE, GOLD, AVO]
    for i, col in enumerate(colors):
        x = 524 + (i % 4) * 96
        y = 98 + (i // 4) * 90
        roundrect(px, x, y, 86, 78, 10, BG)
        roundrect(px, x + 4, y + 4, 78, 70, 8, col)
        roundrect(px, x + 9, y + 9, 68, 8, 4, tuple(min(255, c + 34) for c in col))
        rect(px, x + 10, y + 64, 66, 4, tuple(max(0, c // 2) for c in col))

    # Three small accent dots: the status LEDs of a groove box.
    circle(px, 820, 476, 13, ORANGE)
    circle(px, 858, 476, 13, VIOLET)
    circle(px, 896, 476, 13, BLUE)

    small = downsample(px)
    rows = [small[y * W * 3:(y + 1) * W * 3] for y in range(H)]
    out = Path(__file__).resolve().parent.parent / 'firmware' / 'little-drummer' / 'icon.png'
    out.write_bytes(png(rows))
    print(f'wrote {out} ({out.stat().st_size} bytes)')


if __name__ == '__main__':
    main()
