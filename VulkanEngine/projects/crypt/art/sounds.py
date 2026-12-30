#!/usr/bin/env python3
"""Makes every sound of the game from sine waves and noise. Writes assets/sounds/*.wav."""
import math, os, random, struct, wave
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
R = 22050
T = 2 * math.pi


def save(name, s, peak=.8, loop=False):
    if loop:                                    # the end fades into the beginning
        n = R // 2; body = s[:-n]
        for i in range(n): body[i] = body[i] * (i / n) + s[len(s) - n + i] * (1 - i / n)
        s = body
    m = max(abs(x) for x in s) or 1
    os.makedirs("assets/sounds", exist_ok=True)
    with wave.open(f"assets/sounds/{name}.wav", "wb") as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(R)
        f.writeframes(b"".join(struct.pack("<h", int(x / m * peak * 32000)) for x in s))
    print(f"{name:12} {len(s) / R:.2f} s")


def silence(t): return [0.0] * int(R * t)


def noise(t, low=1.0, high=0.0, seed=1):
    """Noise through a low pass (0..1, smaller is darker) and a high pass."""
    r, a, b, out = random.Random(seed), 0.0, 0.0, []
    for _ in range(int(R * t)):
        a += low * (r.uniform(-1, 1) - a); b += high * (a - b); out.append(a - b if high else a)
    return out


def env(s, attack, decay):
    return [x * min(1, i / R / attack if attack else 1) * math.exp(-i / R / decay) for i, x in enumerate(s)]


def tone(t, f, parts=((1, 1),), f1=None, vib=0):
    out, p = [], 0.0
    n = int(R * t)
    for i in range(n):
        g = f + ((f1 - f) * i / n if f1 else 0); p += T * g * (1 + vib * math.sin(T * 5 * i / R)) / R
        out.append(sum(a * math.sin(p * k) for k, a in parts))
    return out


def add(a, b, at=0.0, g=1.0):
    o = int(at * R)
    if len(a) < o + len(b): a += [0.0] * (o + len(b) - len(a))
    for i, x in enumerate(b): a[o + i] += x * g
    return a


def echo(s, t=.11, g=.35, n=5):
    out = list(s)
    for k in range(1, n + 1): add(out, s, t * k * (1 + .07 * k), g ** k)
    return out


def knock(f, d=.03, seed=1): return add(env(noise(d * 6, .5, 0, seed), .001, d), env(tone(d * 6, f, ((1, 1), (2.3, .4))), .001, d), 0, .8)


for k in range(3):
    save(f"step{k + 1}", echo(add(env(noise(.18, .12, .01, 10 + k), .002, .035), env(noise(.1, .6, .3, 20 + k), .001, .012), .02 + .01 * k, .5), .09, .2, 3), .5)
    s = silence(.05)
    for q in range(4): add(s, knock(700 + 260 * ((q * 7 + k * 3) % 5), .012, q + k), .035 * q, .8 - q * .15)
    save(f"bones{k + 1}", echo(s, .1, .25, 3), .6)
s = env(noise(.6, .25, .02, 5), .03, .13); add(s, env(tone(.2, 500, f1=900), .02, .05), .1, .25); save("splash", echo(s, .13, .3, 3), .6)

s = tone(1.1, 240, ((1, 1), (1.51, .7), (2.02, .5), (3.1, .4)), f1=520, vib=.05)       # it has seen you
h = noise(1.1, .5, .15, 3)
s = [(a * .7 + b * 1.6) * min(1, i / R / .05) * max(0, 1 - i / R / 1.1) ** 1.3 for i, (a, b) in enumerate(zip(s, h))]
save("shriek", echo(s, .17, .4, 5), .85)
s = tone(.9, 90, ((1, 1), (2.02, .6), (3.07, .4)), f1=62, vib=.12); save("growl", echo([x * math.sin(math.pi * i / len(s)) * (1 + .6 * math.sin(T * 27 * i / R)) for i, x in enumerate(s)], .15, .3, 3), .7)
s = env(noise(.9, .35, .02, 8), .004, .16); add(s, env(tone(.9, 70, ((1, 1), (2, .5)), f1=34), .002, .3), 0, 1.4)
for q in range(6): add(s, knock(500 + 170 * q, .014, q), .08 + q * .05, .5)
save("grab", echo(s, .15, .35, 4), .95)

s = silence(.1)
for q, f in enumerate((660, 880, 1320)): add(s, env(tone(1.2, f, ((1, 1), (2.76, .3), (5.4, .1))), .003, .3), q * .09, .6)
save("pickup", echo(s, .16, .3, 4), .6)
s = silence(.1)
for q in range(5): add(s, knock(1900 - 140 * q, .01, q), .06 * q, .7)
add(s, knock(210, .06, 9), .32, 1.6); save("unlock", echo(s, .13, .3, 4), .7)
s = [x * (.55 + .45 * math.sin(T * 9 * i / R)) for i, x in enumerate(noise(2.2, .22, .02, 6))]; add(s, tone(2.2, 74, ((1, .3), (2.9, .15), (5.3, .1)), f1=88), 0, .4)
s = [x * min(1, i / R / .1) * min(1, (len(s) - i) / R / .15) for i, x in enumerate(s)]; add(s, knock(80, .12, 4), 2.15, 1.5); save("gate", echo(s, .14, .3, 3), .7)
s = silence(.1)
for q in range(9): add(s, knock(900 + 60 * (q % 3), .012, q), q * .17, .8)
add(s, knock(120, .1, 5), 1.55, 1.3); save("winch", echo(s, .12, .3, 3), .7)
s = [.5 * x * (.6 + .4 * math.sin(T * 6 * i / R)) for i, x in enumerate(noise(4.5, .1, .01, 12))]
for q in range(26): add(s, knock(620 + 90 * (q % 4), .01, q), .1 + q * .16, .16)
save("machine", s[:int(4.5 * R)], .5, loop=True)
s = env(noise(.5, .3, .05, 2), .02, .1); save("blowout", s, .5)
s = env(noise(.5, .8, .3, 2), .01, .06); add(s, env(noise(.7, .15, .02, 3), .1, .2), .05, 1.2); save("light", s, .5)
s = env(noise(1.4, .07, .02, 7), .5, .5); add(s, env(tone(1.4, 523, ((1, .3), (1.5, .2), (2, .1))), .35, .5), 0, .2); save("steady", s, .35)
s = env(tone(.4, 58, ((1, 1), (2, .3)), f1=40), .008, .07); add(s, env(tone(.4, 52, ((1, 1), (2, .3)), f1=36), .008, .08), .2, .8); save("heart", s, .9)

BELL = ((.5, .5), (1, 1), (1.19, .7), (1.5, .4), (2, .6), (2.51, .3), (3.01, .25), (4.1, .15))
s = silence(6)
for k, a in BELL: add(s, env(tone(6, 146 * k), .003, 2.6 / (k ** .7)), 0, a)
add(s, env(noise(.2, .6, .1), .001, .02), 0, 1); save("bell", s, .9)

s = noise(20, .012, .0008, 31); d = [0.0] * len(s)      # the breath of the crypt
for f, a, w in ((55, .5, .05), (82.5, .3, .08), (110.6, .2, .11), (164, .1, .07)):
    for i in range(len(s)): d[i] += a * math.sin(T * f * i / R) * (.5 + .5 * math.sin(T * w * i / R + f))
m = max(map(abs, s)); s = [x / m * .8 + y * .5 for x, y in zip(s, d)]
save("crypt", s, .5, loop=True)
r = random.Random(4); s = [x * 2 for x in noise(16, .02, .002, 9)]
for q in range(26): f = r.uniform(700, 1700); add(s, echo(env(tone(.18, f, f1=f * 1.5), .002, .03), .14, .4, 4), r.uniform(0, 14.5), r.uniform(.1, .5))
save("water", s[:16 * R], .45, loop=True)
s = noise(16, .03, .003, 19); s = [x * (.5 + .35 * math.sin(T * i / R / 8) + .15 * math.sin(T * i / R / 3.1)) for i, x in enumerate(s)]; save("wind", s, .5, loop=True)


def song(name, chords, bars, beat, bright, peak):
    """Slow broken chords, like a music box."""
    s = silence(bars * beat * 4 + 1)
    for b in range(bars):
        c = chords[b % len(chords)]
        add(s, [x * min(1, i / R / 1.2) * min(1, (beat * 4.4 - i / R) / 1.2) for i, x in enumerate(tone(beat * 4.4, c[0] / 2, ((1, 1), (2, .3), (3, .1)), vib=.002))], b * beat * 4, .3)
        for q, k in enumerate((0, 2, 1, 3, 2, 1, 3, 1)):
            add(s, env(tone(1.6, c[k] * bright, ((1, 1), (2, .25), (3.01, .12))), .004, .5), (b * 4 + q * .5) * beat, .33 if q else .5)
    save(name, s[:int((bars * beat * 4 + .5) * R)], peak, loop=True)


A, C, D, E_, F, G, B, Cs = 220, 261.6, 293.7, 329.6, 349.2, 392, 246.9, 277.2
song("title", ((A, C, E_, A * 2), (F / 2, A, C, F), (D / 2, A, D, F), (E_ / 2, B, E_, G)), 8, .72, 1, .45)
song("dawn", ((C, E_, G, C * 2), (G / 2, D, G, B * 2), (A, C, E_, A * 2), (F / 2, C, F, A * 2)), 8, .6, 1, .5)
