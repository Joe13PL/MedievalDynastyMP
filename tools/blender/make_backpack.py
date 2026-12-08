"""A backpack for the back, made from a model of somebody else's (a .glb, as Sketchfab gives it) on the MDMP template,
without clicking: the bag turned and sized to the template's back, its own shoulder straps (rigid loops for nobody's
body) taken off and new ones laid over the template's shoulders, round the chest and under the arms, the whole made
lighter, weighted to the bones and exported as GLB for the server.

    blender --background --python tools/blender/make_backpack.py -- mdmp_skeleton.glb bag.glb plecak.glb [preview]

With `preview` it also renders the template wearing it (preview_back.png, preview_side.png, preview_front.png beside
the output) to look at before it goes to the server.

Made for "Vintage Leather Adventurer's Backpack" by Mobashir Tahsin (CC-BY-4.0,
https://sketchfab.com/3d-models/vintage-leather-adventurers-backpack-3b2dba722ab445adae27cdc7c29d5ae3): its back
faces -X, it stands on +Z, and the numbers under BAG are its own. Another bag needs them measured again (the
islands of its mesh and their boxes are printed with MDMP_ISLANDS=1).
"""
import math
import os
import sys

import bmesh
import bpy
import mathutils
from mathutils.bvhtree import BVHTree

args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
template = args[0] if args else "mdmp_skeleton.glb"
source = args[1] if len(args) > 1 else "vintage_leather_adventurers_backpack.glb"
target = args[2] if len(args) > 2 else "plecak.glb"
preview = len(args) > 3 and args[3] == "preview"

# the bag, in its own units (as imported, transforms applied)
BAG = {
    "back": -1.36,         # its back panel (x), the side towards the body
    "centre": 3.1,         # the middle of its width (y)
    "panel_top": 36.95,    # the top of the back panel (z)
    "strap_y": 5.3,        # the straps' attachment, either side of the middle (y)
    "strap_top": 36.0,     # where the straps leave the panel at the top (z)
    "strap_bottom": 17.0,  # and at the bottom (z), above the rolled blanket
    # the loops of its own shoulder straps and their buckles: whole islands of the mesh behind the panel
    "loops": lambda lo, hi: hi.x < 0.0 and lo.x < -2.5,
}
SCALE = 0.016          # of the bag's units to metres: the back panel 0.35 m wide, the whole 0.58 m high
PANEL_TOP = 1.50       # the height of the panel's top on the template (its shoulders are at about 1.5 m)
GAP = 0.02             # between the shirt's back and the panel
TRIANGLES = 40000      # the bag made lighter to about this many
STRAP_WIDTH = 0.04
STRAP_THICK = 0.006
STRAP_GAP = 0.012      # the straps over the shirt
BONE = "spine_03"      # the bag hangs from the chest, stiff
DARKER = 0.5           # the game shows the picture lighter than Blender (one material, cloth): the leather made darker

ARMS = ("upperarm", "lowerarm", "hand", "thumb", "index", "middle", "ring", "pinky", "finger")

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=template)
armature = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
bones = armature.data.bones
world = armature.matrix_world


def place(name):
    return world @ bones[name].head_local


# ---- the template's torso: the shirt (and the trousers at the waist) without the arms ----
# Blender's space here: metres, Z up, the character looks towards -Y, its left is +X.
torso_vertices, torso_faces = [], []
for obj in bpy.context.scene.objects:
    name = obj.name.lower()
    if obj.type != "MESH" or not name.startswith("reference_") or "female" in name:
        continue
    if not any(word in name for word in ("shirt", "pants", "trousers")):
        continue
    groups_of = {g.index: g.name.lower() for g in obj.vertex_groups}
    keep = {}
    for v in obj.data.vertices:
        if v.groups:
            heaviest = max(v.groups, key=lambda g: g.weight)
            if any(word in groups_of.get(heaviest.group, "") for word in ARMS):
                continue
        keep[v.index] = len(torso_vertices)
        torso_vertices.append(obj.matrix_world @ v.co)
    for poly in obj.data.polygons:
        if all(i in keep for i in poly.vertices):
            torso_faces.append([keep[i] for i in poly.vertices])
if not torso_faces:
    raise SystemExit("MDMP: the template has no reference shirt; make it again with tools/skeleton_template.py")
body = BVHTree.FromPolygons(torso_vertices, torso_faces)
spine = place(BONE)
print("MDMP: the torso has", len(torso_vertices), "points")


def near(points, **within):
    """the torso's points within the given distances of x, y, z"""
    out = []
    for p in points:
        if all(abs(getattr(p, axis) - value) <= reach for axis, (value, reach) in within.items()):
            out.append(p)
    return out


def ring(z, angle, out=0.0):
    """the farthest point of the torso at height z in a direction (0 = the front, 90 = its left, 180 = the back)"""
    a = math.radians(angle)
    direction = mathutils.Vector((math.sin(a), -math.cos(a), 0.0))
    best = None
    for p in near(torso_vertices, z=(z, 0.02)):
        d = mathutils.Vector((p.x, p.y - spine.y, 0.0))
        if d.length < 1e-6 or d.normalized().dot(direction) < math.cos(math.radians(8)):
            continue
        if best is None or d.length > best:
            best = d.length
    if best is None:
        raise SystemExit("MDMP: no torso at height %.2f, angle %d" % (z, angle))
    r = best + out
    return mathutils.Vector((direction.x * r, spine.y + direction.y * r, z))


# ---- the bag ----
template_objects = set(bpy.context.scene.objects)
bpy.ops.import_scene.gltf(filepath=source)
parts = [o for o in bpy.context.scene.objects if o not in template_objects and o.type == "MESH"]
empties = [o for o in bpy.context.scene.objects if o not in template_objects and o.type == "EMPTY"]
bpy.ops.object.select_all(action="DESELECT")
for o in parts:
    o.select_set(True)
bpy.context.view_layer.objects.active = parts[0]
bpy.ops.object.join()
bag = bpy.context.view_layer.objects.active
bag.name = "Plecak"
bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
for o in empties:
    bpy.data.objects.remove(o, do_unlink=True)

# its own shoulder straps go: whole islands behind the panel
bm = bmesh.new()
bm.from_mesh(bag.data)
bm.verts.ensure_lookup_table()
uv_layer = bm.loops.layers.uv.active
seen, doomed, strap_uvs = set(), [], []
for v in bm.verts:
    if v.index in seen:
        continue
    stack, island = [v], []
    seen.add(v.index)
    while stack:
        a = stack.pop()
        island.append(a)
        for e in a.link_edges:
            b = e.other_vert(a)
            if b.index not in seen:
                seen.add(b.index)
                stack.append(b)
    lo = mathutils.Vector([min(p.co[i] for p in island) for i in range(3)])
    hi = mathutils.Vector([max(p.co[i] for p in island) for i in range(3)])
    if os.environ.get("MDMP_ISLANDS"):
        print("MDMP island", len(island), tuple(round(c, 2) for c in lo), tuple(round(c, 2) for c in hi))
    if BAG["loops"](lo, hi):
        doomed.extend(island)
        if hi.z - lo.z > 10.0:  # a long piece of strap: its leather for the new straps
            for p in island:
                for loop in p.link_loops:
                    strap_uvs.append(loop[uv_layer].uv.copy())
print("MDMP: the bag's own straps:", len(doomed), "vertices off")
bmesh.ops.delete(bm, geom=doomed, context="VERTS")
bm.to_mesh(bag.data)
bm.free()
if not strap_uvs:
    raise SystemExit("MDMP: no strap found in the bag (BAG['loops'])")
strap_uvs.sort(key=lambda uv: (uv.x, uv.y))
strap_uv = strap_uvs[len(strap_uvs) // 2]

# lighter
triangles = sum(len(p.vertices) - 2 for p in bag.data.polygons)
if triangles > TRIANGLES:
    bpy.context.view_layer.objects.active = bag
    decimate = bag.modifiers.new("Decimate", "DECIMATE")
    decimate.ratio = TRIANGLES / triangles
    bpy.ops.object.modifier_apply(modifier="Decimate")
print("MDMP: the bag has", sum(len(p.vertices) - 2 for p in bag.data.polygons), "triangles")

# turned (its back towards -Y, the character's back), sized and set on the back of the shirt
panel_points = []
turn = mathutils.Matrix.Rotation(math.radians(90), 4, "Z")
size = mathutils.Matrix.Scale(SCALE, 4)
bag.data.transform(size @ turn @ mathutils.Matrix.Translation((0.0, -BAG["centre"], -BAG["panel_top"])))
# the panel (now the bag's side at the least y) on the shirt's back, over the height of the panel
lowest = PANEL_TOP - (BAG["panel_top"] - BAG["strap_bottom"]) * SCALE
back = max(p.y for p in near(torso_vertices, x=(0.0, 0.12)) if lowest <= p.z <= PANEL_TOP)
panel_y = back + GAP
shift = mathutils.Vector((-spine.x * 0.0, panel_y - BAG["back"] * SCALE, PANEL_TOP))
bag.data.transform(mathutils.Matrix.Translation(shift))
bag.data.update()
print("MDMP: the shirt's back at y", round(back, 3), "the panel at", round(panel_y, 3))


def on_bag(y_side, z_bag):
    """a point on the panel's face towards the body: y_side = the bag's own y off its middle, z in its units"""
    return mathutils.Vector((-y_side * SCALE, panel_y - 0.004, PANEL_TOP - (BAG["panel_top"] - z_bag) * SCALE))


# ---- the new straps, laid on the torso ----
def outer(origin, direction):
    """the torso's outer surface seen from origin, looking along direction (None where there is a hole)"""
    hit, _normal, _, _ = body.ray_cast(origin, direction)
    return hit


def resample(path, normals, count):
    """the same line through `count` points the same distance apart, with its normals"""
    lengths = [0.0]
    for a, b in zip(path, path[1:]):
        lengths.append(lengths[-1] + (b - a).length)
    points, turned, j = [], [], 0
    for i in range(count):
        at = lengths[-1] * i / (count - 1)
        while j < len(path) - 2 and lengths[j + 1] < at:
            j += 1
        t = min(1.0, (at - lengths[j]) / max(lengths[j + 1] - lengths[j], 1e-9))
        points.append(path[j].lerp(path[j + 1], t))
        turned.append(normals[j].lerp(normals[j + 1], t).normalized())
    return points, turned


def filled(points):
    """the holes (None) of a row of points filled in from their neighbours"""
    known = [i for i, p in enumerate(points) if p is not None]
    if not known:
        raise SystemExit("MDMP: the strap finds no torso")
    out = []
    for i, p in enumerate(points):
        if p is not None:
            out.append(p)
            continue
        before = max((k for k in known if k < i), default=None)
        after = min((k for k in known if k > i), default=None)
        if before is None or after is None:
            out.append(points[after if before is None else before])
        else:
            out.append(points[before].lerp(points[after], (i - before) / (after - before)))
    return out


def strap_path(side):
    """the middle line of one strap and the way it faces, as on any backpack: from the top of the bag over the
    shoulder, straight down the chest to the ribs, then round the side under the arm to the bottom of the bag.
    Laid by looking at the torso from outside, so a hole in the reference shirt does not move it.
    side +1 = the character's left (+X)"""
    off = STRAP_GAP + STRAP_THICK / 2
    x = side * 0.6 * abs(place("upperarm_l").x)  # between the neck and the shoulder's joint
    column = near(torso_vertices, x=(x, 0.015))
    top = max(column, key=lambda p: p.z)
    centre_z = top.z - 0.10
    level = near(column, z=(centre_z, 0.015))
    centre_y = (max(p.y for p in level) + min(p.y for p in level)) / 2
    low = place("upperarm_l").z - 0.21  # the ribs, below the arm

    # over the shoulder: from the back (straight back) over the top to the front (straight forward)
    arc, arc_normals = [], []
    for k in range(25):
        a = math.radians(180 * k / 24)
        d = mathutils.Vector((0.0, math.cos(a), math.sin(a)))
        centre = mathutils.Vector((x, centre_y, centre_z))
        hit = outer(centre + d * 0.5, -d)
        arc.append(hit + d * off if hit is not None else None)
        arc_normals.append(d)
    arc = filled(arc)
    # straight down the chest
    front, front_normals = [], []
    for k in range(1, 13):
        z = centre_z + (low - centre_z) * k / 12
        hit = outer(mathutils.Vector((x, -1.0, z)), mathutils.Vector((0.0, 1.0, 0.0)))
        front.append(mathutils.Vector((x, hit.y - off, z)) if hit is not None else None)
        front_normals.append(mathutils.Vector((0.0, -1.0, 0.0)))
    front = filled(front)
    # round the side, a little down, to the back
    last = front[-1]
    start = math.degrees(math.atan2(abs(last.x), spine.y - last.y))
    side_points, side_normals = [], []
    for k in range(1, 15):
        a = math.radians(start + (165 - start) * k / 14)
        z = low - 0.05 * k / 14
        d = mathutils.Vector((side * math.sin(a), -math.cos(a), 0.0))
        axis = mathutils.Vector((0.0, spine.y, z))
        hit = outer(axis + d * 0.5, -d)
        side_points.append(hit + d * off if hit is not None else None)
        side_normals.append(d)
    side_points = filled(side_points)

    up = mathutils.Vector((0.0, 1.0, 0.0))
    path = [on_bag(-side * BAG["strap_y"], BAG["strap_top"])] + arc + front + side_points +            [on_bag(-side * BAG["strap_y"], BAG["strap_bottom"])]
    normals = [up] + arc_normals + front_normals + side_normals + [up]
    count = 140
    path, normals = resample(path, normals, count)
    for _ in range(2):  # the corners rounded a little, the ends where they are
        path = [path[0]] + [(path[i - 1] + path[i] * 2 + path[i + 1]) / 4 for i in range(1, count - 1)] + [path[-1]]
    smooth = []
    for i in range(count):
        total = mathutils.Vector()
        for k in range(max(0, i - 3), min(count, i + 4)):
            total += normals[k]
        smooth.append(total.normalized())
    if os.environ.get("MDMP_PATH"):
        for i in range(0, count, 7):
            print("MDMP path", side, i, tuple(round(c, 3) for c in path[i]))
    return path, smooth


def ribbon(path, normals, vertices, faces, uvs):
    """a flat band of leather along the path: four corners at each point"""
    start = len(vertices)
    count = len(path)
    for i, p in enumerate(path):
        tangent = (path[min(i + 1, count - 1)] - path[max(i - 1, 0)]).normalized()
        normal = (normals[i] - tangent * normals[i].dot(tangent)).normalized()
        across = tangent.cross(normal).normalized() * (STRAP_WIDTH / 2)
        lift = normal * (STRAP_THICK / 2)
        for corner in (p - across - lift, p + across - lift, p + across + lift, p - across + lift):
            vertices.append(corner)
            uvs.append(strap_uv)
    for i in range(count - 1):
        a, b = start + i * 4, start + (i + 1) * 4
        for k in range(4):
            k2 = (k + 1) % 4
            faces.append((a + k, a + k2, b + k2, b + k))
    faces.append((start + 3, start + 2, start + 1, start))
    end = start + (count - 1) * 4
    faces.append((end, end + 1, end + 2, end + 3))


vertices, faces, uvs = [], [], []
# the left one laid on the torso, the right one its mirror (the reference shirt is not whole on the right shoulder)
path, normals = strap_path(1)
ribbon(path, normals, vertices, faces, uvs)
mirror = lambda v: mathutils.Vector((-v.x, v.y, v.z))
ribbon([mirror(p) for p in path], [mirror(n) for n in normals], vertices, faces, uvs)
straps_mesh = bpy.data.meshes.new("Szelki")
straps_mesh.from_pydata([tuple(v) for v in vertices], [], faces)
straps_mesh.update()
layer = straps_mesh.uv_layers.new(name="UVMap")
for poly in straps_mesh.polygons:
    for loop in poly.loop_indices:
        layer.data[loop].uv = uvs[straps_mesh.loops[loop].vertex_index]
layer.name = bag.data.uv_layers.active.name  # the bag's name: joined, they keep one layer
straps = bpy.data.objects.new("Szelki", straps_mesh)
bpy.context.scene.collection.objects.link(straps)
straps_mesh.materials.append(bag.data.materials[0])
# flat leather, not a tube: its edges sharp
bpy.context.view_layer.objects.active = straps
straps.modifiers.new("EdgeSplit", "EDGE_SPLIT").split_angle = math.radians(40)
bpy.ops.object.modifier_apply(modifier="EdgeSplit")
strap_count = len(straps.data.vertices)

# straps and bag one mesh, one material
bpy.ops.object.select_all(action="DESELECT")
straps.select_set(True)
bag.select_set(True)
bpy.context.view_layer.objects.active = bag
bpy.ops.object.join()
bpy.ops.object.shade_smooth()
mesh = bag.data

# ---- weights: the bag stiff on the chest; the straps over the shoulders to the collarbones ----
deform = [BONE, "spine_02", "clavicle_l", "clavicle_r"]
segments = {}
for name in deform:
    bone = bones[name]
    tail = world @ (bone.children[0].head_local if bone.children else bone.tail_local)
    segments[name] = (place(name), tail)
groups = {name: bag.vertex_groups.new(name=name) for name in deform}
straps_from = len(mesh.vertices) - strap_count  # joined after the bag
for v in mesh.vertices:
    if v.index < straps_from or v.co.y > panel_y - 0.01:  # the bag, and the straps' ends at it
        groups[BONE].add([v.index], 1.0, "REPLACE")
        continue
    p = v.co
    nearest = []
    for name, (a, b) in segments.items():
        ab = b - a
        t = max(0.0, min(1.0, (p - a).dot(ab) / max(ab.length_squared, 1e-9)))
        nearest.append(((p - (a + ab * t)).length, name))
    nearest.sort()
    chosen = nearest[:2]
    raw = [1.0 / max(d, 0.02) ** 4 for d, _ in chosen]
    total = sum(raw)
    for (d, name), w in zip(chosen, raw):
        groups[name].add([v.index], w / total, "REPLACE")
bag.parent = armature
bag.modifiers.new("Armature", "ARMATURE").object = armature

# the client reads the base colour's picture only: the others would only make the file bigger
material = mesh.materials[0]
nodes = material.node_tree.nodes
for node in list(nodes):
    if node.type == "TEX_IMAGE" and not any(link.to_socket.name == "Base Color" for link in node.outputs["Color"].links):
        nodes.remove(node)
for node in list(nodes):
    if node.type in ("NORMAL_MAP", "SEPARATE_COLOR"):
        nodes.remove(node)
for node in nodes:
    if node.type == "TEX_IMAGE" and node.image:
        old = node.image
        width, height = old.size
        pixels = list(old.pixels)
        for i in range(len(pixels)):
            if i % 4 != 3:
                pixels[i] *= DARKER
        picture = bpy.data.images.new("plecak_diffuse", width, height)
        picture.pixels.foreach_set(pixels)
        picture.file_format = "PNG"
        picture.pack()
        node.image = picture
print("MDMP: the backpack has", len(mesh.vertices), "vertices,",
      sum(len(p.vertices) - 2 for p in mesh.polygons), "triangles")


def render_preview():
    scene = bpy.context.scene
    for obj in scene.objects:
        if obj.type == "MESH" and obj.name.startswith("Reference_"):
            name = obj.name.lower()
            wanted = name in ("reference_male_base", "reference_s_male_torso_shirt_a_norm_01_hands",
                              "reference_s_male_legs_pants_b_norm_01", "reference_s_player_m_head_a")
            obj.hide_render = not wanted
        elif obj.type == "MESH" and obj is not bag:
            obj.hide_render = True
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.color_type = "TEXTURE"
    scene.display.shading.light = "STUDIO"
    scene.render.resolution_x, scene.render.resolution_y = 700, 900
    camera = bpy.data.objects.new("Kamera", bpy.data.cameras.new("Kamera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 1.1
    centre = mathutils.Vector((0.0, 0.0, 1.2))
    folder = os.path.dirname(os.path.abspath(target))
    for name, direction in (("back", (0, 1, 0)), ("side", (1, 0.15, 0)), ("front", (0, -1, 0)),
                            ("above", (0.4, 0.6, 0.7))):
        d = mathutils.Vector(direction).normalized()
        camera.location = centre + d * 3.0
        camera.rotation_euler = (-d).to_track_quat("-Z", "Y").to_euler()
        scene.render.filepath = os.path.join(folder, "preview_" + name + ".png")
        bpy.ops.render.render(write_still=True)


if preview:
    render_preview()

# only the backpack and the skeleton go to the server
bpy.ops.object.select_all(action="DESELECT")
bag.select_set(True)
armature.select_set(True)
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_skins=True, export_animations=False,
                          export_yup=True, export_apply=False, use_selection=True,
                          export_copyright="Vintage Leather Adventurer's Backpack by Mobashir Tahsin, CC-BY-4.0, "
                                           "https://sketchfab.com/3d-models/"
                                           "vintage-leather-adventurers-backpack-3b2dba722ab445adae27cdc7c29d5ae3")
print("MDMP: wrote", target, os.path.getsize(target), "bytes")
