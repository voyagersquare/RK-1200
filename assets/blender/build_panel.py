# RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
"""
Procedurally builds the RK-1200 front panel in Blender from assets/panel/layout.json and
renders the image layers the application composites at run time.

    blender -b -P assets/blender/build_panel.py -- \
        --layout assets/panel/layout.json --out assets/panel/render \
        [--scale 2] [--samples 128] [--preview] [--save-blend panel.blend]

Outputs (in --out):
    panel_base.jpg     whole panel, controls at rest, LEDs off, no fader caps / knob caps
    panel_pressed.jpg  same, with every button and pad pushed in (cropped per control)
    panel_leds.jpg     same as base with every LED lit (cropped per LED)
    fader_cap.png      one fader cap with its shadow, transparent background
    knob_<id>.png      vertical film strip of a knob through its rotation
    manifest.json      pixel scale and sprite geometry for the app
"""

import argparse
import json
import math
import os
import sys

import bmesh
import bpy
from mathutils import Vector

# ----------------------------------------------------------------------------------------
# Arguments and layout
# ----------------------------------------------------------------------------------------

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
ap = argparse.ArgumentParser()
ap.add_argument("--layout", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--scale", type=float, default=2.0, help="output pixels per design unit")
ap.add_argument("--samples", type=int, default=128)
ap.add_argument("--knob-frames", type=int, default=64)
ap.add_argument("--preview", action="store_true", help="render only panel_base, quickly")
ap.add_argument("--passes", default="base,pressed,leds,sprites",
                help="comma-separated subset of: base, pressed, leds, sprites")
ap.add_argument("--save-blend", default="")
ap.add_argument("--denoise", action="store_true", help="use OpenImageDenoise (official builds)")
ap.add_argument("--font", default="")
ap.add_argument("--font-bold", default="")
args = ap.parse_args(argv)

with open(args.layout, "r", encoding="utf-8") as f:
    L = json.load(f)

os.makedirs(args.out, exist_ok=True)

DW = L["design"]["width"]
DH = L["design"]["height"]
MM = L["design"]["mmPerUnit"]          # millimetres per design unit
PANEL_W = DW * MM
PANEL_H = DH * MM

PLATE_Z = 1.0                           # top of the faceplate (mm)


def P(u, v, z=0.0):
    """Design units (origin top-left, y down) → world millimetres (origin centre, y up)."""
    return Vector(((u - DW / 2) * MM, (DH / 2 - v) * MM, z))


def D(units):
    return units * MM


# ----------------------------------------------------------------------------------------
# Scene setup
# ----------------------------------------------------------------------------------------

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 0.001

scene.render.engine = "CYCLES"
scene.cycles.device = "CPU"
scene.cycles.samples = 24 if args.preview else args.samples
scene.cycles.use_adaptive_sampling = True
scene.cycles.max_bounces = 6
scene.cycles.use_denoising = bool(args.denoise)
if args.denoise:
    scene.cycles.denoiser = "OPENIMAGEDENOISE"

scene.view_settings.view_transform = "Standard"
scene.view_settings.look = "None"
scene.view_settings.exposure = 0.0
scene.render.resolution_percentage = 100

world = bpy.data.worlds.new("World")
scene.world = world
world.use_nodes = True
bg = world.node_tree.nodes["Background"]
bg.inputs[0].default_value = (0.62, 0.64, 0.66, 1.0)
bg.inputs[1].default_value = 0.12


def find_font(paths):
    for p in paths:
        if p and os.path.exists(p):
            return bpy.data.fonts.load(p)
    return None


FONT = find_font([args.font,
                  "/usr/share/fonts/opentype/inter/Inter-Medium.otf",
                  "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"])
FONT_TITLE = find_font(["/usr/share/fonts/opentype/inter/Inter-ExtraBold.otf",
                        "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"])
FONT_BOLD = find_font([args.font_bold,
                       "/usr/share/fonts/opentype/inter/Inter-Bold.otf",
                       "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf"])

# ----------------------------------------------------------------------------------------
# Materials
# ----------------------------------------------------------------------------------------


def srgb(hex_colour):
    hex_colour = hex_colour.lstrip("#")
    c = [int(hex_colour[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    return tuple(((x + 0.055) / 1.055) ** 2.4 if x > 0.04045 else x / 12.92 for x in c) + (1.0,)


def material(name, colour, roughness=0.5, specular=0.5, metallic=0.0, coat=0.0,
             emission=None, strength=0.0, bump=0.0):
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
    if emission is not None:
        for key in ("Emission Color", "Emission"):
            if key in bsdf.inputs:
                bsdf.inputs[key].default_value = srgb(emission)
                break
        bsdf.inputs["Emission Strength"].default_value = strength
    if bump > 0.0:
        # Fine noise: the slightly textured finish of painted metal and moulded plastic.
        tex = nt.nodes.new("ShaderNodeTexNoise")
        tex.inputs["Scale"].default_value = 2.5
        tex.inputs["Detail"].default_value = 12.0
        bmp = nt.nodes.new("ShaderNodeBump")
        bmp.inputs["Strength"].default_value = bump
        bmp.inputs["Distance"].default_value = 0.02
        nt.links.new(tex.outputs["Fac"], bmp.inputs["Height"])
        nt.links.new(bmp.outputs["Normal"], bsdf.inputs["Normal"])
    return m


MAT = {
    "case":      material("Case", "#33373a", roughness=0.62, specular=0.35, bump=0.15),
    "plate":     material("Plate", "#4a4e51", roughness=0.7, specular=0.3, bump=0.08),
    "strip":     material("Strip", "#c9cbcc", roughness=0.55, specular=0.35, bump=0.05),
    "print":     material("Print", "#eceeee", roughness=0.6, specular=0.3),
    "printDark": material("PrintDark", "#1b1c1d", roughness=0.5, specular=0.3),
    "printGrey": material("PrintGrey", "#5a5d60", roughness=0.6, specular=0.3),
    "blue":      material("Blue", "#3f78c4", roughness=0.55, specular=0.3),
    "scale":     material("Scale", "#a9adb0", roughness=0.6, specular=0.3),
    "cream":     material("Cream", "#efeadc", roughness=0.42, specular=0.45, bump=0.05),
    "red":       material("Red", "#d0283c", roughness=0.4, specular=0.5, bump=0.05),
    "pad":       material("Pad", "#171819", roughness=0.55, specular=0.45, bump=0.25),
    "padRim":    material("PadRim", "#2b2d2f", roughness=0.5, specular=0.4),
    "well":      material("Well", "#0b0b0c", roughness=0.8, specular=0.2),
    "slot":      material("Slot", "#060607", roughness=0.9, specular=0.1),
    "knob":      material("Knob", "#121314", roughness=0.32, specular=0.5, coat=0.3),
    "pointer":   material("Pointer", "#f2f2f0", roughness=0.4, specular=0.4),
    "capBody":   material("CapBody", "#141516", roughness=0.45, specular=0.5),
    "capTop":    material("CapTop", "#f4f3ef", roughness=0.35, specular=0.5),
    "bezel":     material("Bezel", "#0d0e0f", roughness=0.25, specular=0.6, coat=0.6),
    "lcd":       material("LCD", "#46bff7", roughness=0.25, specular=0.5,
                          emission="#46bff7", strength=1.6),
    "ledOff":    material("LedOff", "#5a1010", roughness=0.15, specular=0.8),
    "ledOn":     material("LedOn", "#ff3b2a", roughness=0.15, specular=0.8,
                          emission="#ff2a1a", strength=12.0),
}

# ----------------------------------------------------------------------------------------
# Geometry helpers
# ----------------------------------------------------------------------------------------

COLLECTIONS = {}


def collection(name):
    if name not in COLLECTIONS:
        c = bpy.data.collections.new(name)
        scene.collection.children.link(c)
        COLLECTIONS[name] = c
    return COLLECTIONS[name]


def link(obj, coll="static"):
    collection(coll).objects.link(obj)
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


def slab(name, centre, w, h, depth, mat, radius=0.0, bevel=0.0, bevel_segs=3, coll="static",
         taper=1.0):
    """Rounded-rectangle prism from z=centre.z-depth… to centre.z (top face at centre.z)."""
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
        mod.segments = bevel_segs
        mod.limit_method = "ANGLE"
        mod.angle_limit = math.radians(50)
        mod.harden_normals = False
    for p in obj.data.polygons:
        p.use_smooth = False
    return link(obj, coll)


def cylinder(name, centre, radius, depth, mat, top_radius=None, verts=96, bevel=0.0,
             coll="static"):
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
    obj.data.shade_smooth() if hasattr(obj.data, "shade_smooth") else None
    return link(obj, coll)


def dome(name, centre, radius, height, mat, coll="static"):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=32, ring_count=16, radius=radius,
                                         location=(0, 0, 0))
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = (1.0, 1.0, height / radius)
    obj.location = centre
    obj.data.materials.append(mat)
    bpy.ops.object.shade_smooth()
    for c in obj.users_collection:
        c.objects.unlink(obj)
    return link(obj, coll)


def text(body, u, v, size_units, mat, align="center", bold=False, condense=0.82, z=None,
         coll="static", spacing=1.0, font=None):
    curve = bpy.data.curves.new("txt", "FONT")
    curve.body = body
    font = font or (FONT_BOLD if bold and FONT_BOLD else FONT)
    if font:
        curve.font = font
    curve.size = D(size_units)
    curve.align_x = {"left": "LEFT", "center": "CENTER", "right": "RIGHT"}[align]
    curve.align_y = "CENTER"
    curve.space_character = spacing
    obj = bpy.data.objects.new("txt_" + body[:12], curve)
    obj.location = P(u, v, (PLATE_Z + 0.012) if z is None else z)
    obj.scale = (condense, 1.0, 1.0)
    obj.data.materials.append(mat)
    return link(obj, coll)


def flat_rect(name, u0, v0, u1, v1, z, mat, radius_units=0.0, coll="static"):
    c = P((u0 + u1) / 2, (v0 + v1) / 2, z)
    return slab(name, c, D(abs(u1 - u0)), D(abs(v1 - v0)), 0.01, mat, radius=D(radius_units),
                coll=coll)


# ----------------------------------------------------------------------------------------
# Build the instrument
# ----------------------------------------------------------------------------------------

# Case: a deep tub with softly rounded edges, its top face flush with z = 0.
slab("Case", Vector((0, 0, 0)), PANEL_W, PANEL_H, 60.0, MAT["case"], radius=5.0, bevel=2.2,
     bevel_segs=5)

fp = L["faceplate"]
fp_c = P(fp["x"] + fp["w"] / 2, fp["y"] + fp["h"] / 2, PLATE_Z)
slab("Faceplate", fp_c, D(fp["w"]), D(fp["h"]), 1.2, MAT["plate"], radius=D(fp["radius"]),
     bevel=0.35)

# Light-grey printed strips top and bottom (screen-printed onto the same plate).
top_strip_h = fp["topStrip"]
bot_strip_h = fp["bottomStrip"]
slab("TopStrip", P(fp["x"] + fp["w"] / 2, fp["y"] + top_strip_h / 2, PLATE_Z + 0.006),
     D(fp["w"]), D(top_strip_h), 0.01, MAT["strip"], radius=D(fp["radius"]))
slab("TopStripSquare", P(fp["x"] + fp["w"] / 2, fp["y"] + top_strip_h * 0.75, PLATE_Z + 0.007),
     D(fp["w"]), D(top_strip_h / 2), 0.01, MAT["strip"])
slab("BottomStrip", P(fp["x"] + fp["w"] / 2, fp["y"] + fp["h"] - bot_strip_h / 2, PLATE_Z + 0.006),
     D(fp["w"]), D(bot_strip_h), 0.01, MAT["strip"], radius=D(fp["radius"]))
slab("BottomStripSquare", P(fp["x"] + fp["w"] / 2, fp["y"] + fp["h"] - bot_strip_h * 0.75,
                            PLATE_Z + 0.007),
     D(fp["w"]), D(bot_strip_h / 2), 0.01, MAT["strip"])

# Branding (original wording, not the reference unit's trademarks).
br = L["branding"]
text(br["title"], 118, fp["y"] + top_strip_h * 0.6, 60, MAT["printDark"], align="left",
     condense=0.6, z=PLATE_Z + 0.02, font=FONT_TITLE, spacing=0.92)
text(br["subtitle"], 252, fp["y"] + top_strip_h * 0.71, 9.5, MAT["printDark"], align="left",
     bold=True, condense=0.9, z=PLATE_Z + 0.02)
text(br["maker"], 120, fp["y"] + fp["h"] - bot_strip_h * 0.52, 34, MAT["printGrey"], align="left",
     condense=0.78, z=PLATE_Z + 0.02)

# Blue section rules.
for ln in L["lines"]:
    flat_rect("Rule", ln["x1"], ln["y"] - 1.6, ln["x2"], ln["y"] + 1.6, PLATE_Z + 0.01, MAT["blue"])

# Labels. Small print is scaled up slightly so it stays legible at screen sizes.
SMALL = 1.0  # sizes in layout.json are final
for t in L["text"]:
    if t.get("size", 9) < 18:
        t["size"] = t["size"] * SMALL
    if "list" in t:
        for i, line in enumerate(t["list"]):
            text(line, t["x"], t["y"] + i * t["step"], t["size"], MAT["print"], align=t.get("align", "left"))
    else:
        text(t["t"], t["x"], t["y"], t["size"], MAT["print"], align=t.get("align", "center"),
             bold=t["size"] >= 25, condense=0.8 if t["size"] >= 25 else 0.86)

for tri in L["triangles"]:
    s = D(tri["size"]) / 2
    mesh = bpy.data.meshes.new("tri")
    d = -1 if tri["dir"] == "left" else 1
    mesh.from_pydata([(d * s, 0, 0), (-d * s, s * 0.85, 0), (-d * s, -s * 0.85, 0)], [], [(0, 1, 2)])
    obj = bpy.data.objects.new("Triangle", mesh)
    obj.location = P(tri["x"], tri["y"], PLATE_Z + 0.012)
    obj.data.materials.append(MAT["print"])
    link(obj)

# Fader scale, slots and numbers.
fd = L["faders"]
for i in range(fd["scaleLines"]):
    v = fd["top"] + i * (fd["bottom"] - fd["top"]) / (fd["scaleLines"] - 1)
    flat_rect("Scale", fd["scaleLeft"], v - 0.7, fd["scaleRight"], v + 0.7, PLATE_Z + 0.009, MAT["scale"])

for n, x in enumerate(fd["x"]):
    flat_rect("Slot", x - 3.2, fd["top"] - 6, x + 3.2, fd["bottom"] + 12, PLATE_Z + 0.013, MAT["slot"],
              radius_units=3.0)
    text(str(n + 1), x, L["numberRows"][0]["y"], L["numberRows"][0]["size"] * SMALL, MAT["print"])
    text(str(n + 1), x, L["numberRows"][1]["y"], L["numberRows"][1]["size"] * SMALL, MAT["print"])

# Buttons and pads. Every pressable control gets its own collection entry so it can be
# pushed in for the "pressed" pass.
PRESSABLE = []
for b in L["buttons"]:
    c = P(b["x"], b["y"], PLATE_Z)
    size = D(b["size"])
    style = b["style"]
    if style == "pad":
        slab("PadWell_" + b["id"], c + Vector((0, 0, 0.015)), size * 1.16, size * 1.16, 0.01, MAT["padRim"],
             radius=size * 0.08)
        slab("PadGap_" + b["id"], c + Vector((0, 0, 0.02)), size * 1.06, size * 1.06, 0.01, MAT["well"],
             radius=size * 0.06)
        cap = slab("Pad_" + b["id"], c + Vector((0, 0, 6.0)), size, size, 6.5, MAT["pad"],
                   radius=size * 0.07, bevel=1.4, bevel_segs=5, coll="pressable", taper=0.94)
        cap["travel"] = 2.2
    else:
        slab("Gap_" + b["id"], c + Vector((0, 0, 0.02)), size * 1.12, size * 1.12, 0.01, MAT["well"],
             radius=size * 0.08)
        cap = slab("Btn_" + b["id"], c + Vector((0, 0, 4.5)), size, size, 5.0,
                   MAT["red"] if style == "red" else MAT["cream"], radius=size * 0.06, bevel=0.7,
                   bevel_segs=4, coll="pressable", taper=0.97)
        cap["travel"] = 1.4
    PRESSABLE.append(cap)

# LEDs: a dark bezel ring and a lens whose material is swapped for the lit pass.
LED_LENSES = []
for led in L["leds"]:
    c = P(led["x"], led["y"], PLATE_Z)
    cylinder("LedRing", c + Vector((0, 0, 0.3)), D(5.2), 0.3, MAT["well"], verts=48)
    lens = dome("Led_" + led["id"], c + Vector((0, 0, 0.3)), D(3.6), 1.4, MAT["ledOff"])
    LED_LENSES.append(lens)

# LCD window.
lcd = L["lcd"]
bz = lcd["bezel"]
sc = lcd["screen"]
slab("LcdBezel", P(bz["x"] + bz["w"] / 2, bz["y"] + bz["h"] / 2, PLATE_Z + 0.8), D(bz["w"]), D(bz["h"]),
     0.8, MAT["bezel"], radius=D(4), bevel=0.3)
slab("LcdScreen", P(sc["x"] + sc["w"] / 2, sc["y"] + sc["h"] / 2, PLATE_Z + 0.85), D(sc["w"]), D(sc["h"]),
     0.05, MAT["lcd"], radius=D(1.5))

# Knobs (built at the origin of their own collection so they can be rendered as sprites).
KNOBS = []
for k in L["knobs"]:
    c = P(k["x"], k["y"], PLATE_Z)
    r = D(k["size"]) / 2
    knob = cylinder("Knob_" + k["id"], c + Vector((0, 0, 11.0)), r, 11.0, MAT["knob"], top_radius=r * 0.9,
                    bevel=0.9, coll="knobs")
    ptr = slab("Pointer_" + k["id"], Vector((0, r * 0.45, 0.02)), r * 0.13, r * 0.62, 0.05, MAT["pointer"],
               radius=r * 0.05, coll="knobs")
    ptr.parent = knob
    KNOBS.append((k, knob))

# A fader cap (one, reused as a sprite at every position).
cap_w = D(fd["capWidth"])
cap_h = D(fd["capHeight"])
CAP_HEIGHT = 9.0
cap_body = slab("FaderCap", Vector((0, 0, PLATE_Z + CAP_HEIGHT - 1.2)), cap_w * 0.96, cap_h * 0.9,
                CAP_HEIGHT - 1.2, MAT["capBody"], radius=0.8, bevel=0.5, coll="fader", taper=0.98)
cap_top = slab("FaderCapTop", Vector((0, 0, PLATE_Z + CAP_HEIGHT)), cap_w, cap_h * 0.62, 1.2, MAT["capTop"],
               radius=0.6, bevel=0.35, coll="fader")
cap_line = slab("FaderCapLine", Vector((0, -cap_h * 0.02, PLATE_Z + CAP_HEIGHT + 0.01)), cap_w * 0.98,
                D(2.2), 0.05, MAT["capBody"], coll="fader")
cap_front = slab("FaderCapFront", Vector((0, -cap_h * 0.36, PLATE_Z + CAP_HEIGHT - 0.6)), cap_w * 0.99,
                 cap_h * 0.14, CAP_HEIGHT - 2.0, MAT["capTop"], radius=0.4, bevel=0.3, coll="fader")
for o in (cap_top, cap_line, cap_front):
    o.parent = cap_body
    o.location -= cap_body.location

# ----------------------------------------------------------------------------------------
# Lighting and camera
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
    """Points the orthographic camera straight down at a design-unit rectangle."""
    centre = P((u0 + u1) / 2, (v0 + v1) / 2, 1500.0)
    cam.location = centre
    cam.rotation_euler = (0.0, 0.0, 0.0)
    w, h = D(u1 - u0), D(v1 - v0)
    cam_data.ortho_scale = max(w, h)
    scene.render.resolution_x = int(round(px_w))
    scene.render.resolution_y = int(round(px_h))
    cam_data.sensor_fit = "AUTO"


def set_visible(coll_name, visible):
    if coll_name in COLLECTIONS:
        COLLECTIONS[coll_name].hide_render = not visible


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


# ----------------------------------------------------------------------------------------
# Passes
# ----------------------------------------------------------------------------------------

PASSES = set(x.strip() for x in args.passes.split(","))
manifest_path = os.path.join(args.out, "manifest.json")
manifest = {"design": L["design"], "scale": args.scale, "sprites": {}}
if "sprites" not in PASSES and os.path.exists(manifest_path):
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)
full_w, full_h = DW * args.scale, DH * args.scale

if args.save_blend:
    bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(args.save_blend))

# 1. Base: controls at rest, no moving caps.
set_visible("fader", False)
set_visible("knobs", False)
frame_camera(0, 0, DW, DH, full_w, full_h)
if "base" in PASSES or args.preview:
    render(os.path.join(args.out, "panel_base.jpg"))

if args.preview:
    sys.exit(0)

# 2. Pressed: caps sink into their wells. Seen straight from above that barely changes the
#    silhouette, so the sunken cap also catches less light (darker material variant).
if "pressed" in PASSES:
    sunk = {}
    for obj in PRESSABLE:
        obj.location.z -= obj["travel"]
        base_mat = obj.data.materials[0]
        if base_mat.name not in sunk:
            m = base_mat.copy()
            m.name = base_mat.name + "Sunk"
            bsdf = m.node_tree.nodes["Principled BSDF"]
            col = bsdf.inputs["Base Color"].default_value
            bsdf.inputs["Base Color"].default_value = (col[0] * 0.62, col[1] * 0.62, col[2] * 0.62, 1.0)
            sunk[base_mat.name] = (base_mat, m)
        obj.data.materials[0] = sunk[base_mat.name][1]
    render(os.path.join(args.out, "panel_pressed.jpg"))
    for obj in PRESSABLE:
        obj.location.z += obj["travel"]
        for original, darker in sunk.values():
            if obj.data.materials[0] == darker:
                obj.data.materials[0] = original

# 3. LEDs lit.
if "leds" in PASSES:
    for lens in LED_LENSES:
        lens.data.materials[0] = MAT["ledOn"]
    render(os.path.join(args.out, "panel_leds.jpg"))
    for lens in LED_LENSES:
        lens.data.materials[0] = MAT["ledOff"]

if "sprites" not in PASSES:
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    print("done", flush=True)
    sys.exit(0)

# Sprites are rendered over an invisible shadow catcher so they carry their own shadow.
catcher = slab("ShadowCatcher", Vector((0, 0, PLATE_Z + 0.03)), PANEL_W, PANEL_H, 0.01, MAT["plate"],
               coll="catcher")
catcher.is_shadow_catcher = True
set_visible("static", False)
set_visible("pressable", False)

# 4. Fader cap, centred on the panel origin.
set_visible("fader", True)
cu, cv = DW / 2, DH / 2
sw, sh = fd["capWidth"] * 1.5, fd["capHeight"] * 3.0
frame_camera(cu - sw / 2, cv - sh / 2, cu + sw / 2, cv + sh / 2, sw * args.scale, sh * args.scale)
render(os.path.join(args.out, "fader_cap.png"), transparent=True, fmt="PNG")
manifest["sprites"]["fader_cap"] = {"w": sw, "h": sh}
set_visible("fader", False)

# 5. Knob film strips: -150° … +150°, rendered in place and stitched vertically.
set_visible("knobs", True)
frames = args.knob_frames
for k, knob in KNOBS:
    for _, other in KNOBS:
        other.hide_render = other is not knob
        for ch in other.children:
            ch.hide_render = other is not knob
    span = k["size"] * 1.7
    frame_camera(k["x"] - span / 2, k["y"] - span / 2, k["x"] + span / 2, k["y"] + span / 2,
                 span * args.scale, span * args.scale)
    tiles = []
    for i in range(frames):
        angle = math.radians(150.0 - 300.0 * i / (frames - 1))
        knob.rotation_euler = (0.0, 0.0, angle)
        tile = os.path.join(args.out, f"_tile_{k['id']}_{i:03d}.png")
        render(tile, transparent=True, fmt="PNG")
        tiles.append(tile)

    px = int(round(span * args.scale))
    strip = bpy.data.images.new("strip_" + k["id"], px, px * frames, alpha=True)
    buf = [0.0] * (px * px * frames * 4)
    for i, tile in enumerate(tiles):
        img = bpy.data.images.load(tile)
        pix = list(img.pixels)
        # Blender images are bottom-up: frame 0 must end up at the top of the strip.
        row = frames - 1 - i
        start = row * px * px * 4
        buf[start:start + len(pix)] = pix
        bpy.data.images.remove(img)
        os.remove(tile)
    strip.pixels = buf
    strip.filepath_raw = os.path.join(args.out, f"knob_{k['id']}.png")
    strip.file_format = "PNG"
    strip.save()
    manifest["sprites"]["knob_" + k["id"]] = {"w": span, "h": span, "frames": frames,
                                              "minAngle": -150, "maxAngle": 150}
    knob.rotation_euler = (0.0, 0.0, 0.0)

with open(os.path.join(args.out, "manifest.json"), "w", encoding="utf-8") as f:
    json.dump(manifest, f, indent=2)
print("done", flush=True)
