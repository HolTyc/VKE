#!/usr/bin/env python3
"""Makes every sound of Lantern Moth in assets/. Needs only Python; takes about half a minute."""
import array
import math
import random
import wave
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "assets"
RATE = 32000
TAU = math.tau


def write(name, left, right=None, peak=.85):
    top = max(max(map(abs, left)), max(map(abs, right)) if right else 0) or 1
    k = 32767 * peak / top
    data = array.array("h", (int(v * k) for v in left) if right is None else (int(v * k) for pair in zip(left, right) for v in pair))
    with wave.open(str(OUT / name), "wb") as f:
        f.setnchannels(1 if right is None else 2)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(data.tobytes())
    print(name, round(len(left) / RATE, 2), "s")


def silence(seconds):
    return [0.0] * int(seconds * RATE)


def tone(out, at, freq, length, volume, attack=.005, decay=4.0, partials=((1, 1),), slide=0.0, wrap=False, gain=None):
    """Adds a decaying tone. `slide` is the change of frequency per second, `wrap` lets it run over the end of a loop."""
    n, start, size = int(length * RATE), int(at * RATE), len(out)
    fade = .02 * RATE
    for ratio, level in partials:
        phase, k = 0.0, volume * level
        for i in range(n):
            t = i / RATE
            j = start + i
            if j >= size:
                if not wrap: break
                j %= size
            phase += TAU * (freq + slide * t) * ratio / RATE
            out[j] += math.sin(phase) * k * min(1, t / attack) * math.exp(-decay * ratio ** .5 * t) * min(1, (n - i) / fade) * (gain(t) if gain else 1)


def noise(out, at, length, volume, shape, low, high=None, rng=random.Random(1)):
    """Adds noise between two cut-off frequencies; `high` and `low` may be functions of 0 to 1."""
    n, start = int(length * RATE), int(at * RATE)
    a = b = 0.0
    value = lambda f, t: f(t) if callable(f) else f
    for i in range(n):
        if start + i >= len(out): break
        t = i / n
        x = rng.uniform(-1, 1)
        a += (x - a) * min(1, TAU * value(low, t) / RATE)
        b += (a - b) * min(1, TAU * value(high, t) / RATE) if high else 0
        out[start + i] += (a - b) * volume * shape(t)


BELL = ((1, 1), (2.0, .45), (3.01, .2), (4.2, .1))


def light():
    s = silence(1.5)
    noise(s, 0, .5, 1.6, lambda t: math.sin(math.pi * t ** .5) ** 2, lambda t: 400 + 2600 * t, lambda t: 120 + 300 * t)
    for i, f in enumerate((392, 587.33, 783.99)):
        tone(s, .05 + i * .07, f, 1.2, .32, decay=3.6, partials=BELL)
    write("light.wav", s)


def sputter():
    s = silence(.5)
    for at, v in ((0, 1), (.09, .7), (.15, .9), (.27, .4)):
        noise(s, at, .06, 2.2 * v, lambda t: (1 - t) ** 3, 3200, 500)
    tone(s, 0, 170, .3, .2, decay=10, slide=-160)
    write("sputter.wav", s, peak=.6)


def bat():
    s = silence(.7)
    for i in range(3):
        tone(s, i * .055, 2500 - i * 260, .09, .3, decay=18, slide=-9000)
    noise(s, 0, .4, 2.2, lambda t: (1 - t) ** 2 * (.5 + .5 * math.sin(t * 50)), 700, 90)
    tone(s, 0, 150, .5, .7, decay=8, slide=-150, partials=((1, 1), (1.51, .4)))
    write("bat.wav", s)


def gate():
    s = silence(2.6)
    for i, f in enumerate((293.66, 392, 440, 587.33, 783.99)):
        tone(s, i * .13, f, 2.0, .3, decay=2.2, partials=BELL)
    noise(s, 0, .9, 1.0, lambda t: math.sin(math.pi * t) * (.6 + .4 * math.sin(t * 70)), 500, 160)
    write("gate.wav", s)


def leave():
    s = silence(1.6)
    for i, f in enumerate((587.33, 783.99, 880, 1174.66)):
        tone(s, i * .075, f, 1.2, .25, decay=3.4, partials=BELL)
    write("leave.wav", s, peak=.7)


def fade():
    s = silence(1.7)
    for i, f in enumerate((440, 349.23, 293.66, 220)):
        tone(s, i * .17, f, 1.1, .3, decay=3, partials=((1, 1), (2, .25)), slide=-14)
    noise(s, 0, 1.2, .9, lambda t: (1 - t) ** 2, lambda t: 1500 - 1300 * t, 80)
    write("fade.wav", s)


def night():
    """The loop below everything: crickets, a slow pad and a few notes of a music box. 32 seconds without a seam."""
    length = 32.0
    left, right = silence(length), silence(length)
    rng = random.Random(12)
    chords = ((146.83, 220, 293.66, 349.23), (116.54, 174.61, 293.66, 349.23), (130.81, 196, 261.63, 329.63), (110, 164.81, 261.63, 329.63))
    for c, chord in enumerate(chords):
        for f in chord:                                     # each chord swells over ten seconds and overlaps the next
            swell = lambda t: math.sin(math.pi * min(1, t / 11)) ** 1.6
            tone(left, c * 8, f * .9985, 11, .11, attack=.5, decay=0, partials=((1, 1), (2, .18), (3, .05)), wrap=True, gain=swell)
            tone(right, c * 8, f * 1.0015, 11, .11, attack=.5, decay=0, partials=((1, 1), (2, .18), (3, .05)), wrap=True, gain=swell)
    scale = (587.33, 659.26, 783.99, 880, 1046.5, 1174.66)
    at, note = 1.0, 3
    while at < length - .5:
        note = max(0, min(5, note + rng.choice((-2, -1, -1, 1, 1, 2))))
        pan, volume = rng.uniform(.3, .7), rng.uniform(.05, .1)
        for channel, share in ((left, 1 - pan), (right, pan)):
            tone(channel, at, scale[note], 2.6, volume * share * 2, decay=2.0, partials=((1, 1), (2, .3), (5.4, .06)), wrap=True)
            tone(channel, at + .36, scale[note], 2.0, volume * share * .6, decay=2.4, wrap=True)
        at += rng.choice((1, 1, 2, 2, 3))
    for freq, pace, pan, volume in ((4200, 1.6, .2, .010), (3700, 2.0, .82, .008), (4650, 3.2, .55, .005)):     # crickets
        count = int(length / pace)
        for i in range(count):
            for pulse in range(4):
                for channel, share in ((left, 1 - pan), (right, pan)):
                    tone(channel, i * length / count + pulse * .045, freq, .034, volume * share * 2, attack=.008, decay=12, wrap=True)
    write("night.wav", left, right, peak=.8)


def wind():
    """Eight seconds of wind; the end is blended into the beginning."""
    length, blend = 8.0, 1.5
    s = silence(length + blend)
    n = len(s)
    rng = random.Random(5)
    noise(s, 0, length + blend, 3, lambda t: .6 + .25 * math.sin(t * 13) + .15 * math.sin(t * 31 + 1),
          lambda t: 520 + 240 * math.sin(t * 17), 130, rng)
    k = int(blend * RATE)
    for i in range(k):
        s[i] = s[i] * (i / k) ** .5 + s[n - k + i] * (1 - i / k) ** .5
    write("wind.wav", s[:n - k], peak=.7)


if __name__ == "__main__":
    for make in (light, sputter, bat, gate, leave, fade, wind, night):
        make()
