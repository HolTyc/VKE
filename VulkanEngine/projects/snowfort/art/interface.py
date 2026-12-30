"""Panels, symbols and the lettering of the title."""
from PIL import Image
from draw import *
from village import SNOW

NIGHT, EDGE = rgb('#332c5c'), rgb('#6f66a8')


def panel(w, h, r=16, fill=NIGHT, edge=EDGE, alpha=.9, line=3):
    c = Canvas(w, h, 3)
    c.soft(rrect(5, 8, w - 5, h - 2, r), (20, 15, 45), 2, .5)
    c.paint(c.mask(rrect(4, 4, w - 4, h - 6, r)), edge, 1)
    m = c.mask(rrect(4 + line, 4 + line, w - 4 - line, h - 6 - line, r - line))
    c.im.paste((0, 0, 0, 0), (0, 0), m)
    c.paint(m, fill, alpha)
    return c.done()


def edge_only(w, h, r=16):
    """White rim and a tab on the left, tinted with the player's color."""
    c = Canvas(w, h, 3)
    outer, inner = c.mask(rrect(4, 4, w - 4, h - 6, r)), c.mask(rrect(8, 8, w - 8, h - 10, r - 4))
    c.paint(ImageChops.subtract(outer, inner), (255, 255, 255))
    c.paint(ImageChops.multiply(inner, c.mask([(0, 0), (66, 0), (66, h), (0, h)])), (255, 255, 255), .5)
    return c.done()


def heart():
    c = Canvas(48, 44, 6)
    c.shape(smooth([(24, 38), (8, 23), (7, 11), (15, 6), (24, 13), (33, 6), (41, 11), (40, 23)], 8), (255, 255, 255), line=3, depth=4, shade=.35, light=0)
    return c.done()


def star():
    c = Canvas(48, 48, 6)
    pts = [(24 + math.sin(k * math.pi / 5) * (19 if k % 2 == 0 else 9.5), 25 - math.cos(k * math.pi / 5) * (19 if k % 2 == 0 else 9.5)) for k in range(10)]
    c.shape(pts, (255, 255, 255), line=3, depth=4, shade=.35, light=0)
    return c.done()


def key(label_w):
    c = Canvas(label_w, 40, 4)
    c.shape(rrect(4, 4, label_w - 4, 35, 8), rgb('#d5dcf6'), line=2.5, depth=4)
    return c.done()


def logo():
    """SNOW FORT in thick strokes with snow on top."""
    def arc(cx, cy, rx, ry, a0, a1):
        return ellipse(cx, cy, rx, ry, 0, a0, a1, 22)
    S = [arc(40, 34, 30, 26, -35, -270) + arc(40, 88, 30, 28, -90, 145)]
    N = [[(12, 116), (12, 8), (68, 116), (68, 8)]]
    O = [arc(44, 62, 36, 53, 0, 360)]
    Wl = [[(8, 8), (30, 116), (52, 40), (74, 116), (96, 8)]]
    Fl = [[(12, 116), (12, 8), (62, 8)], [(12, 60), (52, 60)]]
    R = [[(12, 116), (12, 8), (40, 8)] + arc(40, 35, 27, 27, -90, 90) + [(12, 62)], [(40, 62), (68, 116)]]
    T = [[(6, 8), (74, 8)], [(40, 8), (40, 116)]]
    word = [(S, 80), (N, 80), (O, 88), (Wl, 104), (None, 34), (Fl, 68), (O, 88), (R, 78), (T, 80)]
    sp = 24
    width = sum(w for _, w in word) + sp * (len(word) - 1) + 80
    c = Canvas(width, 220, 3)
    x = 40
    ws = 25
    cols = [rgb(h) for h in ('#e4483f', '#2f86e8', '#3fae5a', '#f5b52e')]
    glyphs = []
    k = 0
    for g, w in word:
        if g:
            dy = 48 + (6 if k % 2 else -4)
            glyphs.append(([[(px + x, py + dy) for px, py in line] for line in g], k))
            k += 1
        x += w + sp
    def lines(ls, col, w, dx=0, dy=0, a=1):
        for l in ls:
            c.stroke([(px + dx, py + dy) for px, py in l], col, w, a)
    for ls, k in glyphs:
        lines(ls, INK, ws + 16, 0, 7)
        lines(ls, INK, ws + 16)
    for ls, k in glyphs:
        col = rgb('#ffd98a') if k < 4 else rgb('#ffab4f')
        lines(ls, mix(col, INK, .4), ws, 0, 5)
        lines(ls, col, ws)
        lines(ls, mix(col, (255, 255, 255), .5), ws * .3, -4, -4, .7)
        # Snow lies where the letter has a top.
        m = Image.new('L', c.im.size, 0)
        from PIL import ImageDraw
        d = ImageDraw.Draw(m)
        for l in ls:
            p = [(px * 3, py * 3) for px, py in l]
            d.line(p, fill=255, width=int((ws + 5) * 3), joint='curve')
            for px, py in p:
                q = (ws + 5) * 1.5
                d.ellipse((px - q, py - q, px + q, py + q), fill=255)
        cap = ImageChops.subtract(m, ImageChops.offset(m, 0, 40))
        band = Image.new('L', c.im.size, 0)
        top = min(py for l in ls for px, py in l)
        ImageDraw.Draw(band).rectangle((0, 0, c.im.width, int((top + 22) * 3)), fill=255)
        cap = ImageChops.multiply(cap, band).filter(ImageFilter.GaussianBlur(5)).point(lambda v: 255 if v > 128 else 0).filter(ImageFilter.GaussianBlur(1.5))
        c.paint(ImageChops.offset(cap, 0, 8), mix(col, INK, .45), .8)
        c.paint(cap, SNOW)
        c.paint(ImageChops.subtract(cap, ImageChops.offset(cap, -6, -9)), rgb('#b4bfe8'), .8)
    return c.done()


def make(out):
    panel(300, 84).save(f'{out}/panel.png')
    edge_only(300, 84).save(f'{out}/panel_edge.png')
    panel(620, 440, 26).save(f'{out}/panel_big.png')
    panel(900, 150, 26, alpha=.82).save(f'{out}/banner.png')
    panel(76, 92, 14, fill=rgb('#f2f4ff'), edge=EDGE, alpha=1, line=4).save(f'{out}/digit.png')
    panel(150, 210, 18, fill=rgb('#4a4179'), alpha=.95).save(f'{out}/slot.png')
    panel(420, 58, 16, alpha=.8).save(f'{out}/bar.png')
    panel(1010, 58, 16, alpha=.8).save(f'{out}/bar_wide.png')
    c = Canvas(64, 28, 4)
    c.flat(rrect(2, 2, 62, 26, 11), NIGHT, .78)
    c.done().save(f'{out}/pill.png')
    c = Canvas(270, 34, 4)
    c.flat(rrect(2, 2, 268, 32, 14), NIGHT, .85)
    c.done().save(f'{out}/pill_wide.png')
    heart().save(f'{out}/heart.png')
    star().save(f'{out}/star.png')
    logo().save(f'{out}/logo.png')
