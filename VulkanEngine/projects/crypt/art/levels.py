#!/usr/bin/env python3
"""Writes all prefabs and scenes of Candle Crypt from the floor plans below.

    python3 art/levels.py

One letter is a cell of 4 x 4 m, one plan a storey of 4 m. North (-z) is up.
    #  rock      .  floor      w  pool, 1.2 m deep      o  no floor, open to the storey below
    s  stairs, placed with stairs()                     l  shallow pit under the lift
Walls, railings and ceilings follow from the plan. edge() changes single edges: arch, gate, open, wall_niche ...
"""
import hashlib, json, math, os, random
os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

DIRS = {"N": (0, -1), "E": (1, 0), "S": (0, 1), "W": (-1, 0)}
YAW = {"S": 0, "E": 90, "N": 180, "W": -90}       # a piece whose front (+z) looks in this direction
BACK = {"N": "S", "S": "N", "E": "W", "W": "E"}
ATLAS = "assets/textures/atlas.png"


def r3(v): return [round(x, 4) for x in v]


class File:
    """Entities of one scene or prefab. Ids come from names, so they stay the same from run to run."""
    def __init__(self, path):
        self.path, self.e, self.count = path, [], {}

    def id(self, name):
        n = self.count[name] = self.count.get(name, 0) + 1
        return hashlib.sha256(f"{self.path}/{name}/{n}".encode()).hexdigest()[:16]

    def add(self, name, pos=(0, 0, 0), rot=(0, 0, 0), scale=(1, 1, 1), parent=None, **parts):
        e = {"id": self.id(name), "name": name}
        if parent: e["parent"] = parent
        e["transform"] = {"position": r3(pos), "rotation": r3(rot), "scale": r3(scale)}
        e.update(parts); self.e.append(e)
        return e["id"]

    def prefab(self, file, name, pos, rot=(0, 0, 0), **more):
        """An instance. more: changes to members by name, as {"Player": {...}}."""
        members = {e["name"]: e["id"] for e in PREFABS[file].e}
        top = PREFABS[file].e[0]
        o = {top["id"]: {"name": name, "transform": {"position": r3(pos), "rotation": r3(rot)}}}
        for who, what in more.items(): o.setdefault(members[who], {}).update(what)
        i = self.id("prefab " + name)
        self.e.append({"id": i, "prefab": f"prefabs/{file}.prefab", "overrides": o})
        return i

    def write(self):
        json.dump({"version": 2, "entities": self.e}, open(self.path, "w"), indent=1)
        print(f"{self.path}: {len(self.e)} entities")


def model(name, shader="crypt", tint=(1, 1, 1, 1), **more):
    kay = os.path.exists(f"assets/models/{name}.glb")
    m = {"shader": shader, "specular": .12, "shininess": 14, "albedo": list(tint)}
    if not kay: m["texture"] = ATLAS
    m.update(more.pop("material", {}))
    return {"mesh": f"model:assets/models/{'' if kay else 'crypt/'}{name}.glb", "material": m, **more}


def box(size, offset=(0, 0, 0), **more): return {"shape": "box", "size": list(size), "offset": list(offset), **more}
def script(kind, **props): return [{"type": kind, "props": props}]


# ---------------------------------------------------------------- prefabs

PREFABS = {}


def prefabs():
    p = PREFABS["Player"] = File("prefabs/Player.prefab")
    top = p.add("Player", rigidBody={"keepUpright": True}, collider={"shape": "capsule", "radius": .35, "height": 1.7, "friction": 0},
                character={"stepHeight": .35, "maxSlope": 45}, scripts=script("Player"))
    eyes = p.add("Eyes", (0, .72, 0), parent=top, camera={"fov": 68, "near": .04, "far": 300, "primary": True})
    hand = p.add("Hand", (.33, -.11, -.56), (0, 0, 0), (.8, .8, .8), eyes, meshRenderer=model("candle_hand", visibility="mainView", castShadows=False))
    p.add("Candle flame", (0, .004, 0), (0, 0, 0), (.17, .17, .17), hand, meshRenderer=model("flame", "glow", (1, .55, .16, 1), visibility="mainView", castShadows=False, material={"transparent": True}))
    p.add("Candle glow", (0, .1, .02), parent=hand, light={"type": "point", "color": [1, .62, .3], "intensity": .9, "range": 5})
    p.add("Candle light", (.16, -.02, -.22), (-3, 0, 0), parent=eyes, light={"type": "spot", "color": [1, .62, .3], "intensity": 3.1, "range": 12.5, "innerAngle": 14, "outerAngle": 66, "shadows": True})

    for kind in ("Minion", "Warrior"):
        p = PREFABS[kind] = File(f"prefabs/{kind}.prefab")
        top = p.add(kind, rigidBody={"keepUpright": True}, collider={"shape": "capsule", "radius": .35, "height": 1.7, "friction": 0},
                    character={"stepHeight": .35, "maxSlope": 45}, navAgent={"speed": 1.35, "stopDistance": .5, "turnSpeed": 420}, scripts=script("Skeleton"))
        s = lambda clip, **k: {"clip": clip, "fade": .25, **k}
        p.add(kind + " look", (0, -.85, 0), (0, 180, 0), (.83, .83, .83), top, skinnedMesh={
            "model": f"assets/models/Skeleton_{kind}.glb", "state": "idle", "material": {"shader": "skinned", "specular": .15, "shininess": 12},
            "states": {"idle": s("Idle"), "walk": s("Walking_D_Skeletons"), "run": s("Running_C", fade=.2), "alert": s("Idle_Combat"),
                       "shield": s("Blocking", fade=.3), "grab": s("Unarmed_Melee_Attack_Punch_A", fade=.12, speed=1.3),
                       "sleep": s("Skeletons_Inactive_Floor_Pose"), "wake": s("Skeletons_Awaken_Floor", loop=False, next="alert")}})
        p.add(kind + " eyes", (0, .62, -.42), parent=top, light={"type": "point", "color": [.45, .85, 1], "intensity": .45, "range": 2.2})

    p = PREFABS["Torch"] = File("prefabs/Torch.prefab")
    top = p.add("Torch", scripts=script("Flicker"), meshRenderer=model("torch", castShadows=False))
    p.add("Torch flame", (0, .24, .3), (0, 0, 0), (1.1, 1.1, 1.1), top, meshRenderer=model("flame", "glow", (1, .45, .10, 1), castShadows=False, material={"transparent": True}))
    p.add("Torch light", (0, .5, .34), (-28, 180, 0), parent=top, light={"type": "spot", "color": [1, .55, .24], "intensity": 3.2, "range": 9.5, "innerAngle": 50, "outerAngle": 84})
    p.add("Torch sparks", (0, .5, .3), parent=top, particles={"color": [1, .5, .15, .8], "gravity": [0, .5, 0], "lifetime": .9, "rate": 5, "size": .022, "spread": .22, "velocity": [0, .5, 0]})

    p = PREFABS["Overlay"] = File("prefabs/Overlay.prefab")
    top = p.add("Overlay", scripts=script("Overlay"))
    WAX, NIGHT = [.94, .89, .76, 1], [.03, .035, .045, .78]
    def ui(name, anchor, offset, size, font, color=WAX, back=NIGHT, **k):
        p.add(name, parent=top, ui={"kind": "text", "anchor": anchor, "offset": offset, "size": size, "fontSize": font, "color": color, "background": back, "visible": False, "text": "", **k})
    # texts have no background of their own, a full bar behind them does
    def panel(name, anchor, offset, size, font, color=WAX):
        ui(name + " back", anchor, offset, size, font, NIGHT, [0, 0, 0, 0], kind="bar", value=1)
        ui(name, anchor, offset, size, font, color, order=1)
    panel("Prompt", [.5, .5], [0, 110], [430, 44], 22)
    panel("Message", [.5, 1], [0, -36], [1010, 46], 21)
    panel("Carried", [0, 0], [24, 20], [430, 38], 19, [.95, .74, .33, 1])
    ui("Title card", [.5, .32], [0, 0], [900, 90], 60, back=[0, 0, 0, 0])
    ui("Fade", [.5, .5], [0, 0], [4000, 3000], 20, [0, 0, 0, 1], [0, 0, 0, 1], order=5, kind="bar", value=1)
    ui("Pause panel", [.5, .5], [0, 0], [4000, 3000], 20, [.01, .015, .02, .72], [0, 0, 0, 0], order=6, kind="bar", value=1)
    ui("Pause text", [.5, .5], [0, -170], [500, 80], 54, back=[0, 0, 0, 0], order=7, text="Paused")
    for k, (name, text) in enumerate((("Resume", "Go on"), ("Restart", "Start this level again"), ("Mouse", "Mouse speed"), ("To title", "Back to the title"))):
        ui(name, [.5, .5], [0, -70 + k * 68], [380, 56], 24, back=[.16, .12, .09, .95], order=8 + k, kind="button", text=text)
    for f in PREFABS.values(): f.write()


# ---------------------------------------------------------------- levels

class Level(File):
    def __init__(self, path, plans, seed):
        super().__init__(path)
        self.t, self.edges, self.steps, self.rnd = {}, {}, [], random.Random(seed)
        for l, plan in enumerate(plans):
            for r, row in enumerate(plan.split()):
                for c, ch in enumerate(row): self.t[l, c, r] = ch

    def at(self, l, c, r, dx=0, dz=0, dy=0): return (c * 4 + dx, l * 4 + dy, r * 4 + dz)
    def cell(self, l, c, r): return self.t.get((l, c, r), "#")

    def key(self, l, c, r, d):
        if d in "NW": dx, dz = DIRS[d]; return l, c + dx, r + dz, BACK[d]
        return l, c, r, d

    def edge(self, l, c, r, d, what): self.edges[self.key(l, c, r, d)] = (what, d)

    def stairs(self, l, c, r, d):
        """Low cell and the direction in which they climb. They end on the storey above, two cells further."""
        dx, dz = DIRS[d]; self.steps.append((l, c, r, d))
        for q in (0, 1): self.t[l, c + dx * q, r + dz * q] = "s"; self.t[l + 1, c + dx * q, r + dz * q] = "o"
        self.edge(l, c, r, BACK[d], "open"); self.edge(l, c, r, d, "open")
        self.edge(l + 1, c + dx, r + dz, d, "open")

    def piece(self, name, pos, yaw=0, collider=None, **more):
        parts = {"meshRenderer": model(name, **more)}
        if collider: parts["collider"] = collider
        return self.add(name, pos, (0, yaw, 0), **parts)

    def put(self, name, l, c, r, dx=0, dz=0, yaw=0, scale=1, size=None, dy=0, parent=None, **more):
        """Furniture. size: of its collider, None for things one walks through."""
        parts = {"meshRenderer": model(name, **more)}
        if size: parts["collider"] = box(size, (0, size[1] / 2, 0))
        return self.add(name, self.at(l, c, r, dx, dz, dy), (0, yaw, 0), (scale,) * 3, parent, **parts)

    def torch(self, l, c, r, d, along=0, wall=0.0, shadows=False):
        """On the wall of a cell that lies in direction d."""
        dx, dz = DIRS[d]
        more = {"Torch light": {"light": {"shadows": True}}} if shadows else {}
        self.prefab("Torch", "Torch", self.at(l, c, r, dx * (1.95 - wall) + dz * along, dz * (1.95 - wall) + dx * along, 2.05), (0, YAW[BACK[d]], 0), **more)

    def build(self):
        used = set()
        wall_box, double_box = box((4, 4, .4), (0, 2, -.2)), box((4, 4, .6), (0, 2, 0))
        for (l, c, r), t in sorted(self.t.items()):
            if t == "#": continue
            here = self.at(l, c, r)
            if t == ".": self.piece("floor_wood" if self.wooden(l) else "floor_" + self.rnd.choice("aabbc"), here, self.rnd.choice((0, 180) if self.wooden(l) else (0, 90, 180, 270)), box((4, .4, 4), (0, -.2, 0)))
            if t in "wl": self.piece("floor_" + self.rnd.choice("ab"), (here[0], here[1] - (1.2 if t == "w" else .3), here[2]), 0, box((4, .4, 4), (0, -.2, 0)), tint=(.6, .75, .7, 1) if t == "w" else (.7, .7, .7, 1))
            if self.cell(l + 1, c, r) != "o" and self.ceiling(l): self.piece("ceiling", (here[0], here[1] + 3.55, here[2]), self.rnd.choice((0, 90)))
            if self.wooden(l + 1) and self.cell(l + 1, c, r) == "#": self.piece("floor_wood", (here[0], here[1] + 4, here[2]), 0)     # boards above
            for d, (dx, dz) in DIRS.items():
                k = self.key(l, c, r, d)
                if k in used: continue
                used.add(k)
                o = self.cell(l, c + dx, r + dz)
                what, side = self.edges.get(k, (None, d))
                mid = self.at(l, c, r, dx * 2, dz * 2)
                face = YAW[BACK[d]]                             # looks into this cell
                pool = [q for q, z in ((face, t), (YAW[d], o)) if z == "w"]
                if t == "s" and what is None and o not in "#": what = "wall_double"
                if o == "s" and what is None: what = "wall_double"
                if what is None:
                    if o == "#": what = "wall"
                    elif (t == "o") != (o == "o"): what = "rail"
                    else: what = "open"
                if len(pool) == 1 and what != "pool_steps":
                    self.piece("skirt", mid, pool[0], box((4, 1.6, .4), (0, -.8, -.2)))
                if what in ("open", "pool_steps", "sky"): continue
                if what == "rail": self.piece("rail", mid, face, box((4, 1.1, .24), (0, .55, 0))); continue
                if what in ("arch", "gate", "door"):
                    self.piece("arch", mid, face)
                    for s in (-1, 1): self.add("arch side", mid, (0, face, 0), collider=box((.8, 4, .7), (s * 1.6, 2, 0)))
                    continue
                if what == "wall_double": self.piece(what, mid, face, double_box); continue
                if what == "wall": what = "wall_moss" if self.mossy(l, c, r) else "wall_" + self.rnd.choice("abc")
                self.piece(what, mid, face, wall_box)
                if what == "window": self.piece("panes", (mid[0] + dx * .04, mid[1], mid[2] + dz * .04), face, shader="glass", castShadows=False, tint=(.9, .9, .9, 1), material={"texture": "assets/textures/panes.png", "transparent": True})
        for l, c, r, d in self.steps:
            dx, dz = DIRS[d]; low = self.at(l, c, r, -dx * 2, -dz * 2)
            self.add("stairs", low, (0, YAW[BACK[d]], 0), meshRenderer=model("stairs"), collider={"shape": "mesh", "mesh": "model:assets/models/crypt/ramp.glb"})

    def wooden(self, l): return False
    def ceiling(self, l): return True
    def mossy(self, l, c, r): return False

    def basics(self, title, hint, start, yaw):
        self.prefab("Player", "Player", (start[0], start[1] + .87, start[2]), Player={"scripts": {"0": {"props": {"yaw": yaw}}}})
        self.prefab("Overlay", "Overlay", (0, 0, 0), Overlay={"scripts": {"0": {"props": {"level": self.path, "title": title, "hint": hint}}}})

    def skeleton(self, kind, name, places, yaw=0, **props):
        x, y, z = places[0]
        self.prefab(kind, name, (x, y + .87, z), (0, yaw, 0), **{kind: {"scripts": {"0": {"props": {"round": "; ".join("%g,%g,%g" % tuple(p) for p in places), **props}}}}})

    def zone(self, name, pos, size, scripts): self.add(name, pos, collider=box(size, trigger=True), scripts=scripts)

    def dust(self, l, c, r, size=1.0):
        self.add("Dust", self.at(l, c, r, dy=1.6), particles={"color": [.75, .68, .55, .30], "gravity": [0, -.015, 0], "lifetime": 9, "rate": 5 * size, "size": .018, "spread": .32, "velocity": [.05, .02, .03]})

    def sound(self, clip, volume): self.add("Sound " + clip, audio={"clip": f"assets/sounds/{clip}.wav", "volume": volume, "loop": True, "playOnStart": True})


CRATE = {"box_large": (1.5, 1.5, 1.5), "box_small": (1, 1, 1), "barrel_large": (1.6, 2, 1.6), "barrel_small_stack": (1.8, 1.7, .9), "box_stacked": (3.2, 3.2, 3.2), "crates_stacked": (2, 2, 2), "pillar": (1.3, 4, 1.3), "table_long": (2, 1, 4), "column": (.7, 1.4, .7), "tomb": (1.3, 1.2, 2.6), "tomb_open": (1.3, .9, 2.6), "altar": (1.9, 1.05, 1.3), "winch": (1.3, 1.2, .8), "hook": (.8, 2.6, .8), "grave": (.8, 1.4, .3)}


def furnish(L, items):
    for name, l, c, r, dx, dz, yaw, *s in items: L.put(name, l, c, r, dx, dz, yaw, s[0] if s else 1, CRATE.get(name))


def level1():
    L = Level("scenes/level1.scene", ["""
        ##########
        ####s#####
        #..#s#####
        .....#s##s
        .#...#s##s
        .#........
        .##.###.#.
        ..#.......
        ..###..###""", """
        ####.#####
        ######....
        ######....
        ##########"""], 1)
    L.stairs(0, 4, 2, "N"); L.stairs(0, 6, 4, "N"); L.stairs(0, 9, 4, "N")
    L.edge(0, 4, 2, "S", "gate")
    for c, r, d in ((0, 7, "N"), (0, 3, "E"), (3, 5, "S"), (4, 5, "E"), (6, 5, "N"), (9, 5, "N"), (7, 6, "N"), (9, 6, "S"), (1, 3, "N"), (4, 7, "E")): L.edge(0, c, r, d, "arch")
    for c, r, d in ((0, 5, "W"), (0, 4, "E"), (1, 2, "N"), (2, 2, "N"), (3, 3, "N"), (8, 5, "N"), (7, 5, "N"), (5, 8, "S"), (6, 8, "S"), (1, 8, "E"), (4, 7, "S"), (8, 7, "S")): L.edge(0, c, r, d, "wall_niche")
    for c, r, d in ((7, 1, "N"), (8, 1, "N"), (7, 2, "S")): L.edge(1, c, r, d, "wall_niche")
    L.build()
    L.basics("I.  The Tombs", "A light that moves wakes the dead. Hold still, and the flame grows steady: they cannot come near it.", L.at(0, 0, 8, 0, .8), 0)
    gate = L.add("Gate", L.at(0, 4, 3, 0, -2), meshRenderer=model("gate"), collider=box((2.4, 3, .2), (0, 1.5, 0)),
                 scripts=script("Gate", needs="key", prompt="Unlock the gate", locked="Locked. The key must be somewhere in the tombs."))
    L.put("altar", 1, 7, 1, 2, -.9, 0, size=CRATE["altar"])
    L.add("Key", L.at(1, 7, 1, 2, -.75, 1.5), (0, 0, 0), meshRenderer=model("key"), scripts=script("Pickup", item="key", prompt="Take the key", text="The key of the gate. Something behind you has heard it."))
    L.add("Key glow", L.at(1, 7, 1, 2, -.4, 2.3), light={"type": "point", "color": [1, .75, .35], "intensity": 1.2, "range": 4})
    furnish(L, [
        ("tomb_open", 0, 1, 8, .5, 0, 0), ("tomb_lid", 0, 1, 8, -.75, .3, 14), ("bones", 0, 0, 7, -1.3, .9, 0), ("candles", 0, 1, 7, 1.4, -1.4, 20),
        ("tomb", 0, 1, 2, 0, -.5, 90), ("tomb", 0, 2, 2, 0, -.5, 90), ("candles", 0, 2, 2, 1.5, .6, 0),
        ("pillar", 0, 2, 3, 2, 2, 0), ("pillar", 0, 3, 4, 2, 2, 0), ("pillar", 0, 2, 4, 2, 2, 0), ("pillar", 0, 3, 3, 2, 2, 0),
        ("barrel_large", 0, 2, 5, -1.2, 1.2, 0, .6), ("box_small", 0, 2, 5, -.1, 1.4, 12, .7), ("rubble", 0, 0, 5, -1.1, 1.2, 0),
        ("tomb", 0, 5, 8, -.9, .4, 0), ("tomb", 0, 6, 8, .9, .4, 0), ("bones", 0, 5, 8, 1.2, 1.2, 40), ("rubble", 0, 9, 7, 1, 1.1, 30),
        ("crates_stacked", 0, 3, 7, -.9, .9, 0, .6), ("barrel_small_stack", 0, 8, 7, 0, 1.4, 0, .7), ("box_large", 0, 8, 5, .9, 1.25, 8, .65),
        ("tomb", 1, 6, 1, -.6, .2, 0), ("tomb", 1, 9, 1, .6, .2, 0), ("bones", 1, 8, 2, .5, 1, 80), ("candles", 1, 7, 1, 1.35, -.9, 0), ("candles", 1, 7, 1, 2.7, -.7, 90)])
    for e in L.e[-2:]: e["transform"]["position"][1] += 1.09       # candles on the altar
    for a in ((0, 0, 7, "W"), (0, 0, 4, "W"), (0, 2, 3, "N", 1.2), (0, 4, 4, "E"), (0, 3, 6, "W"), (0, 5, 5, "S"), (0, 8, 5, "S", -1.2), (0, 9, 6, "E"), (0, 6, 7, "N"), (1, 6, 2, "W"), (1, 9, 2, "E"), (1, 4, 0, "W")): L.torch(*a)
    for c, r in ((0, 5), (3, 4), (8, 5), (6, 7)): L.dust(0, c, r)
    L.dust(1, 7, 2)
    L.put("door", 1, 4, 0, 0, -1.9)
    L.skeleton("Minion", "Watcher", [L.at(0, 3, 3), L.at(0, 4, 5, -.5), L.at(0, 2, 5, 1), L.at(0, 2, 3)])
    L.skeleton("Minion", "Digger", [L.at(0, 9, 7), L.at(0, 5, 7), L.at(0, 7, 5), L.at(0, 9, 5)])
    L.skeleton("Warrior", "Sleeper", [L.at(1, 8, 2, 1.2, -.2), L.at(1, 6, 2)], 90, asleep=True, wakes="key")
    L.zone("Whisper gate", L.at(0, 4, 3, dy=1), (4, 2, 4), script("Whisper", text="Behind the gate, stairs lead up. It needs a key."))
    L.zone("Whisper dark", L.at(0, 6, 5, dy=1), (3, 2, 3), script("Whisper", text="Without a light they hardly see you. [F] or (X) puts out the candle, but then nothing keeps them away."))
    L.zone("Way out", L.at(1, 4, 0, 0, -.4, 1), (3.6, 2, 2.4), script("WayOut", to="scenes/level2.scene"))
    L.sound("crypt", .5)
    L.write()


class Hall(Level):
    def mossy(self, l, c, r): return l == 0 and self.rnd.random() < .6


def level2():
    L = Hall("scenes/level2.scene", ["""
        #########
        ####s####
        ####s####
        #.......#
        #wwwwwww#
        #wwwwwww#
        #wwwwwww#
        #........
        .ss#.#ss.
        .........
        ..####..#""", """
        ####.####
        #########
        #########
        #.ooooo.#
        #.ooooo.#
        #.ooooo.#
        #.ooooo.#
        #.......#
        #oo.#.oo#
        #########"""], 2)
    L.stairs(0, 4, 2, "N"); L.stairs(0, 1, 8, "E"); L.stairs(0, 7, 8, "W")
    for c, r, d in ((4, 3, "N"), (4, 8, "N"), (4, 8, "S"), (7, 7, "E"), (1, 8, "W"), (7, 8, "E")): L.edge(0, c, r, d, "arch")
    for c, r, d in ((3, 9, "S"), (4, 9, "S"), (2, 3, "N"), (6, 3, "N"), (0, 9, "W")): L.edge(0, c, r, d, "wall_niche")
    for c, r, d in ((1, 5, "W"), (7, 5, "E")): L.edge(1, c, r, d, "window")
    L.edge(1, 3, 8, "N", "arch"); L.edge(1, 5, 8, "N", "arch")
    L.edge(0, 6, 6, "S", "pool_steps"); L.edge(1, 4, 3, "N", "wall_double")
    L.build()
    L.basics("II.  The Flooded Hall", "The way on lies across the water. A barge hangs on a winch high above the hall.", L.at(0, 0, 10, 0, .6), 0)
    L.add("pool steps", L.at(0, 6, 6, 0, -2), (0, 180, 0), meshRenderer=model("pool_steps"), collider={"shape": "mesh", "mesh": "model:assets/models/crypt/pool_ramp.glb"})
    L.add("Water sheet", L.at(0, 4, 5, dy=-.35), scale=(28, 1, 12), scripts=script("Ripples"),
          meshRenderer=model("sheet", "water", castShadows=False, material={"transparent": True, "specular": 1.4, "shininess": 90}))
    L.add("Water", L.at(0, 4, 5, dy=-.35), collider=box((28, 1.7, 12), (0, -.85, 0), trigger=True))
    barge = L.add("Barge", L.at(0, 4, 6, 0, .45), rigidBody={"kinematic": True, "gravityScale": 0}, collider=box((3, .3, 3), (0, -.15, 0)), meshRenderer=model("barge"),
                  audio={"clip": "assets/sounds/machine.wav", "loop": True, "playOnStart": False, "spatial": True, "range": 22, "volume": .6},
                  scripts=script("Ferry", needs="barge on", travel=[0, 0, -8.9], speed=1.7, wait=4))
    for s in (-1, 1): L.add("Barge side", (s * 1.42, .45, 0), parent=barge, collider=box((.12, .9, 2.8)))
    winch = L.put("winch", 1, 1, 3, .9, -.2, 90, size=CRATE["winch"])
    crank = L.add("Crank in place", L.at(1, 1, 3, .9, -.2 - .68, .95), (0, 180, 0), meshRenderer=model("crank"))
    L.e[-2]["name"] = "Winch"
    L.e[-2]["scripts"] = script("Machine", needs="crank", starts="barge on", prompt="Turn the winch", locked="The crank is missing. Perhaps it is on the other side of the gallery.",
                                text="The chains tighten. Down in the hall the barge begins to move.", part={"entity": crank}, turn=300.0)
    L.put("altar", 1, 7, 3, 0, -.9, 0, size=CRATE["altar"])
    L.add("Crank", L.at(1, 7, 3, 0, -.7, 1.35), meshRenderer=model("crank"), scripts=script("Pickup", item="crank", prompt="Take the crank", text="A brass crank. It fits the winch across the hall."))
    L.add("Crank glow", L.at(1, 7, 3, 0, -.3, 2.3), light={"type": "point", "color": [1, .75, .35], "intensity": 1.2, "range": 4})
    furnish(L, [
        ("barrel_large", 0, 1, 10, 1.1, .9, 0, .6), ("barrel_small_stack", 0, 1, 10, .6, -1.2, 0, .6), ("rubble", 0, 0, 10, -1.2, 1.2, 0), ("box_large", 0, 6, 10, -1, .8, 5, .7), ("box_small", 0, 7, 10, .9, 1, 30, .7),
        ("pillar", 0, 1, 7, 2, -1.2, 0), ("pillar", 0, 2, 7, 2, -1.2, 0), ("pillar", 0, 5, 7, 2, -1.2, 0), ("pillar", 0, 6, 7, 2, -1.2, 0),
        ("pillar", 0, 1, 3, 1.3, 1.2, 0), ("pillar", 0, 7, 3, -1.3, 1.2, 0), ("tomb", 0, 2, 3, 0, -.9, 90), ("tomb", 0, 6, 3, 0, -.9, 90), ("candles", 0, 3, 3, 1.2, -1.4, 0), ("candles", 0, 5, 3, -1.2, -1.4, 0),
        ("bones", 0, 8, 7, 1, -1, 0), ("bones", 1, 4, 7, 0, 1.2, 0), ("box_large", 1, 1, 7, -1, 1, 10, .65), ("barrel_large", 1, 7, 7, 1, 1, 0, .55), ("candles", 1, 7, 3, .6, -.8, 0)])
    L.e[-1]["transform"]["position"][1] += 1.09
    for c in (1, 7):                                       # columns that carry the galleries, standing in the water
        for r in (4, 6): L.put("pillar", 0, c, r, 1.5 if c == 1 else -1.5, 0, 0, size=CRATE["pillar"], dy=-1.2, scale=1.18)
    for a in ((0, 0, 10, "W"), (0, 0, 8, "N"), (0, 4, 9, "S", -1.6), (0, 8, 9, "S"), (0, 3, 7, "S"), (0, 6, 7, "S"), (0, 3, 3, "N"), (0, 5, 3, "N"), (1, 2, 7, "S"), (1, 6, 7, "S"), (1, 1, 4, "W"), (1, 7, 4, "E"), (1, 4, 0, "W")): L.torch(*a)
    for x, d in ((1, "W"), (7, "E")):
        dx = DIRS[d][0]
        L.add("Moon", L.at(1, x, 5, dx * 4.5, 0, 6.5), (-38, -90 if dx < 0 else 90, 0), light={"type": "spot", "color": [.42, .66, .85], "intensity": 3.4, "range": 24, "innerAngle": 12, "outerAngle": 24, "shadows": True})
    L.add("Mist", L.at(0, 4, 5, dy=.1), particles={"color": [.45, .62, .68, .05], "gravity": [0, 0, 0], "lifetime": 8, "rate": 9, "size": 1.6, "spread": 1.1, "velocity": [0, .03, 0]})
    for l, c, r in ((0, 4, 9), (1, 4, 7), (1, 2, 5), (1, 6, 5)): L.dust(l, c, r)
    L.put("door", 1, 4, 0, 0, -1.9)
    L.skeleton("Minion", "Monk", [L.at(0, 7, 9), L.at(0, 4, 9), L.at(0, 4, 7), L.at(0, 7, 7), L.at(0, 8, 8)])
    L.skeleton("Minion", "Walker", [L.at(1, 4, 7), L.at(1, 7, 7), L.at(1, 7, 5), L.at(1, 7, 7), L.at(1, 1, 7), L.at(1, 1, 5), L.at(1, 1, 7)])
    L.skeleton("Warrior", "Ferryman", [L.at(0, 1, 3, .5), L.at(0, 7, 3, -.5)])
    L.zone("Whisper water", L.at(0, 4, 7, dy=1), (6, 2, 4), script("Whisper", text="The dead shun the water. But water is the end of every candle."))
    L.zone("Way out", L.at(1, 4, 0, 0, -.4, 1), (3.6, 2, 2.4), script("WayOut", to="scenes/level3.scene"))
    L.sound("water", .55); L.sound("crypt", .3)
    L.write()


class Tower(Level):
    def wooden(self, l): return 0 < l < 4
    def ceiling(self, l): return False


def level3():
    L = Tower("scenes/level3.scene", ["""
        .....
        ....s
        s.l.s
        s....
        .....""", """
        .ss##
        ..ooo
        o.ooo
        o.oo.
        ..ss.""", """
        .oo..
        .....
        ..o..
        .....
        ..oo.""", """
        #####
        #...#
        #.o.#
        #...#
        #####"""], 3)
    L.stairs(0, 0, 3, "N"); L.stairs(0, 4, 1, "S"); L.stairs(1, 1, 0, "E"); L.stairs(1, 3, 4, "W")
    for l, c, r, d in ((0, 2, 0, "N"), (0, 1, 0, "N"), (0, 3, 0, "N"), (2, 0, 2, "W"), (2, 4, 2, "E"), (2, 4, 0, "N"), (2, 0, 4, "S"), (1, 4, 4, "E")): L.edge(l, c, r, d, "window")
    for l, c, r, d in ((0, 0, 4, "S"), (0, 4, 4, "E"), (1, 0, 1, "W")): L.edge(l, c, r, d, "wall_niche")
    for c in (1, 2, 3): L.edge(3, c, 1, "N", "rail"); L.edge(3, c, 3, "S", "rail"); L.edge(3, 1, c, "W", "rail"); L.edge(3, 3, c, "E", "rail")
    for d in "NESW": L.edge(3, 2, 2, d, "open"); L.edge(0, 2, 2, d, "open")
    L.build()
    L.basics("III.  The Bell Tower", "The bell hangs high above. The lift lacks its counterweight.", L.at(0, 1, 4, 0, .6), -20)
    lift = L.add("Lift", L.at(0, 2, 2), rigidBody={"kinematic": True, "gravityScale": 0}, collider=box((3.8, .28, 3.8), (0, -.14, 0)), meshRenderer=model("lift"),
                 audio={"clip": "assets/sounds/machine.wav", "loop": True, "playOnStart": False, "spatial": True, "range": 26, "volume": .7},
                 scripts=script("Ferry", needs="lift on", travel=[0, 12, 0], speed=1.9, wait=.8, calls=True))
    for q in range(4): L.add("chain", (0, 3.7 + q * 4, 0), parent=lift, meshRenderer=model("chain"))
    hung = L.add("Weight in place", L.at(0, 3, 1, 0, .7 + .4, .65), meshRenderer=model("weight"))
    L.put("hook", 0, 3, 1, 0, .7, 0, size=CRATE["hook"]); L.e[-1]["name"] = "Hook"
    L.e[-1]["scripts"] = script("Machine", needs="weight", starts="lift on", prompt="Hang up the counterweight", locked="Something heavy has to hang here. The ringers kept their weights upstairs.",
                                text="The chain runs. Step onto the lift.", part={"entity": hung}, turn=0.0)
    L.put("box_large", 2, 0, 0, -.6, -.6, 0, .6, (1.5, 1.5, 1.5))
    L.add("Weight", L.at(2, 0, 0, -.6, -.6, .9), meshRenderer=model("weight"), scripts=script("Pickup", item="weight", prompt="Take the counterweight", text="Heavy. You cannot run with it. Down to the hook beside the lift.", spins=False))
    L.add("Weight glow", L.at(2, 0, 0, 0, 0, 2.6), light={"type": "point", "color": [1, .75, .35], "intensity": 1.3, "range": 4.5})
    bell = L.add("Bell", L.at(3, 2, 1, 0, -.4, 4.6), meshRenderer=model("bell"))
    L.add("bell beam", L.at(3, 2, 1, 0, -.4, 5.2), scale=(12, .35, .35), meshRenderer=model("sheet") | {"mesh": "primitive:cube", "material": {"shader": "crypt", "albedo": [.25, .17, .11, 1]}})
    L.add("Rope", L.at(3, 2, 1, .0, -.4, -.35), meshRenderer=model("rope"), scripts=script("BellRope", bell={"entity": bell}))
    for x in (1, 3):
        for z in (1, 3): L.put("pillar", 3, x, z, (x - 2) * 1.75, (z - 2) * 1.75, 0, size=CRATE["pillar"], scale=1.45)
    L.add("Roof", L.at(3, 2, 2, dy=5.75), scale=(.68, .8, .68), meshRenderer=model("roof"))
    L.add("Sky", L.at(0, 2, 2), scale=(140, 140, 140), meshRenderer=model("dome", "sky", (0, 0, 0, 1), castShadows=False))
    L.add("Moon above", L.at(3, 2, 2, -12, -18, 14), (-31, 180 + 33.7, 0), light={"type": "spot", "color": [.45, .65, .9], "intensity": 3.5, "range": 48, "innerAngle": 14, "outerAngle": 22, "shadows": True})
    furnish(L, [
        ("barrel_large", 0, 0, 0, -.9, -.9, 0, .6), ("barrel_small_stack", 0, 0, 0, .7, -1.3, 0, .6), ("crates_stacked", 0, 4, 4, .8, .8, 0, .65), ("box_small", 0, 3, 4, 1.3, 1.2, 15, .7), ("rubble", 0, 2, 4, 1.2, 1.2, 0), ("bones", 0, 4, 0, 1, -1, 0), ("table_long", 0, 2, 0, 0, -.9, 90, .75),
        ("pillar", 0, 1, 1, -2, -2, 0), ("pillar", 0, 1, 3, -2, 2, 0), ("pillar", 0, 3, 3, 2, 2, 0),
        ("box_large", 1, 0, 0, -1, -1, 8, .65), ("barrel_large", 1, 4, 4, 1, 1, 0, .6), ("bones", 1, 1, 4, -1, 1.2, 0),
        ("table_long", 2, 2, 4 - 1, 0, .8, 90, .7), ("crates_stacked", 2, 4, 4, .9, .9, 0, .6), ("barrel_small_stack", 2, 4, 0, 1, -1, 45, .6), ("box_small", 2, 4, 1, 1.3, .2, 20, .7), ("weight", 2, 0, 4, -1, 1, 0), ("weight", 2, 0, 4, -.3, 1.2, 0, .8)])
    for a in ((0, 0, 4, "W"), (0, 4, 4, "S"), (0, 2, 4, "S"), (0, 0, 0, "W"), (0, 4, 0, "E"), (1, 0, 0, "N"), (1, 0, 4, "W"), (1, 4, 3, "E"), (2, 3, 0, "N"), (2, 1, 4, "S"), (2, 0, 1, "W"), (2, 4, 3, "E")): L.torch(*a)
    for x, z in ((1, 1), (3, 1)): L.add("candles", L.at(3, x, z, 0, -1.2), meshRenderer=model("candles"))
    L.add("Belfry light", L.at(3, 2, 1, 0, .2, 2), light={"type": "point", "color": [1, .7, .4], "intensity": 1.4, "range": 7})
    for l, x, d in ((0, 2, "N"),):
        L.add("Moon", L.at(l, x, 0, 0, -6, 6.2), (-32, 180, 0), light={"type": "spot", "color": [.45, .66, .9], "intensity": 3.6, "range": 20, "innerAngle": 20, "outerAngle": 32, "shadows": True})
    for l, c, r in ((0, 2, 1), (0, 3, 3), (1, 2, 2), (2, 1, 2), (2, 3, 2)): L.dust(l, c, r)
    L.skeleton("Warrior", "Ringer", [L.at(0, 3, 0, .5), L.at(0, 3, 3), L.at(0, 1, 3, 0, -1), L.at(0, 1, 0, 0, 1)])
    L.skeleton("Minion", "Climber", [L.at(1, 1, 1), L.at(1, 1, 4), L.at(1, 0, 4), L.at(1, 1, 3)])
    L.skeleton("Minion", "Keeper", [L.at(2, 3, 1), L.at(2, 3, 3), L.at(2, 1, 3), L.at(2, 1, 1)])
    L.sound("wind", .5); L.sound("crypt", .25)
    L.write()


# ---------------------------------------------------------------- title and ending

def ui(L, name, text, anchor, offset, size, font, kind="text", color=(.94, .89, .76, 1), back=(0, 0, 0, 0), **k):
    L.add(name, ui={"kind": kind, "text": text, "anchor": list(anchor), "offset": list(offset), "size": list(size), "fontSize": font, "color": list(color), "background": list(back), **k})


BUTTON = (.16, .12, .09, .92)


def title():
    L = Level("scenes/main.scene", ["""
        ##...##
        ##...##
        ##...##
        ##...##"""], 7)
    for r in range(4): L.edge(0, 2, r, "W", ("wall_a", "wall_niche", "wall_b", "wall_niche")[r]); L.edge(0, 4, r, "E", ("wall_niche", "wall_c", "wall_niche", "wall_a")[r])
    L.edge(0, 3, 0, "N", "arch"); L.build()
    L.add("Camera", L.at(0, 3, 3, 0, .5, 1.45), (-1, 6, 0), camera={"fov": 58, "near": .05, "far": 100, "primary": True}, scripts=script("Screen", ambient=[.055, .068, .085]))
    furnish(L, [("tomb", 0, 2, 2, .4, -.4, 0), ("altar", 0, 3, 2, 1.5, .4, -12), ("bones", 0, 4, 1, .8, .5, 0), ("rubble", 0, 2, 1, -.8, .6, 0), ("candles", 0, 3, 2, 1.4, .3, 0)])
    L.e[-1]["transform"]["position"][1] += 1.09
    for q, (x, z, s) in enumerate(((0, 0, 1.0), (.13, .05, .8), (-.1, .09, .75))):
        L.add("Altar flame", L.at(0, 3, 2, 1.4 + x, .3 + z, 1.09 + (.3, .18, .12)[q]), scale=(.3, .3 * s, .3), meshRenderer=model("flame", "glow", (1, .5, .14, 1), castShadows=False, material={"transparent": True}))
    L.add("Altar light", L.at(0, 3, 2, 1.4, .9, 1.9), (-8, 15, 0), light={"type": "spot", "color": [1, .64, .32], "intensity": 3.4, "range": 14, "innerAngle": 40, "outerAngle": 74, "shadows": True})
    L.add("Altar glow", L.at(0, 3, 2, 1.4, .5, 1.7), light={"type": "point", "color": [1, .62, .3], "intensity": 1.5, "range": 5})
    L.torch(0, 2, 0, "W", 0); L.torch(0, 4, 0, "E", 0)
    for r in (1, 2): L.dust(0, 3, r, 1.6)
    skel = {"model": "assets/models/Skeleton_Minion.glb", "clip": "Walking_D_Skeletons", "speed": .8, "material": {"shader": "skinned", "specular": .15}}
    L.add("Passer-by", L.at(0, 2, 0, -.6, .2), (0, 90, 0), (.83,) * 3, skinnedMesh=skel, scripts=script("Stroll", to=[9.4, 0, 0], seconds=9.0))
    ui(L, "Name", "Candle Crypt", (.5, 0), (0, 90), (900, 130), 96)
    ui(L, "Line", "The dead hunt what moves. Hold still, and the light holds them.", (.5, 0), (0, 215), (900, 44), 23, color=(.80, .74, .62, 1))
    ui(L, "Start", "Wake up", (0, 1), (70, -118), (280, 60), 28, "button", back=BUTTON, order=1)
    ui(L, "Quit", "Quit", (0, 1), (70, -48), (280, 52), 22, "button", back=BUTTON, order=2)
    ui(L, "Keys 1", "W A S D  walk      Shift  run      E  use      F  candle      Esc  pause", (1, 1), (-50, -84), (760, 34), 18, color=(.72, .68, .58, 1), back=(.03, .035, .045, .6))
    ui(L, "Keys 2", "Gamepad:  sticks      LB  run      A  use      X  candle      Start  pause", (1, 1), (-50, -48), (760, 34), 18, color=(.72, .68, .58, 1), back=(.03, .035, .045, .6))
    ui(L, "Fade", "", (.5, .5), (0, 0), (4000, 3000), 20, "bar", (0, 0, 0, 1), (0, 0, 0, 0), order=9, value=1)
    L.sound("title", .5); L.sound("crypt", .3)
    L.write()


def ending():
    L = Level("scenes/end.scene", [], 8)
    L.add("Camera", (2.5, 2.3, 13), (3, 7, 0), camera={"fov": 60, "near": .1, "far": 400, "primary": True}, scripts=script("Screen", ending=True, ambient=[.30, .27, .30]))
    L.add("Sky", (0, -4, 0), scale=(180, 180, 180), meshRenderer=model("dome", "sky", (1, 1, 1, 1), castShadows=False))
    L.add("Sun", (0, 20, 0), (-20, 160, 0), light={"type": "directional", "color": [1, .72, .45], "intensity": 1.9, "shadows": True})
    L.add("hills", (0, 0, 0), meshRenderer=model("hills", "basic"))
    # the tower that lies behind, seen from outside
    P = L.add("Tower", (-15, 0, -17))
    for l in range(3):
        for d in "NESW":
            dx, dz = DIRS[d]
            for q in (-1, 0, 1):
                n = "window" if q == 0 and l else "wall_" + L.rnd.choice("abc")
                L.add(n, (dx * 6 + dz * q * 4, l * 4, dz * 6 + dx * q * 4), (0, YAW[d], 0), parent=P, meshRenderer=model(n, "basic"))
                if n == "window": L.add("panes", (dx * 5.9, l * 4, dz * 5.9), (0, YAW[d], 0), parent=P, meshRenderer=model("panes", "basic", (.8, .8, .9, 1), material={"texture": "assets/textures/panes.png"}))
    for x in (-1, 1):
        for z in (-1, 1): L.add("pillar", (x * 5.2, 12, z * 5.2), (0, 0, 0), (1.2, 1, 1.2), P, meshRenderer=model("pillar", "basic"))
    L.add("floor", (0, 12, 0), scale=(12.6, .4, 12.6), parent=P, meshRenderer={"mesh": "primitive:cube", "material": {"shader": "basic", "albedo": [.35, .32, .3, 1]}})
    L.add("bell", (0, 15.6, 0), parent=P, meshRenderer=model("bell", "basic")); L.add("roof", (0, 16, 0), scale=(.7, .8, .7), parent=P, meshRenderer=model("roof", "basic"))
    r = L.rnd
    for q in range(46):
        a, d = r.uniform(0, 6.28), r.uniform(17, 48); x, z = math.sin(a) * d, math.cos(a) * d
        if abs(x - 2 - (13 - z) * .02) < 5 or math.hypot(x + 15, z + 17) < 12: continue
        h = max(0, d - 12) * .06 + math.sin(x * .13 + 1) * math.cos(z * .11) * min(3, d * .05)
        L.add("tree", (x, h - .15, z), (0, r.uniform(0, 360), 0), (r.uniform(1.1, 2.1),) * 3, meshRenderer=model("tree", "basic"))
    for x, z, y in ((-1.6, 6, 10), (.2, 3.2, -8), (5.6, 5, -14), (7.4, 1.5, 6), (4.4, -2, 3), (-2.4, 0, 16), (8.6, 7.6, -20), (1.7, -5, 0)): L.add("grave", (x, -.05, z), (0, y, (y % 5) - 2), meshRenderer=model("grave", "basic"))
    L.add("candles", (3.1, .0, 9.6), scale=(1.3,) * 3, meshRenderer=model("candles", "basic"))
    L.add("Pollen", (3, 1.2, 6), particles={"color": [1, .85, .55, .5], "gravity": [0, .01, 0], "lifetime": 8, "rate": 14, "size": .03, "spread": .7, "velocity": [.15, .05, 0]})
    ui(L, "Name", "Morning", (.5, 0), (0, 70), (900, 120), 84, color=(1, .97, .90, 1))
    ui(L, "Result", "", (.5, 0), (0, 185), (900, 46), 24, color=(1, .97, .9, 1), back=(.10, .07, .06, .55))
    ui(L, "Again", "Back to the title", (.5, 1), (0, -108), (320, 58), 26, "button", back=BUTTON, order=1)
    ui(L, "Quit", "Quit", (.5, 1), (0, -44), (320, 50), 22, "button", back=BUTTON, order=2)
    ui(L, "Credit", "Skeletons, crates and pillars: KayKit by Kay Lousberg (CC0)", (0, 1), (16, -10), (520, 28), 15, color=(1, .97, .9, .9))
    ui(L, "Fade", "", (.5, .5), (0, 0), (4000, 3000), 20, "bar", (1, .93, .8, 1), (0, 0, 0, 0), order=9, value=1)
    L.sound("dawn", .6); L.sound("wind", .25)
    L.write()


if __name__ == "__main__":
    os.makedirs("prefabs", exist_ok=True)
    prefabs(); level1(); level2(); level3(); title(); ending()
