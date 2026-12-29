"""Builds every model and animation of the game.

    blender -b --factory-startup -P art/build_art.py

Writes assets/**/*.glb and art/*.blend. Blender is Z-up and the models face +Y,
which the glTF exporter turns into the engine's Y-up and -Z forward.
"""
import bpy, bmesh, math, os, random
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets")
random.seed(7)

# ------------------------------------------------------------------- palette
def srgb(h):
    c = [int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    return tuple(x / 12.92 if x <= .04045 else ((x + .055) / 1.055) ** 2.4 for x in c)
PALETTE = dict(shell="F4B942", shell2="E8963A", cream="F3E9D2", ink="2A2D3E", slate="4A5068", steel="9AA3B5",
               screen="151826", mint="5CF2C4", pink="FF5FA8", white="F7F7F2", red="E5484D", glow="FFFFFF", wood="B98A5A")

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
def material(name):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.use_nodes = True
    c = (*srgb(PALETTE[name]), 1)
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = c
    m.diffuse_color = c
    return m

# ---------------------------------------------------------------- primitives
def finish(o, color, bevel=0, segments=3, angle=40):
    bpy.context.view_layer.objects.active = o
    o.select_set(True)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    if bevel:
        b = o.modifiers.new("b", "BEVEL")
        b.width, b.segments, b.limit_method = bevel, segments, "ANGLE"
        bpy.ops.object.modifier_apply(modifier="b")
    o.data.materials.clear()
    o.data.materials.append(material(color))
    o.data.shade_smooth()
    o.data.set_sharp_from_angle(angle=math.radians(angle))
    o.select_set(False)
    return o
def box(at, size, color, bevel=.02, rot=(0, 0, 0), segments=3):
    bpy.ops.mesh.primitive_cube_add(size=1, location=at, rotation=[math.radians(r) for r in rot])
    o = bpy.context.object; o.scale = size
    return finish(o, color, bevel, segments)
def ball(at, size, color, rot=(0, 0, 0), detail=24):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=detail, ring_count=detail // 2, radius=.5, location=at, rotation=[math.radians(r) for r in rot])
    o = bpy.context.object; o.scale = size if hasattr(size, "__len__") else (size,) * 3
    return finish(o, color, angle=80)
def tube(a, b, r, color, r2=None, bevel=.0, sides=24):
    a, b = Vector(a), Vector(b)
    bpy.ops.mesh.primitive_cone_add(vertices=sides, radius1=r, radius2=r if r2 is None else r2, depth=(b - a).length, location=(a + b) / 2)
    o = bpy.context.object
    o.rotation_euler = (b - a).to_track_quat("Z", "Y").to_euler()
    return finish(o, color, bevel, 2)
def ring(at, R, r, color, axis=(0, 1, 0), major=40, minor=12):
    bpy.ops.mesh.primitive_torus_add(major_radius=R, minor_radius=r, major_segments=major, minor_segments=minor, location=at)
    o = bpy.context.object
    o.rotation_euler = Vector(axis).to_track_quat("Z", "Y").to_euler()
    return finish(o, color, angle=80)

# Baked contact shading: the engine has no shadows or ambient occlusion, but it
# multiplies vertex colors, so darken creases here.
def occlude(objects, strength=.75, reach=.12):
    dg = bpy.context.evaluated_depsgraph_get()
    verts, faces = [], []
    for o in objects:
        base = len(verts)
        verts += [o.matrix_world @ v.co for v in o.data.vertices]
        faces += [[base + i for i in p.vertices] for p in o.data.polygons]
    tree = BVHTree.FromPolygons(verts, faces)
    rays = []
    for i in range(48):
        z = (i + .5) / 48; a = i * 2.399963
        s = math.sqrt(1 - z * z); rays.append(Vector((s * math.cos(a), s * math.sin(a), z)))
    for o in objects:
        me = o.data
        attr = me.color_attributes.get("AO") or me.color_attributes.new("AO", "FLOAT_COLOR", "POINT")
        nm = o.matrix_world.to_3x3().inverted().transposed()
        for v in me.vertices:
            n = (nm @ v.normal).normalized(); q = Vector((0, 0, 1)).rotation_difference(n)
            p = o.matrix_world @ v.co + n * .002; hit = 0
            for r in rays:
                h = tree.ray_cast(p, q @ r, reach)
                if h[0]: hit += 1 - h[3] / reach
            k = max(.46, 1 - strength * hit / len(rays) * 1.3)  # corners hidden in other parts must not turn whole faces black
            attr.data[v.index].color = (k, k, k, 1)
        me.color_attributes.active_color = attr
        me.color_attributes.render_color_index = me.color_attributes.active_color_index

def join(objects, name, origin=(0, 0, 0)):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objects: o.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    if len(objects) > 1: bpy.ops.object.join()
    o = bpy.context.object; o.name = o.data.name = name
    bpy.context.scene.cursor.location = origin
    bpy.ops.object.origin_set(type="ORIGIN_CURSOR")
    o.select_set(False)
    return o
def export(objects, path, **extra):
    bpy.ops.object.select_all(action="DESELECT")
    keep = [(o, o.location.copy()) for o in objects]
    for o in objects:
        o.select_set(True)
        if o.type == "MESH" and not extra: o.location = (0, 0, 0)
    file = os.path.join(OUT, path); os.makedirs(os.path.dirname(file), exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=file, export_format="GLB", use_selection=True, export_apply=not extra,
                              export_vertex_color="ACTIVE", export_all_vertex_colors=False, export_yup=True, **extra)
    for o, l in keep: o.location = l
def save(name): bpy.ops.wm.save_as_mainfile(filepath=os.path.join(ROOT, "art", name + ".blend"), compress=True)

# --------------------------------------------------------------------- robot
# A wind-up toy with a television for a head. Rigid parts, one for each joint.
JOINTS = {  # name: (parent, position)
    "root": (None, (0, 0, 0)), "body": ("root", (0, 0, .36)), "head": ("body", (0, 0, .69)), "eyes": ("head", (0, .19, .88)),
    "antenna": ("head", (.0, -.02, 1.05)), "tip": ("antenna", (0, -.02, 1.15)), "key": ("body", (0, -.17, .52)),
    "arm.L": ("body", (-.215, 0, .61)), "hand.L": ("arm.L", (-.235, 0, .46)), "arm.R": ("body", (.215, 0, .61)), "hand.R": ("arm.R", (.235, 0, .46)),
    "leg.L": ("body", (-.095, 0, .34)), "foot.L": ("leg.L", (-.095, 0, .16)), "leg.R": ("body", (.095, 0, .34)), "foot.R": ("leg.R", (.095, 0, .16))}

def robot():
    reset()
    P = {}
    P["body"] = [ball((0, 0, .50), (.40, .34, .40), "shell"), tube((0, 0, .335), (0, 0, .375), .135, "slate", bevel=.012), ring((0, 0, .50), .198, .014, "shell2", (0, 0, 1)),
                 tube((0, .13, .53), (0, .176, .53), .062, "cream", bevel=.008), tube((0, 0, .66), (0, 0, .71), .07, "slate", bevel=.01), box((0, -.158, .52), (.07, .03, .07), "slate", .008)]
    P["belly"] = [ball((0, .172, .53), (.085, .03, .085), "glow")]
    P["key"] = [tube((0, -.165, .52), (0, -.235, .52), .014, "steel"), ring((-.045, -.25, .52), .036, .012, "steel", (0, 1, 0), 24, 8), ring((.045, -.25, .52), .036, .012, "steel", (0, 1, 0), 24, 8)]
    P["head"] = [box((0, 0, .88), (.46, .32, .35), "shell", .07, segments=5), box((0, .145, .88), (.38, .06, .27), "cream", .05, segments=4), box((0, .166, .88), (.33, .04, .22), "screen", .035, segments=4)]
    for s in (-1, 1): P["head"] += [tube((s * .225, 0, .88), (s * .262, 0, .88), .07, "shell2", bevel=.012), tube((s * .25, 0, .88), (s * .275, 0, .88), .035, "slate", bevel=.006)]
    P["eyes"] = [box((s * .075, .19, .895), (.052, .012, .092), "glow", .02, segments=4) for s in (-1, 1)]
    P["mouth"] = [box((x * .02, .19, .812 + abs(x) * .006), (.021, .01, .016), "glow", .005) for x in (-2, -1, 0, 1, 2)]
    P["antenna"] = [tube((0, -.02, 1.04), (0, -.02, 1.065), .035, "slate", bevel=.006), tube((0, -.02, 1.06), (0, -.02, 1.155), .008, "steel", sides=10)]
    P["tip"] = [ball((0, -.02, 1.18), .07, "glow")]
    for n, s in (("L", -1), ("R", 1)):
        P["arm." + n] = [ball((s * .215, 0, .61), .105, "shell2"), tube((s * .22, 0, .60), (s * .235, 0, .47), .032, "slate", sides=16)]
        P["hand." + n] = [ball((s * .235, 0, .46), .072, "slate"), tube((s * .235, 0, .45), (s * .235, 0, .37), .05, "shell", .058, .012, 20),
                          ball((s * .235, 0, .345), (.10, .10, .09), "cream"), ball((s * .19, .035, .345), (.04, .05, .05), "cream")]
        P["leg." + n] = [ball((s * .095, 0, .335), .09, "slate"), tube((s * .095, 0, .33), (s * .095, 0, .17), .034, "slate", sides=16)]
        P["foot." + n] = [ball((s * .095, 0, .16), .08, "slate"), tube((s * .095, 0, .155), (s * .095, 0, .075), .05, "shell", .062, .01, 20), box((s * .095, .035, .042), (.135, .22, .084), "shell2", .035, segments=4), box((s * .095, .035, .010), (.14, .225, .02), "ink", .008)]
    occlude([o for v in P.values() for o in v])
    where = {"belly": "body", "mouth": "head"}
    parts = {n: join(v, n, JOINTS[where.get(n, n)][1]) for n, v in P.items()}
    for n, o in parts.items(): export([o], f"robot/{n.replace('.', '_').lower()}.glb")

    # ---- skeleton. Every bone points up, so its axes are the engine's axes.
    bpy.ops.object.armature_add(location=(0, 0, 0)); rig = bpy.context.object; rig.name = "Rig"
    bpy.ops.object.mode_set(mode="EDIT")
    eb = rig.data.edit_bones; eb.remove(eb[0])
    for n, (parent, at) in JOINTS.items():
        b = eb.new(n); b.head = at; b.tail = Vector(at) + Vector((0, 0, .08)); b.roll = 0
        if parent: b.parent = eb[parent]
    bpy.ops.object.mode_set(mode="OBJECT")
    for n, o in parts.items():  # for editing in Blender: parts follow the bones
        o.parent = rig; o.parent_type = "BONE"; o.parent_bone = where.get(n, n)
        o.matrix_parent_inverse = (rig.matrix_world @ Matrix.Translation(Vector(JOINTS[where.get(n, n)][1]) + Vector((0, 0, .08))) @ rig.data.bones[where.get(n, n)].matrix_local.to_3x3().to_4x4()).inverted()
    animate(rig)
    # The engine loads animations only with a skinned mesh, so give it a speck.
    me = bpy.data.meshes.new("speck"); me.from_pydata([(0, 0, 0), (.001, 0, 0), (0, .001, 0)], [], [(0, 1, 2)])
    speck = bpy.data.objects.new("speck", me); bpy.context.collection.objects.link(speck)
    speck.vertex_groups.new(name="root").add([0, 1, 2], 1, "REPLACE")
    speck.parent = rig; speck.modifiers.new("a", "ARMATURE").object = rig
    export([rig, speck], "robot/rig.glb", export_animations=True, export_animation_mode="NLA_TRACKS", export_force_sampling=True, export_optimize_animation_size=False)
    save("robot")

# Clips are functions of time (0..1) that return poses: degrees around X (limbs
# swing forward, bodies lean back), Y (turn left) and Z (tip left), optionally
# with "at" (an offset) and "size" (a scale).
def animate(rig):
    s = lambda x: math.sin(2 * math.pi * x); c = lambda x: math.cos(2 * math.pi * x)
    def pulse(t, at, w): return max(0, 1 - abs(t - at) / w)
    def ease(t): return t * t * (3 - 2 * t)
    def hop(t): return abs(math.sin(math.pi * t))
    blink = lambda t, *at: min([1] + [abs(t - a) / .02 if abs(t - a) < .02 else 1 for a in at])
    def idle(t):
        look = 22 * (ease(min(1, max(0, (t - .30) / .05))) - ease(min(1, max(0, (t - .48) / .05)))) - 26 * (ease(min(1, max(0, (t - .52) / .05))) - ease(min(1, max(0, (t - .70) / .05))))
        tap = 16 * hop(t * 24) if .74 < t < .99 else 0
        return {"body": dict(r=(0, 0, 1.5 * s(t)), at=(0, .006 * s(2 * t), 0), size=(1 - .012 * s(2 * t), 1 + .02 * s(2 * t), 1 - .012 * s(2 * t))),
                "head": dict(r=(-3 * s(2 * t), look, 5 * s(t) + look * .25)), "eyes": dict(size=(1, max(.08, blink(t, .12, .31, .51, .71, .74)), 1)),
                "antenna": dict(r=(8 * s(3 * t), 0, -look * .5 + 6 * s(2 * t))), "tip": dict(r=(12 * s(3 * t - .1), 0, 0)), "key": dict(r=(0, 0, 360 * t)),
                "arm.L": dict(r=(4 * s(2 * t), 0, -9 - 2 * s(2 * t))), "arm.R": dict(r=(-4 * s(2 * t), 0, 9 + 2 * s(2 * t))), "hand.L": dict(r=(12, 0, 0)), "hand.R": dict(r=(12, 0, 0)),
                "foot.R": dict(r=(tap, 0, 0)), "leg.L": dict(r=(0, 0, -2)), "leg.R": dict(r=(0, 0, 2))}
    def walk(t):  # a proud waddle
        return {"body": dict(r=(-4, 7 * s(t), 9 * c(t)), at=(.02 * -c(t), .03 * hop(2 * t + .5), 0)), "head": dict(r=(3 * s(2 * t), -7 * s(t), -13 * c(t))),
                "antenna": dict(r=(14 * s(2 * t - .15), 0, 16 * c(t - .12))), "tip": dict(r=(20 * s(2 * t - .25), 0, 14 * c(t - .2))), "key": dict(r=(0, 0, 720 * t)),
                "leg.L": dict(r=(36 * s(t), 0, 0)), "leg.R": dict(r=(-36 * s(t), 0, 0)), "foot.L": dict(r=(-34 * max(0, c(t)), 0, 0)), "foot.R": dict(r=(-34 * max(0, -c(t)), 0, 0)),
                "arm.L": dict(r=(-44 * s(t), 0, -14)), "arm.R": dict(r=(44 * s(t), 0, 14)), "hand.L": dict(r=(28 - 14 * s(t), 0, 0)), "hand.R": dict(r=(28 + 14 * s(t), 0, 0))}
    def run(t):  # arms trailing behind like a plane
        f = 5 * s(2 * t)
        return {"body": dict(r=(-24, 6 * s(t), 4 * c(t)), at=(0, .05 * hop(2 * t + .5), 0)), "head": dict(r=(18 + f * .6, -6 * s(t), -4 * c(t))), "eyes": dict(size=(1.1, .72, 1)),
                "antenna": dict(r=(42 + 10 * s(2 * t), 0, 6 * s(4 * t))), "tip": dict(r=(24 + 14 * s(2 * t - .1), 0, 0)), "key": dict(r=(0, 0, 1440 * t)),
                "leg.L": dict(r=(24 + 58 * s(t), 0, 0)), "leg.R": dict(r=(24 - 58 * s(t), 0, 0)), "foot.L": dict(r=(-30 - 52 * max(0, c(t)), 0, 0)), "foot.R": dict(r=(-30 - 52 * max(0, -c(t)), 0, 0)),
                "arm.L": dict(r=(-78 + f, 0, -24)), "arm.R": dict(r=(-78 - f, 0, 24)), "hand.L": dict(r=(-8 + 10 * s(4 * t), 0, 0)), "hand.R": dict(r=(-8 - 10 * s(4 * t), 0, 0))}
    def jump(t):
        k = ease(min(1, t * 1.8)); back = 1 - k
        return {"body": dict(r=(-10 * back + 4 * k, 0, 0), size=(1 - .10 * math.sin(math.pi * t), 1 + .20 * math.sin(math.pi * t), 1 - .10 * math.sin(math.pi * t))), "head": dict(r=(14 * k, 0, 0)),
                "eyes": dict(size=(1.1, 1.15, 1)), "antenna": dict(r=(0, 0, 0), size=(1, 1 + .5 * k, 1)), "leg.L": dict(r=(50 * k, 0, -6)), "leg.R": dict(r=(18 * k, 0, 6)), "foot.L": dict(r=(-80 * k, 0, 0)), "foot.R": dict(r=(-46 * k, 0, 0)),
                "arm.L": dict(r=(168 * k, 0, -12)), "arm.R": dict(r=(168 * k, 0, 12)), "hand.L": dict(r=(10, 0, 0)), "hand.R": dict(r=(10, 0, 0))}
    def fall(t):  # flapping does not help, but it is worth a try
        flap = 48 * s(2 * t)
        return {"body": dict(r=(8, 5 * s(t), 6 * s(t))), "head": dict(r=(-22, 9 * s(2 * t), 0)), "eyes": dict(size=(1.25, 1.4, 1)), "antenna": dict(r=(10 * s(4 * t), 0, 10 * c(4 * t)), size=(1, 1.7, 1)), "key": dict(r=(0, 0, -720 * t)),
                "arm.L": dict(r=(0, 0, -98 + flap)), "arm.R": dict(r=(0, 0, 98 - flap)), "hand.L": dict(r=(0, 0, -22 + flap * .6)), "hand.R": dict(r=(0, 0, 22 - flap * .6)),
                "leg.L": dict(r=(10 + 40 * s(2 * t), 0, -10)), "leg.R": dict(r=(10 - 40 * s(2 * t), 0, 10)), "foot.L": dict(r=(-40 + 26 * c(2 * t), 0, 0)), "foot.R": dict(r=(-40 - 26 * c(2 * t), 0, 0))}
    def land(t):
        q = (1 - t) ** 2 * math.cos(t * 9)
        return {"body": dict(r=(-14 * q, 0, 0), at=(0, -.10 * q, 0), size=(1 + .20 * q, 1 - .30 * q, 1 + .20 * q)), "head": dict(r=(-10 * q, 0, 0), at=(0, -.04 * q, 0)), "eyes": dict(size=(1.15, max(.1, 1 - .9 * q), 1)),
                "antenna": dict(r=(50 * (1 - t) * math.sin(t * 22), 0, 0)), "leg.L": dict(r=(44 * q, 0, -14 * q)), "leg.R": dict(r=(44 * q, 0, 14 * q)), "foot.L": dict(r=(-52 * q, 0, 0)), "foot.R": dict(r=(-52 * q, 0, 0)),
                "arm.L": dict(r=(0, 0, -10 - 52 * max(0, q))), "arm.R": dict(r=(0, 0, 10 + 52 * max(0, q)))}
    def dizzy(t):
        k = 1 - t
        return {"body": dict(r=(9 * k * s(2 * t), 0, 9 * k * c(2 * t))), "head": dict(r=(20 * k * c(2 * t), 0, 20 * k * s(2 * t))), "eyes": dict(r=(0, 0, 720 * ease(t)), size=(.8, .8, 1)),
                "antenna": dict(r=(36 * k * c(3 * t), 0, 36 * k * s(3 * t))), "arm.L": dict(r=(0, 0, -30 * k - 8)), "arm.R": dict(r=(0, 0, 30 * k + 8)), "leg.L": dict(r=(14 * k * s(2 * t), 0, -4)), "leg.R": dict(r=(-14 * k * s(2 * t), 0, 4))}
    def dance(t):  # two bars: sway with the arms up, then spin with a kick
        b = t * 8  # beats
        if t < .5:
            side = s(b / 2); up = hop(b)
            return {"body": dict(r=(0, 12 * side, 12 * side), at=(.05 * -side, .05 * up, 0)), "head": dict(r=(-6 + 12 * up, 0, -22 * side)), "eyes": dict(size=(1, .35 if up > .55 else 1, 1)), "antenna": dict(r=(0, 0, 34 * c(b / 2))), "tip": dict(r=(0, 0, 30 * c(b / 2 - .1))), "key": dict(r=(0, 0, 1440 * t)),
                    "arm.L": dict(r=(0, 0, -150 + 34 * side)), "arm.R": dict(r=(0, 0, 150 + 34 * side)), "hand.L": dict(r=(0, 0, 26 * c(b / 2))), "hand.R": dict(r=(0, 0, 26 * c(b / 2))),
                    "leg.L": dict(r=(0, 0, -8 - 9 * side)), "leg.R": dict(r=(0, 0, 8 - 9 * side)), "foot.L": dict(r=(20 * max(0, side), 0, 0)), "foot.R": dict(r=(20 * max(0, -side), 0, 0))}
        u = (t - .5) * 2; spin = ease(min(1, u * 1.5)); w = max(0, min(1, (u - .62) / .1)); up = math.sin(math.pi * min(1, u * 1.5))
        return {"root": dict(r=(0, 720 * spin, 0), at=(0, .20 * up, 0)), "body": dict(r=(10 * w, 0, 0)), "head": dict(r=(-4 + 14 * w, 0, 12 * w)), "eyes": dict(size=(1, 1 - .7 * w * (1 if u < .92 else 0), 1)), "antenna": dict(r=(30 * up, 0, 0)), "key": dict(r=(0, 0, 1440 * t)),
                "arm.L": dict(r=(20 * w, 0, -90 + 40 * w)), "arm.R": dict(r=(150 * w, 0, 90 * (1 - w) + 20)), "hand.L": dict(r=(0, 0, -60 * w)), "hand.R": dict(r=(0, 0, 14 * s(u * 5) * w)),
                "leg.L": dict(r=(0, 0, -6)), "leg.R": dict(r=(64 * w, 0, 8)), "foot.R": dict(r=(-10 * w, 0, 0)), "foot.L": dict(r=(0, 0, 0))}
    clips = dict(idle=(idle, 5.0), walk=(walk, .72), run=(run, .46), jump=(jump, .42), fall=(fall, .50), land=(land, .42), dizzy=(dizzy, 1.3), dance=(dance, 3.75))
    fps = bpy.context.scene.render.fps = 30
    rig.animation_data_create()
    for name, (pose, seconds) in clips.items():
        action = bpy.data.actions.new(name); rig.animation_data.action = action
        frames = max(6, round(seconds * fps))
        for f in range(frames + 1):
            now = pose(f / frames)
            for b in rig.pose.bones:
                b.rotation_mode = "XYZ"
                k = now.get(b.name, {})
                b.rotation_euler = [math.radians(a) for a in k.get("r", (0, 0, 0))]
                b.location = k.get("at", (0, 0, 0)); b.scale = k.get("size", (1, 1, 1))
                # Time scaled so that the clip has exactly the intended length.
                at = 1 + f * seconds * fps / frames
                for p in ("rotation_euler", "location", "scale"): b.keyframe_insert(p, frame=at)
        track = rig.animation_data.nla_tracks.new(); track.name = name
        strip = track.strips.new(name, 1, action); strip.name = name
        rig.animation_data.action = None; track.mute = True
    for t in rig.animation_data.nla_tracks: t.mute = False
    for b in rig.pose.bones: b.rotation_euler = (0, 0, 0); b.location = (0, 0, 0); b.scale = (1, 1, 1)

# ----------------------------------------------------------------------- gun
def gun():
    reset()
    b = [ring((0, 0, 0), .078, .011, "cream"), ring((0, .15, 0), .070, .010, "cream"), ring((0, -.018, 0), .080, .005, "shell2")]
    for a in (90, 210, 330):
        x, z = math.cos(math.radians(a)), math.sin(math.radians(a))
        b += [tube((x * .080, -.02, z * .080), (x * .072, .17, z * .072), .0075, "slate", sides=12), tube((x * .072, .165, z * .072), (x * .034, .275, z * .034), .008, "steel", .005, sides=12), ball((x * .034, .275, z * .034), .017, "shell2", detail=12)]
    b += [box((0, .055, -.105), (.045, .19, .035), "shell", .012), box((0, -.005, -.165), (.036, .052, .12), "ink", .014, (14, 0, 0)), ring((0, .055, -.142), .026, .005, "slate", (1, 0, 0), 24, 8), tube((0, .075, -.128), (0, .062, -.15), .005, "steel", sides=8),
          tube((.05, .02, -.098), (.05, .10, -.098), .018, "slate", bevel=.004, sides=16), box((-.03, .055, -.105), (.02, .10, .022), "shell2", .006)]
    occlude(b, reach=.05); export([join(b, "gun")], "gun/gun.glb")
    g = [ball((0, .262, 0), .030, "glow", detail=16), tube((.05, .035, -.0975), (.05, .085, -.0975), .0195, "glow", sides=16)]
    export([join(g, "gun_glow")], "gun/gun_glow.glb")
    # The strip. Its shader computes the shape from UV (x along the loop, y
    # across) and turns it; this is the same shape at rest, for bounds.
    N, M, R, W = 160, 8, .047, .040
    bm = bmesh.new(); uvl = bm.loops.layers.uv.new("uv"); grid = []
    for i in range(N + 1):
        t = 2 * math.pi * i / N; row = []
        for j in range(M + 1):
            w = (j / M - .5) * W; a = t / 2; r = R + w * math.cos(a)
            row.append((bm.verts.new((r * math.cos(t), -w * math.sin(a), r * math.sin(t))), (i / N, j / M)))
        grid.append(row)
    for i in range(N):
        for j in range(M):
            q = [grid[i][j], grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]]
            f = bm.faces.new([v for v, _ in q])
            for l, (_, uv) in zip(f.loops, q): l[uvl].uv = (uv[0], 1 - uv[1])  # glTF flips V
    me = bpy.data.meshes.new("moebius"); bm.to_mesh(me); o = bpy.data.objects.new("moebius", me); bpy.context.collection.objects.link(o)
    me.materials.append(material("glow")); me.shade_smooth()
    export([o], "gun/moebius.glb"); save("gun")

# --------------------------------------------------------------------- props
def props():
    reset(); made = {}
    def model(name, parts, ao=.12):
        occlude(parts, reach=ao); made[name] = join(parts, name); export([made[name]], f"props/{name}.glb")
    def light(name, parts): made[name] = join(parts, name); export([made[name]], f"props/{name}.glb")
    # A power cell with a face, .7 m. Asleep until somebody needs it.
    c = [box((0, 0, 0), (.62, .62, .62), "cream", .07, segments=4)]
    for x in (-1, 1):
        for y in (-1, 1):
            c += [box((x * .265, y * .265, 0), (.16, .16, .70), "shell", .035), box((x * .265, 0, y * .265), (.15, .56, .15), "shell2", .03), box((0, x * .265, y * .265), (.56, .15, .15), "shell2", .03)]
    for s in (-1, 1): c += [box((0, s * .305, 0), (.34, .03, .30), "screen", .03), box((s * .305, 0, 0), (.03, .34, .30), "screen", .03)]
    model("cell", c, .16)
    f = []
    for s in (-1, 1): f += [ring((s * .075, .325, .02), .030, .008, "glow", (0, 1, 0), 20, 6)]
    f += [tube((-.03, .325, -.06), (.03, .325, -.06), .008, "glow", sides=8)]
    for s in (-1, 1): f += [box((s * .325, 0, 0), (.012, .20, .035), "glow", .005), box((0, -.325, 0), (.20, .012, .035), "glow", .005)]
    f += [box((0, 0, .315), (.20, .20, .012), "glow", .005)]
    light("cell_glow", f)
    # Pressure pad
    model("pad_base", [tube((0, 0, 0), (0, 0, .07), .78, "slate", .72, .015, 48), ring((0, 0, .075), .66, .035, "shell2", (0, 0, 1), 56, 10)])
    model("pad_plate", [tube((0, 0, -.05), (0, 0, .055), .57, "cream", .55, .02, 48), tube((0, 0, .05), (0, 0, .066), .20, "slate", bevel=.006, sides=32)])
    light("pad_glow", [ring((0, 0, .06), .40, .016, "glow", (0, 0, 1), 48, 8)])
    # Door, 2 x 2.6 m, in two halves that meet in the middle (origin at their edge)
    model("door_frame", [box((-1.13, 0, 1.38), (.26, .56, 2.76), "slate", .04), box((1.13, 0, 1.38), (.26, .56, 2.76), "slate", .04), box((0, 0, 2.74), (2.52, .56, .26), "slate", .04),
                         box((-1.13, .285, 1.4), (.12, .03, 1.8), "shell", .012), box((1.13, .285, 1.4), (.12, .03, 1.8), "shell", .012), box((-1.13, -.285, 1.4), (.12, .03, 1.8), "shell", .012), box((1.13, -.285, 1.4), (.12, .03, 1.8), "shell", .012)], .3)
    leaf = [box((.5, 0, 1.3), (1.0, .22, 2.6), "cream", .03), box((.5, 0, .45), (.80, .25, .5), "shell", .05), box((.5, 0, 2.15), (.80, .25, .5), "shell", .05), tube((.42, -.14, 1.3), (.42, .14, 1.3), .30, "slate", bevel=.02, sides=40), box((.04, 0, 1.3), (.08, .25, 2.6), "ink", .015)]
    model("door_leaf", leaf, .2)
    light("door_glow", [ring((.42, s * .14, 1.3), .20, .022, "glow", (0, 1, 0), 40, 8) for s in (-1, 1)] + [ball((.42, s * .14, 1.3), (.13, .05, .13), "glow") for s in (-1, 1)])
    # Floating platform, 2 x 2 m, top at 0
    model("platform", [box((0, 0, -.09), (2, 2, .18), "cream", .05), box((0, 0, -.015), (1.62, 1.62, .034), "slate", .012), tube((0, 0, -.18), (0, 0, -.42), .55, "slate", .22, .03, 32), ring((0, 0, -.20), .60, .05, "shell2", (0, 0, 1), 40, 10)], .25)
    light("platform_glow", [ball((0, 0, -.44), (.40, .40, .22), "glow"), ring((0, 0, .002), .55, .02, "glow", (0, 0, 1), 48, 6)])
    # The finale
    stage = [tube((0, 0, 0), (0, 0, .22), 1.9, "ink", 1.85, .02, 64), tube((0, 0, .20), (0, 0, .26), 1.72, "slate", bevel=.015, sides=64)]
    model("stage", stage, .2)
    light("stage_glow", [ring((0, 0, .235), 1.80, .028, "glow", (0, 0, 1), 72, 8)])
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20, ring_count=12, radius=.42); d = finish(bpy.context.object, "white", angle=1)
    model("disco", [d, tube((0, 0, .40), (0, 0, .50), .06, "steel", bevel=.01)], .02)
    cake = [tube((0, 0, 0), (0, 0, .03), .42, "white", bevel=.008, sides=48), tube((0, 0, .03), (0, 0, .20), .33, "wood", bevel=.02, sides=48), tube((0, 0, .19), (0, 0, .235), .345, "pink", bevel=.018, sides=48), tube((0, 0, .23), (0, 0, .36), .20, "wood", bevel=.02, sides=40), tube((0, 0, .35), (0, 0, .39), .215, "cream", bevel=.016, sides=40)]
    for i in range(9): a = 2 * math.pi * i / 9; cake += [ball((.335 * math.cos(a), .335 * math.sin(a), .19 - .015 * (i % 3)), (.05, .05, .11), "pink", detail=12), ball((.27 * math.cos(a), .27 * math.sin(a), .255), .055, "red", detail=12)]
    cake += [tube((0, 0, .38), (0, 0, .50), .014, "mint", sides=12), ring((0, 0, .40), .05, .014, "steel", (0, 0, 1), 6, 6)]
    model("cake", cake, .08); light("cake_glow", [ball((0, 0, .535), (.03, .03, .06), "glow", detail=12)])
    # Things to look at
    model("pipe", [tube((0, 0, 0), (0, 0, 2), .13, "steel", sides=24), ring((0, 0, .15), .14, .035, "shell2", (0, 0, 1), 28, 8), ring((0, 0, 1.85), .14, .035, "shell2", (0, 0, 1), 28, 8)], .12)
    model("lamp", [box((0, 0, 0), (1.3, .34, .10), "slate", .03)], .1); light("lamp_glow", [box((0, 0, -.05), (1.14, .20, .03), "glow", .012)])
    model("step", [box((0, 0, -.25), (1.6, 1.6, .5), "cream", .05), box((0, 0, -.44), (1.66, 1.66, .14), "shell", .04), box((0, 0, -.01), (1.3, 1.3, .035), "slate", .012)], .25)
    for i, o in enumerate(made.values()): o.location.x = i * 3
    save("props")

robot(); gun(); props()
print("ART OK")
