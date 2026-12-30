"""The square, everything that stands in it, and small effects."""
import math
import random
from PIL import Image, ImageFilter
from draw import *

W, H, U = 2560, 1440, 96
SNOW, WARM, LAMP = rgb('#eef2ff'), rgb('#ffd98a'), rgb('#ffab4f')
WOOD, DARKWOOD = rgb('#9a6248'), rgb('#463a5e')
SOFT = rgb('#3a3360')


def px(x, y):
    return (x + W / U / 2) * U, (7.5 - y) * U


def noise(w, h, cell, r):
    """Smooth random grey values."""
    sw, sh = w // cell + 3, h // cell + 3
    small = Image.new('L', (sw, sh))
    small.putdata([r.randrange(256) for _ in range(sw * sh)])
    return small.resize((sw * cell, sh * cell), Image.BICUBIC).crop((cell, cell, w + cell, h + cell))


def radial(w, h, curve):
    """Grey values curve(distance): 0 in the middle, 1 at the nearest edge."""
    g = Image.radial_gradient('L').resize((max(1, int(w)), max(1, int(h))), Image.BICUBIC)
    return g.point([max(0, min(255, int(255 * curve(i / 180)))) for i in range(256)])


def window(c, x, y, w, h, cross=True, arch=False):
    pts = rrect(x, y, x + w, y + h, 5) if not arch else ellipse(x + w / 2, y + w / 2, w / 2, w / 2, 0, 180, 360, 16) + [(x + w, y + h), (x, y + h)]
    c.soft([(x - 9, y - 9), (x + w + 9, y - 9), (x + w + 9, y + h + 9), (x - 9, y + h + 9)], LAMP, 9, .55)
    m = c.shape(pts, WARM, line=5, ink=mix(WOOD, INK, .45), shade=.25, light=.35, depth=6)
    c.soft(ellipse(x + w * .5, y + h * .75, w * .4, h * .35), rgb('#fff3c4'), 5, .8)
    c.flat([(x, y), (x + w * .34, y), (x + w * .12, y + h * .8), (x, y + h)], rgb('#e8845a'), .5, m)
    c.flat([(x + w, y), (x + w * .66, y), (x + w * .88, y + h * .8), (x + w, y + h)], rgb('#e8845a'), .5, m)
    if cross:
        c.stroke([(x + w / 2, y + 2), (x + w / 2, y + h)], mix(WOOD, INK, .45), 3.5)
        c.stroke([(x, y + h * .48), (x + w, y + h * .48)], mix(WOOD, INK, .45), 3.5)
    c.shape(smooth([(x - 9, y + h + 6), (x - 4, y + h - 2), (x + w * .3, y + h - 5), (x + w * .7, y + h - 3), (x + w + 4, y + h - 2), (x + w + 9, y + h + 6), (x + w / 2, y + h + 9)]), SNOW, line=2, ink=SOFT, depth=3)


def house(w, wall, roof, seed, door=True, timber=False, sign=None):
    """A front 185 pixels high under a tall snowy roof. The base is at the lower edge."""
    r = random.Random(seed)
    hh = 440
    c = Canvas(w + 60, hh, 2)
    x0, x1, base, eave = 30, w + 30, hh - 14, hh - 190
    c.shape([(x0, eave), (x1, eave), (x1, base), (x0, base)], wall, line=3, ink=SOFT, shade=.3, light=.1, depth=16)
    for k in range(int(w / 14)):    # brush marks on the plaster
        x, y = r.uniform(x0 + 10, x1 - 30), r.uniform(eave + 30, base - 14)
        c.stroke([(x, y), (x + r.uniform(8, 20), y)], mix(wall, r.choice([INK, (255, 240, 230)]), .3), 3, .35)
    if timber:
        for x in (x0 + 7, x1 - 7, x0 + w * .5):
            c.stroke([(x, eave), (x, base)], mix(WOOD, INK, .5), 10)
        c.stroke([(x0 + 4, eave + 92), (x1 - 4, eave + 92)], mix(WOOD, INK, .5), 9)
    c.shape(rrect(x0 - 4, base - 20, x1 + 4, base + 2, 4), rgb('#6d6593'), line=2, ink=SOFT, depth=4)
    n = max(2, int(w // 125))
    step = w / n
    di = r.randrange(n) if door else -1
    for i in range(n):
        mx = x0 + step * (i + .5)
        if i == di:
            c.shape(ellipse(mx, base - 82, 30, 30, 0, 180, 360, 16) + [(mx + 30, base - 2), (mx - 30, base - 2)], mix(WOOD, rgb('#a34b45'), .35), line=5, ink=mix(WOOD, INK, .55), depth=7)
            c.stroke([(mx - 10, base - 104), (mx - 10, base - 6)], mix(WOOD, INK, .4), 2, .6)
            c.stroke([(mx + 10, base - 104), (mx + 10, base - 6)], mix(WOOD, INK, .4), 2, .6)
            c.flat(ellipse(mx + 19, base - 48, 4, 4), WARM)
            c.shape(ellipse(mx, base - 74, 14, 14), rgb('#3f7d5a'), line=2, ink=SOFT, depth=3)
            c.flat(ellipse(mx, base - 74, 6.5, 6.5), mix(WOOD, INK, .25))
            c.shape(smooth([(mx - 44, base + 4), (mx - 34, base - 6), (mx, base - 8), (mx + 34, base - 6), (mx + 44, base + 4), (mx, base + 8)]), SNOW, line=0, depth=3)
        else:
            window(c, mx - 27, eave + 58, 54, 66)
    # Roof
    top = 60 + r.randrange(0, 40)
    inset = 46
    roofp = [(x0 - 24, eave + 26), (x0 + inset, top), (x1 - inset, top), (x1 + 24, eave + 26)]
    c.shape(roofp, roof, line=3, ink=SOFT, depth=8)
    m = c.mask(roofp)
    for row in range(1, 9):
        y = top + (eave + 26 - top) * row / 9
        for x in range(int(x0 - 24 + (row % 2) * 16), int(x1 + 24), 32):
            c.flat(ellipse(x, y - 4, 16, 14, 0, 0, 180, 10), mix(roof, INK, .28), .55, m)
            c.flat(ellipse(x, y - 8, 15, 13, 0, 0, 180, 10), roof, .9, m)
    sn = [(x0 + inset - 20, top + 30), (x0 + inset - 4, top - 14), (x1 - inset + 4, top - 14), (x1 - inset + 20, top + 30)]
    k = int(w // 50)
    low = []
    for i in range(k + 1):
        t = i / k
        low.append((x1 - 6 - t * (w - 12), top + (96 if i % 2 else 56) + r.uniform(-12, 34)))
    c.shape(smooth([(x0 - 2, top + 82), sn[1], sn[2], (x1 + 2, top + 82)] + low[1:-1], 6), SNOW, line=2, ink=SOFT, depth=9, shade=.36)
    # Snow and icicles along the eaves
    for i in range(int(w // 26)):
        x = x0 - 10 + i * 26 + r.uniform(0, 14)
        c.shape([(x - 4, eave + 30), (x + 4, eave + 30), (x, eave + 40 + r.uniform(3, 18))], rgb('#cfe6ff'), line=1.2, ink=SOFT, depth=2)
    edge = [(x0 - 32, eave + 34), (x0 - 28, eave + 14)]
    for i in range(1, k + 1):
        edge.append((x0 - 24 + (w + 48) * i / (k + 1), eave + 14 + r.uniform(-9, 4)))
    edge += [(x1 + 28, eave + 14), (x1 + 32, eave + 34), ((x0 + x1) / 2, eave + 37)]
    c.shape(smooth(edge, 6), SNOW, line=2, ink=SOFT, depth=5)
    # Chimney
    chx = x0 + inset + r.uniform(20, max(30, w - 2 * inset - 70))
    c.shape(rrect(chx, top - 46, chx + 40, top + 8, 3), rgb('#8a5a62'), line=3, ink=SOFT, depth=6)
    c.shape(rrect(chx - 6, top - 58, chx + 46, top - 40, 8), SNOW, line=2, ink=SOFT, depth=3)
    if sign:
        mx = x0 + w * .5
        c.shape(rrect(mx - 34, eave + 34, mx + 34, eave + 56, 6), WOOD, line=3, ink=SOFT, depth=3)
        if sign == 'bread':
            c.flat(ellipse(mx, eave + 45, 20, 7), WARM)
            for d in (-9, 0, 9):
                c.stroke([(mx + d - 2, eave + 41), (mx + d + 2, eave + 48)], WOOD, 2)
    return c.done()


def fir(w=190, h=270, seed=1, line=2.4):
    r = random.Random(seed)
    c = Canvas(w, h, 3)
    cx, base = w / 2, h - 16
    c.soft(ellipse(cx + 6, base - 2, w * .36, 14), (46, 38, 100), 5, .5)
    c.shape(rrect(cx - 11, base - 40, cx + 11, base, 4), rgb('#6b4a4e'), line=line, depth=4)
    col = rgb('#3c6470')
    for i in range(4):
        y1 = base - 24 - i * (h * .172)
        half = w * (.42 - i * .078)
        y0 = y1 - h * .33
        n = 5 - (i > 1)
        pts = [(cx, y0)]
        for k in range(n + 1):
            t = k / n
            pts.append((cx + half - 2 * half * t, y1 - (0 if k in (0, n) else 0) + (9 if k % 2 else -3)))
        c.shape(smooth(pts, 5), mix(col, INK, .12 * (3 - i) / 3), line=line, depth=7)
        if i == 3:
            low = [(cx + half * .62 - half * 1.24 * k / 4, y0 + h * (.17 if k % 2 else .11) + r.uniform(0, 9)) for k in range(5)]
            c.shape(smooth([(cx, y0 - 5)] + low, 5), SNOW, line=0, depth=5, shade=.4)
        else:
            for s in (-1, 1):   # snow on the tips of the branches
                x, y = cx + s * half * .66, y1 - 9
                q = half * .4
                c.shape(smooth([(x - q, y + 4), (x - q * .5, y - 9 - (4 if s > 0 else 0)), (x + q * .4, y - 10 + (4 if s > 0 else 0)), (x + q * .9, y + 5), (x + q * .3, y + 7), (x - q * .4, y + 5)]), SNOW, line=0, depth=4, shade=.4)
    return c.done()


def lamp():
    c = Canvas(110, 300, 3)
    cx = 55
    c.soft(ellipse(cx + 4, 284, 30, 9), (46, 38, 100), 3, .5)
    c.soft(ellipse(cx, 66, 34, 38), LAMP, 9, .6)
    c.shape(capsule((cx, 100), (cx, 270), 5), DARKWOOD, depth=3)
    c.shape(rrect(cx - 14, 262, cx + 14, 282, 5), DARKWOOD, depth=3)
    c.shape([(cx - 20, 48), (cx + 20, 48), (cx + 14, 98), (cx - 14, 98)], WARM, line=4, depth=4)
    c.soft(ellipse(cx, 76, 10, 16), (255, 250, 225), 3, .95)
    c.stroke([(cx, 48), (cx, 98)], DARKWOOD, 2.4)
    c.shape(rrect(cx - 18, 94, cx + 18, 104, 4), DARKWOOD, depth=3)
    c.shape(smooth([(cx - 27, 50), (cx - 21, 34), (cx, 24), (cx + 21, 34), (cx + 27, 50), (cx, 54)]), SNOW, depth=4)
    c.shape(smooth([(cx - 24, 284), (cx - 12, 274), (cx + 12, 274), (cx + 24, 284), (cx, 289)]), SNOW, line=2, depth=3)
    return c.done()


def fountain():
    c = Canvas(330, 330, 3)
    cx = 165
    c.soft(ellipse(cx + 6, 256, 146, 60), (46, 38, 100), 8, .5)
    stone = rgb('#8b86b5')
    c.shape(ellipse(cx, 246, 140, 62), mix(stone, INK, .18), depth=9)
    c.shape(ellipse(cx, 222, 140, 62), stone, depth=0)
    for k in range(9):
        a = math.radians(12 + k * 19.5)
        x, y = cx + 139 * math.cos(a), 232 + 60 * math.sin(a)
        c.stroke([(x, y - 6), (x, y + 14)], mix(stone, INK, .5), 2.2, .7)
    m = c.shape(ellipse(cx, 220, 116, 47), rgb('#9fd6f4'), depth=8, light=0)
    for pts in ([(80, 214), (120, 224), (138, 214)], [(208, 238), (236, 226), (262, 228)], [(120, 224), (132, 246)], [(236, 226), (228, 208)]):
        c.stroke(pts, (255, 255, 255), 2.4, .75)
    c.soft(ellipse(cx - 46, 204, 42, 10), (255, 255, 255), 5, .6)
    c.shape(rrect(cx - 19, 120, cx + 19, 220, 8), stone, depth=6)
    c.shape(ellipse(cx, 126, 62, 24), mix(stone, INK, .15), depth=6)
    c.shape(ellipse(cx, 116, 62, 22), rgb('#b9e4fa'), depth=5)
    for x, l in ((-54, 34), (-40, 50), (-26, 30), (26, 38), (41, 56), (55, 30)):   # frozen water
        c.shape([(cx + x - 7, 124), (cx + x + 7, 124), (cx + x + 1, 126 + l)], rgb('#cdeeff'), line=2, depth=4)
    c.shape(smooth([(cx - 17, 116), (cx - 13, 78), (cx - 5, 52), (cx, 40), (cx + 6, 54), (cx + 13, 80), (cx + 18, 116), (cx, 122)]), rgb('#cdeeff'), depth=6)
    c.shape(smooth([(cx - 66, 112), (cx - 48, 98), (cx - 24, 104), (cx - 14, 112), (cx - 34, 120)]), SNOW, line=2, depth=3)
    c.shape(smooth([(cx + 18, 112), (cx + 34, 100), (cx + 58, 102), (cx + 66, 114), (cx + 40, 121)]), SNOW, line=2, depth=3)
    rim = ellipse(cx, 222, 141, 63, 0, 186, 262, 14) + ellipse(cx, 219, 112, 45, 0, 262, 186, 14)
    c.shape(rim, SNOW, line=2, depth=3)
    rim = ellipse(cx, 222, 141, 63, 0, 285, 352, 14) + ellipse(cx, 219, 113, 45, 0, 352, 285, 14)
    c.shape(rim, SNOW, line=2, depth=3)
    rim = ellipse(cx, 222, 141, 64, 0, 40, 132, 14) + ellipse(cx, 220, 114, 46, 0, 132, 40, 14)
    c.shape(rim, SNOW, line=2, depth=3)
    return c.done()


def snowman():
    c = Canvas(150, 200, 3)
    cx = 75
    c.soft(ellipse(cx + 5, 182, 50, 13), (46, 38, 100), 4, .5)
    c.stroke([(cx - 30, 112), (cx - 58, 88), (cx - 66, 92)], DARKWOOD, 5)
    c.stroke([(cx - 54, 91), (cx - 56, 76)], DARKWOOD, 4)
    c.stroke([(cx + 30, 112), (cx + 58, 98), (cx + 64, 86)], DARKWOOD, 5)
    c.shape(ellipse(cx, 146, 46, 40), SNOW, depth=9, shade=.4)
    c.shape(ellipse(cx, 102, 34, 30), SNOW, depth=7, shade=.4)
    c.shape(ellipse(cx, 62, 27, 25), SNOW, depth=6, shade=.4)
    c.shape(rrect(cx - 26, 78, cx + 26, 90, 6), rgb('#8a6aa8'), line=2.4, depth=3)
    c.shape(rrect(cx + 8, 82, cx + 20, 112, 4), rgb('#8a6aa8'), line=2.4, depth=3)
    for x in (-10, 10):
        c.flat(ellipse(cx + x, 57, 3.4, 3.8), INK)
    c.shape([(cx - 3, 62), (cx - 3, 69), (cx - 24, 69)], rgb('#ee9a5a'), line=2, depth=2)
    for y in (104, 134, 150):
        c.flat(ellipse(cx + 2, y, 3.4, 3.4), INK)
    c.shape(rrect(cx - 30, 36, cx + 30, 44, 4), rgb('#5a4d78'), line=2.4, depth=3)
    c.shape(rrect(cx - 19, 10, cx + 19, 40, 5), rgb('#5a4d78'), line=2.4, depth=5)
    c.shape(smooth([(cx - 21, 14), (cx - 12, 4), (cx + 12, 4), (cx + 21, 14), (cx, 18)]), SNOW, line=2, depth=3)
    return c.done()


def crates():
    c = Canvas(210, 180, 3)
    c.soft(ellipse(108, 156, 94, 18), (46, 38, 100), 5, .5)

    def crate(x, y, w, h):
        c.shape(rrect(x, y, x + w, y + h, 4), WOOD, depth=7)
        for k in (.33, .66):
            c.stroke([(x + 5, y + h * k), (x + w - 5, y + h * k)], mix(WOOD, INK, .45), 2.4)
        c.shape(rrect(x + 2, y, x + 13, y + h, 3), mix(WOOD, WARM, .22), line=2, depth=3)
        c.shape(rrect(x + w - 13, y, x + w - 2, y + h, 3), mix(WOOD, WARM, .22), line=2, depth=3)
        c.shape(smooth([(x - 5, y + 5), (x, y - 10), (x + w * .3, y - 15), (x + w * .7, y - 12), (x + w, y - 10), (x + w + 5, y + 5), (x + w * .75, y + 9), (x + w * .5, y + 4), (x + w * .25, y + 10)]), SNOW, line=2.4, depth=4)
    crate(18, 84, 84, 74)
    crate(110, 92, 80, 66)
    crate(60, 24, 78, 66)
    return c.done()


def sled():
    c = Canvas(210, 130, 3)
    c.soft(ellipse(106, 110, 88, 14), (46, 38, 100), 4, .5)
    for y in (106, 88):
        c.stroke(smooth([(24, y), (150, y), (182, y - 8), (194, y - 30), (184, y - 42)], closed=False), INK, 10)
        c.stroke(smooth([(24, y), (150, y), (182, y - 8), (194, y - 30), (184, y - 42)], closed=False), rgb('#b98a5a'), 5)
    for x in (48, 132):
        c.shape(rrect(x - 4, 62, x + 4, 100, 2), WOOD, line=2, depth=2)
    for k in range(3):
        c.shape(rrect(22, 44 + k * 13, 164, 55 + k * 13, 4), mix(WOOD, WARM, .25), line=2.4, depth=3)
    c.shape(smooth([(20, 50), (34, 36), (72, 32), (108, 40), (98, 54), (64, 60), (38, 62)]), SNOW, line=2, depth=4)
    return c.done()


def ground():
    r = random.Random(7)
    n = Image.blend(Image.blend(noise(W, H, 220, r), noise(W, H, 90, r), .4), noise(W, H, 34, r), .18)
    t = n.point([max(0, min(255, int((i - 70) * 1.9))) for i in range(256)])
    im = Image.composite(Image.new('RGB', (W, H), rgb('#b0bae4')), Image.new('RGB', (W, H), rgb('#9ea9d8')), t)
    # Drifts: soft slopes, lit from the upper left.
    b = n.filter(ImageFilter.GaussianBlur(26))
    slope = ImageChops.subtract(b, ImageChops.offset(b, 16, 16), 2.2, 128).filter(ImageFilter.GaussianBlur(4))
    slope.paste(128, (0, 0, 24, H))
    slope.paste(128, (0, 0, W, 24))
    im = ImageChops.add(im, Image.merge('RGB', (slope, slope, slope)), 1, -128)
    # The square is trodden: a ring around the fountain.
    c = Canvas(W // 4, H // 4, 1)
    fx, fy = px(0, -1.2)
    ring = ImageChops.subtract(c.mask(ellipse(fx / 4, fy / 4, 130, 88)), c.mask(ellipse(fx / 4, fy / 4, 62, 40)))
    ring = ring.filter(ImageFilter.GaussianBlur(14)).point(lambda v: int(v * .34)).resize((W, H), Image.BICUBIC)
    im.paste(rgb('#8f9acb'), (0, 0), ring)
    dark = radial(W * 1.25, H * 1.35, lambda d: .5 * max(0, d - .45)).crop((int(W * .125), int(H * .13), int(W * .125) + W, int(H * .13) + H))
    im.paste(rgb('#565c9c'), (0, 0), dark)
    im = im.convert('RGBA')
    c = Canvas(W, H, 1.5)
    # Cobbles that show through where many feet passed
    for _ in range(15):
        a = r.uniform(0, 6.28)
        cx, cy = fx + math.cos(a) * r.uniform(300, 520), fy + math.sin(a) * r.uniform(190, 330)
        for k in range(r.randrange(4, 9)):
            x, y = cx + r.uniform(-60, 60), cy + r.uniform(-30, 30)
            q = r.uniform(9, 15)
            c.flat(ellipse(x, y + 2.5, q + 2, q * .62 + 2, n=14), rgb('#7480ba'), .5)
            c.flat(ellipse(x, y, q, q * .62, n=14), rgb('#8d97c9'), .8)
    # Little drifts: a light back above a violet shade
    for _ in range(95):
        x, y = r.uniform(0, W), r.uniform(H * .29, H)
        w, h = r.uniform(26, 74), r.uniform(6, 13)
        c.flat(smooth([(x - w, y + 4), (x - w * .4, y - h * .4), (x + w * .3, y - h * .2), (x + w, y + 5), (x + w * .2, y + h * .9), (x - w * .5, y + h * .7)]), rgb('#8590c8'), .5)
        c.flat(smooth([(x - w, y + 2), (x - w * .45, y - h), (x + w * .25, y - h * .8), (x + w, y + 3), (x + w * .2, y + 1), (x - w * .5, y + 1)]), rgb('#ccd4f4'), .75)
    for _ in range(150):
        x, y, q = r.uniform(0, W), r.uniform(H * .29, H), r.uniform(2, 4.5)
        c.flat([(x - q, y), (x, y - q * 1.3), (x + q, y), (x, y + q * 1.3)], (255, 255, 255), .7)
    im.alpha_composite(c.done())
    return im.convert('RGB')


def footprints(im, r):
    c = Canvas(W, H, 1)
    for _ in range(34):
        x, y = px(r.uniform(-11, 11), r.uniform(-6, 2.6))
        a = r.uniform(0, 6.28)
        for k in range(r.randrange(5, 14)):
            a += r.uniform(-.25, .25)
            x += math.cos(a) * 26
            y += math.sin(a) * 20
            s = 7 if k % 2 else -7
            c.flat(ellipse(x - math.sin(a) * s, y + math.cos(a) * s, 7, 4, math.degrees(a), n=10), rgb('#6c78b4'), .34)
    im.alpha_composite(c.im)


HOUSES = [(330, '#a47f9b', '#6a5a8f', 3, False, None), (400, '#c99a8a', '#574f86', 8, True, 'bread'), (350, '#8f8bbd', '#7a5277', 5, False, None),
          (420, '#c7a58e', '#5a5488', 12, True, None), (360, '#9a7fa8', '#74568a', 21, False, None), (380, '#b98f93', '#5b5290', 4, True, None)]


def background():
    im = ground()
    r = random.Random(5)
    base_y = px(0, 3.75)[1]
    pools = []
    x = -26
    placed = []
    for w, wall, roof, seed, timber, sign in HOUSES:
        h = house(w, rgb(wall), rgb(roof), seed, timber=timber, sign=sign)
        placed.append((h, int(x)))
        n = max(2, int(w // 125))
        for i in range(n):
            pools.append((x + 30 + w / n * (i + .5), base_y + 56, 100, 84, .6))
        x += w + 58
    for lx, ly in LAMPS:
        X, Y = px(lx, ly)
        pools.append((X, Y + 4, 230, 145, .8))
    glow = Image.new('L', (W, H), 0)
    for X, Y, rx, ry, s in pools:
        spot = radial(rx * 5, ry * 5, lambda d: s * max(0, math.exp(-(d * 2.5) ** 2 * .9) - .004))
        layer = Image.new('L', (W, H), 0)
        layer.paste(spot, (int(X - rx * 2.5), int(Y - ry * 2.5)))
        glow = ImageChops.add(glow, layer)
    lit = Image.blend(im, Image.new('RGB', (W, H), rgb('#ffc98a')), .74)
    im = Image.composite(lit, im, glow.point(lambda v: min(v, 215))).convert('RGBA')
    footprints(im, r)
    # Sky glow behind the roofs, then firs, then houses.
    im.paste(rgb('#3a3468') + (255,), (0, 0, W, int(base_y) - 40))
    for k in range(13):
        t = fir(200, 330, 40 + k, 2)
        im.alpha_composite(Image.blend(t, Image.composite(Image.new('RGBA', t.size, rgb('#3a3468') + (255,)), Image.new('RGBA', t.size), t.getchannel('A')), .45), (min(W - 200, max(0, k * 205 - 60)), 0))
    for h, x in placed:
        X = max(0, x)
        im.alpha_composite(h.crop((X - x, 0, min(h.width, W - x), h.height)), (X, int(base_y) - h.height + 14))
    # String lights from house to house
    c = Canvas(W, 560, 2)
    for k in range(7):
        xa, xb = -40 + k * 390, -40 + (k + 1) * 390
        pts = [(xa + (xb - xa) * i / 24, 208 + 58 * (1 - (2 * i / 24 - 1) ** 2)) for i in range(25)]
        c.stroke(pts, SOFT, 2.4)
        for i in range(2, 24, 3):
            bx, by = pts[i]
            c.soft(ellipse(bx, by + 8, 11, 11), LAMP, 5, .8)
            c.shape(ellipse(bx, by + 8, 5.4, 7), WARM, line=1.6, ink=SOFT, depth=2)
    im.alpha_composite(c.done(), (0, 0))
    # Snow banks in front of the walls
    c = Canvas(W, 120, 2)
    pts = [(-40, 130), (-40, 60)]
    xk = -10
    while xk < W + 60:
        pts.append((xk, 50 + r.uniform(-9, 14)))
        xk += r.uniform(50, 110)
    pts += [(W + 60, 60), (W + 60, 84)]
    while xk > -40:
        pts.append((xk, 78 + r.uniform(-4, 12)))
        xk -= r.uniform(70, 130)
    c.shape(pts and smooth(pts[1:], 6), rgb('#cdd5f3'), line=0, depth=7, light=.4, shade=.35)
    im.alpha_composite(c.done(), (0, int(base_y) - 52))
    return im.convert('RGB')


def edge(foreground=True):
    """The lower fence with firs, drawn over the players."""
    c = Canvas(W, 260, 2)
    y = 150
    for x in range(-10, W + 40, 46):
        c.shape([(x, y - 46), (x + 13, y - 62), (x + 26, y - 46), (x + 26, y + 40), (x, y + 40)], rgb('#6f5470'), line=3, ink=SOFT, depth=5)
        c.shape(smooth([(x - 4, y - 44), (x + 4, y - 60), (x + 13, y - 69), (x + 22, y - 60), (x + 30, y - 44), (x + 13, y - 49)]), SNOW, line=2, ink=SOFT, depth=3)
    c.shape(rrect(-30, y - 26, W + 30, y - 12, 4), rgb('#846480'), line=2.4, ink=SOFT, depth=3)
    r = random.Random(9)
    pts = [(-60, 300), (-60, y + 20)]
    x = -20
    while x < W + 80:
        pts.append((x, y + 16 + r.uniform(-12, 14)))
        x += r.uniform(60, 130)
    pts += [(W + 90, 300)]
    c.shape(smooth(pts, 6), rgb('#b4bde4'), line=0, depth=8, shade=.4)
    im = c.done()
    alpha = im.getchannel('A')
    fade = Image.linear_gradient('L').resize((W, 260)).point(lambda v: int(v * .4))
    im.paste(rgb('#3a3468') + (255,), (0, 0), fade)
    alpha.paste(0, (0, 256, W, 260))  # textures repeat: an opaque last row would show above the first
    im.putalpha(alpha)
    return im


def tinted(color, alpha):
    im = Image.new('RGBA', alpha.size, rgb(color) + (255,))
    im.putalpha(alpha)
    return im


def glow():
    return tinted('#ffbf6b', radial(256, 256, lambda d: max(0, 1 - d * 1.42) ** 1.8))


def vignette():
    g = radial(860, 480, lambda d: .8 * max(0, d - .42) ** 1.5 * 1.7)
    return tinted('#241d48', g.crop((110, 60, 750, 420)))


def wall(tall, stage, seed=3):
    """A low wall of snow bricks. stage 0 is whole, 2 is about to fall."""
    r = random.Random(seed + stage)
    w, h = (100, 200) if tall else (190, 130)
    c = Canvas(w, h, 3)
    cx = w / 2
    snow, brick = rgb('#f3f6ff'), rgb('#dbe3fa')
    lines = rgb('#8e9ace')
    half = 32 if tall else 82
    y1 = h - 14
    front = 50 if tall else 52
    top = (h - 172) if tall else 30
    drop = (0, 7, 20)[stage]
    c.soft(ellipse(cx + 5, y1 - 4, half + 12, 14), (46, 38, 100), 4, .5)
    roof_low = y1 - front + drop
    nick = [0, 5, 13][stage]
    # Front face
    body = [(cx - half, roof_low - 6), (cx + half, roof_low - 6), (cx + half + 2, y1 - 4), (cx + half - 6, y1), (cx - half + 6, y1), (cx - half - 2, y1 - 4)]
    m = c.shape(body, brick, depth=7, shade=.42)
    rows = 3
    for i in range(1, rows):
        y = roof_low + (y1 - roof_low) * i / rows
        c.paint(ImageChops.multiply(m, c.mask(rrect(cx - half, y - 1.4, cx + half, y + 1.4, 1))), lines)
    for i in range(rows):
        ya, yb = roof_low + (y1 - roof_low) * i / rows, roof_low + (y1 - roof_low) * (i + 1) / rows
        for x in range(int(cx - half + (18 if i % 2 else 36)), int(cx + half - 6), 37):
            c.stroke([(x, ya), (x, yb)], lines, 2.6)
    # Top
    if tall:
        pts = [(cx - half - 4, roof_low + 3), (cx - half - 5, top + 12 + drop), (cx - half + 8, top + drop * .6), (cx + half - 8, top + drop), (cx + half + 5, top + 12 + drop), (cx + half + 4, roof_low + 3), (cx + 8, roof_low + 9), (cx - 12, roof_low + 5)]
    else:
        pts = [(cx - half - 6, roof_low + 3), (cx - half - 4, top + 6 + drop), (cx - half * .5, top + drop * .7 + nick), (cx, top - 3 + drop), (cx + half * .5, top + drop + nick * 1.3), (cx + half + 4, top + 6 + drop), (cx + half + 6, roof_low + 3), (cx + half * .4, roof_low + 9), (cx - half * .3, roof_low + 5)]
    m = c.shape(smooth(pts, 7), snow, depth=6, shade=.34)
    if tall:    # the joints of the blocks from above
        for k in range(1, 4):
            y = top + drop + 6 + k * 29
            c.paint(ImageChops.multiply(m, c.mask(smooth([(cx - half, y), (cx, y + 3), (cx + half, y), (cx + half, y + 2.6), (cx, y + 5.6), (cx - half, y + 2.6)]))), rgb('#b9c4ea'))
    if stage:
        for _ in range(3 * stage):
            x, y = r.uniform(cx - half + 12, cx + half - 14), r.uniform(roof_low + 2, y1 - 20)
            c.stroke([(x, y - 14), (x + r.uniform(-8, 8), y - 4), (x + r.uniform(-9, 9), y + 6), (x + r.uniform(-12, 12), y + 15)], rgb('#5c68a8'), 3)
        for _ in range(4 * stage):
            x = r.uniform(cx - half - 6, cx + half + 6)
            c.shape(ellipse(x, y1 - r.uniform(-3, 6), r.uniform(5, 10), r.uniform(4, 7)), snow, line=2, depth=2)
        if stage == 2:
            x = cx + half * .35
            yy = roof_low - 4 if not tall else top + 50
            c.shape(smooth([(x - 20, yy - 10), (x, yy - 16), (x + 19, yy - 8), (x + 13, yy + 10), (x - 12, yy + 12)]), rgb('#a5b0dd'), line=2.4, depth=4)
    return c.done()


def ball():
    c = Canvas(56, 56, 6)
    c.shape(ellipse(28, 28, 20, 20), rgb('#f7f9ff'), line=3.4, depth=7, shade=.42)
    c.flat(ellipse(21, 20, 5, 3.6, -35), (255, 255, 255))
    for x, y in ((33, 24), (27, 34), (36, 33)):
        c.flat(ellipse(x, y, 2.2, 1.7), rgb('#b5c0e8'))
    return c.done()


def splat():
    sheet = Image.new('RGBA', (6 * 160, 160))
    r = random.Random(4)
    bits = [(r.uniform(0, 6.28), r.uniform(.6, 1.1), r.uniform(5, 14)) for _ in range(13)]
    for k in range(6):
        t = (k + 1) / 6
        c = Canvas(160, 160, 3)
        reach = 62 * (1 - (1 - t) ** 2)
        for a, d, s in bits:
            x, y = 80 + math.cos(a) * reach * d, 84 + math.sin(a) * reach * d * .72 - 16 * math.sin(t * 3.14)
            q = s * (1.15 - t * .85) * (1.35 if k < 2 else 1)
            c.shape(ellipse(x, y, q, q * .9), rgb('#f4f7ff'), line=2.2 if k < 3 else 0, depth=3, alpha=1 - max(0, t - .5) * 1.7)
        if k < 3:
            q = (26, 32, 25)[k]
            c.shape(smooth([(80 + math.cos(j * math.pi / 7) * q * (1.15 if j % 2 else .72), 82 + math.sin(j * math.pi / 7) * q * (1.0 if j % 2 else .62)) for j in range(14)], 4), (255, 255, 255), line=2.6, depth=3, alpha=(1, .95, .6)[k])
        sheet.paste(c.done(), (k * 160, 0))
    return sheet


def ring():
    c = Canvas(180, 110, 4)
    m = ImageChops.subtract(c.mask(ellipse(90, 55, 80, 44)), c.mask(ellipse(90, 55, 68, 35)))
    c.paint(ImageChops.subtract(c.mask(ellipse(90, 55, 84, 48)), c.mask(ellipse(90, 55, 64, 31))), INK, .55)
    c.paint(m, (255, 255, 255))
    c.flat(ellipse(90, 55, 66, 33), (255, 255, 255), .22)
    return c.done()


def target():
    c = Canvas(128, 88, 4)
    for col, w, a in ((INK, 9, .6), ((255, 255, 255), 5, 1)):
        for k in range(8):
            c.stroke(ellipse(64, 44, 48, 30, 0, k * 45 + 6, k * 45 + 32, 6), col, w, a)
        c.stroke([(56, 44), (72, 44)], col, w, a)
        c.stroke([(64, 38), (64, 50)], col, w, a)
    return c.done()


def arrow():
    c = Canvas(64, 56, 6)
    c.shape(smooth([(8, 10), (32, 15), (56, 10), (34, 48), (30, 48)], 5), (255, 255, 255), line=4, depth=4, shade=.12, light=0)
    return c.done()


def shadow():
    c = Canvas(64, 40, 4)
    c.soft(ellipse(32, 20, 19, 10), (40, 32, 90), 2.5, .62)
    return c.done()


LAMPS = [(-8.3, 1.9), (8.3, 1.9), (-8.6, -4.6), (8.6, -4.6)]


def make(out):
    background().save(f'{out}/square.png')
    edge().save(f'{out}/fence.png')
    glow().save(f'{out}/glow.png')
    vignette().save(f'{out}/vignette.png')
    fir().save(f'{out}/fir.png')
    lamp().save(f'{out}/lamp.png')
    fountain().save(f'{out}/fountain.png')
    snowman().save(f'{out}/snowman.png')
    crates().save(f'{out}/crates.png')
    sled().save(f'{out}/sled.png')
    for name, tall in (('wall_flat', False), ('wall_tall', True)):
        ims = [wall(tall, s) for s in range(3)]
        sh = Image.new('RGBA', (ims[0].width * 3, ims[0].height))
        for k, i in enumerate(ims):
            sh.paste(i, (k * i.width, 0))
        sh.save(f'{out}/{name}.png')
    ball().save(f'{out}/snowball.png')
    splat().save(f'{out}/splat.png')
    ring().save(f'{out}/ring.png')
    target().save(f'{out}/target.png')
    arrow().save(f'{out}/arrow.png')
    shadow().save(f'{out}/shadow.png')
