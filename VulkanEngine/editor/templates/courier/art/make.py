#!/usr/bin/env python3
"""Draws the roof tiles and plays the music into ../assets. Needs only Python.

    assets/roof.png    4 x 2 tiles. Above, the edge of a roof. Below, the wall:
                       plain, and with a dark, a dim and a lit window.
    assets/night.wav   a quiet loop of four bars that starts again unheard
"""
import array
import math
import struct
import wave
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "assets"

# ------------------------------------------------------------- tiles, 8 x 8

COLORS = {"c": "#ffb451", "f": "#a43d47", "#": "#49366f", ".": "#241e49", "d": "#373063", "o": "#60437d", "x": "#f7937d"}
EDGE = ["cccccccc", "ffffffff"] + ["########"] * 6
WALL = ["........"] * 8


def window(color):
    return WALL[:2] + [".." + color * 4 + ".."] * 6


# Neighbors in the sheet have the same edges, because small views blend them.
SHEET = [[EDGE] * 4, [WALL, window("d"), window("o"), window("x")]]
PIXEL = 16  # of the picture for each one drawn here, as large as the courier's


def draw_tiles():
    rows = []
    for tiles in SHEET:
        for y in range(8):
            row = b"".join(bytes.fromhex(COLORS[c][1:]) * PIXEL for tile in tiles for c in tile[y])
            rows += [b"\0" + row] * PIXEL
    width, height = len(SHEET[0]) * 8 * PIXEL, len(rows)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    (OUT / "roof.png").write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                                   chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))


# ------------------------------------------------------------------- music

RATE = 11025
BEAT = 0.66  # seconds
BARS = [  # bass, the four notes that go up and down, and a few slow ones above
    (45, (57, 60, 64, 67), ((0, 76, 3),)),
    (41, (53, 57, 60, 64), ((0, 72, 2), (2, 74, 2))),
    (48, (55, 60, 64, 71), ((0, 76, 3), (3, 79, 1))),
    (43, (55, 59, 62, 66), ((0, 74, 3.5),)),
]


def play_music():
    total = round(len(BARS) * 4 * BEAT * RATE)
    mix = [0.0] * total

    def note(beat, key, beats, volume, overtones, attack, fade):
        """A soft tone. What sounds past the end is added to the beginning."""
        step = 2 * math.pi * 440 * 2 ** ((key - 69) / 12) / RATE
        first, length = round(beat * BEAT * RATE), round((beats * BEAT + 3 * fade) * RATE)
        for i in range(length):
            t = i / RATE
            level = min(t / attack, 1) * volume * (math.exp(-(t - beats * BEAT) / fade) if t > beats * BEAT else 1)
            mix[(first + i) % total] += level * sum(a * math.sin(step * n * i) for n, a in overtones)

    for bar, (bass, steps, melody) in enumerate(BARS):
        note(bar * 4, bass, 3.6, 0.19, ((1, 1), (2, 0.25)), 0.03, 0.25)
        for i, step in enumerate((0, 1, 2, 3, 2, 1, 2, 1)):
            note(bar * 4 + i / 2, steps[step], 0.05, 0.15, ((1, 1), (3, 0.11), (5, 0.04)), 0.006, 0.28)
        for beat, key, beats in melody:
            note(bar * 4 + beat, key, beats, 0.055, ((1, 1), (2, 0.3), (3, 0.12)), 0.12, 0.4)

    loudest = max(abs(v) for v in mix)
    samples = array.array("h", (round(v / loudest * 0.7 * 32767) for v in mix))
    with wave.open(str(OUT / "night.wav"), "wb") as out:
        out.setparams((1, 2, RATE, 0, "NONE", ""))
        out.writeframes(samples.tobytes())


if __name__ == "__main__":
    draw_tiles()
    play_music()
