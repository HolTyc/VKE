#!/usr/bin/env python3
"""Draws every picture of Lantern Moth into assets/. Needs only Pillow.

python3 art/make_art.py            everything
python3 art/make_art.py garden2    one scene (also: garden1, garden3, main, end)
python3 art/make_art.py sprites    everything except the scenes

A scene is painted from its file: the hedges from the rows of its tilemap, and one picture of light with
shadows for every lantern. So change the scene first, then run this.
"""
import json
import math
import random
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets"
U = 64                          # pixels per unit in the painted gardens
VIEW = (46, 22)                 # units painted around the center of a scene
LIGHT = 14                      # units covered by the light of one lantern
BLUR = Image.Resampling.BICUBIC


def rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (1, 3, 5))


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def scale(a, k):
    return tuple(max(0, min(255, round(x * k))) for x in a)


def save(image, name):
    OUT.mkdir(exist_ok=True)
    image.save(OUT / name, optimize=True)
    print(name, image.size)


def with_alpha(color, alpha):
    image = Image.new("RGBA", alpha.size, color + (0,))
    image.putalpha(alpha)
    return image


# ------------------------------------------------------------------------------------------------ gardens

def leaf_clump(rng, radius, base):
    """A round bush seen from above, lit from the top left."""
    s = 2
    r = radius * s
    size = int(r * 2.6)
    image = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(image)
    c = size / 2
    draw.ellipse([c - r * .92, c - r * .92, c + r * .92, c + r * .92], fill=scale(base, .38) + (255,))
    leaves = []
    for _ in range(int(radius * 5.5)):
        a, d = rng.uniform(0, math.tau), math.sqrt(rng.random())
        leaves.append((d, a))
    leaves.sort(reverse=True)           # the outer leaves lie lowest
    for d, a in leaves:
        x, y = math.cos(a) * d, math.sin(a) * d
        height = math.sqrt(max(0, 1 - d * d))
        shade = .42 + .62 * max(0, -.5 * x - .62 * y + .55 * height) + rng.uniform(-.1, .1)
        color = scale(mix(base, (190, 205, 120), max(0, shade - .75) * .6), shade)
        length, width = r * rng.uniform(.2, .3), r * rng.uniform(.09, .13)
        turn = a + rng.uniform(-.8, .8)
        px, py = c + x * r, c + y * r
        tip, side = (math.cos(turn), math.sin(turn)), (-math.sin(turn), math.cos(turn))
        draw.polygon([(px - tip[0] * length, py - tip[1] * length), (px + side[0] * width, py + side[1] * width),
                      (px + tip[0] * length, py + tip[1] * length), (px - side[0] * width, py - side[1] * width)],
                     fill=color + (255,))
    return image.resize((size // s, size // s), Image.Resampling.LANCZOS)


class Painting:
    def __init__(self, scene, seed):
        data = json.loads((ROOT / "scenes" / f"{scene}.scene").read_text())
        self.scene, self.rng = scene, random.Random(seed)
        self.lanterns, self.gate, rows, origin = [], None, [], (0, 0)
        for entity in data["entities"]:
            if "tilemap" in entity:
                rows, origin = entity["tilemap"]["rows"], entity["transform"]["position"]
            for override in entity.get("overrides", {}).values():
                place = override.get("transform", {}).get("position")
                if place and entity["prefab"].endswith("Lantern.prefab"):
                    self.lanterns.append((place[0], place[1]))
                if place and entity["prefab"].endswith("Gate.prefab"):
                    self.gate = (place[0], place[1])
        self.tiles = {}
        for r, row in enumerate(rows):
            for c, ch in enumerate(row):
                self.tiles[(math.floor(origin[0] + c), math.floor(origin[1] - r))] = ch == "#"
        self.size = (VIEW[0] * U, VIEW[1] * U)

    def solid(self, x, y):
        if (x, y) in self.tiles:
            return self.tiles[(x, y)]
        if self.gate and y >= self.gate[1] - .5 and abs(x + .5 - self.gate[0]) < 1.6:
            return False                # the path behind the gate
        return True

    def pixel(self, x, y):
        return (x + VIEW[0] / 2) * U, (VIEW[1] / 2 - y) * U

    def ground(self):
        rng = self.rng
        image = Image.new("RGB", self.size, (104, 122, 66))
        for cells, strength in ((9, 24), (24, 22)):         # large, soft differences of the lawn
            noise = Image.effect_noise((cells * 2, cells), strength).resize(self.size, BLUR)
            tone = Image.merge("RGB", [noise.point(lambda v, k=k: max(0, min(255, int(128 + (v - 128) * k))))
                                       for k in (.55, .5, .4)])
            image = ImageChops.overlay(image, tone)
        draw = ImageDraw.Draw(image)
        for _ in range(42000):                              # blades of grass
            x, y = rng.uniform(0, self.size[0]), rng.uniform(0, self.size[1])
            base = image.getpixel((int(x), int(y)))
            draw.line([x, y, x + rng.uniform(-4, 4), y - rng.uniform(4, 11)],
                      fill=scale(base, rng.uniform(.72, 1.3)), width=rng.choice((1, 1, 2)))
        if self.gate:
            for _ in range(60):
                self.stone(draw, self.gate[0] + rng.uniform(-1.4, 1.4), self.gate[1] + rng.uniform(-1.3, 3.5), rng.uniform(.14, .27))
        for x, y in self.lanterns:                          # a ring of pale stones marks each lantern
            for i in range(13):
                a = i / 13 * math.tau + rng.uniform(-.1, .1)
                self.stone(draw, x + math.cos(a) * 1.02, y - .3 + math.sin(a) * .8, rng.uniform(.15, .23))
            for _ in range(16):
                a, d = rng.uniform(0, math.tau), rng.uniform(0, .72)
                self.stone(draw, x + math.cos(a) * d, y - .3 + math.sin(a) * d * .78, rng.uniform(.09, .15), .82)
        for _ in range(150):                                # flowers in small groups
            x, y = rng.uniform(-16, 16), rng.uniform(-9, 9)
            if self.solid(math.floor(x), math.floor(y)):
                continue
            color = rng.choice(((226, 214, 236), (190, 170, 226), (236, 224, 180), (170, 200, 232)))
            for _ in range(rng.randint(2, 6)):
                px, py = self.pixel(x + rng.gauss(0, .3), y + rng.gauss(0, .3))
                for i in range(5):
                    a = i * math.tau / 5
                    draw.ellipse([px + math.cos(a) * 3 - 2.3, py + math.sin(a) * 3 - 2.3, px + math.cos(a) * 3 + 2.3, py + math.sin(a) * 3 + 2.3], fill=color)
                draw.ellipse([px - 1.6, py - 1.6, px + 1.6, py + 1.6], fill=(214, 160, 70))
        return image

    def stone(self, draw, x, y, r, tone=1.0):
        px, py = self.pixel(x, y)
        rng, points = self.rng, []
        for i in range(9):
            a = i / 9 * math.tau
            k = rng.uniform(.85, 1.08) * r * U
            points.append((px + math.cos(a) * k, py + math.sin(a) * k * .82))
        color = scale(rng.choice(((158, 156, 146), (142, 146, 142), (172, 164, 148))), tone)
        draw.polygon([(a + 1, b + 4) for a, b in points], fill=scale(color, .4))
        draw.polygon(points, fill=color)
        draw.polygon([(px + (a - px) * .7 - 1.5, py + (b - py) * .65 - 2) for a, b in points], fill=scale(color, 1.14))

    def hedges(self):
        """The hedge as a picture with alpha: many round bushes, drawn from north to south."""
        rng = self.rng
        stamps = [leaf_clump(rng, rng.uniform(.4, .56) * U, rng.choice(((74, 104, 58), (66, 98, 62), (84, 108, 54)))) for _ in range(26)]
        layer = Image.new("RGBA", self.size)
        places = []
        for x in range(-VIEW[0] // 2 - 1, VIEW[0] // 2 + 1):
            for y in range(-VIEW[1] // 2 - 1, VIEW[1] // 2 + 1):
                if not self.solid(x, y):
                    continue
                for sx in (.25, .75):
                    for sy in (.25, .75):
                        px, py = x + sx + rng.uniform(-.12, .12), y + sy + rng.uniform(-.12, .12)
                        # Bushes at an open side step back so that the picture ends where the collider does.
                        if sx < .5 and not self.solid(x - 1, y): px += .16
                        if sx > .5 and not self.solid(x + 1, y): px -= .16
                        if sy < .5 and not self.solid(x, y - 1): py += .3
                        if sy > .5 and not self.solid(x, y + 1): py -= .02
                        places.append((px, py))
        places.sort(key=lambda p: -p[1])
        for x, y in places:
            stamp = rng.choice(stamps)
            px, py = self.pixel(x, y)
            layer.alpha_composite(stamp, (max(0, int(px - stamp.width / 2)), max(0, int(py - stamp.height / 2))))
        return layer

    def paint(self):
        ground, hedges = self.ground(), self.hedges()
        shape = hedges.getchannel("A")
        shadow = ImageChops.offset(shape, int(.1 * U), int(.42 * U)).filter(ImageFilter.GaussianBlur(.16 * U))
        ground = Image.composite(ImageChops.multiply(ground, Image.new("RGB", self.size, (70, 78, 104))), ground, shadow)
        side = Image.new("RGB", self.size, (30, 42, 28))    # the south face below the leaves
        picture = ground.copy()
        for step in range(int(.3 * U), 0, -3):
            picture.paste(side, (0, step), shape)
        picture.paste(hedges.convert("RGB"), (0, 0), shape)
        self.day, self.shape = picture, shape

        night = ImageChops.multiply(picture, Image.new("RGB", self.size, (74, 120, 158)))
        # Moonlight on the leaves: what is bright becomes a little brighter and bluer.
        bright = picture.convert("L").point(lambda v: max(0, min(255, int((v - 112) * 1.5))))
        night = ImageChops.add(night, ImageChops.multiply(Image.merge("RGB", [bright] * 3), Image.new("RGB", self.size, (34, 56, 74))))
        depth = Image.new("L", (VIEW[0] * 4, VIEW[1] * 4))  # outside the garden the night closes in
        ImageDraw.Draw(depth).rounded_rectangle([26, 6, VIEW[0] * 4 - 27, VIEW[1] * 4 - 7], 10, fill=255)
        depth = depth.filter(ImageFilter.GaussianBlur(5)).resize(self.size, BLUR)
        night = Image.composite(night, ImageChops.multiply(night, Image.new("RGB", self.size, (70, 80, 110))), depth)
        save(night, f"{self.scene}.png")

        warm = ImageChops.multiply(picture, Image.new("RGB", self.size, (255, 184, 104)))
        warm = ImageChops.add(warm, ImageChops.multiply(picture, Image.new("RGB", self.size, (214, 78, 14))))
        for index, place in enumerate(self.lanterns):
            self.light(warm, index, *place)

    def light(self, warm, index, x, y):
        """One lantern: the warm garden, cut out where its light arrives."""
        k = 24                                              # pixels per unit of the shadow picture
        size, half = LIGHT * k, LIGHT / 2
        total = Image.new("L", (size, size))
        lamps = 12
        for i in range(lamps):                              # a flame has a size, so shadows have soft edges
            a = i * 2.39996
            r = .3 * math.sqrt((i + .5) / lamps)
            lx, ly = x + math.cos(a) * r, y + .1 + math.sin(a) * r
            sight = Image.new("L", (size, size), 255)
            draw = ImageDraw.Draw(sight)
            for tx in range(math.floor(x - half), math.ceil(x + half)):
                for ty in range(math.floor(y - half), math.ceil(y + half)):
                    if not self.solid(tx, ty):
                        continue
                    # Light reaches a little into the leaves: a hedge throws its shadow from inside.
                    x0 = tx + (0 if self.solid(tx - 1, ty) else .45)
                    x1 = tx + 1 - (0 if self.solid(tx + 1, ty) else .45)
                    y0 = ty + (0 if self.solid(tx, ty - 1) else .45)
                    y1 = ty + 1 - (0 if self.solid(tx, ty + 1) else .45)
                    if x1 <= x0: x0 = x1 = (x0 + x1) / 2
                    if y1 <= y0: y0 = y1 = (y0 + y1) / 2
                    corners = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
                    for a0, b0 in zip(corners, corners[1:] + corners[:1]):
                        far = [(p[0] + (p[0] - lx) * 40, p[1] + (p[1] - ly) * 40) for p in (b0, a0)]
                        draw.polygon([((px - x + half) * k, (half - py + y) * k) for px, py in (a0, b0, *far)], fill=0)
            total = ImageChops.add(total, sight.point(lambda v: v // lamps))
        total = total.point(lambda v: min(255, int(v * 255 / (255 // lamps * lamps))))
        fall = Image.new("L", (size, size))
        pixels = fall.load()
        for py in range(size):
            for px in range(size):
                d = math.hypot(px - size / 2 + .5, py - size / 2 + .5) / (size / 2)
                if d < 1:
                    pixels[px, py] = int(245 * (1 - d) ** 1.25 * (1 - .25 * d) * min(1, (1 - d) * 6))
        alpha = ImageChops.multiply(total, fall).filter(ImageFilter.GaussianBlur(2.2)).resize((LIGHT * U, LIGHT * U), BLUR)
        cx, cy = self.pixel(x, y)
        box = (int(cx - half * U), int(cy - half * U), int(cx + half * U), int(cy + half * U))
        color = Image.composite(warm.crop(box), Image.new("RGB", alpha.size, (90, 60, 24)), alpha.point(lambda v: 255 if v > 1 else 0))
        color.putalpha(alpha)                               # the hidden part has one color, so the file stays small
        save(color, f"{self.scene.replace('garden', 'light')}_{index}.png" if self.scene.startswith("garden") else f"light_{self.scene}_{index}.png")


# ------------------------------------------------------------------------------------------------ sprites

def blob(size, power, peak=255):
    image = Image.new("L", (size, size))
    pixels = image.load()
    for y in range(size):
        for x in range(size):
            d = math.hypot(x - size / 2 + .5, y - size / 2 + .5) / (size / 2)
            pixels[x, y] = int(peak * max(0, 1 - d) ** power) if d < 1 else 0
    return image


def curve(points, steps=14):
    """A closed, smooth line through the points (Catmull-Rom)."""
    result, n = [], len(points)
    for i in range(n):
        p0, p1, p2, p3 = (points[(i + j - 1) % n] for j in range(4))
        for s in range(steps):
            t = s / steps
            result.append(tuple(.5 * (2 * p1[a] + (p2[a] - p0[a]) * t + (2 * p0[a] - 5 * p1[a] + 4 * p2[a] - p3[a]) * t * t
                                      + (3 * p1[a] - p0[a] - 3 * p2[a] + p3[a]) * t ** 3) for a in (0, 1)))
    return result


def moth_frame(open_, size=224, dim=0.0):
    """The moth from above, head up. `open_` is 1 with spread wings and near 0 with closed ones."""
    s = 3
    n = size * s
    image = Image.new("RGBA", (n, n))
    draw = ImageDraw.Draw(image)
    cream, brown, dark = rgb("#f0d9a8"), rgb("#a8663a"), rgb("#5a3626")
    c = n / 2
    k = n / 2.15

    def put(points, color, side):
        width = .16 + .84 * open_
        draw.polygon([(c + side * x * width * k, c + (y + (1 - open_) * .1 * abs(x)) * k) for x, y in points], fill=color + (255,))

    hind = curve([(.05, .02), (.42, .02), (.66, .26), (.62, .56), (.38, .74), (.16, .56), (.05, .3)])
    fore = curve([(.04, -.22), (.4, -.56), (.84, -.68), (.98, -.52), (.86, -.18), (.6, .1), (.3, .16), (.05, .1)])

    def inner(points, f, ox=0.0, oy=0.0):
        mx, my = sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points)
        return [(mx + (x - mx) * f + ox, my + (y - my) * f + oy) for x, y in points]

    shade = .8 + .2 * open_
    for side in (-1, 1):
        for wing, eye in ((hind, (.4, .4, .1)), (fore, (.62, -.3, .115))):
            put(wing, scale(brown, shade), side)
            put(inner(wing, .9), scale(mix(cream, brown, .3), shade), side)
            put(inner(wing, .78, -.02), scale(brown, shade * .92), side)
            put(inner(wing, .7, -.03), scale(cream, shade), side)
            put(inner(wing, .4, -.12, .02), scale(mix(cream, (255, 246, 222), .7), shade), side)
            x, y, r = eye
            ring = [(x + math.cos(a / 20 * math.tau) * r, y + math.sin(a / 20 * math.tau) * r) for a in range(20)]
            put(ring, scale(dark, shade), side)
            put(inner(ring, .66), scale(rgb("#ffb347"), shade), side)
            put(inner(ring, .3), scale(dark, shade), side)
        # feathered antennae
        previous = (c + side * .05 * k, c - .4 * k)
        for i in range(1, 9):
            t = i / 8
            point = (c + side * (.05 + .3 * t ** .8) * k, c - (.4 + .42 * t - .1 * t * t) * k)
            draw.line([previous, point], fill=dark + (255,), width=int(.02 * k))
            barb = .085 * k * math.sin(t * math.pi * .9 + .2)
            for direction in (-1, 1):
                draw.line([point, (point[0] + direction * barb * .8, point[1] - barb * .5)], fill=mix(brown, cream, .3) + (255,), width=max(1, int(.012 * k)))
            previous = point
    rng = random.Random(4)
    for i in range(7):                                      # abdomen
        t = i / 6
        w, y = (.115 - .06 * t) * k, c + (.12 + .42 * t) * k
        draw.ellipse([c - w, y - .06 * k, c + w, y + .07 * k], fill=(mix(cream, brown, .25) if i % 2 else brown) + (255,))
    for i in range(170):                                    # fluffy collar
        a, d = rng.uniform(0, math.tau), math.sqrt(rng.random())
        x, y = c + math.cos(a) * d * .135 * k, c - .12 * k + math.sin(a) * d * .19 * k
        color = mix(cream, (255, 250, 235), rng.random()) if rng.random() < .75 else mix(cream, brown, .5)
        draw.line([x, y, x + math.cos(a) * .05 * k, y + math.sin(a) * .05 * k], fill=color + (255,), width=int(.016 * k))
    draw.ellipse([c - .085 * k, c - .44 * k, c + .085 * k, c - .28 * k], fill=brown + (255,))
    for side in (-1, 1):
        draw.ellipse([c + side * .07 * k - .035 * k, c - .41 * k, c + side * .07 * k + .035 * k, c - .33 * k], fill=(30, 18, 20, 255))
    return image.resize((size, size), Image.Resampling.LANCZOS)


def bat_frame(open_, size=256):
    s = 3
    n = size * s
    image = Image.new("RGBA", (n, n))
    draw = ImageDraw.Draw(image)
    skin, rim, body = rgb("#3b3560"), rgb("#8d84c9"), rgb("#575088")
    c, k = n / 2, n / 2.1
    lift = (1 - open_) * .25
    width = .32 + .68 * open_
    for side in (-1, 1):
        at = lambda x, y: (c + side * x * width * k, c + (y + lift * x * 1.2) * k)
        outline = [(.04, -.12), (.2, -.3), (.42, -.42), (.7, -.34), (.98, .02), (.86, .1), (.76, .24), (.66, .16), (.5, .3), (.4, .2), (.24, .34), (.14, .22), (.03, .24)]
        draw.polygon([at(x, y) for x, y in outline], fill=skin + (255,))
        for x, y in ((.98, .02), (.76, .24), (.5, .3), (.24, .34)):         # the fingers of the wing
            draw.line([at(.42, -.4), at(x, y)], fill=mix(skin, rim, .55) + (255,), width=int(.016 * k))
        draw.line([at(x, y) for x, y in outline[:5]], fill=rim + (255,), width=int(.034 * k), joint="curve")
        draw.polygon([(c + side * .04 * k, c - .3 * k), (c + side * .15 * k, c - .5 * k), (c + side * .17 * k, c - .26 * k)], fill=body + (255,))
    draw.ellipse([c - .13 * k, c - .22 * k, c + .13 * k, c + .32 * k], fill=body + (255,))
    draw.ellipse([c - .09 * k, c - .17 * k, c + .05 * k, c + .12 * k], fill=mix(body, rim, .4) + (255,))
    draw.ellipse([c - .15 * k, c - .4 * k, c + .15 * k, c - .12 * k], fill=mix(body, rim, .25) + (255,))
    for side in (-1, 1):
        x, y = c + side * .07 * k, c - .31 * k
        draw.ellipse([x - .042 * k, y - .042 * k, x + .042 * k, y + .042 * k], fill=rgb("#ff5a7a") + (255,))
        draw.ellipse([x - .018 * k, y - .026 * k, x + .012 * k, y + .004 * k], fill=(255, 226, 232, 255))
    return image.resize((size, size), Image.Resampling.LANCZOS)


def lantern_frame(flame, size=(160, 240)):
    """`flame` is None for a cold lantern, otherwise a phase from 0 to 1."""
    s = 4
    w, h = size[0] * s, size[1] * s
    image = Image.new("RGBA", (w, h))
    draw = ImageDraw.Draw(image)
    lit = flame is not None
    metal = mix(rgb("#5f8fa8"), (120, 84, 52), .8) if lit else rgb("#46697f")
    edge = (255, 206, 130) if lit else rgb("#8fbdd2")
    deep = scale(metal, .42)
    c = w / 2
    box = lambda x0, y0, x1, y1, f, r=0: draw.rounded_rectangle([c + x0 * w, y0 * h, c + x1 * w, y1 * h], r * w, fill=f + (255,))
    draw.ellipse([c - .36 * w, .86 * h, c + .36 * w, .985 * h], fill=(6, 10, 20, 130))
    box(-.26, .87, .26, .935, deep, .03); box(-.26, .86, .26, .91, metal, .03)          # foot
    box(-.15, .8, .15, .88, scale(metal, .75), .02)
    glass = Image.new("RGBA", (w, h))
    g = ImageDraw.Draw(glass)
    pane = [(c - .2 * w, .79 * h), (c + .2 * w, .79 * h), (c + .29 * w, .4 * h), (c - .29 * w, .4 * h)]
    if lit:
        g.polygon(pane, fill=(255, 158, 58, 255))
        warm = with_alpha((255, 226, 140), blob(int(.62 * w), 1.1).resize((int(.66 * w), int(.4 * h))))
        glass.alpha_composite(warm, (int(c - .33 * w), int(.42 * h)))
        a = flame * math.tau
        sway, tall = math.sin(a) * .022, 1 + .1 * math.cos(a * 2)
        for f, color in ((1, (255, 196, 84)), (.68, (255, 236, 168)), (.36, (255, 252, 236))):
            tip = (c + sway * w * 1.6, (.745 - .25 * tall * f) * h)
            g.polygon(curve([tip, (c + (.062 * f + sway) * w, (.745 - .12 * f) * h), (c + .075 * f * w, (.745 - .035 * f) * h), (c, .755 * h),
                             (c - .075 * f * w, (.745 - .035 * f) * h), (c - (.062 * f - sway) * w, (.745 - .12 * f) * h)]), fill=color + (255,))
        cut = Image.new("L", (w, h)); ImageDraw.Draw(cut).polygon(pane, fill=255)
        glass.putalpha(ImageChops.multiply(glass.getchannel("A"), cut))
    else:
        g.polygon(pane, fill=(17, 30, 48, 255))
        g.polygon([(c - .15 * w, .76 * h), (c - .08 * w, .76 * h), (c - .1 * w, .43 * h), (c - .22 * w, .43 * h)], fill=(52, 84, 108, 255))
        g.rounded_rectangle([c - .035 * w, .69 * h, c + .035 * w, .78 * h], 6, fill=(110, 128, 138, 255))
        g.line([c, .69 * h, c + .01 * w, .655 * h], fill=(20, 24, 34, 255), width=int(.014 * w))
    image.alpha_composite(glass)
    for side in (-1, 1):
        draw.line([c + side * .2 * w, .8 * h, c + side * .29 * w, .39 * h], fill=metal + (255,), width=int(.045 * w))
        draw.line([c + side * .07 * w, .8 * h, c + side * .1 * w, .39 * h], fill=scale(metal, .72) + (255,), width=int(.022 * w))
    draw.line([c - .215 * w, .8 * h, c - .305 * w, .39 * h], fill=edge + (255,), width=int(.014 * w))
    draw.polygon([(c - .38 * w, .405 * h), (c + .38 * w, .405 * h), (c + .33 * w, .355 * h), (c + .12 * w, .23 * h), (c - .12 * w, .23 * h), (c - .33 * w, .355 * h)], fill=metal + (255,))
    draw.polygon([(c + .38 * w, .405 * h), (c + .33 * w, .355 * h), (c + .12 * w, .23 * h), (c + .02 * w, .23 * h), (c + .1 * w, .405 * h)], fill=scale(metal, .68) + (255,))
    draw.line([(c - .38 * w, .402 * h), (c - .33 * w, .355 * h), (c - .12 * w, .23 * h)], fill=edge + (255,), width=int(.018 * w), joint="curve")
    box(-.12, .185, .12, .24, scale(metal, .85), .02)
    draw.ellipse([c - .115 * w, .045 * h, c + .115 * w, .195 * h], outline=metal + (255,), width=int(.034 * w))
    draw.arc([c - .115 * w, .045 * h, c + .115 * w, .195 * h], 170, 290, fill=edge + (255,), width=int(.016 * w))
    return image.resize(size, Image.Resampling.LANCZOS)


def gate_frame(open_, size=(396, 248)):
    s = 3
    w, h = size[0] * s, size[1] * s
    u = w / 4.4
    image = Image.new("RGBA", (w, h))
    draw = ImageDraw.Draw(image)
    c, base = w / 2, h * .93
    iron, light = rgb("#46697f"), rgb("#8fbdd2")
    reach = 1.5 * u * (1 - .86 * open_)                      # a door seen from the front gets narrow when it opens
    for side in (-1, 1):
        hinge = c + side * 1.5 * u
        swing = open_ * .3 * u
        at = lambda t, y: (hinge - side * reach * t, base - y * u + swing * t)
        for i in range(7):
            t = .04 + i / 6 * .93
            top = 1.15 + .42 * math.sin(t * math.pi / 2)
            draw.line([at(t, .05), at(t, top)], fill=iron + (255,), width=int(.062 * u))
            draw.line([(at(t, .05)[0] - .02 * u, at(t, .05)[1]), (at(t, top)[0] - .02 * u, at(t, top)[1])], fill=light + (255,), width=int(.014 * u))
            x, y = at(t, top)
            draw.ellipse([x - .06 * u, y - .11 * u, x + .06 * u, y + .03 * u], fill=light + (255,))
        for y in (.2, .95):
            draw.line([at(0, y), at(1, y)], fill=iron + (255,), width=int(.07 * u))
        arc = [at(t / 12, 1.08 + .42 * math.sin(t / 12 * math.pi / 2)) for t in range(13)]
        draw.line(arc, fill=iron + (255,), width=int(.06 * u), joint="curve")
        for t in (.3, .65):                                  # curls
            x, y = at(t, .57)
            r = .17 * u
            f = max(.16, 1 - .86 * open_)
            draw.ellipse([x - r * f, y - r, x + r * f, y + r], outline=iron + (255,), width=int(.04 * u))
        x = hinge + side * .3 * u                            # pillar
        draw.rounded_rectangle([x - .3 * u, base - 1.75 * u, x + .3 * u, base + .08 * u], .05 * u, fill=(58, 74, 92, 255))
        draw.rounded_rectangle([x - .3 * u, base - 1.75 * u, x - .12 * u, base + .08 * u], .05 * u, fill=(88, 112, 130, 255))
        for i in range(1, 6):
            y = base + .08 * u - i * .32 * u
            draw.line([x - .3 * u, y, x + .3 * u, y], fill=(36, 48, 64, 255), width=int(.022 * u))
        draw.rounded_rectangle([x - .38 * u, base - 1.92 * u, x + .38 * u, base - 1.72 * u], .04 * u, fill=(104, 130, 148, 255))
        draw.ellipse([x - .2 * u, base - 2.28 * u, x + .2 * u, base - 1.88 * u], fill=(88, 112, 130, 255))
        draw.ellipse([x - .15 * u, base - 2.24 * u, x + .02 * u, base - 2.06 * u], fill=(150, 184, 200, 255))
    return image.resize(size, Image.Resampling.LANCZOS)


def sheet(frames, columns, name):
    w, h = frames[0].size
    image = Image.new("RGBA", (w * columns, h * ((len(frames) + columns - 1) // columns)))
    for i, frame in enumerate(frames):
        image.paste(frame, (i % columns * w, i // columns * h))
    save(image, name)


# ---------------------------------------------------------------------------------------------- lettering
# Thin round capitals on a grid of height 1: lines, and arcs as (cx, cy, rx, ry, from, to) in degrees, clockwise from the right.

LETTERS = {
    "A": (.72, [[(0, 1), (.36, 0), (.72, 1)], [(.13, .66), (.59, .66)]]),
    "B": (.56, [[(0, 0), (0, 1)], [(0, 0), (.26, 0), (.26, .23, .24, .23, -90, 90), (0, .46)], [(0, .46), (.28, .46), (.28, .73, .28, .27, -90, 90), (0, 1)]]),
    "C": (.74, [[(.5, .5, .5, .5, 318, 42, -1)]]),
    "D": (.7, [[(0, 0), (.2, 0), (.2, .5, .5, .5, -90, 90), (0, 1), (0, 0)]]),
    "E": (.5, [[(.5, 0), (0, 0), (0, 1), (.5, 1)], [(0, .48), (.4, .48)]]),
    "F": (.48, [[(.48, 0), (0, 0), (0, 1)], [(0, .48), (.38, .48)]]),
    "G": (.86, [[(.5, .5, .5, .5, 318, 0, -1), (.6, .5)]]),
    "H": (.66, [[(0, 0), (0, 1)], [(.66, 0), (.66, 1)], [(0, .48), (.66, .48)]]),
    "I": (.0, [[(0, 0), (0, 1)]]),
    "K": (.56, [[(0, 0), (0, 1)], [(.54, 0), (0, .58)], [(.2, .4), (.56, 1)]]),
    "L": (.48, [[(0, 0), (0, 1), (.48, 1)]]),
    "M": (.82, [[(0, 1), (.08, 0), (.41, .74), (.74, 0), (.82, 1)]]),
    "N": (.68, [[(0, 1), (0, 0), (.68, 1), (.68, 0)]]),
    "O": (1.0, [[(.5, .5, .5, .5, -90, 270)]]),
    "R": (.56, [[(0, 1), (0, 0), (.26, 0), (.26, .25, .27, .25, -90, 90), (0, .5)], [(.24, .5), (.56, 1)]]),
    "S": (.5, [[(.27, .24, .23, .24, 320, 90, -1), (.25, .74, .25, .26, -90, 140)]]),
    "T": (.64, [[(0, 0), (.64, 0)], [(.32, 0), (.32, 1)]]),
    "U": (.64, [[(0, 0), (0, .66), (.32, .66, .32, .34, 180, 0, -1), (.64, 0)]]),
    "V": (.68, [[(0, 0), (.34, 1), (.68, 0)]]),
    "W": (.98, [[(0, 0), (.25, 1), (.49, .22), (.73, 1), (.98, 0)]]),
    "Y": (.64, [[(0, 0), (.32, .5), (.64, 0)], [(.32, .5), (.32, 1)]]),
    " ": (.3, []),
    ":": (.1, [[(.05, .32, .045, .045, 0, 360)], [(.05, .74, .045, .045, 0, 360)]]),
    "0": (.6, [[(.3, .5, .3, .5, -90, 270)]]),
    "1": (.6, [[(.12, .2), (.34, 0), (.34, 1)]]),
    "2": (.6, [[(.3, .28, .27, .28, 190, 380), (.03, 1), (.58, 1)]]),
    "3": (.6, [[(.28, .24, .24, .24, 200, 450), (.28, .73, .29, .27, -90, 155)]]),
    "4": (.6, [[(.44, 1), (.44, 0), (.02, .7), (.6, .7)]]),
    "5": (.6, [[(.52, 0), (.12, 0), (.08, .44), (.27, .68, .3, .32, 230, 505)]]),
    "6": (.6, [[(.48, 0), (.06, .56)], [(.3, .7, .28, .3, -90, 270)]]),
    "7": (.6, [[(.02, 0), (.58, 0), (.2, 1)]]),
    "8": (.6, [[(.3, .23, .23, .23, -90, 270)], [(.3, .73, .28, .27, -90, 270)]]),
    "9": (.6, [[(.3, .3, .28, .3, -90, 270)], [(.54, .44), (.12, 1)]]),
}


def strokes(letter):
    for stroke in LETTERS[letter][1]:
        points = []
        for part in stroke:
            if len(part) == 2:
                points.append(part)
                continue
            cx, cy, rx, ry, start, end = part[:6]
            if len(part) == 7:                               # counterclockwise
                while end > start: end -= 360
            steps = 40
            points += [(cx + rx * math.cos(math.radians(start + (end - start) * i / steps)),
                        cy + ry * math.sin(math.radians(start + (end - start) * i / steps))) for i in range(steps + 1)]
        yield points


def lettering(text, name, size, height, pen=.075, gap=.24, glow=1.0, color="#ffe9a8", fixed=False):
    """`size` is the picture in pixels, `height` that of the capitals."""
    s = 3
    w, h = size[0] * s, size[1] * s
    k = height * s
    mask = Image.new("L", (w, h))
    draw = ImageDraw.Draw(mask)
    width = sum(LETTERS[ch][0] + gap for ch in text) - gap
    x, y = (w - width * k) / 2, (h - k) / 2
    r = pen * k / 2
    for ch in text:
        for points in strokes(ch):
            line = [(x + px * k, y + py * k) for px, py in points]
            for a, b in zip(line, line[1:]):                 # a round pen: circles along the line
                n = max(1, int(math.dist(a, b) / (r * .25)))
                for i in range(n + 1):
                    px, py = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
                    draw.ellipse([px - r, py - r, px + r, py + r], fill=255)
        x += (LETTERS[ch][0] + gap) * k
    mask = mask.resize(size, Image.Resampling.LANCZOS)
    image = Image.new("RGBA", size, rgb("#ff9a3c") + (0,))
    halo = ImageChops.add(mask.filter(ImageFilter.GaussianBlur(height * .2)), mask.filter(ImageFilter.GaussianBlur(height * .07)))
    image.putalpha(halo.point(lambda v: min(255, int(v * .62 * glow))))
    image.alpha_composite(with_alpha(rgb(color), mask))
    if name:
        save(image, name)
    return image


def sprites():
    save(with_alpha((255, 255, 255), blob(256, 1.7)), "halo.png")
    save(with_alpha((3, 6, 14), blob(128, 1.1, 230)), "shadow.png")
    save(Image.new("RGBA", (8, 8), (4, 7, 15, 255)), "black.png")
    ring = Image.new("L", (512, 512))
    ImageDraw.Draw(ring).ellipse([40, 40, 472, 472], outline=255, width=14)
    save(with_alpha((255, 214, 140), ring.filter(ImageFilter.GaussianBlur(7)).resize((256, 256))), "ring.png")
    streak = Image.new("L", (1040, 200))
    pixels = streak.load()
    for x in range(1040):
        t = x / 1039
        y = 100 + math.sin(t * 5) * 34
        strength = math.sin(math.pi * t) ** 1.5 * 255
        for d in range(-26, 27):
            pixels[x, int(y + d)] = int(strength * max(0, 1 - abs(d) / (4 + 20 * t * (1 - t) * 3)))
    save(with_alpha(rgb("#bfe3ea"), streak.resize((260, 50), Image.Resampling.LANCZOS)), "streak.png")
    leaf = Image.new("RGBA", (256, 256))
    draw = ImageDraw.Draw(leaf)
    draw.polygon(curve([(20, 128), (90, 66), (180, 74), (240, 124), (170, 180), (86, 186)]), fill=(142, 176, 150, 255))
    draw.polygon(curve([(20, 128), (90, 100), (180, 100), (240, 124), (170, 180), (86, 186)]), fill=(104, 142, 124, 255))
    draw.line([(14, 128), (236, 124)], fill=(190, 216, 196, 255), width=8)
    save(leaf.resize((64, 64), Image.Resampling.LANCZOS), "leaf.png")

    flap = [1, .88, .6, .3, .16, .34, .64, .9]
    slow = [1, .97, .9, .82, .76, .82, .9, .97]
    sheet([moth_frame(o) for o in flap + slow], 8, "moth.png")
    sheet([bat_frame(o) for o in (1, .9, .66, .36, .16, .34, .66, .9)], 8, "bat.png")
    sheet([lantern_frame(None)] + [lantern_frame(i / 4) for i in range(4)], 5, "lantern.png")
    sheet([gate_frame(min(1, i / 5)) for i in range(6)], 6, "gate.png")

    s = 4                                                    # the frame of the glow bar, 340 x 34
    frame = Image.new("RGBA", (340 * 2 * s // 2, 34 * s))
    draw = ImageDraw.Draw(frame)
    left, right, top, bottom = 41 * s, (340 - 13) * s, 8.5 * s, 25.5 * s
    metal, shine = rgb("#46697f") + (255,), rgb("#8fbdd2") + (255,)
    # Corners that cover the ends of the straight bar below, then the rim.
    cover = Image.new("L", frame.size)
    d = ImageDraw.Draw(cover)
    d.rounded_rectangle([left - 3 * s, top - 3 * s, right + 3 * s, bottom + 3 * s], 11.5 * s, fill=255)
    d.rounded_rectangle([left + 1 * s, top + 1 * s, right - 1 * s, bottom - 1 * s], 7.5 * s, fill=0)
    frame.paste(metal, (0, 0), cover)
    draw.arc([left - 3 * s, top - 3 * s, left + 20 * s, bottom + 3 * s], 150, 270, fill=shine, width=int(1.2 * s))
    draw.line([left + 8 * s, top - 2.4 * s, right - 8 * s, top - 2.4 * s], fill=shine, width=int(1.2 * s))
    cost = left + .35 * (right - left)                       # the price of a lantern
    draw.polygon([(cost - 4 * s, top - 4 * s), (cost + 4 * s, top - 4 * s), (cost, top + 4.5 * s)], fill=shine)
    draw.line([cost, top, cost, bottom], fill=(20, 32, 48, 190), width=int(1.4 * s))
    frame = frame.resize((680, 68), Image.Resampling.LANCZOS)
    frame.alpha_composite(moth_frame(1, 68), (4, 0))
    save(frame, "bar_frame.png")

    lettering("LANTERN MOTH", "title.png", (1500, 300), 130, pen=.07, glow=1.25)
    for i, text in enumerate(("HEDGE COURT", "BAT HOLLOW", "WINDWARD"), 1):
        lettering(text, f"name{i}.png", (1200, 195), 76, gap=.34)
    lettering("EVERY LANTERN BURNS", "end_title.png", (1500, 200), 78, gap=.27)
    sheet([lettering(ch, None, (100, 160), 82, pen=.08, glow=.8) for ch in "0123456789:"], 11, "digits.png")


SCENES = {"garden1": 3, "garden2": 8, "garden3": 21, "main": 5, "end": 13}

if __name__ == "__main__":
    wanted = sys.argv[1:] or ["sprites", *SCENES]
    for name in wanted:
        if name == "sprites":
            sprites()
        else:
            random.seed(SCENES[name])
            Painting(name, SCENES[name]).paint()
