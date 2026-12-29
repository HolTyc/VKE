"""Writes scenes/main.scene, the wall textures and the sounds.

    python3 art/build_level.py        (needs Pillow)
"""
import json, math, os, random, struct, wave
from PIL import Image, ImageDraw
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
random.seed(11)
count = [0x5000]
E = []
V = lambda a: [round(float(x), 5) for x in a]
def ent(name, pos=(0, 0, 0), rot=(0, 0, 0), scale=(1, 1, 1), parent=None, **c):
    count[0] += 1
    e = {"id": "%016x" % count[0], "name": name, "transform": {"position": V(pos), "rotation": V(rot), "scale": V(scale)}}
    if parent: e["parent"] = parent["id"]
    e.update(c); E.append(e); return e
ref = lambda e: {"entity": e["id"]}
script = lambda t, **p: [{"type": t, "props": p}]
MINT, PINK, AMBER = (.36, .95, .76), (1.0, .37, .66), (.95, .62, .16)
def model(path, shader="toy", color=(1, 1, 1), spec=.35, shin=42, vis=None):
    r = {"mesh": path if ":" in path else "model:assets/%s.glb" % path, "material": {"albedo": V(color) + [1.0], "shininess": float(shin), "specular": float(spec), "shader": shader}}
    if vis: r["visibility"] = vis
    return r
glow = lambda path, color=MINT, k=1.0, vis=None: model(path, "glow", color, k, 1, vis)
def block(kind, x0, x1, y0, y1, z0, z1):
    x0, x1, y0, y1, z0, z1 = *sorted((x0, x1)), *sorted((y0, y1)), *sorted((z0, z1))
    pos, size = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2), (x1 - x0, y1 - y0, z1 - z0)
    if kind == "slime": return ent("Slime", pos, scale=size, meshRenderer=model("primitive:cube", "slime", (.55, .12, .62)), collider={"shape": "box", "trigger": True}, scripts=script("Slime"))
    light = kind == "light"
    m = model("primitive:cube", "tiled", (.80, .77, .70) if light else {"dark": (.44, .48, .70), "floor": (.30, .32, .46), "top": (.24, .26, .42)}[kind], .12, 20)
    m["material"].update(texture="assets/panel.png" if light else "assets/wall.png", uvScale=.5)
    e = ent("Portal Wall" if light else "Wall", pos, scale=size, meshRenderer=m, collider={"shape": "box", "friction": .6})
    if light: e["scripts"] = script("PortalSurface")
    return e
def trigger(name, x, y, z, sx, sy, sz, **c): return ent(name, (x, y + sy / 2, z), scale=(sx, sy, sz), collider={"shape": "box", "trigger": True}, **c)
def hint(x0, x1, y, z0, z1, text, withGun="", **p): trigger("Hint", (x0 + x1) / 2, y, (z0 + z1) / 2, x1 - x0, 3, abs(z1 - z0), scripts=script("Hint", text=text, withGun=withGun, **p))
def checkpoint(x, y, z, sx, sz): ent("Checkpoint", (x, y + .95, z), scale=(sx, 1.8, sz), collider={"shape": "box", "trigger": True})

# --- lights: two suns, one per portal, one on stage, three that move about
ent("Key Light", rot=(-56, 32, 0), light={"type": "directional", "color": [1.0, .95, .88], "intensity": .62})
ent("Fill Light", rot=(-28, 212, 0), light={"type": "directional", "color": [.70, .78, 1.0], "intensity": .30})
stage_light = ent("Stage Light", (0, 3.6, -82), light={"type": "point", "color": [1.0, .8, .9], "intensity": .4, "range": 8.0})

# --- the robot
EYE = .9
player = ent("Player", (0, EYE, 3)); camera = ent("Camera", (0, EYE, 3), camera={"fov": 72.0, "near": .04, "far": 300.0, "primary": True})
robot = ent("Robot", (0, -EYE, 0), parent=player, scripts=script("Robot", rig="assets/robot/rig.glb"))
at = {"body": (0, .36), "belly": (0, .36), "key": (0, .52, .17), "head": (0, .69), "mouth": (0, .69), "eyes": (0, .88, -.19), "antenna": (0, 1.05, .02), "tip": (0, 1.15, .02), "arm.L": (-.215, .61), "arm.R": (.215, .61), "hand.L": (-.235, .46), "hand.R": (.235, .46), "leg.L": (-.095, .34), "leg.R": (.095, .34), "foot.L": (-.095, .16), "foot.R": (.095, .16)}
for n, p in at.items():
    f = "robot/" + n.replace(".", "_").lower()
    ent(n, (*p, *([0] * (3 - len(p)))), parent=robot, meshRenderer=glow(f, vis="portalViews") if n in ("belly", "mouth", "eyes", "tip") else model(f, vis="portalViews"))
def gun(name, parent, vis, pos=(0, 0, 0), scale=1):
    g = ent(name, pos, scale=(scale,) * 3, parent=parent)
    ent("Gun Body", parent=g, meshRenderer=model("gun/gun", vis=vis)); ent("Gun Light", parent=g, meshRenderer=glow("gun/gun_glow", vis=vis))
    s = ent("Strip", (0, 0, -.08), parent=g, meshRenderer=model("gun/moebius", "moebius", MINT, 0, 0, vis)); return g, s
hand, hand_strip = gun("gun", robot, "portalViews")
view, strip = gun("Gun View", camera, "mainView", (.17, -.10, -.33))
def shadow(owner, r): ent("Shadow", parent=owner, scale=(.6, 1, .6), meshRenderer=model("primitive:plane", "shadow", spec=.7), scripts=script("BlobShadow", radius=r, reach=5.0))
player.update(collider={"shape": "box", "size": [.5, 1.1, .5], "offset": [0.0, -.35, 0.0], "friction": 0.0}, rigidBody={"mass": 4.0, "keepUpright": True}, scripts=script("Player", camera=ref(camera), gunView=ref(view)))
shadow(player, .30)

# --- portals
def portal(name, color):
    e = ent(name, (0, -60, 0)); ent("Glow", (0, 0, .6), parent=e, light={"type": "point", "color": V(color), "intensity": 0.0, "range": 4.0}); return e
mint, pink = portal("Mint Portal", MINT), portal("Pink Portal", PINK)
for a, b, c in ((mint, pink, (.10, .95, .62)), (pink, mint, (1.0, .18, .50))): a["portal"] = {"target": ref(b), "size": [1.3, 1.9], "color": V(c), "open": 0.0}
shots = [ent(n, (0, -60, 0), scale=(0, 0, 0), meshRenderer=glow("primitive:sphere", c, 1.3)) for n, c in (("Mint Shot", MINT), ("Pink Shot", PINK))]
view["scripts"] = script("Looper", player=ref(player), mint=ref(mint), pink=ref(pink), mintShot=ref(shots[0]), pinkShot=ref(shots[1]), shotSpeed=70.0, strip=ref(strip), handStrip=ref(hand_strip))

lamps = ent("Lamps", scripts=script("LampPool", intensity=1.05, range=13.0, player=ref(player)))
for i in range(3): ent("Moving Light", (0, 5, -3 * i), parent=lamps, light={"type": "point", "color": [1.0, .90, .76], "intensity": 0.0, "range": 12.0})
def lamp(x, y, z):  # y = ceiling
    ent("Lamp", (x, y - 1.1, z), parent=lamps); ent("Lamp Body", (x, y - .06, z), meshRenderer=model("props/lamp")); ent("Lamp Glow", (x, y - .06, z), meshRenderer=glow("props/lamp_glow", (1.0, .88, .70), 1.15))
def pipe(x, y, z, n=1, rot=(0, 0, 0), d=(0, 2, 0)):
    for i in range(n): ent("Pipe", (x + d[0] * i, y + d[1] * i, z + d[2] * i), rot, meshRenderer=model("props/pipe"))

# --- 1: find your feet
block("floor", -5, 5, -4, 0, 5, -6); block("slime", -5, 5, -4, -2.4, -6, -16); block("floor", -5, 5, -4, 1.6, -16, -19.5); block("slime", -5, 5, -4, -1.2, -19.5, -28.5); block("floor", -5, 5, -4, 1.6, -28.5, -33)
for a, b in ((-6, -5), (5, 6)): block("dark", a, b, -4, 8, 6, -33)
block("dark", -5, 5, -4, 8, 5, 6); block("top", -6, 6, 8, 9, 6, -33)
def step(x, y, z): ent("Step", (x, y, z), meshRenderer=model("props/step"), collider={"shape": "box", "size": [1.6, .5, 1.6], "offset": [0.0, -.25, 0.0], "friction": .6})
step(0, .4, -7.9); step(1.7, .95, -10.7); step(-.4, 1.5, -13.4)
p = ent("Platform", (0, 1.6, -20.8), collider={"shape": "box", "size": [2.0, .2, 2.0], "offset": [0.0, -.1, 0.0], "friction": .8}, rigidBody={"kinematic": True}, scripts=script("Platform", travel=V((0, 0, -6.4)), seconds=3.2, wait=1.0))
ent("Platform Body", parent=p, meshRenderer=model("props/platform")); ent("Platform Light", parent=p, meshRenderer=glow("props/platform_glow"))
for z in (1, -8, -17.5, -30.5): lamp(0, 8, z)
pipe(-4.75, 0, -3, 4); pipe(4.75, -4, -18, 6); pipe(4.75, -4, -18.5, 6); pipe(-4.75, -4, -29, 6)
hint(-5, 5, 0, 5, -6, "WASD to move, Space to jump, Shift to stroll|V switches between your eyes and an outside view")
hint(-5, 5, 1.6, -16, -19.5, "Wait for the platform")
checkpoint(0, 0, 3, 3, 2); checkpoint(0, 1.6, -17.8, 6, 2.5); checkpoint(0, 1.6, -36, 2, 2)

# --- 2: over there is over here
Y = 1.6
def doorway(z, light, y1):
    for a, b in ((-6, -1.2), (1.2, 6)): block("light" if light else "dark", a, b, Y, y1, z, z + 1)
    block("dark", -1.2, 1.2, Y + 2.8, y1, z, z + 1)
    ent("Door Frame", (0, Y, z + .5), meshRenderer=model("props/door_frame"))
doorway(-34, True, 7.6)
block("floor", -6, 6, -4, Y, -33, -41); block("slime", -6, 6, -4, -1.6, -41, -47); block("floor", -6, 6, -4, Y, -47, -55)
for a, b in ((-7, -6), (6, 7)): block("light", a, b, Y, 7.6, -34, -41); block("dark", a, b, -4, 7.6, -41, -47); block("light", a, b, Y, 7.6, -47, -54)
block("top", -7, 7, 7.6, 8.6, -33, -55); doorway(-55, True, 7.6)
for z in (-37.5, -44, -50.5): lamp(0, 7.6, z)
pipe(-5.75, -4, -41.5, 6); pipe(5.75, -4, -46.5, 6)
stand = ent("Gun Stand", (0, Y, -37.6)); ent("Stand Foot", parent=stand, scale=(.42, 1.3, .42), meshRenderer=model("props/pad_base")); ent("Stand Pole", (0, .05, 0), parent=stand, scale=(.5, .30, .5), meshRenderer=model("props/pipe"))
holder = ent("Holder", (0, 1.02, 0), parent=stand); show, show_strip = gun("Display", holder, None, scale=1.5)
trigger("Gun Pickup", 0, Y, -37.6, 1.3, 2, 1.3, scripts=script("GunPickup", display=ref(show), strip=ref(show_strip)))
def cell(x, y, z):
    c = ent("Power Cell", (x, y + .36, z), (0, 150, 0), collider={"shape": "box", "size": [.7, .7, .7], "friction": .7}, rigidBody={"mass": 1.0}, scripts=script("PowerCell"))
    ent("Cell Body", parent=c, meshRenderer=model("props/cell")); ent("Cell Light", parent=c, meshRenderer=glow("props/cell_glow", AMBER, .5)); shadow(c, .5)
cell(3.6, Y, -37.4)
def leaf(name, z, turn):
    d = ent(name, (0, Y, z), collider={"shape": "box", "size": [1.0, 2.6, .22], "offset": [0.5 if not turn else -.5, 1.3, 0.0]}, rigidBody={"kinematic": True})
    ent("Door Body", rot=(0, turn, 0), parent=d, meshRenderer=model("props/door_leaf")); ent("Door Light", rot=(0, turn, 0), parent=d, meshRenderer=glow("props/door_glow", PINK, .8)); return d
left, right = leaf("Left Door", -54.5, 180), leaf("Right Door", -54.5, 0)
ent("Pad Base", (3.5, Y, -50.5), meshRenderer=model("props/pad_base"), collider={"shape": "box", "size": [1.1, .07, 1.1], "offset": [0.0, .035, 0.0]})
plate = ent("Pad Plate", (3.5, Y + .07, -50.5), meshRenderer=model("props/pad_plate")); ent("Pad Light", parent=plate, meshRenderer=glow("props/pad_glow", PINK, .8))
trigger("Pad", 3.5, Y + .12, -50.5, .95, .7, .95, scripts=script("Pad", leftDoor=ref(left), rightDoor=ref(right), plate=ref(plate), slide=.98, seconds=.7))
hint(-6, 6, Y, -34, -41, "Take the Looper from its stand", "Left and right mouse button shoot two portals onto light walls|E picks up the power cell")
hint(-6, 6, Y, -47, -54, "", "The pad needs something heavy")

# --- 3: a long way down is a long way across
block("floor", -1.2, 1.2, Y - 1, Y, -55, -59); block("dark", -2.2, -1.2, Y - 1, Y + 2.8, -55, -58); block("dark", 1.2, 2.2, Y - 1, Y + 2.8, -55, -58); block("top", -2.2, 2.2, Y + 2.8, Y + 3.8, -55, -58)
checkpoint(0, Y, -57, 2, 1.5)
for a, b in ((-6, -1.2), (1.2, 6)): block("dark", a, b, Y, 5.6, -58, -59)
block("dark", -1.2, 1.2, Y + 2.8, 5.6, -58, -59); block("light", -6, 6, 5.6, 10.6, -58, -59); ent("Door Frame", (0, Y, -58.5), meshRenderer=model("props/door_frame"))
block("floor", -6, 6, -12, Y, -59, -63); block("light", -6, 6, -11.4, -10.4, -63, -71); block("slime", -6, 6, -11.4, -10.2, -71, -73); block("floor", -6, 6, -12, .6, -73, -89)
for a, b in ((-7, -6), (6, 7)): block("dark", a, b, -12, 11.6, -59, -89)
block("top", -7, 7, 11.6, 12.6, -58, -89); block("dark", -6, 6, .6, 11.6, -89, -90)
for x, y, z in ((0, 11.6, -61), (0, 11.6, -68), (0, 11.6, -77), (-3.5, 11.6, -85)): lamp(x, y, z)
pipe(-5.75, -10, -64, 10); pipe(5.75, -10, -66, 10); pipe(5.75, -10, -66.5, 10); pipe(-5.7, .6, -88.6, 5); pipe(5.7, .6, -88.6, 5)
checkpoint(0, Y, -60.6, 8, 2); hint(-6, 6, Y, -59, -63, "Too far to jump. Unless you arrive with a lot of speed:|one portal far below, one high up behind you")
ent("Stage Floor", (0, .345, -82), meshRenderer=model("props/stage")); edge = ent("Stage Edge", (0, .372, -82), meshRenderer=glow("props/stage_glow"))
ball = ent("Mirror Ball", (0, 4.4, -82), meshRenderer=model("props/disco", spec=2.2, shin=160)); ent("Ball Pole", (0, 4.8, -82), scale=(.25, 3.4, .25), meshRenderer=model("props/pipe"))
trigger("Stage", 0, .6, -82, 2.6, 2, 2.6, scripts=script("Stage", ball=ref(ball), edge=ref(edge), light=ref(stage_light)), audio={"clip": "assets/sound/dance.wav", "volume": .5, "loop": True, "playOnStart": False})
ent("Cake Table", (3.3, 1.2, -84), (0, 20, 0), (.62, 1.2, .62), meshRenderer=model("props/step"), collider={"shape": "box", "size": [1.6, .5, 1.6], "offset": [0.0, -.25, 0.0]}); ent("Cake", (3.3, 1.2, -84), meshRenderer=model("props/cake")); ent("Candle", (3.3, 1.2, -84), meshRenderer=glow("props/cake_glow", (1, .72, .25), 1.4))
hint(-6, 6, .6, -73, -80.6, "You made it. Stand still on the stage for a moment", height=.91); hint(-6, 6, .6, -83.4, -89, "Robots cannot eat cake. It is the thought that counts", height=.91)
ent("Autoplay", scripts=script("Autoplay"))
json.dump({"version": 2, "entities": E}, open("scenes/main.scene", "w"), indent=1); print(len(E), "entities")

# --- textures, 2 m each
def texture(name, N, base, paint):
    im = Image.new("RGB", (N * 2, N * 2), base); paint(ImageDraw.Draw(im), N * 2); im = im.resize((N, N), Image.LANCZOS)
    px = im.load()
    for y in range(N):
        for x in range(N): k = random.randint(-3, 3); px[x, y] = tuple(max(0, min(255, c + k)) for c in px[x, y])
    im.save("assets/%s.png" % name, optimize=True)
def panel(d, n):
    h = n // 2
    for i in range(2):
        for j in range(2):
            a, b = i * h + 5, j * h + 5; d.rounded_rectangle((a, b, a + h - 11, b + h - 11), 30, fill=(236, 233, 224), outline=(196, 190, 178), width=5)
            for x in (30, h - 41):
                for y in (30, h - 41): d.ellipse((a + x - 7, b + y - 7, a + x + 7, b + y + 7), fill=(204, 198, 186))
def wall(d, n):
    d.rounded_rectangle((8, 8, n - 9, n - 9), 40, fill=(150, 154, 166), outline=(112, 116, 130), width=8)
    for i in range(5): d.rounded_rectangle((70, 90 + i * 26, n // 2 - 40, 102 + i * 26), 6, fill=(120, 124, 138))
    d.rounded_rectangle((n // 2 + 20, n - 130, n - 70, n - 80), 24, fill=(134, 138, 151)); d.line((n // 2, 30, n // 2, n - 30), fill=(126, 130, 144), width=6)
    for x in (44, n - 44):
        for y in (44, n - 44): d.ellipse((x - 10, y - 10, x + 10, y + 10), fill=(108, 112, 126))
texture("panel", 256, (172, 166, 154), panel); texture("wall", 256, (92, 96, 110), wall)

# --- sounds
R = 22050; S = lambda f, t: math.sin(2 * math.pi * f * t); sq = lambda f, t: 1.0 if (f * t) % 1 < .5 else -1.0; noise = lambda: random.random() * 2 - 1
def write(name, samples):
    m = len(samples); out = b"".join(struct.pack("<h", int(max(-1, min(1, v)) * 21000)) for v in samples)
    with wave.open("assets/sound/%s.wav" % name, "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(R); w.writeframes(out)
def tone(name, secs, f):
    m = int(R * secs); write(name, [f(i / m, i / R) * min(1, i / 50) * min(1, (m - i) / 250) for i in range(m)])
def sweep(name, secs, freq, f):  # freq(t) is integrated, so sweeps stay smooth
    m = int(R * secs); ph = 0; o = []
    for i in range(m): ph += freq(i / m) / R; o.append(f(i / m, ph) * min(1, i / 50) * min(1, (m - i) / 250))
    write(name, o)
sweep("jump", .22, lambda t: 380 + 520 * t, lambda t, p: (.4 * S(1, p) + .12 * sq(1, p)) * (1 - t))
sweep("land", .16, lambda t: 170 - 90 * t, lambda t, p: (.7 * S(1, p) + .12 * noise()) * (1 - t) ** 2)
sweep("step", .06, lambda t: 420 - 180 * t, lambda t, p: (.5 * S(1, p) + .2 * noise()) * (1 - t) ** 3)
sweep("mint", .30, lambda t: 900 - 620 * t + 60 * S(18, t), lambda t, p: (.45 * S(1, p) + .2 * S(2.01, p)) * (1 - t) ** 1.6)
sweep("pink", .30, lambda t: 640 - 420 * t + 50 * S(18, t), lambda t, p: (.45 * S(1, p) + .2 * S(2.01, p)) * (1 - t) ** 1.6)
sweep("open", .42, lambda t: 220 + 440 * t * t, lambda t, p: (.4 * S(1, p) + .25 * S(1.5, p)) * math.sin(math.pi * t))
tone("fizzle", .28, lambda t, s: .4 * noise() * (1 - t) ** 3 + .3 * S(140 - 60 * t, s) * (1 - t))
sweep("enter", .36, lambda t: 260 + 520 * math.sin(math.pi * t), lambda t, p: (.35 * S(1, p) + .15 * S(3, p) + .06 * noise()) * math.sin(math.pi * t))
sweep("grab", .16, lambda t: 520 if t < .45 else 780, lambda t, p: .4 * S(1, p) * (1 - t))
sweep("pad_down", .18, lambda t: 330 if t < .4 else 494, lambda t, p: (.35 * S(1, p) + .1 * sq(1, p)) * (1 - t * .7)); sweep("pad_up", .18, lambda t: 494 if t < .4 else 330, lambda t, p: (.35 * S(1, p) + .1 * sq(1, p)) * (1 - t * .7))
sweep("door", .7, lambda t: 90 + 40 * math.sin(math.pi * t), lambda t, p: (.35 * S(1, p) + .15 * S(2, p) + .08 * noise()) * math.sin(math.pi * t))
sweep("splash", .5, lambda t: 300 - 200 * t + 60 * S(9, t), lambda t, p: (.4 * S(1, p) + .22 * noise() * (1 - t)) * (1 - t))
notes = [523, 659, 784, 1047]; tone("pickup", .56, lambda t, s: .35 * S(notes[min(3, int(t * 5))], s) * (1 - (t * 5 % 1) * .5 if t < .8 else (1 - t) * 5) + .08 * sq(notes[min(3, int(t * 5))], s) * (1 - t))
def dance():  # four bars, 128 beats a minute, as long as two rounds of the dance clip
    beat = 60 / 128; total = beat * 16; m = int(R * total); o = [0.0] * m
    def add(at, secs, f):
        a = int(at * R)
        for i in range(int(secs * R)):
            if a + i < m: t = i / (secs * R); o[a + i] += f(t, i / R) * min(1, i / 40)
    midi = lambda n: 440 * 2 ** ((n - 69) / 12)
    for b in range(16):
        ph = [0]
        def kick(t, s): ph[0] += (150 * math.exp(-22 * t) + 46) / R; return .75 * S(1, ph[0]) * (1 - t) ** 2
        add(b * beat, .30, kick); add((b + .5) * beat, .06, lambda t, s: .16 * noise() * (1 - t) ** 3)
        if b % 2: add(b * beat, .16, lambda t, s: (.26 * noise() + .15 * S(200, s)) * (1 - t) ** 3)
    for bar, root in enumerate((45, 41, 48, 43)):
        for k, step in enumerate((0, .75, 1.5, 2.0, 2.75, 3.5)): n = root + (12 if k in (2, 5) else 0); add((bar * 4 + step) * beat, .20, lambda t, s, n=n: .20 * (sq(midi(n), s) * .5 + S(midi(n), s)) * (1 - t))
        for n in ((57, 60, 64), (57, 60, 65), (55, 60, 64), (55, 59, 62))[bar]: 
            for k in (.5, 1.5, 2.5, 3.5): add((bar * 4 + k) * beat, .16, lambda t, s, n=n: .06 * sq(midi(n), s) * (1 - t))
    for at, n in zip((0, .75, 1.5, 2, 3, 4, 4.75, 5.5, 6, 7, 8, 8.75, 9.5, 10, 10.5, 11, 12, 12.5, 13, 13.5, 14, 15), (76, 72, 76, 81, 79, 77, 72, 77, 81, 79, 76, 72, 76, 79, 84, 83, 79, 74, 79, 83, 86, 83)): add(at * beat, .22, lambda t, s, n=n: .15 * (S(midi(n), s) + .35 * S(2 * midi(n), s)) * (1 - t) ** 1.4)
    write("dance", [v * .8 for v in o])
dance()
