"""Synthesizes every sound of the game into assets/sounds. Run: python3 art/make_sounds.py"""
import math
import pathlib
import random
import struct
import wave

OUT = pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'sounds'
SR = 22050
R = random.Random(11)


def save(name, data, peak=.8):
    m = max(1e-6, max(abs(v) for v in data))
    k = peak / m
    with wave.open(str(OUT / name), 'wb') as f:
        f.setnchannels(1), f.setsampwidth(2), f.setframerate(SR)
        f.writeframes(b''.join(struct.pack('<h', int(32767 * max(-1, min(1, v * k)))) for v in data))


def silence(sec):
    return [0.0] * int(sec * SR)


def add(buf, at, src, gain=1.0):
    i0 = int(at * SR)
    if len(buf) < i0 + len(src):
        buf.extend([0.0] * (i0 + len(src) - len(buf)))
    for i, v in enumerate(src):
        buf[i0 + i] += v * gain
    return buf


def noise(sec, lo, hi, env):
    """Filtered noise. `lo` and `hi` are cutoffs in Hz and may be functions of the progress from 0 to 1."""
    n = int(sec * SR)
    a = b = 0.0
    out = []
    for i in range(n):
        t = i / n
        h = hi(t) if callable(hi) else hi
        l = lo(t) if callable(lo) else lo
        x = R.uniform(-1, 1)
        a += (x - a) * (1 - math.exp(-6.283 * h / SR))
        b += (a - b) * (1 - math.exp(-6.283 * l / SR))
        out.append((a - b) * env(t))
    return out


def tone(sec, f, env, partials=((1, 1),)):
    n = int(sec * SR)
    ph = 0.0
    out = []
    for i in range(n):
        t = i / n
        ph += 6.28318 * (f(t) if callable(f) else f) / SR
        out.append(sum(g * math.sin(ph * k) for k, g in partials) * env(t))
    return out


def bell(f, sec=1.2, g=1.0):
    """A small music box: soft, with quickly fading high partials."""
    n = int(sec * SR)
    out = []
    for i in range(n):
        t = i / SR
        a = min(1, i / 40)
        v = math.sin(6.28318 * f * t) * math.exp(-3.2 * t) + .35 * math.sin(6.28318 * f * 3.0 * t) * math.exp(-9 * t) + .16 * math.sin(6.28318 * f * 5.4 * t) * math.exp(-18 * t)
        out.append(v * a * g * (1 - i / n))
    return out


def grains(sec, count, lo, hi, size=.02):
    buf = silence(sec)
    for _ in range(count):
        add(buf, R.uniform(0, sec - size * 2), noise(R.uniform(size * .5, size * 1.5), lo, hi, lambda t: (1 - t) ** 2), R.uniform(.3, 1))
    return buf


def note(n):
    return 440 * 2 ** ((n - 69) / 12)


def effects():
    decay = lambda p: (lambda t: (1 - t) ** p)
    save('throw.wav', noise(.22, 500, lambda t: 1400 + 2600 * math.sin(t * 3.14), lambda t: math.sin(t * 3.14) ** 1.5), .5)
    s = noise(.22, 200, lambda t: 5200 * (1 - t) + 500, decay(3))
    add(s, 0, tone(.12, lambda t: 170 - 90 * t, decay(2)), .5)
    save('splat.wav', add(s, .03, grains(.2, 14, 700, 5000), .5), .6)
    s = noise(.16, 150, 2600, decay(3))
    add(s, 0, tone(.16, lambda t: 240 - 130 * t, decay(2)), .9)
    add(s, .05, tone(.2, lambda t: 620 - 190 * t, lambda t: math.sin(3.14 * t) * .5, ((1, 1), (2, .4), (3, .15))), .6)
    save('hit.wav', s, .8)
    s = silence(.2)
    for k, n in enumerate((96, 91, 88, 84, 79, 76)):
        add(s, k * .055, bell(note(n), .9, .6))
    add(s, 0, grains(.5, 40, 2500, 9000, .012), .5)
    add(s, .3, tone(.5, lambda t: 150 - 60 * t, decay(2)), .7)
    save('freeze.wav', s, .8)
    save('scoop.wav', grains(.42, 60, 500, 4200, .03), .55)
    s = noise(.1, 120, 1500, decay(3))
    add(s, 0, tone(.1, 130, decay(2)), .8)
    add(s, .13, noise(.12, 120, 1900, decay(3)))
    add(s, .13, tone(.12, 160, decay(2)), .8)
    save('build.wav', s, .75)
    s = noise(.7, 90, lambda t: 2400 * (1 - t) + 300, decay(2))
    add(s, 0, grains(.6, 50, 300, 3500, .035), .9)
    save('crumble.wav', s, .75)
    save('step.wav', grains(.09, 9, 900, 3800, .02), .35)
    save('empty.wav', add(tone(.09, 200, decay(1)), .1, tone(.12, 150, decay(1))), .4)
    save('tick.wav', bell(note(76), .5), .6)
    s = bell(note(84), 1.0)
    save('go.wav', add(add(s, 0, bell(note(79), 1.0)), 0, bell(note(72), 1.0)), .75)
    save('click.wav', bell(note(88), .16), .45)
    s = bell(note(79), .5)
    save('join.wav', add(s, .11, bell(note(84), .7)), .6)
    s = bell(note(76), .5)
    save('leave.wav', add(s, .13, bell(note(71), .7)), .55)
    s = silence(.1)
    for k, n in enumerate((72, 76, 79, 84)):
        add(s, k * .12, bell(note(n), .9))
    save('round.wav', s, .75)
    s = silence(.1)
    for at, n in ((0, 67), (.15, 72), (.3, 76), (.45, 79), (.75, 76), (.9, 79), (1.05, 84), (1.05, 76), (1.05, 72)):
        add(s, at, bell(note(n), 1.6))
    save('match.wav', s, .85)
    s = silence(.1)
    for at in (0, .22, .44):
        add(s, at, bell(note(70), .8)), add(s, at, bell(note(71), .8), .7)
    save('cold.wav', add(s, 0, noise(1.4, 300, lambda t: 500 + 900 * math.sin(3.14 * t), lambda t: math.sin(3.14 * t))), .7)


def wind(sec=12):
    n = int(sec * SR)
    raw = noise(sec + 1, 160, lambda t: 420 + 160 * math.sin(t * 6.283 * 3), lambda t: .6 + .4 * math.sin(t * 6.283 * 2))
    out = raw[:n]
    for i in range(SR):     # cross-fade, so that the loop has no seam
        k = i / SR
        out[i] = raw[i] * k + raw[n + i] * (1 - k)
    save('wind.wav', out, .5)


def music():
    """A slow music box waltz in G, 16 bars that loop."""
    beat = .44
    bars = [(55, 59, 62), (52, 55, 59), (48, 52, 55), (50, 54, 57)] * 2 + [(48, 52, 55), (55, 59, 62), (57, 60, 64), (50, 54, 57), (52, 55, 59), (48, 52, 55), (50, 54, 57), (55, 59, 62)]
    tune = [(74, 2), (79, 1), (78, 1), (76, 1), (74, 1), (72, 2), (76, 1), (74, 3),
            (74, 2), (79, 1), (83, 1), (81, 1), (79, 1), (81, 2), (79, 1), (78, 3),
            (76, 2), (72, 1), (74, 2), (71, 1), (72, 1), (74, 1), (76, 1), (74, 3),
            (79, 2), (76, 1), (76, 1), (74, 1), (72, 1), (69, 1), (71, 1), (72, 1), (71, 3)]
    total = int(16 * 3 * beat * SR)
    buf = silence(16 * 3 * beat + 3)
    for b, chord in enumerate(bars):
        for k in range(3):
            add(buf, (b * 3 + k) * beat + R.uniform(0, .012), bell(note(chord[k] + (0 if k else 0)), 1.9), .42 if k == 0 else .27)
            if k:
                add(buf, (b * 3 + k + .5) * beat, bell(note(chord[(k + 1) % 3] + 12), .9), .1)
    at = 0
    for n, d in tune:
        add(buf, at * beat + R.uniform(0, .015), bell(note(n), 2.2), .6)
        at += d
    for i in range(total, len(buf)):    # the last notes ring into the beginning
        buf[i - total] += buf[i]
    save('music.wav', buf[:total], .6)


if __name__ == '__main__':
    OUT.mkdir(parents=True, exist_ok=True)
    effects()
    wind()
    music()
