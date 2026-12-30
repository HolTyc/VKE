"""Small drawing kit: outlined, softly shaded shapes on a supersampled canvas."""
import math
from PIL import Image, ImageChops, ImageDraw, ImageFilter

SS = 4
INK = (42, 37, 71)
VIOLET = (92, 78, 150)


def rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def ellipse(cx, cy, rx, ry, rot=0, a0=0, a1=360, n=48):
    r = math.radians(rot)
    pts = []
    for i in range(n + 1):
        t = math.radians(a0 + (a1 - a0) * i / n)
        x, y = rx * math.cos(t), ry * math.sin(t)
        pts.append((cx + x * math.cos(r) - y * math.sin(r), cy + x * math.sin(r) + y * math.cos(r)))
    return pts


def capsule(p, q, r, r2=None):
    r2 = r if r2 is None else r2
    a = math.degrees(math.atan2(q[1] - p[1], q[0] - p[0]))
    return ellipse(p[0], p[1], r, r, 0, a + 90, a + 270, 14) + ellipse(q[0], q[1], r2, r2, 0, a - 90, a + 90, 14)


def rrect(x0, y0, x1, y1, r):
    r = min(r, (x1 - x0) / 2, (y1 - y0) / 2)
    return (ellipse(x1 - r, y0 + r, r, r, 0, -90, 0, 8) + ellipse(x1 - r, y1 - r, r, r, 0, 0, 90, 8)
            + ellipse(x0 + r, y1 - r, r, r, 0, 90, 180, 8) + ellipse(x0 + r, y0 + r, r, r, 0, 180, 270, 8))


def smooth(pts, n=8, closed=True):
    """Catmull-Rom curve through the points."""
    out, m = [], len(pts)
    for i in range(m if closed else m - 1):
        if closed:
            p = [pts[(i + k) % m] for k in (-1, 0, 1, 2)]
        else:
            p = [pts[max(0, min(m - 1, i + k))] for k in (-1, 0, 1, 2)]
        for j in range(n):
            t = j / n
            out.append(tuple(.5 * (2 * p[1][a] + (p[2][a] - p[0][a]) * t
                       + (2 * p[0][a] - 5 * p[1][a] + 4 * p[2][a] - p[3][a]) * t * t
                       + (3 * p[1][a] - p[0][a] - 3 * p[2][a] + p[3][a]) * t ** 3) for a in (0, 1)))
    if not closed:
        out.append(pts[-1])
    return out


class Canvas:
    def __init__(self, w, h, ss=SS):
        self.w, self.h, self.ss = w, h, ss
        self.im = Image.new('RGBA', (int(w * ss), int(h * ss)), (0, 0, 0, 0))

    def _pts(self, pts):
        return [(x * self.ss, y * self.ss) for x, y in pts]

    def mask(self, pts, grow=0):
        m = Image.new('L', self.im.size, 0)
        d = ImageDraw.Draw(m)
        p = self._pts(pts)
        d.polygon(p, fill=255)
        if grow:
            g = grow * self.ss
            d.line(p + [p[0], p[1]], fill=255, width=int(2 * g), joint='curve')
            for x, y in (p[0], p[-1]):
                d.ellipse((x - g, y - g, x + g, y + g), fill=255)
        return m

    def paint(self, mask, color, alpha=1.0):
        if alpha < 1:
            mask = mask.point(lambda v: int(v * alpha))
        layer = Image.new('RGBA', self.im.size, tuple(color[:3]) + (255,))
        layer.putalpha(mask)
        self.im.alpha_composite(layer)

    def shape(self, pts, color, line=3, ink=INK, shade=.32, light=.28, depth=5, clip=None, alpha=1.0):
        """A filled shape with an outline, violet shade at the lower right and light at the upper left."""
        if line:
            self.paint(self.mask(pts, line), ink, alpha)
        m = self.mask(pts)
        if clip is not None:
            m = ImageChops.multiply(m, clip)
        self.paint(m, color, alpha)
        k = int(depth * self.ss)
        if shade and k:
            self.paint(ImageChops.subtract(m, ImageChops.offset(m, -k, -k)), mix(color, VIOLET, .75), shade * 1.5 * alpha)
        if light and k:
            k = max(1, int(k * .6))
            self.paint(ImageChops.subtract(m, ImageChops.offset(m, k, k)), mix(color, (255, 250, 240), .8), light * 1.4 * alpha)
        return m

    def flat(self, pts, color, alpha=1.0, clip=None):
        m = self.mask(pts)
        if clip is not None:
            m = ImageChops.multiply(m, clip)
        self.paint(m, color, alpha)
        return m

    def stroke(self, pts, color, width, alpha=1.0):
        m = Image.new('L', self.im.size, 0)
        d = ImageDraw.Draw(m)
        p = self._pts(pts)
        w = width * self.ss
        d.line(p, fill=255, width=int(w), joint='curve')
        for x, y in p:
            d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)
        self.paint(m, color, alpha)

    def soft(self, pts, color, blur, alpha=1.0):
        m = self.mask(pts).filter(ImageFilter.GaussianBlur(blur * self.ss))
        self.paint(m, color, alpha)

    def done(self):
        # Shrink with multiplied alpha, so that no dark fringe appears.
        return self.im.convert('RGBa').resize((self.w, self.h), Image.LANCZOS).convert('RGBA')
