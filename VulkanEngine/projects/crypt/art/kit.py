#!/usr/bin/env python3
"""Draws the texture atlas and builds every model of the crypt that is not from KayKit.

Usage: python3 art/kit.py [atlas] [models]     (writes into the project this file belongs to)
"""
import json, math, os, random, struct, sys
from PIL import Image, ImageDraw, ImageFilter

os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# ---------------------------------------------------------------- atlas

FIELD, N = 512, 4
FIELDS = ["wallA", "wallB", "moss", "slabA", "slabB", "wood", "plank", "iron",
          "brass", "bone", "wax", "cloth", "mortar", "leather", "grass", "bronze"]


def noise(size, cell, seed):
    """Smooth grey noise that repeats at its borders."""
    rnd = random.Random(seed)
    n = max(1, size // cell)
    small = Image.new("L", (n + 2, n + 2))
    vals = [[rnd.randint(0, 255) for _ in range(n)] for _ in range(n)]
    for y in range(n + 2):
        for x in range(n + 2):
            small.putpixel((x, y), vals[(y - 1) % n][(x - 1) % n])
    big = small.resize(((n + 2) * cell, (n + 2) * cell), Image.BICUBIC)
    return big.crop((cell, cell, cell + size, cell + size))


def hexrgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


def tone(gray, dark, light):
    """Maps a grey picture onto the way between two colors."""
    d, l = hexrgb(dark), hexrgb(light)
    return Image.merge("RGB", [gray.point([int(d[c] + (l[c] - d[c]) * i / 255) for i in range(256)]) for c in range(3)])


def mix(a, b, t):
    return Image.blend(a, b, t)


def stone(seed, dark, light, cracks=5, pits=60):
    s = FIELD
    g = mix(noise(s, 128, seed), noise(s, 32, seed + 1), .35)
    g = mix(g, noise(s, 8, seed + 2), .12).filter(ImageFilter.MedianFilter(9))   # broad strokes, as on the KayKit pieces
    img = tone(g, dark, light)
    d = ImageDraw.Draw(img)
    rnd = random.Random(seed)
    D, L = hexrgb(dark), hexrgb(light)
    low = tuple(int(c * .72) for c in D)
    for _ in range(pits):
        x, y, r = rnd.randrange(s), rnd.randrange(s), rnd.choice([2, 3, 4, 6])
        d.ellipse((x + 1, y + 2, x + r + 1, y + r * .8 + 2), fill=tuple(min(255, int(c * 1.06)) for c in L))
        d.ellipse((x, y, x + r, y + r * .8), fill=low)
    for _ in range(cracks):
        x, y, a = rnd.randrange(s), rnd.randrange(s), rnd.uniform(0, 6.28)
        for _ in range(rnd.randrange(5, 12)):
            a += rnd.uniform(-.7, .7)
            nx, ny = x + math.cos(a) * 16, y + math.sin(a) * 16
            d.line((x + 1, y + 2, nx + 1, ny + 2), fill=L, width=2)
            d.line((x, y, nx, ny), fill=low, width=rnd.choice([2, 3]))
            x, y = nx, ny
    return img.filter(ImageFilter.GaussianBlur(.8))


def wood(seed, dark, light, planks):
    s = FIELD
    img = Image.new("RGB", (s, s))
    rnd = random.Random(seed)
    w = s // planks
    for p in range(planks):
        g = noise(s, 64, seed + p * 7).resize((s, s * 6)).crop((0, 0, s, s))
        g = mix(g, noise(s, 16, seed + p).resize((s, s * 8)).crop((0, 0, s, s)), .4)
        t = tone(g, dark, light).crop((0, 0, w + 1, s))
        d = ImageDraw.Draw(t)
        for _ in range(3):
            x, y = rnd.randrange(w), rnd.randrange(s)
            d.ellipse((x - 7, y - 11, x + 7, y + 11), outline=hexrgb(dark), width=3)
        d.line((0, 0, 0, s), fill=tuple(int(c * .45) for c in hexrgb(dark)), width=6)
        img.paste(t, (p * w, 0))
    return img.filter(ImageFilter.GaussianBlur(.7))


def metal(seed, dark, light):
    return tone(mix(noise(FIELD, 64, seed), noise(FIELD, 16, seed + 1), .45).filter(ImageFilter.MedianFilter(7)), dark, light)


def atlas():
    pics = {
        "wallA": stone(11, "#5d534c", "#93877c"), "wallB": stone(24, "#474b53", "#757b85"),
        "slabA": stone(37, "#544e47", "#80796f", 3, 80), "slabB": stone(48, "#48443f", "#726b62", 9, 90),
        "wood": wood(5, "#3e2817", "#74502f", 4), "plank": wood(9, "#5a4028", "#94704a", 3),
        "iron": metal(3, "#2c3036", "#5c626b"), "brass": metal(4, "#a86f1f", "#f0c468"),
        "bone": stone(61, "#b8ab8a", "#ece3cb", 4, 40), "wax": metal(6, "#dccba0", "#fbf3dc"),
        "cloth": metal(7, "#5a1f22", "#8c3a36"), "mortar": stone(71, "#1b1918", "#322e2b", 0, 40),
        "leather": metal(8, "#4a3323", "#7a573c"), "grass": metal(12, "#2f4a2a", "#5f7f3f"),
        "bronze": metal(13, "#6a4a22", "#b98a45"),
    }
    m = stone(82, "#4c5046", "#767a6c")
    mask = mix(noise(FIELD, 64, 5), noise(FIELD, 16, 9), .4).point(lambda v: 255 if v > 118 else 0)
    m.paste(tone(noise(FIELD, 16, 77), "#3b4f2c", "#6f8a48"), (0, 0), mask.filter(ImageFilter.GaussianBlur(3)))
    pics["moss"] = m
    out = Image.new("RGB", (FIELD * N, FIELD * N))
    for i, name in enumerate(FIELDS):
        out.paste(pics[name], (i % N * FIELD, i // N * FIELD))
    os.makedirs("assets/textures", exist_ok=True)
    out.save("assets/textures/atlas.png")


# ---------------------------------------------------------------- models

DENSITY = 256 / (FIELD * N)     # atlas units per meter


class Mesh:
    def __init__(self, seed=1):
        self.v, self.i, self.rnd = [], [], random.Random(seed)

    def window(self, field, w, h):
        """A random part of a field, w x h meters (shrunk to fit)."""
        k = FIELDS.index(field)
        size, pad = 1 / N, 6 / (FIELD * N)
        uw, uh = min(w * DENSITY, size - 2 * pad), min(h * DENSITY, size - 2 * pad)
        u = k % N * size + pad + self.rnd.random() * (size - 2 * pad - uw)
        v = k // N * size + pad + self.rnd.random() * (size - 2 * pad - uh)
        return u, v, uw, uh

    def dot(self, field):
        return self.window(field, 0, 0)[:2]

    def poly(self, pts, uvs, normals=None):
        if normals is None:
            a, b, c = pts[0], pts[1], pts[2]
            e, f = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
            n = (e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0])
            l = math.sqrt(sum(x * x for x in n)) or 1
            normals = [tuple(x / l for x in n)] * len(pts)
        base = len(self.v)
        self.v += [(p, n, uv) for p, n, uv in zip(pts, normals, uvs)]
        for k in range(1, len(pts) - 1):
            self.i += [base, base + k, base + k + 1]

    def quad(self, pts, field):
        u, v, w, h = self.window(field, math.dist(pts[0], pts[1]), math.dist(pts[1], pts[2]))
        self.poly(pts, [(u, v + h), (u + w, v + h), (u + w, v), (u, v)])

    def panel(self, x0, x1, y0, y1, z, field="mortar"):
        self.quad([(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], field)

    def mirror(self):
        """Adds the same again, turned by half a circle: walls with two sides."""
        base, vs, ix = len(self.v), list(self.v), list(self.i)
        self.v += [((-p[0], p[1], -p[2]), (-n[0], n[1], -n[2]), uv) for p, n, uv in vs]
        self.i += [base + q for q in ix]

    def block(self, c, s, field, bevel=.04, skip="", rot=None):
        """A box around c with cut edges. skip: faces nobody sees (x y z negative side, X Y Z positive)."""
        hx, hy, hz = s[0] / 2, s[1] / 2, s[2] / 2
        b = min(bevel, hx * .9, hy * .9, hz * .9)

        def P(x, y, z):
            if rot:
                a = math.radians(rot[1]); x, z = x * math.cos(a) + z * math.sin(a), -x * math.sin(a) + z * math.cos(a)
                a = math.radians(rot[0]); y, z = y * math.cos(a) - z * math.sin(a), y * math.sin(a) + z * math.cos(a)
                a = math.radians(rot[2]); x, y = x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a)
            return (c[0] + x, c[1] + y, c[2] + z)
        F = {
            "Z": [(-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)], "z": [(1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)],
            "X": [(1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)], "x": [(-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)],
            "Y": [(-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)], "y": [(-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1)]}
        axis = {"x": 0, "y": 1, "z": 2}

        def corner(face, sg):
            a = axis[face.lower()]
            q = [sg[0] * (hx - b), sg[1] * (hy - b), sg[2] * (hz - b)]
            q[a] = sg[a] * (hx, hy, hz)[a]
            return P(*q)
        for f, cs in F.items():
            if f not in skip: self.quad([corner(f, q) for q in cs], field)
        if b < .004: return
        for f, cs in F.items():         # each edge once
            for k in range(4):
                p, q = cs[k], cs[(k + 1) % 4]
                other = [g for g in F if g != f and p in F[g] and q in F[g]][0]
                if f > other or f in skip or other in skip: continue
                self.quad([corner(f, q), corner(f, p), corner(other, p), corner(other, q)], field)
        for sg in F["Z"] + F["z"]:
            fs = [("X" if sg[0] > 0 else "x"), ("Y" if sg[1] > 0 else "y"), ("Z" if sg[2] > 0 else "z")]
            if any(f in skip for f in fs): continue
            t = [corner(f, sg) for f in fs]
            if sg[0] * sg[1] * sg[2] < 0: t.reverse()
            u, v, w, h = self.window(field, b, b)
            self.poly(t, [(u, v), (u + w, v), (u, v + h)])

    def lathe(self, c, profile, field, n=12, axis="y", smooth=True):
        """Turns [(radius, height)...], from low to high outside, around an axis through c."""
        def T(x, y, z):
            if axis == "x": return (y, x, -z)
            if axis == "z": return (x, -z, y)
            return (x, y, z)
        P = lambda x, y, z: tuple(o + q for o, q in zip(c, T(x, y, z)))
        for (r0, y0), (r1, y1) in zip(profile, profile[1:]):
            dr, dy = r1 - r0, y1 - y0
            l = math.hypot(dr, dy)
            if l < 1e-6: continue
            nr, ny = dy / l, -dr / l
            for j in range(n):
                a0, a1 = 2 * math.pi * j / n, 2 * math.pi * (j + 1) / n
                u, v, w, h = self.window(field, max(r0, r1) * 6.28 / n, l)
                pts = [(r0, y0, a0, u, v + h), (r0, y0, a1, u + w, v + h), (r1, y1, a1, u + w, v), (r1, y1, a0, u, v)]
                if r0 < 1e-6: pts.pop(0)
                if r1 < 1e-6: pts.pop()
                self.poly([P(math.sin(a) * r, y, math.cos(a) * r) for r, y, a, _, _ in pts], [(p[3], p[4]) for p in pts],
                          [T(math.sin(p[2]) * nr, ny, math.cos(p[2]) * nr) for p in pts] if smooth else None)

    def rod(self, a, b, r, field, n=8):
        """A round bar between two points."""
        d = [b[k] - a[k] for k in range(3)]; l = math.sqrt(sum(x * x for x in d)); d = [x / l for x in d]
        t = (0, 0, 1) if abs(d[2]) < .9 else (1, 0, 0)
        cross = lambda p, q: (p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0])
        e = cross(d, t); m = math.sqrt(sum(x * x for x in e)); e = [x / m for x in e]; f = cross(d, e)
        nor = lambda k: tuple(e[q] * math.cos(6.28318 * k / n) + f[q] * math.sin(6.28318 * k / n) for q in range(3))
        ring = lambda o, k: tuple(o[q] + nor(k)[q] * r for q in range(3))
        for k in range(n):
            u, v, w, h = self.window(field, 6.28 * r / n, l)
            self.poly([ring(a, k), ring(a, k + 1), ring(b, k + 1), ring(b, k)], [(u, v + h), (u + w, v + h), (u + w, v), (u, v)],
                      [nor(k), nor(k + 1), nor(k + 1), nor(k)])
        self.poly([ring(b, k) for k in range(n)], [self.dot(field)] * n)
        self.poly([ring(a, n - k) for k in range(n)], [self.dot(field)] * n)

    def save(self, name, folder="assets/models/crypt"):
        os.makedirs(folder, exist_ok=True)
        P = b"".join(struct.pack("<3f", *v[0]) for v in self.v)
        No = b"".join(struct.pack("<3f", *v[1]) for v in self.v)
        T = b"".join(struct.pack("<2f", *v[2]) for v in self.v)
        I = struct.pack("<%dI" % len(self.i), *self.i)
        lo = [min(v[0][k] for v in self.v) for k in range(3)]; hi = [max(v[0][k] for v in self.v) for k in range(3)]
        views, off = [], 0
        for d, t in ((P, 34962), (No, 34962), (T, 34962), (I, 34963)):
            views.append({"buffer": 0, "byteOffset": off, "byteLength": len(d), "target": t}); off += len(d)
        j = {"asset": {"version": "2.0", "generator": "Candle Crypt art/kit.py"}, "scene": 0, "scenes": [{"nodes": [0]}],
             "nodes": [{"mesh": 0, "name": name}],
             "materials": [{"name": "atlas", "pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": 1}}],
             "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": 0}]}],
             "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(self.v), "type": "VEC3", "min": lo, "max": hi},
                           {"bufferView": 1, "componentType": 5126, "count": len(self.v), "type": "VEC3"},
                           {"bufferView": 2, "componentType": 5126, "count": len(self.v), "type": "VEC2"},
                           {"bufferView": 3, "componentType": 5125, "count": len(self.i), "type": "SCALAR"}],
             "bufferViews": views, "buffers": [{"byteLength": off}]}
        js = json.dumps(j, separators=(",", ":")).encode(); js += b" " * (-len(js) % 4)
        data = P + No + T + I
        with open(f"{folder}/{name}.glb", "wb") as f:
            f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(data)) + struct.pack("<I4s", len(js), b"JSON") + js
                    + struct.pack("<I4s", len(data), b"BIN\0") + data)
        print(f"{name:14} {len(self.i) // 3:5} triangles, {[round(h - l, 2) for l, h in zip(lo, hi)]} m")


STONES = ["wallA", "wallA", "wallB"]


def courses(m, x0, x1, y0, y1, z, fields, hole=None, rows=.66, depth=.3, back=True):
    """Rows of stones in the plane z, seen from +z. hole(x, y) is true where there is an opening."""
    r = m.rnd
    n = max(1, round((y1 - y0) / rows)); h = (y1 - y0) / n
    keep = "z" if not hole else ""
    for k in range(n):
        x, y, first = x0, y0 + k * h, True
        while x < x1 - 1e-6:
            w = r.uniform(.75, 1.45) * (.6 if first and k % 2 else 1); first = False
            if x1 - (x + w) < .5: w = x1 - x
            if not (hole and any(hole(x + w * f, y + h * g) for f in (.02, .2, .35, .5, .65, .8, .98) for g in (.05, .5, .95))):
                m.block((x + w / 2, y + h / 2, z - depth / 2 + r.uniform(0, .055)), (w - .025, h - .025, depth), r.choice(fields), .045, keep)
            elif hole:              # narrow stones up to the opening
                q = w / 6
                for s in range(6):
                    if not any(hole(x + q * (s + f), y + h * g) for f in (.1, .9) for g in (.1, .5, .9)):
                        m.block((x + q * (s + .5), y + h / 2, z - depth / 2), (q + .001, h - .025, depth), fields[0], .02, keep)
            x += w
    if back and not hole: m.panel(x0, x1, y0, y1, z - .03)


def skull(m, c, s=.13, turn=0):
    a = math.radians(turn)
    R = lambda x, y, z: (c[0] + x * math.cos(a) + z * math.sin(a), c[1] + y, c[2] - x * math.sin(a) + z * math.cos(a))
    m.lathe(R(0, s * .75, 0), [(0, -s * .6), (s * .7, -s * .45), (s * .98, .1 * s), (s * .75, s * .7), (0, s)], "bone", 9)
    m.block(R(0, s * .18, s * .55), (s, s * .55, s * .7), "bone", .02, rot=(0, turn, 0))
    for e in (-1, 1): m.block(R(e * s * .38, s * .72, s * .82), (s * .42, s * .42, s * .2), "mortar", .015, rot=(0, turn, 0))


def ring(m, c, r, t, field, axis="z", n=10):
    m.lathe(c, [(r - t, -t), (r + t, -t), (r + t, t), (r - t, t), (r - t, -t)], field, n, axis)


def walls():
    """Origin in the middle of the lower edge, the front looks to +z."""
    foot = ((0, .16, .05), (4, .32, .2))
    for k in range(3):
        m = Mesh(100 + k); courses(m, -2, 2, 0, 4, 0, STONES); m.block(*foot, "wallB", .05, "xXyz"); m.save(f"wall_{'abc'[k]}")
    m = Mesh(110); courses(m, -2, 2, 0, 4, 0, ["wallB", "moss", "moss"]); m.block(*foot, "moss", .05, "xXyz"); m.save("wall_moss")

    m = Mesh(120)                   # burial niches with bones
    courses(m, -2, 2, 0, 4, 0, STONES, lambda x, y: abs(x) < 1.45 and (.55 < y < 1.5 or 1.85 < y < 2.8), rows=.5)
    m.block(*foot, "wallB", .05, "xXyz")
    m.panel(-2, 2, 0, 4, -.7); m.panel(-2, 2, 0, .5, -.06); m.panel(-2, 2, 3, 4, -.06); m.panel(-2, -1.5, 0, 4, -.06); m.panel(1.5, 2, 0, 4, -.06)
    for x in (-1, 1):
        for y in (1.05, 2.35): m.block((x * 1.53, y, -.35), (.26, 1.3, .72), "wallB", .03)
    for y in (.5, 1.75): m.block((0, y, -.3), (3.2, .14, .84), "slabA", .03)
    for y in (1.58, 2.93): m.block((0, y, -.3), (3.2, .1, .7), "slabB", .03)
    for y in (.57, 1.82):
        for q in range(4):
            skull(m, (-1.1 + q * .62 + m.rnd.uniform(-.1, .1), y, -.2 + m.rnd.uniform(-.1, .08)), m.rnd.uniform(.12, .15), m.rnd.uniform(-35, 35))
        for q in range(7):
            x = m.rnd.uniform(-1.2, .9)
            m.rod((x, y + .04, -.45), (x + .45, y + .04 + m.rnd.uniform(0, .12), -.35 + m.rnd.uniform(-.1, .1)), .028, "bone", 6)
    m.save("wall_niche")

    # an archway, 2.4 m wide and 3 m high, seen from both sides, centered on its edge
    arch = lambda x, y: abs(x) < 1.2 and y < 1.9 + math.sqrt(max(0, 1 - (x / 1.2) ** 2)) * 1.1
    m = Mesh(130); courses(m, -2, 2, 0, 4, .3, STONES, arch, rows=.5, back=False); m.mirror()
    for k in range(9):
        a = math.pi * (k + .5) / 9
        m.block((math.cos(a) * 1.33, 1.9 + math.sin(a) * 1.23, 0), (.3, .5, .8), "wallB" if k != 4 else "wallA", .04, rot=(0, 0, math.degrees(a)))
    for x in (-1, 1):
        for k in range(4): m.block((x * 1.35, .2375 + k * .475, 0), (.34 + (k % 2) * .08, .465, .82), "wallB", .04)
        m.block((x * 1.75, 2, 0), (.5, 4, .5), "mortar", 0)
    m.block((0, 3.6, 0), (4, .7, .5), "mortar", 0)
    m.save("arch")

    m = Mesh(140); courses(m, -2, 2, 0, 4, .3, STONES); m.mirror(); m.save("wall_double")      # between two rooms

    # a tall window: stone frame here, the colored panes are a second model
    win = lambda x, y: abs(x) < .8 and .9 < y < 2.6 + math.sqrt(max(0, 1 - (x / .8) ** 2)) * .8
    m = Mesh(250); courses(m, -2, 2, 0, 4, 0, STONES, win, rows=.5)
    for x in (-1, 1): m.block((x * .9, 1.75, 0), (.22, 1.75, .36), "wallB", .04)
    m.block((0, .84, .03), (2.2, .18, .46), "wallB", .04); m.block(*foot, "wallB", .05, "xXyz")
    for k in range(7):
        a = math.pi * (k + .5) / 7
        m.block((math.cos(a) * .9, 2.6 + math.sin(a) * .9, 0), (.22, .42, .36), "wallB", .03, rot=(0, 0, math.degrees(a)))
    m.rod((0, .9, -.05), (0, 3.4, -.05), .03, "iron", 6)
    for y in (1.4, 1.95, 2.5): m.rod((-.8, y, -.05), (.8, y, -.05), .025, "iron", 6)
    m.panel(-2, -1, 0, 4, -.06); m.panel(1, 2, 0, 4, -.06); m.panel(-1, 1, 0, .8, -.06); m.panel(-1, 1, 3.5, 4, -.06)
    m.save("window")
    m = Mesh(251); m.poly([(-.85, .9, 0), (.85, .9, 0), (.85, 3.4, 0), (-.85, 3.4, 0)], [(0, 1), (1, 1), (1, 0), (0, 0)]); m.save("panes")

    # sides of the pool, 1.6 m down from the origin
    m = Mesh(175); courses(m, -2, 2, -1.6, -.2, 0, ["moss", "moss", "wallB"], rows=.7); m.block((0, -.1, -.1), (4, .2, .34), "slabA", .04, "xXyz"); m.save("skirt")

    m = Mesh(180)                   # railing on an edge, 1.1 m high
    for x in (-1.85, 1.85): m.block((x, .55, 0), (.3, 1.1, .3), "wallB", .05, "y")
    m.block((0, 1.0, 0), (3.5, .16, .24), "wallA", .04); m.block((0, .08, 0), (3.5, .16, .24), "wallA", .04, "y")
    for q in range(6): m.lathe((-1.4 + q * .56, .15, 0), [(.07, 0), (.11, .15), (.05, .42), (.08, .7), (.08, .78)], "wallA", 7)
    m.save("rail")


def floors():
    """Origin in the middle of the upper side."""
    for k in range(3):
        m = Mesh(150 + k); r = m.rnd; n = 4 if k < 2 else 3
        for a in range(n):
            z, x = -2 + a * 4 / n, -2.0
            while x < 2 - 1e-6:
                w = r.uniform(.8, 1.6)
                if 2 - (x + w) < .6: w = 2 - x
                m.block((x + w / 2, -.1 - r.uniform(0, .025), z + 2 / n), (w - .03, .2, 4 / n - .03), r.choice(["slabA", "slabA", "slabB"]), .035, "y")
                x += w
        m.quad([(-2, -.06, 2), (2, -.06, 2), (2, -.06, -2), (-2, -.06, -2)], "mortar")
        m.save(f"floor_{'abc'[k]}")
    m = Mesh(155)                   # boards of the bell tower
    for a in range(8): m.block((-1.75 + a * .5, -.06 - m.rnd.uniform(0, .02), 0), (.48, .12, 4), "wood" if a % 3 else "plank", .02)
    for z in (-1.3, 1.3): m.block((0, -.24, z), (4, .24, .26), "wood", .03, "xX")
    m.save("floor_wood")

    m = Mesh(160)                   # ceiling, seen from below, origin at its height
    for a in range(3):
        x = -2.0
        while x < 2 - 1e-6:
            w = m.rnd.uniform(.9, 1.5)
            if 2 - (x + w) < .6: w = 2 - x
            m.block((x + w / 2, .1 + m.rnd.uniform(0, .04), -2 + (a + .5) * 4 / 3), (w - .03, .2, 4 / 3 - .03), m.rnd.choice(["wallB", "slabB"]), .04, "Y")
            x += w
    m.quad([(-2, .06, -2), (2, .06, -2), (2, .06, 2), (-2, .06, 2)], "mortar")
    m.block((0, -.16, 0), (4, .36, .42), "wallA", .06, "xXY"); m.block((0, -.16, 0), (.42, .36, 4), "wallA", .06, "zZY")
    m.block((0, -.2, 0), (.7, .5, .7), "wallB", .08, "Y")
    m.save("ceiling")

    # stairs: 16 steps, 4 m up on 8 m. The low end is at z = 0, they climb towards -z.
    m = Mesh(170)
    for k in range(16):
        for x in (-1, 1): m.block((x, (k + 1) * .25 - .2, -.25 - k * .5), (1.98, .4, .56), "slabA" if (k + x) % 3 else "slabB", .035, "yz")
    m.quad([(-2, -.12, 0), (2, -.12, 0), (2, 3.88, -8), (-2, 3.88, -8)], "mortar")       # behind the joints
    m.save("stairs")
    m = Mesh(171)                   # out of the pool: 1.2 m up on 4 m
    for k in range(5):
        for x in (-1, 1): m.block((x, -1.2 + (k + 1) * .24 - .2, -.4 - k * .8), (1.98, .4, .86), "moss" if (k + x) % 2 else "slabB", .035, "yz")
    m.save("pool_steps")
    for name, lo, rise, run in (("ramp", 0, 4, 8), ("pool_ramp", -1.2, 1.2, 4)):   # what feet touch, never drawn
        m = Mesh(1); hi = lo + rise
        m.quad([(-2, lo, 0), (2, lo, 0), (2, hi, -run), (-2, hi, -run)], "mortar")
        m.quad([(-2, lo - .3, 0), (-2, hi - .3, -run), (2, hi - .3, -run), (2, lo - .3, 0)], "mortar")
        m.save(name)


def machines():
    leaf = lambda x: 1.95 + math.sqrt(1 - (x / 1.2) ** 2)
    m = Mesh(190)                   # iron gate, fits the archway
    for q in range(7): m.rod((-1.08 + q * .36, 0, 0), (-1.08 + q * .36, leaf(-1.08 + q * .36), 0), .038, "iron", 7)
    for y in (.35, 1.2, 1.95): m.block((0, y, 0), (2.34, .1, .11), "iron", .02)
    m.block((0, 1.2, 0), (.4, .5, .24), "brass", .04)
    for z in (-.125, .125): m.block((0, 1.12, z), (.06, .16, .02), "mortar", .005)
    m.save("gate")
    m = Mesh(195)                   # wooden door, fits the archway
    for q in range(6): m.block((-1.0 + q * .4, leaf(-1 + q * .4) / 2, 0), (.39, leaf(-1 + q * .4), .16), "wood", .025)
    for y in (.5, 1.9):
        for z in (-.1, .1): m.block((0, y, z), (2.3, .16, .05), "iron", .015)
    for z in (-.14, .14): ring(m, (.75, 1.15, z), .09, .02, "brass")
    m.save("door")

    m = Mesh(200)                   # torch, the wall is behind it (-z)
    m.block((0, 0, .03), (.2, .42, .06), "iron", .02); m.rod((0, -.12, .05), (0, .02, .26), .03, "iron"); m.rod((0, -.25, .2), (0, .22, .3), .035, "wood")
    m.lathe((0, .2, .3), [(.05, -.06), (.1, .0), (.12, .12), (.0, .12)], "iron", 8)
    m.save("torch")
    m = Mesh(201); m.lathe((0, 0, 0), [(0, -.02), (.06, .02), (.085, .1), (.06, .2), (.025, .31), (0, .38)], "wax", 9); m.save("flame")

    m = Mesh(210)                   # what the player holds. Origin at the wick, the hand comes from below.
    m.lathe((0, 0, 0), [(.034, -.24), (.034, -.03), (.026, -.012), (.012, -.02), (0, -.02)], "wax", 12)
    for a, l in ((.6, .09), (2.4, .14), (4.4, .06)): m.rod((math.sin(a) * .034, -.02 - l, math.cos(a) * .034), (math.sin(a) * .031, -.02, math.cos(a) * .031), .009, "wax", 6)
    m.rod((0, -.03, 0), (.002, .012, 0), .004, "mortar", 5)
    m.lathe((0, -.26, 0), [(0, -.02), (.05, -.02), (.088, .015), (.094, .03), (.084, .026), (.045, 0), (.042, .05), (.036, .05), (.036, .02)], "brass", 14)
    ring(m, (.108, -.25, 0), .027, .008, "brass")
    m.block((.03, -.325, .03), (.12, .08, .12), "leather", .025, rot=(8, 15, 0))
    for q in range(4): m.block((-.045 + q * .004, -.292 - q * .004, -.02 + q * .034), (.034, .05, .031), "leather", .012, rot=(0, 10, -12))
    m.block((.098, -.262, .038), (.03, .075, .034), "leather", .012, rot=(10, 0, -14))
    m.block((.055, -.45, .1), (.15, .2, .15), "cloth", .03, rot=(24, 12, 6)); m.block((.075, -.62, .19), (.17, .26, .17), "cloth", .03, rot=(24, 12, 6))
    m.block((.04, -.372, .062), (.165, .035, .165), "leather", .012, rot=(24, 12, 6))
    m.save("candle_hand")
    m = Mesh(211)                   # candles that stand about
    for x, z, h, r in ((0, 0, .3, .05), (.13, .05, .18, .045), (-.1, .09, .12, .05)): m.lathe((x, 0, z), [(r * 1.5, 0), (r, .02), (r, h - .02), (r * .7, h), (0, h - .012)], "wax", 9)
    m.save("candles")

    m = Mesh(220)                   # key
    ring(m, (0, .26, 0), .095, .022, "brass", n=14); m.rod((0, -.24, 0), (0, .17, 0), .024, "brass"); m.lathe((0, .12, 0), [(.024, -.03), (.045, 0), (.024, .03)], "brass", 8)
    m.block((.07, -.2, 0), (.12, .045, .035), "brass", .01); m.block((.055, -.11, 0), (.09, .045, .035), "brass", .01)
    m.save("key")
    m = Mesh(221)                   # crank of the winch
    m.rod((0, 0, -.06), (0, 0, .2), .035, "iron"); m.rod((0, 0, .18), (0, .42, .18), .032, "brass"); m.rod((0, .42, .14), (0, .42, .42), .042, "wood")
    m.lathe((0, 0, .18), [(0, -.05), (.06, -.05), (.06, .05), (0, .05)], "brass", 10, axis="z")
    m.save("crank")
    m = Mesh(222)                   # winch
    m.block((0, .1, 0), (1.3, .2, .9), "slabB", .04, "y")
    for x in (-.5, .5): m.block((x, .65, 0), (.14, 1.0, .5), "wood", .03)
    m.rod((-.62, .95, 0), (.62, .95, 0), .05, "iron")
    m.lathe((0, .95, 0), [(0, -.4), (.26, -.4), (.26, -.34), (.17, -.33), (.17, .33), (.26, .34), (.26, .4), (0, .4)], "wood", 12, axis="x")
    for q in range(7): m.lathe((-.24 + q * .08, .95, 0), [(.17, -.035), (.2, -.012), (.2, .012), (.17, .035)], "iron", 12, axis="x")
    m.lathe((.64, .95, 0), [(0, -.04), (.09, -.04), (.09, .04), (.04, .04), (.04, 0)], "brass", 10, axis="x")
    m.save("winch")
    m = Mesh(223)                   # counterweight
    m.lathe((0, 0, 0), [(0, 0), (.22, 0), (.25, .05), (.25, .34), (.2, .42), (.07, .45), (.05, .5), (0, .5)], "iron", 12)
    m.lathe((0, 0, 0), [(.252, .12), (.262, .13), (.262, .2), (.252, .21)], "brass", 12); ring(m, (0, .57, 0), .07, .02, "brass")
    m.save("weight")
    m = Mesh(224)                   # the post it hangs on
    m.block((0, .1, 0), (.9, .2, .9), "slabB", .04, "y"); m.block((0, 1.4, -.25), (.26, 2.6, .26), "wood", .04); m.block((0, 2.6, .1), (.22, .22, .9), "wood", .04)
    m.lathe((0, 2.6, .4), [(0, -.05), (.17, -.05), (.12, 0), (.17, .05), (0, .05)], "brass", 12, axis="x")
    for q in range(8): ring(m, (0, 2.35 - q * .13, .4), .035, .012, "iron", "xz"[q % 2], 8)
    ring(m, (0, 1.25, .4), .07, .02, "brass")
    m.save("hook")
    m = Mesh(225)                   # bell, hangs from the origin
    m.lathe((0, 0, 0), [(.95, -1.5), (1.05, -1.5), (1.06, -1.38), (.86, -1.1), (.7, -.6), (.6, -.15), (.42, .05), (.15, .1), (0, .1)], "bronze", 20)
    m.lathe((0, 0, 0), [(0, -.1), (.5, -.2), (.6, -.6), (.95, -1.5)], "mortar", 20); m.lathe((0, 0, 0), [(.75, -.7), (.78, -.68), (.76, -.6), (.69, -.58)], "brass", 20)
    m.lathe((0, -1.45, 0), [(0, -.16), (.13, -.08), (.15, .02), (.05, .12), (.03, 1.2)], "iron", 10); m.block((0, .3, 0), (.3, .5, .3), "iron", .05)
    m.save("bell")
    m = Mesh(226)
    m.rod((0, 1.1, 0), (0, 6, 0), .028, "plank"); m.lathe((0, 1, 0), [(0, -.12), (.055, -.1), (.07, 0), (.055, .22), (.03, .28)], "brass", 10); m.lathe((0, .86, 0), [(0, -.2), (.07, -.18), (.03, 0)], "cloth", 8)
    m.save("rope")

    # barge and lift, origin in the middle of the deck
    m = Mesh(230)
    for q in range(6): m.block((-1.25 + q * .5, -.07, 0), (.48, .14, 3.0), "plank" if q % 2 else "wood", .025)
    for z in (-1.1, 1.1): m.block((0, -.24, z), (3.0, .2, .22), "wood", .04)
    for x in (-1.42, 1.42):
        for z in (-1.2, 0, 1.2): m.lathe((x, -.26, z), [(0, -.58), (.17, -.58), (.21, -.28), (.17, 0), (0, 0)], "wood", 8)
        for z in (-1.38, 1.38): m.block((x, .45, z), (.12, .9, .12), "iron", .02)
        m.block((x, .85, 0), (.07, .07, 2.7), "iron", .015); m.block((x, .45, 0), (.05, .05, 2.7), "iron", .015)
    m.save("barge")
    m = Mesh(231)
    for q in range(8): m.block((-1.645 + q * .47, -.08, 0), (.45, .16, 3.76), "plank" if q % 2 else "wood", .025)
    for z in (-1.8, 1.8): m.block((0, -.12, z), (3.76, .24, .16), "iron", .02)
    for x in (-1.8, 1.8): m.block((x, -.12, 0), (.16, .24, 3.4), "iron", .02)
    for x in (-1.75, 1.75):
        for z in (-1.75, 1.75): m.rod((x, 0, z), (x, 2.7, z), .045, "iron"); m.rod((x, 2.7, z), (0, 3.6, 0), .035, "iron")
    m.rod((0, 3.5, 0), (0, 3.75, 0), .09, "brass")
    m.save("lift")
    m = Mesh(232)
    for q in range(31): ring(m, (0, .13 * q, 0), .046, .017, "iron", "xz"[q % 2], 8)
    m.save("chain")


def furniture():
    m = Mesh(240)
    m.block((0, .1, 0), (1.3, .2, 2.6), "slabB", .05, "y")
    for x in (-.5, .5): m.block((x, .55, 0), (.16, .72, 2.3), "wallA", .04)
    for z in (-1.07, 1.07): m.block((0, .55, z), (1.0, .72, .16), "wallA", .04)
    m.block((0, .3, 0), (.9, .1, 2.1), "cloth", .02)
    for x in (-.59, .59):
        for q in range(3): m.block((x, .55, -.72 + q * .72), (.05, .42, .5), "wallB", .02)
    m.save("tomb_open")
    m.block((0, 1.0, 0), (1.25, .2, 2.5), "slabA", .06); m.block((0, 1.14, -.75), (.6, .1, .5), "slabB", .04)
    m.block((0, 1.16, .2), (.5, .12, 1.2), "wallA", .05); m.block((0, 1.24, .05), (.1, .06, 1.1), "iron", .015); m.block((0, 1.24, -.25), (.4, .06, .1), "iron", .015)
    m.save("tomb")
    m = Mesh(242); m.block((0, .1, 0), (1.25, .2, 2.5), "slabA", .06); m.save("tomb_lid")
    m = Mesh(243)
    m.block((0, .15, 0), (1.9, .3, 1.3), "slabB", .05, "y"); m.block((0, .62, 0), (1.3, .7, .8), "wallA", .05); m.block((0, 1.03, 0), (1.7, .14, 1.1), "slabA", .05); m.block((0, 1.06, .02), (.5, .1, 1.14), "cloth", .02)
    m.save("altar")
    m = Mesh(244); r = m.rnd
    for q in range(16):
        a, d = r.uniform(0, 6.28), r.uniform(0, .55); skull(m, (math.sin(a) * d, max(0, .42 - d * .85), math.cos(a) * d), r.uniform(.11, .14), r.uniform(0, 360))
    for q in range(12):
        a = r.uniform(0, 6.28); x, z = r.uniform(-.6, .6), r.uniform(-.6, .6); m.rod((x, .04, z), (x + math.cos(a) * .4, .06 + r.uniform(0, .1), z + math.sin(a) * .4), .026, "bone", 6)
    m.save("bones")
    m = Mesh(245); r = m.rnd
    for q in range(14):
        a, d = r.uniform(0, 6.28), r.uniform(0, .9); s = r.uniform(.12, .42) * (1.2 - d * .6)
        m.block((math.sin(a) * d, s * .3, math.cos(a) * d), (s * 1.3, s * .8, s), r.choice(STONES), .035, rot=(r.uniform(-20, 20), r.uniform(0, 360), r.uniform(-15, 15)))
    m.save("rubble")
    m = Mesh(252); m.poly([(-.5, 0, .5), (.5, 0, .5), (.5, 0, -.5), (-.5, 0, -.5)], [(0, 1), (1, 1), (1, 0), (0, 0)]); m.save("sheet")   # water


def outside():
    """For the ending: hills, trees, graves and the roof of the tower."""
    m = Mesh(260); n, size = 28, 120
    def height(x, z): d = math.hypot(x, z); return max(0, d - 12) * .06 + math.sin(x * .13 + 1) * math.cos(z * .11) * min(3, d * .05)
    for a in range(n):
        for b in range(n):
            def q(i, j): x, z = (i / n - .5) * size, (j / n - .5) * size; return (x, height(x, z), z)
            u, v, w, h = m.window("grass", 1.5, 1.5)
            P, U = [q(a, b + 1), q(a + 1, b + 1), q(a + 1, b), q(a, b)], [(u, v + h), (u + w, v + h), (u + w, v), (u, v)]
            m.poly(P[:3], U[:3]); m.poly([P[0], P[2], P[3]], [U[0], U[2], U[3]])
    m.save("hills")
    m = Mesh(261); m.lathe((0, 0, 0), [(.13, 0), (.09, .9), (.07, 1.6)], "wood", 7, smooth=False)
    for y, s in ((1.0, 1.0), (1.7, .8), (2.35, .58)): m.lathe((0, y, 0), [(0, -.02), (s, 0), (s * .45, .55), (0, 1.0)], "grass", 8, smooth=False)
    m.save("tree")
    m = Mesh(262)
    m.block((0, .55, 0), (.8, 1.1, .2), "wallB", .07, "y"); m.lathe((0, 1.1, 0), [(0, -.1), (.4, -.1), (.4, .1), (0, .1)], "wallB", 14, axis="z")
    m.block((0, .95, .11), (.09, .5, .05), "wallA", .02); m.block((0, 1.02, .11), (.34, .09, .05), "wallA", .02)
    m.save("grave")
    m = Mesh(263)
    for a in range(4):
        s, c = (0, 1, 0, -1)[a], (1, 0, -1, 0)[a]
        R = lambda x, y, z: (x * c + z * s, y, -x * s + z * c)
        for k in range(9):
            w0, w1 = 10.6 * (1 - k / 9), 10.6 * (1 - (k + 1) / 9); u, v, w, h = m.window("wood", 1.8, 1.8)
            m.poly([R(-w0, k, w0), R(w0, k, w0), R(w1, k + 1, w1), R(-w1, k + 1, w1)][:4 if k < 8 else 3], [(u, v + h), (u + w, v + h), (u + w, v), (u, v)][:4 if k < 8 else 3])
    m.quad([(-10.6, 0, -10.6), (10.6, 0, -10.6), (10.6, 0, 10.6), (-10.6, 0, 10.6)], "wood")
    m.save("roof")
    m = Mesh(264)                   # the sky, seen from inside
    m.lathe((0, 0, 0), [(0, 1)] + [(math.sin(a * math.pi / 20), math.cos(a * math.pi / 20)) for a in range(1, 15)], "mortar", 24); m.save("dome")


def panes():
    """The picture in the glass of the bell tower: a candle in a halo."""
    s = 4; W, H = 340 * s, 500 * s
    img = Image.new("RGBA", (W, H), (18, 20, 24, 255)); d = ImageDraw.Draw(img); rnd = random.Random(4)
    colors = ["#2c5f8a", "#3b7f9a", "#24507a", "#4a6fa8", "#2f7f7a"]
    cx, cy = W / 2, H * .42
    for k_ring in range(9):         # rays of cut glass around the flame
        r0, r1 = k_ring * 72 * s, (k_ring + 1) * 72 * s; n = 6 + k_ring * 3
        for k in range(n):
            a0, a1 = 2 * math.pi * (k + .5 * (k_ring % 2)) / n, 2 * math.pi * (k + 1 + .5 * (k_ring % 2)) / n
            P = [(cx + math.sin(a) * r, cy + math.cos(a) * r) for r, a in ((r0, a0), (r1, a0), (r1, (a0 + a1) / 2), (r1, a1), (r0, a1), (r0, (a0 + a1) / 2))]
            c = hexrgb("#f7d27a" if k_ring == 0 else "#e8973c" if k_ring == 1 else "#b8452f" if k_ring == 2 else rnd.choice(colors))
            d.polygon(P, fill=c + (215,)); d.line(P + P[:1], fill=(12, 12, 14, 255), width=4 * s)
    d.rectangle((cx - 26 * s, cy + 40 * s, cx + 26 * s, H), fill=(240, 226, 190, 235), outline=(12, 12, 14, 255), width=5 * s)
    d.ellipse((cx - 24 * s, cy - 62 * s, cx + 24 * s, cy + 36 * s), fill=(255, 240, 180, 240), outline=(12, 12, 14, 255), width=4 * s)
    keep = Image.new("L", (W, H), 0); k = ImageDraw.Draw(keep); top = int(H * .8 / 2.5)      # rounded, as the frame
    k.rectangle((0, top, W, H), fill=255); k.ellipse((0, 0, W, top * 2), fill=255)
    out = Image.new("RGBA", (W, H), (0, 0, 0, 0)); out.paste(img, (0, 0), keep)
    out.resize((340, 500), Image.LANCZOS).save("assets/textures/panes.png")


if __name__ == "__main__":
    what = sys.argv[1:] or ["atlas", "models"]
    if "atlas" in what: atlas(); panes()
    if "models" in what: walls(); floors(); machines(); furniture(); outside()
