#!/usr/bin/env python3
"""Draws every picture and sound of the game into ../assets. Needs Pillow."""
import math
import random
import struct
import wave
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

OUT = Path(__file__).resolve().parent.parent / "assets"
S = 4  # everything is drawn larger and scaled down for smooth edges
random.seed(7)


def canvas(w, h, color=(0, 0, 0, 0)):
    image = Image.new("RGBA", (w * S, h * S), color)
    return image, ImageDraw.Draw(image)


def save(image, name):
    image = image.resize((image.width // S, image.height // S), Image.LANCZOS)
    image.save(OUT / name, optimize=True)


def disc(draw, x, y, r, color, squash=1.0):
    draw.ellipse([(x - r) * S, (y - r * squash) * S, (x + r) * S, (y + r * squash) * S], fill=color)


def glow(w, h, spots, blur):
    layer, draw = canvas(w, h)
    for x, y, r, color in spots:
        disc(draw, x, y, r, color)
    return layer.filter(ImageFilter.GaussianBlur(blur * S))


def shade(shape, color, dx, dy, blur):
    """The inside of `shape` that a copy moved by (dx, dy) does not cover."""
    alpha = shape.getchannel("A")
    rest = ImageChops.subtract(alpha, ImageChops.offset(alpha, dx * S, dy * S)).filter(ImageFilter.GaussianBlur(blur * S))
    layer = Image.new("RGBA", shape.size, color)
    layer.putalpha(ImageChops.multiply(ImageChops.multiply(rest, alpha), Image.new("L", shape.size, color[3])))
    return layer


def with_shadow(image, dy, alpha=110):
    shadow = Image.new("RGBA", image.size, (3, 14, 24, 255))
    mask = ImageChops.offset(image.getchannel("A"), 0, dy * S).filter(ImageFilter.GaussianBlur(3 * S))
    shadow.putalpha(mask.point(lambda a: a * alpha // 255))
    return Image.alpha_composite(shadow, image)


def pond():
    w, h = 1280, 720
    small = Image.new("RGB", (160, 90))
    for y in range(90):
        for x in range(160):
            d = min(1, math.hypot((x - 118) / 112, (y - 30) / 78))
            top, low = (32, 104, 116), (7, 26, 50)
            small.putpixel((x, y), tuple(round(a + (b - a) * d ** .8) for a, b in zip(top, low)))
    image = small.resize((w * S, h * S), Image.BICUBIC).convert("RGBA")
    # The moon and its broken reflection.
    image = Image.alpha_composite(image, glow(w, h, [(1010, 190, 120, (190, 226, 214, 70))], 60))
    layer, draw = canvas(w, h)
    disc(draw, 1010, 190, 46, (232, 244, 222, 150))
    for i in range(9):
        y, width = 262 + i * 17, 40 - i * 3 + random.randint(-7, 7)
        x = 1010 + random.randint(-9, 9)
        draw.rounded_rectangle([(x - width) * S, y * S, (x + width) * S, (y + 5) * S], 3 * S, fill=(214, 236, 218, 95 - i * 9))
    # Ripples.
    for _ in range(46):
        x, y, r = random.randint(40, w - 40), random.randint(40, h - 40), random.randint(14, 60)
        start = random.randint(0, 360)
        draw.arc([(x - r) * S, (y - r * .45) * S, (x + r) * S, (y + r * .45) * S], start, start + random.randint(50, 140),
                 fill=(150, 214, 206, random.randint(20, 46)), width=2 * S)
    image = Image.alpha_composite(image, layer.filter(ImageFilter.GaussianBlur(S)))
    # Reeds and banks frame the water.
    layer, draw = canvas(w, h)
    for i in range(150):
        side = i % 2
        x = random.uniform(0, 1) ** 2.2 * 300
        x = w - x if side else x
        base, tall = h + 10, random.randint(60, 190) * (1.15 - abs(x - (w if side else 0)) / 400)
        lean = random.uniform(-26, 26)
        tone = random.choice([(6, 38, 46, 255), (9, 52, 54, 255), (14, 68, 62, 255)])
        draw.polygon([((x - 4) * S, base * S), ((x + 4) * S, base * S), ((x + lean) * S, (base - tall) * S)], fill=tone)
        if i % 9 == 0:
            draw.line([(x * S, base * S), ((x + lean * .6) * S, (base - tall * .8) * S)], fill=(20, 72, 62, 255), width=3 * S)
            cx, cy = x + lean * .6, base - tall * .8
            draw.rounded_rectangle([(cx - 5) * S, (cy - 30) * S, (cx + 5) * S, (cy + 4) * S], 5 * S, fill=(120, 78, 56, 255))
    save(Image.alpha_composite(image, layer), "pond.png")


def lily(name, tone, notch):
    image, draw = canvas(200, 200)
    box = [14 * S, 14 * S, 186 * S, 186 * S]
    draw.pieslice(box, notch + 16, notch + 344, fill=tone)
    dark, light = tuple(int(c * .72) for c in tone[:3]), tuple(min(255, int(c * 1.22)) for c in tone[:3])
    veins, vein = canvas(200, 200)
    for i in range(1, 9):
        a = math.radians(notch + 16 + i * 328 / 9)
        vein.line([(100 * S, 100 * S), ((100 + 74 * math.cos(a)) * S, (100 + 74 * math.sin(a)) * S)], fill=light + (120,), width=3 * S)
    image = Image.alpha_composite(image, veins)
    image = Image.alpha_composite(image, shade(image, light + (190,), 5, 6, 2))
    image = Image.alpha_composite(image, shade(image, dark + (220,), -5, -7, 3))
    save(with_shadow(image, 7), name)


def flower():
    image, draw = canvas(128, 128)
    for ring, (count, reach, width, color) in enumerate([(8, 50, 15, (214, 110, 160, 255)), (8, 40, 13, (240, 150, 188, 255)),
                                                         (6, 26, 10, (255, 206, 220, 255))]):
        for i in range(count):
            a = 2 * math.pi * (i + ring * .5) / count
            petal = Image.new("RGBA", image.size, (0, 0, 0, 0))
            ImageDraw.Draw(petal).ellipse([(64 - width) * S, (64 - reach) * S, (64 + width) * S, 66 * S], fill=color)
            petal = petal.rotate(-math.degrees(a), center=(64 * S, 64 * S), resample=Image.BICUBIC)
            image = Image.alpha_composite(image, petal)
            image = Image.alpha_composite(image, shade(petal, (150, 52, 110, 110), -2, -3, 1))
    disc(ImageDraw.Draw(image), 64, 64, 9, (255, 214, 104, 255))
    save(with_shadow(image, 5), "flower.png")


def rock():
    image, draw = canvas(200, 160)
    points = [(24, 92), (40, 46), (84, 22), (134, 28), (174, 64), (178, 108), (142, 136), (72, 138), (34, 122)]
    big = [(x * S, y * S) for x, y in points]
    draw.polygon(big, fill=(86, 104, 122, 255))
    draw.line(big + big[:2], fill=(86, 104, 122, 255), width=16 * S, joint="curve")
    image = Image.alpha_composite(image, shade(image, (160, 186, 190, 230), 8, 12, 4))
    image = Image.alpha_composite(image, shade(image, (34, 48, 74, 240), -12, -16, 7))
    moss, draw = canvas(200, 160)
    for x, y, r in [(70, 40, 20), (96, 32, 18), (118, 34, 13), (50, 56, 12)]:
        disc(draw, x, y, r, (86, 148, 92, 235), .7)
    moss = Image.alpha_composite(moss, shade(moss, (150, 206, 120, 200), 2, 4, 2))
    save(with_shadow(Image.alpha_composite(image, moss), 8), "rock.png")


def frog():
    """Faces up. The body is light grey, so that the game can tint it."""
    w = 160
    body, draw = canvas(w, w)
    skin, belly = (226, 226, 226, 255), (255, 255, 255, 255)
    for side in (-1, 1):
        def x(v):
            return (80 + side * v) * S
        # Hind leg, front leg, toes.
        draw.line([(x(18), 104 * S), (x(48), 90 * S), (x(38), 124 * S)], fill=(196, 196, 196, 255), width=17 * S, joint="curve")
        draw.line([(x(38), 124 * S), (x(56), 134 * S)], fill=(196, 196, 196, 255), width=9 * S)
        draw.line([(x(22), 66 * S), (x(46), 52 * S)], fill=(206, 206, 206, 255), width=13 * S)
        for tx, ty in [(48, 90), (38, 124), (56, 134), (46, 52), (52, 44), (55, 54), (62, 127), (62, 139)]:
            disc(draw, 80 + side * tx, ty, 6 if ty not in (90, 124) else 8, (206, 206, 206, 255))
    disc(draw, 80, 90, 34, skin, 1.12)
    disc(draw, 80, 56, 30, skin, .86)
    for side in (-1, 1):
        disc(draw, 80 + side * 20, 38, 13, skin)
    for px, py, r in [(66, 98, 7), (92, 86, 6), (84, 112, 8), (72, 78, 4)]:
        disc(draw, px, py, r, (178, 178, 178, 255))
    body = Image.alpha_composite(body, shade(body, belly[:3] + (230,), 5, 8, 3))
    body = Image.alpha_composite(body, shade(body, (96, 96, 116, 230), -6, -9, 4))
    save(with_shadow(body, 6), "frog.png")
    face, draw = canvas(w, w)
    for side in (-1, 1):
        disc(draw, 80 + side * 20, 36, 10, (255, 250, 226, 255))
        disc(draw, 80 + side * 19, 33, 6.5, (24, 26, 44, 255))
        disc(draw, 80 + side * 19 - 2, 30.5, 2.2, (255, 255, 255, 255))
        disc(draw, 80 + side * 25, 55, 5, (255, 132, 132, 130), .7)
        disc(draw, 80 + side * 5, 34, 1.6, (40, 44, 60, 160))
    save(face, "face.png")


def rings():
    image, draw = canvas(160, 160)
    for r, a in [(72, 210), (62, 70)]:
        draw.ellipse([(80 - r) * S, (80 - r) * S, (80 + r) * S, (80 + r) * S], outline=(255, 255, 255, a), width=4 * S)
    save(image, "ring.png")


def firefly():
    halo = Image.new("L", (128, 128))
    for y in range(128):
        for x in range(128):
            near = max(0, 1 - math.hypot(x - 63.5, y - 63.5) / 63)
            halo.putpixel((x, y), round(235 * near ** 2.1))
    image = Image.new("RGBA", (128 * S, 128 * S), (255, 214, 96, 255))
    image.putalpha(halo.resize(image.size, Image.BICUBIC))
    draw = ImageDraw.Draw(image)
    for side in (-1, 1):
        draw.ellipse([(64 + side * 11 - 9) * S, 50 * S, (64 + side * 11 + 9) * S, 61 * S], fill=(224, 246, 255, 170))
    disc(draw, 64, 66, 7, (255, 255, 224, 255), 1.3)
    disc(draw, 64, 56, 4.5, (92, 62, 48, 255))
    save(image, "firefly.png")


def panels():
    for name, size, radius in [("chip.png", (150, 64), 30), ("panel.png", (640, 300), 34)]:
        image, draw = canvas(*size)
        box = [2 * S, 2 * S, (size[0] - 2) * S, (size[1] - 2) * S]
        draw.rounded_rectangle(box, radius * S, fill=(6, 24, 40, 214), outline=(140, 214, 200, 120), width=2 * S)
        save(image, name)


def sound(name, seconds, voice):
    rate = 22050
    samples = [voice(i / rate) for i in range(int(rate * seconds))]
    with wave.open(str(OUT / name), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, s)) * 32000)) for s in samples))


def catch(t):
    note = 880 if t < .07 else 1320
    return .4 * math.exp(-9 * (t if t < .07 else t - .07)) * (math.sin(2 * math.pi * note * t) + .3 * math.sin(4 * math.pi * note * t))


def hop(t):
    phase = 2 * math.pi * (180 * t + 520 * t * t)
    return .45 * math.exp(-14 * t) * math.sin(phase) + .1 * math.exp(-30 * t) * random.uniform(-1, 1)


OUT.mkdir(exist_ok=True)
pond()
lily("lily.png", (74, 152, 92, 255), 300)
lily("lily2.png", (112, 172, 84, 255), 60)
flower()
rock()
frog()
rings()
firefly()
panels()
sound("catch.wav", .45, catch)
sound("hop.wav", .3, hop)
