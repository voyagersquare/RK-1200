# RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
"""
Renders the console (mixer window) graphics in Blender from assets/mixer/mixer_layout.json.

    blender -b -P assets/blender/build_mixer.py -- \
        --layout assets/mixer/mixer_layout.json --out assets/mixer/render [--scale 2] [--samples 64] \
        [--passes console,knobs,buttons,fader]

Outputs (in --out):
    mixer_console.jpg          the channel-strip plates, screws and fader slots (legends are drawn live)
    mixer_knob_<colour>.png    64-frame vertical film strips, -150° … +150°, with their own shadow
    mixer_button_<colour>_up.png / _down.png
    mixer_fader_cap.png
    mixer_manifest.json        sprite sizes in design units
"""

import argparse
import json
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
ap = argparse.ArgumentParser()
ap.add_argument("--layout", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--scale", type=float, default=2.0)
ap.add_argument("--samples", type=int, default=64)
ap.add_argument("--knob-frames", type=int, default=64)
ap.add_argument("--passes", default="console,knobs,buttons,fader")
ap.add_argument("--only-colours", default="")
args = ap.parse_args(argv)

with open(args.layout, "r", encoding="utf-8") as f:
    L = json.load(f)
os.makedirs(args.out, exist_ok=True)

DW = L["design"]["width"]
DH = L["design"]["height"]
MM = L["design"]["mmPerUnit"]
WEAR = float(L.get("wear", 0.0))
PLATE_Z = 1.0


def P(u, v, z=0.0):
    return Vector(((u - DW / 2) * MM, (DH / 2 - v) * MM, z))


def D(units):
    return units * MM


bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 0.001
scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = args.samples
scene.cycles.use_adaptive_sampling = True
scene.cycles.max_bounces = 6
scene.cycles.use_denoising = False
scene.view_settings.view_transform = "Standard"
scene.view_settings.look = "None"
scene.render.resolution_percentage = 100

world = bpy.data.worlds.new("World")
scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.62, 0.64, 0.66, 1.0)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.12

# ----------------------------------------------------------------------------------------
# Materials
# ----------------------------------------------------------------------------------------


def srgb(hex_colour):
    hex_colour = hex_colour.lstrip("#")
    c = [int(hex_colour[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    return tuple(((x + 0.055) / 1.055) ** 2.4 if x > 0.04045 else x / 12.92 for x in c) + (1.0,)


def material(name, colour, roughness=0.5, specular=0.5, metallic=0.0, coat=0.0, bump=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = nt.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = srgb(colour)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    for key in ("Specular IOR Level", "Specular"):
        if key in bsdf.inputs:
            bsdf.inputs[key].default_value = specular
            break
    for key in ("Coat Weight", "Clearcoat"):
        if key in bsdf.inputs:
            bsdf.inputs[key].default_value = coat
            break
    if bump > 0.0:
        tex = nt.nodes.new("ShaderNodeTexNoise")
        tex.inputs["Scale"].default_value = 2.5
        tex.inputs["Detail"].default_value = 12.0
        bmp = nt.nodes.new("ShaderNodeBump")
        bmp.inputs["Strength"].default_value = bump
        bmp.inputs["Distance"].default_value = 0.02
        nt.links.new(tex.outputs["Fac"], bmp.inputs["Height"])
        nt.links.new(bmp.outputs["Normal"], bsdf.inputs["Normal"])
    return m


class Wear:
    """Node helpers for procedural weathering (see build_panel.py for the panel's version)."""

    def __init__(self, mat):
        self.nt = mat.node_tree
        self.n = self.nt.nodes
        self.l = self.nt.links
        self.bsdf = self.n["Principled BSDF"]
        coord = self.n.new("ShaderNodeTexCoord")
        self.obj = coord.outputs["Object"]
        info = self.n.new("ShaderNodeObjectInfo")
        self.rand = self.math("MULTIPLY", info.outputs["Random"], 100.0)

    def math(self, op, a, b=0.0, clamp=False):
        m = self.n.new("ShaderNodeMath")
        m.operation = op
        m.use_clamp = clamp
        for i, v in enumerate((a, b)):
            if hasattr(v, "is_output"):
                self.l.new(v, m.inputs[i])
            else:
                m.inputs[i].default_value = v
        return m.outputs[0]

    def noise(self, scale, detail=6.0, rough=0.55, stretch=(1.0, 1.0, 1.0), rot=0.0, distortion=0.0):
        mp = self.n.new("ShaderNodeMapping")
        self.l.new(self.obj, mp.inputs["Vector"])
        mp.inputs["Scale"].default_value = stretch
        mp.inputs["Rotation"].default_value = (0.0, 0.0, math.radians(rot))
        tx = self.n.new("ShaderNodeTexNoise")
        tx.noise_dimensions = "4D"
        self.l.new(mp.outputs["Vector"], tx.inputs["Vector"])
        self.l.new(self.rand, tx.inputs["W"])
        tx.inputs["Scale"].default_value = scale
        tx.inputs["Detail"].default_value = detail
        tx.inputs["Roughness"].default_value = rough
        tx.inputs["Distortion"].default_value = distortion
        return tx.outputs["Fac"]

    def ramp(self, fac, lo, hi):
        r = self.n.new("ShaderNodeMapRange")
        r.interpolation_type = "SMOOTHSTEP"
        self.l.new(fac, r.inputs["Value"])
        r.inputs["From Min"].default_value = lo
        r.inputs["From Max"].default_value = hi
        return r.outputs["Result"]

    def edges(self, radius):
        bevel = self.n.new("ShaderNodeBevel")
        bevel.inputs["Radius"].default_value = radius
        bevel.samples = 8
        geo = self.n.new("ShaderNodeNewGeometry")
        dot = self.n.new("ShaderNodeVectorMath")
        dot.operation = "DOT_PRODUCT"
        self.l.new(bevel.outputs["Normal"], dot.inputs[0])
        self.l.new(geo.outputs["Normal"], dot.inputs[1])
        return self.ramp(self.math("SUBTRACT", 1.0, dot.outputs["Value"]), 0.002, 0.04)

    def cavity(self, distance):
        ao = self.n.new("ShaderNodeAmbientOcclusion")
        ao.samples = 8
        ao.inputs["Distance"].default_value = distance
        return self.math("SUBTRACT", 1.0, ao.outputs["AO"], clamp=True)

    def lines(self, scale, stretch, rots, width, keep_lo, keep_hi):
        total = None
        for rot in rots:
            n = self.noise(scale, detail=2.0, rough=0.5, stretch=(1.0, stretch, 1.0), rot=rot)
            line = self.ramp(self.math("ABSOLUTE", self.math("SUBTRACT", n, 0.5)), width, 0.0)
            keep = self.ramp(self.noise(scale * 0.5, detail=2.0), keep_lo, keep_hi)
            s = self.math("MULTIPLY", line, keep)
            total = s if total is None else self.math("MAXIMUM", total, s)
        return total

    def base_color(self):
        inp = self.bsdf.inputs["Base Color"]
        if inp.is_linked:
            return inp.links[0].from_socket
        rgb = self.n.new("ShaderNodeRGB")
        rgb.outputs[0].default_value = inp.default_value
        return rgb.outputs[0]

    def mix(self, a, b, fac, blend="MIX"):
        m = self.n.new("ShaderNodeMixRGB")
        m.blend_type = blend
        for sock, v in ((m.inputs["Fac"], fac), (m.inputs["Color1"], a), (m.inputs["Color2"], b)):
            if hasattr(v, "is_output"):
                self.l.new(v, sock)
            elif isinstance(v, str):
                sock.default_value = srgb(v)
            else:
                sock.default_value = v
        return m.outputs["Color"]


def weather(mat, *, grime_hex, grime, scratch_hex, scratch, chip_hex, chips, rough, stains=0.0, flecks=0.0,
            polish=0.0):
    """Light studio wear: dirt in corners, hairline scratches, scuffs, stains and flecks."""
    w = Wear(mat)
    a = WEAR
    col = w.base_color()
    dirt = w.math("ADD", w.math("MULTIPLY", w.cavity(2.0), 0.9),
                  w.math("MULTIPLY", w.ramp(w.noise(0.12, 8.0), 0.45, 0.8), 0.3))
    col = w.mix(col, grime_hex, w.math("MULTIPLY", w.math("MINIMUM", dirt, 1.0), grime * a))
    if stains > 0.0:
        dark = w.ramp(w.noise(0.02, detail=4.0, distortion=0.8), 0.56, 0.76)
        light = w.ramp(w.noise(0.025, detail=4.0, distortion=0.6, rot=40.0), 0.6, 0.8)
        col = w.mix(col, grime_hex, w.math("MULTIPLY", dark, 0.55 * stains * a))
        col = w.mix(col, scratch_hex, w.math("MULTIPLY", light, 0.18 * stains * a))
    if scratch > 0.0:
        long_ = w.lines(0.06, 40.0, (17.0, -48.0, 73.0, 88.0), 0.012, 0.6 - scratch * 0.1 * a, 0.7 - scratch * 0.1 * a)
        micro = w.lines(0.4, 14.0, (5.0, 62.0, -31.0, 118.0), 0.01, 0.6, 0.66)
        col = w.mix(col, scratch_hex, w.math("MULTIPLY", long_, min(1.0, scratch * a)))
        col = w.mix(col, scratch_hex, w.math("MULTIPLY", micro, 0.7 * scratch * a))
    chip = w.math("MULTIPLY", w.edges(0.5), w.ramp(w.noise(0.25, detail=6.0), 0.55 - chips * 0.15 * a, 0.6 - chips * 0.15 * a))
    col = w.mix(col, chip_hex, w.math("MULTIPLY", chip, min(1.0, chips * a * 1.5)))
    if flecks > 0.0:
        lf = w.ramp(w.noise(2.2, detail=3.0), 0.68, 0.72)
        df = w.ramp(w.noise(1.8, detail=3.0, rot=90.0), 0.69, 0.73)
        col = w.mix(col, scratch_hex, w.math("MULTIPLY", lf, 0.8 * flecks * a))
        col = w.mix(col, "#111213", w.math("MULTIPLY", df, 0.6 * flecks * a))
    w.l.new(col, w.bsdf.inputs["Base Color"])
    r = w.math("ADD", rough, w.math("MULTIPLY", w.math("SUBTRACT", w.noise(0.08, 4.0), 0.5), 0.25))
    w.l.new(r, w.bsdf.inputs["Roughness"])


def darker(mat, factor):
    w = Wear(mat)
    w.l.new(w.mix(w.base_color(), (factor, factor, factor, 1.0), 1.0, blend="MULTIPLY"), w.bsdf.inputs["Base Color"])


MAT = {
    "tub":     material("Tub", "#1c1d1f", roughness=0.6, specular=0.3, bump=0.1),
    "plate":   material("Plate", "#33363a", roughness=0.62, specular=0.32, bump=0.06),
    "master":  material("MasterPlate", "#2b2e31", roughness=0.62, specular=0.32, bump=0.06),
    "screw":   material("Screw", "#9a9c9e", roughness=0.35, specular=0.6, metallic=0.9),
    "slot":    material("Slot", "#050506", roughness=0.9, specular=0.1),
    "skirt":   material("Skirt", "#18191b", roughness=0.4, specular=0.5),
    "body":    material("KnobBody", "#2c2e31", roughness=0.35, specular=0.5, coat=0.2),
    "pointer": material("Pointer", "#f4f4f0", roughness=0.4, specular=0.4),
    "btnGrey": material("BtnGrey", "#d6d6cf", roughness=0.45, specular=0.45, bump=0.04),
    "btnRed":  material("BtnRed", "#b8252b", roughness=0.42, specular=0.5, bump=0.04),
    "capBody": material("FaderBody", "#202123", roughness=0.45, specular=0.5),
    "capTop":  material("FaderTop", "#b8babb", roughness=0.38, specular=0.55, metallic=0.25),
    "capLine": material("FaderLine", "#f2f2ee", roughness=0.4, specular=0.4),
    "capGroove": material("FaderGroove", "#55585b", roughness=0.5, specular=0.4),
}

KNOB_COLOURS = {
    "grey":  "#9fa3a7",
    "white": "#e6e6e1",
    "red":   "#b5242a",
    "green": "#2f7d4b",
    "blue":  "#2c5f9f",
    "brown": "#7a4a2a",
    "black": "#232427",
}
for name, hex_ in KNOB_COLOURS.items():
    MAT["cap_" + name] = material("Cap_" + name, hex_, roughness=0.33, specular=0.55, coat=0.35)

if WEAR > 0.0:
    weather(MAT["plate"], grime_hex="#202224", grime=0.6, scratch_hex="#6b6f73", scratch=0.8, chip_hex="#8d9195",
            chips=0.7, rough=0.62, stains=0.8, flecks=0.7)
    weather(MAT["master"], grime_hex="#1c1e20", grime=0.6, scratch_hex="#65696d", scratch=0.8, chip_hex="#8d9195",
            chips=0.7, rough=0.62, stains=0.8, flecks=0.7)
    weather(MAT["tub"], grime_hex="#111213", grime=0.5, scratch_hex="#3c3f42", scratch=0.6, chip_hex="#4b4e51",
            chips=0.5, rough=0.6, stains=0.5)
    weather(MAT["btnGrey"], grime_hex="#8f8a7c", grime=0.5, scratch_hex="#f0efe9", scratch=0.3, chip_hex="#bdbab0",
            chips=0.3, rough=0.45, stains=0.4)
    weather(MAT["capTop"], grime_hex="#5d5f60", grime=0.4, scratch_hex="#e2e3e4", scratch=0.5, chip_hex="#8e9091",
            chips=0.3, rough=0.38)

# ----------------------------------------------------------------------------------------
# Geometry helpers
# ----------------------------------------------------------------------------------------

COLLECTIONS = {}


def link(obj, coll="console"):
    if coll not in COLLECTIONS:
        c = bpy.data.collections.new(coll)
        scene.collection.children.link(c)
        COLLECTIONS[coll] = c
    COLLECTIONS[coll].objects.link(obj)
    return obj


def rounded_rect_points(w, h, r, segs=6):
    r = max(0.0, min(r, w / 2 - 1e-4, h / 2 - 1e-4))
    pts = []
    corners = [(w / 2 - r, h / 2 - r, 0), (-w / 2 + r, h / 2 - r, 90),
               (-w / 2 + r, -h / 2 + r, 180), (w / 2 - r, -h / 2 + r, 270)]
    for cx, cy, start in corners:
        if r <= 0:
            pts.append((cx, cy))
            continue
        for i in range(segs + 1):
            a = math.radians(start + 90.0 * i / segs)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts


def slab(name, centre, w, h, depth, mat, radius=0.0, bevel=0.0, coll="console", taper=1.0):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    pts = rounded_rect_points(w, h, radius)
    bottom = [bm.verts.new((x, y, -depth)) for x, y in pts]
    top = [bm.verts.new((x * taper, y * taper, 0.0)) for x, y in pts]
    bm.faces.new(top)
    bm.faces.new(list(reversed(bottom)))
    n = len(pts)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((bottom[i], bottom[j], top[j], top[i]))
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = centre
    obj.data.materials.append(mat)
    if bevel > 0.0:
        mod = obj.modifiers.new("Bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 3
        mod.limit_method = "ANGLE"
        mod.angle_limit = math.radians(50)
    return link(obj, coll)


def cylinder(name, centre, radius, depth, mat, top_radius=None, verts=96, bevel=0.0, coll="console"):
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    top_radius = radius if top_radius is None else top_radius
    bottom = [bm.verts.new((radius * math.cos(2 * math.pi * i / verts),
                            radius * math.sin(2 * math.pi * i / verts), -depth)) for i in range(verts)]
    top = [bm.verts.new((top_radius * math.cos(2 * math.pi * i / verts),
                         top_radius * math.sin(2 * math.pi * i / verts), 0.0)) for i in range(verts)]
    bm.faces.new(top)
    bm.faces.new(list(reversed(bottom)))
    for i in range(verts):
        j = (i + 1) % verts
        bm.faces.new((bottom[i], bottom[j], top[j], top[i]))
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj.location = centre
    obj.data.materials.append(mat)
    if bevel > 0.0:
        mod = obj.modifiers.new("Bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 4
        mod.limit_method = "ANGLE"
        mod.angle_limit = math.radians(40)
    for p in obj.data.polygons:
        p.use_smooth = len(p.vertices) == 4
    return link(obj, coll)


def screw(u, v):
    c = P(u, v, PLATE_Z)
    head = cylinder("Screw", c + Vector((0, 0, 0.55)), D(5.0), 0.6, MAT["screw"], top_radius=D(4.2), verts=48,
                    bevel=0.12)
    head.rotation_euler = (0, 0, (u * 7.3 + v * 3.1) % 3.14)
    for rot in (0.0, math.pi / 2):
        s = slab("Cross", Vector((0, 0, 0.02)), D(6.4), D(1.3), 0.35, MAT["slot"])
        s.parent = head
        s.rotation_euler = (0, 0, rot)


# ----------------------------------------------------------------------------------------
# Lights and camera (same arrangement as the panel, so shadows agree)
# ----------------------------------------------------------------------------------------

key = bpy.data.lights.new("Key", "AREA")
key.energy = 5.0e6
key.size = 420.0
key_obj = bpy.data.objects.new("Key", key)
key_obj.location = (160.0, -320.0, 650.0)
key_obj.rotation_euler = (Vector((0, 0, 0)) - key_obj.location).to_track_quat("-Z", "Y").to_euler()
link(key_obj, "lights")
fill = bpy.data.lights.new("Fill", "AREA")
fill.energy = 1.6e6
fill.size = 600.0
fill_obj = bpy.data.objects.new("Fill", fill)
fill_obj.location = (-300.0, 260.0, 700.0)
fill_obj.rotation_euler = (Vector((0, 0, 0)) - fill_obj.location).to_track_quat("-Z", "Y").to_euler()
link(fill_obj, "lights")

cam_data = bpy.data.cameras.new("Camera")
cam_data.type = "ORTHO"
cam_data.clip_start = 1.0
cam_data.clip_end = 5000.0
cam = bpy.data.objects.new("Camera", cam_data)
link(cam, "lights")
scene.camera = cam


def frame_camera(u0, v0, u1, v1, px_w, px_h):
    cam.location = P((u0 + u1) / 2, (v0 + v1) / 2, 1500.0)
    cam.rotation_euler = (0.0, 0.0, 0.0)
    cam_data.ortho_scale = max(D(u1 - u0), D(v1 - v0))
    scene.render.resolution_x = int(round(px_w))
    scene.render.resolution_y = int(round(px_h))


def render(path, transparent=False, fmt="JPEG", quality=92):
    scene.render.film_transparent = transparent
    scene.render.image_settings.file_format = fmt
    if fmt == "JPEG":
        scene.render.image_settings.color_mode = "RGB"
        scene.render.image_settings.quality = quality
    else:
        scene.render.image_settings.color_mode = "RGBA"
        scene.render.image_settings.compression = 90
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    print("rendered", path, flush=True)


def only(coll_name):
    for name, c in COLLECTIONS.items():
        c.hide_render = name not in (coll_name, "lights", "catcher")


PASSES = set(x.strip() for x in args.passes.split(","))
manifest_path = os.path.join(args.out, "mixer_manifest.json")
manifest = {"scale": args.scale, "sprites": {}}
if os.path.exists(manifest_path):
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)
manifest["scale"] = args.scale

# ----------------------------------------------------------------------------------------
# 1. Console: tub, one plate per strip (each weathered differently), screws, fader slots
# ----------------------------------------------------------------------------------------

margin, sw, mw, n = L["margin"], L["stripWidth"], L["masterWidth"], L["strips"]
slab("Tub", P(DW / 2, DH / 2, 0.0), D(DW), D(DH), 30.0, MAT["tub"], radius=1.5, bevel=0.8)


def plate(x0, w, mat, fader, name):
    slab(name, P(x0 + w / 2, DH / 2, PLATE_Z), D(w - 1.6), D(DH - 2 * margin), 1.0, mat, radius=D(2.0), bevel=0.25)
    for v in (margin + 9, DH - margin - 9):
        screw(x0 + w / 2, v)
    fx = x0 + w / 2 + fader["offset"]
    slab("Slot", P(fx, (fader["top"] + fader["bottom"]) / 2, PLATE_Z + 0.01), D(5.0),
         D(fader["bottom"] - fader["top"] + 34), 0.02, MAT["slot"], radius=D(2.5))


if "console" in PASSES:
    for i in range(n):
        plate(margin + i * sw, sw, MAT["plate"], L["fader"], f"Plate{i}")
    plate(margin + n * sw, mw, MAT["master"], L["masterFader"], "Master")
    only("console")
    frame_camera(0, 0, DW, DH, DW * args.scale, DH * args.scale)
    render(os.path.join(args.out, "mixer_console.jpg"))
    COLLECTIONS["console"].hide_render = True

# Sprites carry their own shadow from an invisible catcher.
catcher = slab("Catcher", P(DW / 2, DH / 2, PLATE_Z + 0.02), D(DW), D(DH), 0.01, MAT["plate"], coll="catcher")
catcher.is_shadow_catcher = True
CU, CV = DW / 2, DH / 2


def sprite_camera(w_units, h_units):
    frame_camera(CU - w_units / 2, CV - h_units / 2, CU + w_units / 2, CV + h_units / 2,
                 w_units * args.scale, h_units * args.scale)


def stitch(tiles, px_w, px_h, path):
    frames = len(tiles)
    strip = bpy.data.images.new("strip", px_w, px_h * frames, alpha=True)
    buf = [0.0] * (px_w * px_h * frames * 4)
    for i, tile in enumerate(tiles):
        img = bpy.data.images.load(tile)
        pix = list(img.pixels)
        row = frames - 1 - i  # Blender images are bottom-up: frame 0 at the top
        start = row * px_w * px_h * 4
        buf[start:start + len(pix)] = pix
        bpy.data.images.remove(img)
        os.remove(tile)
    strip.pixels = buf
    strip.filepath_raw = path
    strip.file_format = "PNG"
    strip.save()
    bpy.data.images.remove(strip)


# ----------------------------------------------------------------------------------------
# 2. Knobs: dark skirt, dark body, coloured cap, white pointer line
# ----------------------------------------------------------------------------------------

if "knobs" in PASSES:
    R = D(L["knob"]) / 2
    span = L["knob"] * 1.6
    colours = [c for c in KNOB_COLOURS if not args.only_colours or c in args.only_colours.split(",")]
    for colour in colours:
        coll = "knob_" + colour
        c = P(CU, CV, PLATE_Z)
        skirt = cylinder("Skirt", c + Vector((0, 0, 2.2)), R, 2.2, MAT["skirt"], top_radius=R * 0.94, bevel=0.25,
                         coll=coll)
        body = cylinder("Body", c + Vector((0, 0, 9.0)), R * 0.8, 6.8, MAT["body"], top_radius=R * 0.76, bevel=0.5,
                        coll=coll)
        cap = cylinder("Cap", Vector((0, 0, 1.0)), R * 0.72, 1.2, MAT["cap_" + colour], top_radius=R * 0.66,
                       bevel=0.45, coll=coll)
        cap.parent = body
        ptr = slab("Pointer", Vector((0, R * 0.42, 1.02)), R * 0.1, R * 0.5, 0.05, MAT["pointer"], radius=R * 0.04,
                   coll=coll)
        ptr.parent = body
        # Skirt index line, turning with the knob.
        tick = slab("Tick", Vector((0, R * 0.86, -6.75)), R * 0.07, R * 0.16, 0.05, MAT["pointer"], coll=coll)
        tick.parent = body
        only(coll)
        sprite_camera(span, span)
        tiles = []
        for i in range(args.knob_frames):
            angle = math.radians(150.0 - 300.0 * i / (args.knob_frames - 1))
            body.rotation_euler = (0.0, 0.0, angle)
            tile = os.path.join(args.out, f"_tile_{colour}_{i:03d}.png")
            render(tile, transparent=True, fmt="PNG")
            tiles.append(tile)
        px = int(round(span * args.scale))
        stitch(tiles, px, px, os.path.join(args.out, f"mixer_knob_{colour}.png"))
        manifest["sprites"]["knob_" + colour] = {"w": span, "h": span, "frames": args.knob_frames,
                                                  "minAngle": -150, "maxAngle": 150}
        COLLECTIONS[coll].hide_render = True
        del skirt

# ----------------------------------------------------------------------------------------
# 3. Buttons: up and pushed in
# ----------------------------------------------------------------------------------------

if "buttons" in PASSES:
    bw, bh = D(L["button"]["w"]), D(L["button"]["h"])
    for colour, mat in (("grey", MAT["btnGrey"]), ("red", MAT["btnRed"])):
        coll = "button_" + colour
        btn = slab("Btn", P(CU, CV, PLATE_Z + 3.2), bw, bh, 3.2, mat, radius=bh * 0.12, bevel=0.35, coll=coll,
                   taper=0.97)
        only(coll)
        w_units, h_units = L["button"]["w"] * 1.5, L["button"]["h"] * 1.9
        sprite_camera(w_units, h_units)
        render(os.path.join(args.out, f"mixer_button_{colour}_up.png"), transparent=True, fmt="PNG")
        btn.location.z -= 1.6
        pressed = mat.copy()
        darker(pressed, 0.72)
        btn.data.materials[0] = pressed
        render(os.path.join(args.out, f"mixer_button_{colour}_down.png"), transparent=True, fmt="PNG")
        manifest["sprites"]["button_" + colour] = {"w": w_units, "h": h_units}
        COLLECTIONS[coll].hide_render = True

# ----------------------------------------------------------------------------------------
# 4. Fader cap
# ----------------------------------------------------------------------------------------

if "fader" in PASSES:
    fd = L["fader"]
    cw, ch = D(fd["capWidth"]), D(fd["capHeight"])
    H = 9.0
    body = slab("CapBody", P(CU, CV, PLATE_Z + H - 1.4), cw * 0.94, ch * 0.9, H - 1.4, MAT["capBody"],
                radius=0.8, bevel=0.4, coll="fader", taper=0.97)
    top = slab("CapTop", P(CU, CV, PLATE_Z + H), cw, ch, 1.4, MAT["capTop"], radius=1.0, bevel=0.45, coll="fader")
    for dv in (-0.3, 0.3):
        slab("Groove", P(CU, CV + fd["capHeight"] * dv, PLATE_Z + H + 0.01), cw * 0.9, D(1.4), 0.05,
             MAT["capGroove"], coll="fader")
    slab("Line", P(CU, CV, PLATE_Z + H + 0.012), cw * 0.96, D(2.0), 0.05, MAT["capLine"], coll="fader")
    only("fader")
    w_units, h_units = fd["capWidth"] * 1.5, fd["capHeight"] * 2.2
    sprite_camera(w_units, h_units)
    render(os.path.join(args.out, "mixer_fader_cap.png"), transparent=True, fmt="PNG")
    manifest["sprites"]["fader_cap"] = {"w": w_units, "h": h_units}

with open(manifest_path, "w", encoding="utf-8") as f:
    json.dump(manifest, f, indent=2)
print("done", flush=True)
