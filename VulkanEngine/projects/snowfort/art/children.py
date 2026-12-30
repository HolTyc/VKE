"""The four children: assets/children.png (18 x 16 frames) and their portraits."""
import math
from PIL import Image
from draw import *

COLORS = [rgb('#e4483f'), rgb('#2f86e8'), rgb('#3fae5a'), rgb('#f5b52e')]
CREAM, SKIN, BLUSH = rgb('#fdf3e2'), rgb('#f7cfae'), rgb('#ef9a86')
BOOT, SNOW, HAIR = rgb('#6b4a4e'), rgb('#f4f7ff'), [rgb('#7a4a36'), rgb('#4a3a4a'), rgb('#c9793f'), rgb('#5a3b34')]
F = 160
CX, GROUND = 80, 147


def hat(c, who, hx, hy, d, tilt=0):
    col = COLORS[who]
    dark = mix(col, INK, .28)
    s = 1 if d != 'side' else 1
    if who == 0:    # bobble hat
        c.shape(ellipse(hx, hy - 37, 9.5, 9), CREAM)
        dome = ellipse(hx, hy - 6, 31, 27, 0, 180, 360) + [(hx + 31, hy - 4), (hx - 31, hy - 4)]
        m = c.shape(dome, col)
        for k in (-16, 0, 16):
            c.stroke([(hx + k * .55, hy - 31), (hx + k, hy - 10)], dark, 2.2, .55)
        c.shape(rrect(hx - 33, hy - 13, hx + 33, hy - 2, 5.5), CREAM, depth=3)
        for k in range(-26, 30, 9):
            c.stroke([(hx + k, hy - 10), (hx + k, hy - 5)], mix(CREAM, VIOLET, .35), 1.6, .7)
    elif who == 1:  # ear flaps
        c.shape(ellipse(hx, hy - 5, 32, 29, 0, 180, 360) + [(hx + 32, hy - 2), (hx - 32, hy - 2)], col)
        fur = rgb('#e9e2f2')
        flaps = [(-1, -31), (1, 31)] if d != 'side' else [(1, -3)]
        for sgn, fx in flaps:
            c.shape(smooth([(hx + fx - 8, hy - 8), (hx + fx + 8, hy - 8), (hx + fx + 9, hy + 14), (hx + fx, hy + 23), (hx + fx - 9, hy + 14)]), fur, depth=4)
        c.shape(rrect(hx - 35, hy - 17, hx + 35, hy - 1, 8), fur, depth=4)
        if d == 'down':
            c.shape(ellipse(hx, hy - 18, 5.5, 5.5), rgb('#ffd98a'), line=2, depth=2)
    elif who == 2:  # long pointed hat
        side = -1 if d == 'side' else 1
        c.shape(smooth([(hx - 30, hy - 8), (hx - 24, hy - 28), (hx - 4, hy - 43), (hx + side * 20, hy - 46),
                        (hx + side * 38, hy - 30), (hx + side * 32, hy - 27), (hx + 18, hy - 29) if side > 0 else (hx + 8, hy - 34), (hx + 30, hy - 8)]), col)
        c.shape(ellipse(hx + side * 38, hy - 24, 7.5, 7.5), CREAM, depth=3)
        c.shape(rrect(hx - 33, hy - 14, hx + 33, hy - 3, 5.5), mix(col, CREAM, .75), depth=3)
    else:           # wide brim
        hy -= 8
        c.shape(ellipse(hx, hy - 6, 44, 11), dark, depth=3)
        c.shape(smooth([(hx - 27, hy - 8), (hx - 25, hy - 29), (hx - 10, hy - 37), (hx + 10, hy - 37), (hx + 25, hy - 29), (hx + 27, hy - 8), (hx, hy - 3)]), col)
        c.flat(smooth([(hx - 27, hy - 9), (hx - 27, hy - 16), (hx, hy - 11), (hx + 27, hy - 16), (hx + 27, hy - 9), (hx, hy - 3)]), rgb('#7a4a56'))


def face(c, hx, hy, d, eyes):
    if d == 'up':
        return
    xs = (-11, 11) if d == 'down' else (17,)
    for x in xs:
        if eyes == 'open':
            c.flat(ellipse(hx + x, hy + 5, 3.7, 4.8), INK)
            c.flat(ellipse(hx + x - 1.1, hy + 3.2, 1.4, 1.5), (255, 255, 255))
        elif eyes == 'aim':
            c.flat(ellipse(hx + x, hy + 6, 3.6, 3.6), INK)
            s = 1 if x > 0 else -1
            c.stroke([(hx + x - 5 * s, hy + 1.5), (hx + x + 5 * s, hy - 1.5)] if d == 'down' else [(hx + x - 5, hy - 2), (hx + x + 4, hy + 1)], INK, 2.4)
        elif eyes == 'happy':
            c.stroke(ellipse(hx + x, hy + 7, 4.4, 4.4, 0, 200, 340, 8), INK, 2.6)
        else:  # hurt
            s = 1 if x > 0 else -1
            c.stroke([(hx + x + 4 * s, hy + 2), (hx + x - 3 * s, hy + 5), (hx + x + 4 * s, hy + 8)], INK, 2.4)
    for x in ((-19, 19) if d == 'down' else (11,)):
        c.flat(ellipse(hx + x, hy + 13, 5, 3.2), BLUSH, .75)
    mx = hx if d == 'down' else hx + 20
    if eyes == 'happy':
        c.flat(ellipse(mx, hy + 12, 6, 7, 0, 0, 180), rgb('#a8443f'))
    elif eyes == 'hurt':
        c.stroke(ellipse(mx, hy + 18, 4.5, 3.5, 0, 200, 340, 8), INK, 2)
    elif eyes == 'aim':
        c.stroke([(mx - 3, hy + 15), (mx + 3, hy + 14.4)], INK, 2)
    else:
        c.stroke(ellipse(mx, hy + 11.5, 4.5, 4, 0, 20, 160, 8), INK, 2)


def child(who, d, feet, hands, drop=0, lean=0, eyes='open', ball=None, jump=0, heap=0, splat=False, c=None):
    """feet, hands: two (dx, dy) each. `ball` is the hand that holds one. The far one comes first."""
    c = c or Canvas(F, F)
    col = COLORS[who]
    sleeve = mix(col, INK, .16)
    g = GROUND - jump
    by = g - 32 + drop            # middle of the body
    hx, hy = CX + lean + (3 if d == 'side' else 0), g - 81 + drop * 1.5
    shoulders = ((-19, -12), (19, -12)) if d != 'side' else ((3, -11), (-2, -10))
    half = 23 if d != 'side' else 19

    def arm(i):
        sx, sy = CX + lean * .5 + shoulders[i][0], by + shoulders[i][1]
        x, y = CX + lean * .5 + hands[i][0], by + hands[i][1]
        c.shape(capsule((sx, sy), (x, y), 7.5, 7), sleeve, depth=3)
        c.shape(ellipse(x, y, 8, 8), CREAM, depth=3)
        if ball == i:
            c.shape(ellipse(x + (3 if d == 'side' else 0), y - 10, 11, 11), SNOW, depth=4)

    def leg(i):
        x = CX + feet[i][0]
        y = g - 6 - feet[i][1]
        c.shape(capsule((CX + feet[i][0] * .7, by + 14), (x, y - 5), 7), rgb('#4b4577'), depth=2)
        c.shape(ellipse(x + (4 if d == 'side' else 0), y, 11 if d == 'side' else 9.5, 7), BOOT, depth=3)

    def torso():
        w = half
        pts = smooth([(CX + lean * .6 - w * .72, by - 19), (CX + lean * .6 + w * .72, by - 19), (CX + w, by + 6),
                      (CX + w + 2, by + 16), (CX, by + 19), (CX - w - 2, by + 16), (CX - w, by + 6)])
        c.shape(pts, col)
        hem = smooth([(CX - w - 3, by + 11), (CX, by + 14.5), (CX + w + 3, by + 11), (CX + w + 3, by + 18), (CX, by + 21), (CX - w - 3, by + 18)])
        c.shape(hem, CREAM, depth=2, line=2.4)
        if d == 'down':
            for k in (-4, 5):
                c.flat(ellipse(CX + lean * .3, by + k, 2.6, 2.6), CREAM)

    def head():
        c.shape(rrect(CX + lean * .8 - 20, by - 25, CX + lean * .8 + 20, by - 12, 6), CREAM, depth=3)
        if d == 'down':
            c.shape(rrect(CX + lean * .8 + 7, by - 18, CX + lean * .8 + 17, by + 2, 4), CREAM, depth=2, line=2.4)
        if d == 'side':
            c.shape(smooth([(CX - 14, by - 20), (CX - 25, by - 13), (CX - 27, by - 1), (CX - 18, by - 2), (CX - 13, by - 12)]), CREAM, depth=2, line=2.4)
        if d == 'up':
            c.shape(ellipse(hx, hy, 31, 27), HAIR[who])
        else:
            if d == 'side':
                c.shape(ellipse(hx + 30, hy + 7, 5, 4.4), SKIN, depth=2)
            m = c.shape(ellipse(hx, hy, 31, 27), SKIN, depth=5)
            if d == 'side':
                c.flat(ellipse(hx - 22, hy + 2, 20, 26), HAIR[who], 1, m)
            else:
                c.flat(ellipse(hx - 30, hy - 2, 9, 18), HAIR[who], 1, m)
                c.flat(ellipse(hx + 30, hy - 2, 9, 18), HAIR[who], 1, m)
        face(c, hx, hy, d, eyes)
        hat(c, who, hx, hy, d)

    c.soft(ellipse(CX, GROUND - 1, 27, 9), (50, 40, 100), 2.5, .42)
    if d == 'up':
        for i in (0, 1):
            leg(i)
        front = [i for i in (0, 1) if hands[i][1] > -14]
        for i in front:
            arm(i)
        torso()
        head()
        for i in (0, 1):
            if i not in front:
                arm(i)
    elif d == 'side':
        arm(0)
        leg(0)
        leg(1)
        torso()
        head()
        arm(1)
    else:
        for i in (0, 1):
            leg(i)
        torso()
        raised = [i for i in (0, 1) if hands[i][1] < -40]
        for i in raised:
            arm(i)
        head()
        for i in (0, 1):
            if i not in raised:
                arm(i)
    if heap:
        x = CX + {'down': 0, 'up': 0, 'side': 34}[d]
        y = GROUND + (0 if d == 'down' else -2 if d == 'side' else -14)
        if d != 'up':
            c.shape(smooth([(x - 9 - heap, y + 3), (x - 6, y - heap * .8), (x + 5, y - heap), (x + 10 + heap, y + 3)]), SNOW, depth=4, line=2.4)
    if splat:
        for x, y, r in ((-12, 4, 9), (2, 9, 7), (-20, -6, 5), (14, -4, 4), (-8, 22, 8), (6, 28, 5)):
            c.flat(ellipse(hx + x, hy + y, r, r * .85), SNOW)
    return c


def frames(who):
    rows = []
    for d in ('down', 'up', 'side'):
        side, up = d == 'side', d == 'up'
        out = []
        rest = ((14, 9), (-8, 10)) if side else ((-27, 8), (27, 8))
        stand = ((6, 1), (-6, 0)) if side else ((-11, 0), (11, 0))
        for k in (0, 1):
            out.append(child(who, d, stand, [(x, y + k * 1.5) for x, y in rest], drop=k * 1.6))
        for k in range(6):
            a = 2 * math.pi * k / 6
            s, bob = math.sin(a), abs(math.cos(a)) * 3
            if side:
                feet = ((21 * s, max(0, math.cos(a)) * 12), (-21 * s, max(0, -math.cos(a)) * 12))
                hands = ((3 - 17 * s, 5 - abs(s) * 4), (-2 + 17 * s, 5 - abs(s) * 4))
            else:
                feet = ((-11, max(0, s) * 14), (11, max(0, -s) * 14))
                hands = ((-27, 5 + 8 * s), (27, 5 - 8 * s))
            out.append(child(who, d, feet, hands, lean=(5 if side else s * 2), jump=bob))
        for k in (0, 1):
            j = k * 2
            if side:
                out.append(child(who, d, ((13, 0), (-13, 0)), ((26, -6), (-33, -30 + j)), lean=-7, drop=2 + k, eyes='aim', ball=1))
            else:
                out.append(child(who, d, ((-14, 0), (14, 0)), ((-24, -8 if not up else -6), (36, -40 + j)), lean=4, drop=2 + k, eyes='aim', ball=1))
        for k in range(3):
            if side:
                hand = ((8, -62), (38, -28), (28, 2))[k]
                out.append(child(who, d, ((15, 0), (-15, 3)), ((-14, 4), hand), lean=(2, 11, 8)[k], drop=2, eyes='aim'))
            else:
                hand = ((26, -60), (17, -14 if not up else -48), (8, 8 if not up else -30))[k]
                out.append(child(who, d, ((-14, 2), (13, 0)), ((-30, 2), hand), lean=(2, -4, -4)[k], drop=(0, 5, 4)[k], eyes='aim'))
        for k in range(4):
            a = (0, 1, 0, -1)[k]
            if side:
                out.append(child(who, d, ((9, 0), (-13, 0)), ((30 + a * 4, 15 - (k == 1) * 6), (24 - a * 5, 16 - (k == 3) * 6)), lean=12, drop=11 + abs(a), heap=8 + 3 * k))
            else:
                out.append(child(who, d, ((-15, 0), (15, 0)), ((-12 + a * 4, 15 - (k == 1) * 6), (12 + a * 4, 15 - (k == 3) * 6)), drop=11 + abs(a), heap=8 + 3 * k))
        out.append(child(who, d, stand, ((-20, -14), (22, -16)) if side else ((-36, -16), (36, -16)), lean=-9 if side else -4, eyes='hurt', splat=not up))
        rows.append([c.done() for c in out])
    extra = [frozen(who)]
    for k in (0, 1):
        extra.append(child(who, 'down', ((-11, 0), (11, 0)) if not k else ((-15, 3), (15, 3)), ((-30, -44), (30, -44)) if not k else ((-35, -50), (35, -50)),
                           eyes='happy', jump=0 if not k else 9, drop=2 if not k else 0).done())
    rows.append(extra)
    return rows


def frozen(who):
    c = child(who, 'down', ((-9, 0), (9, 0)), ((-13, 0), (13, 0)), eyes='hurt')
    ice, deep = rgb('#bfeaff'), rgb('#7cc4ee')
    block = smooth([(38, 40), (62, 22), (100, 24), (122, 42), (127, 92), (124, 146), (80, 152), (36, 146), (33, 92)], 5)
    m = c.mask(block)
    ring = ImageChops.subtract(c.mask(block, 3), m)
    c.paint(m, deep, .26)
    c.paint(ImageChops.subtract(m, ImageChops.offset(m, -36, -28)), rgb('#4f86d6'), .3)
    c.paint(ring, INK)
    c.paint(ImageChops.subtract(m, ImageChops.offset(m, 14, 14)), (255, 255, 255), .85)
    for a, b, w in (((48, 70), (66, 48), 6), ((50, 86), (60, 74), 4), ((104, 126), (116, 112), 5)):
        c.stroke([a, b], (255, 255, 255), w, .8)
    c.stroke([(112, 60), (103, 74), (109, 84), (101, 97)], ice, 2.4, .9)
    c.shape(smooth([(30, 46), (40, 28), (62, 13), (100, 15), (120, 30), (130, 46), (120, 52), (112, 44), (100, 52), (84, 43), (66, 53), (52, 43), (42, 54)], 6), SNOW, depth=5)
    c.shape(smooth([(24, 151), (34, 139), (54, 143), (80, 139), (106, 144), (126, 138), (137, 151), (80, 156)], 6), SNOW, depth=3, line=2)
    return c.done()


def make(out):
    sheet = Image.new('RGBA', (18 * F, 16 * F))
    for who in range(4):
        for r, row in enumerate(frames(who)):
            for k, im in enumerate(row):
                sheet.paste(im, (k * F, (who * 4 + r) * F))
        face_only = sheet.crop((0, who * 4 * F, F, who * 4 * F + F)).crop((26, 14, 134, 122))
        face_only = face_only.resize((96, 96), Image.LANCZOS)
        face_only.paste((0, 0, 0, 0), (0, 94, 96, 96))  # textures repeat
        face_only.save(f'{out}/portrait{who}.png')
    sheet.save(f'{out}/children.png')
    return sheet
