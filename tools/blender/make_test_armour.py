"""An example piece of armour made on the MDMP template, without clicking: a cuirass round the chest, weighted to the
bones of the spine and the shoulders, with a picture of its own, exported as GLB for the server.

    blender --background --python tools/blender/make_test_armour.py -- mdmp_skeleton.glb kirys.glb

What a person does by hand in Blender is the same: import the template (File > Import > glTF), model on the reference
body, give the mesh vertex groups named after the bones (Armature modifier on the template's armature), delete the
Reference_* meshes and export glTF Binary (.glb) with skinning.
"""
import math
import sys

import bpy
import mathutils
import numpy as np

args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
template = args[0] if args else "mdmp_skeleton.glb"
target = args[1] if len(args) > 1 else "kirys.glb"

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=template)
armature = next(o for o in bpy.context.scene.objects if o.type == "ARMATURE")
bones = armature.data.bones
world = armature.matrix_world


def place(name):
    return world @ bones[name].head_local


# Blender's space here: metres, Z up, the character looks towards -Y, its left is +X.
# The cuirass is made round the body of the template: for each ring, the farthest point of the shirt (and the trousers
# at the waist) in each direction, plus a gap, so it sits on the clothes the character already wears.
pelvis = place("Pelvis")
neck = place("neck_01")
arms = ("upperarm", "lowerarm", "hand", "thumb", "index", "middle", "ring", "pinky", "finger")
body = []
for obj in bpy.context.scene.objects:
    name = obj.name.lower()
    if obj.type != "MESH" or not name.startswith("reference_") or "female" in name:
        continue
    if not any(word in name for word in ("shirt", "pants", "trousers")):
        continue
    groups_of = {g.index: g.name.lower() for g in obj.vertex_groups}
    for v in obj.data.vertices:
        if v.groups:
            heaviest = max(v.groups, key=lambda g: g.weight)
            if any(word in groups_of.get(heaviest.group, "") for word in arms):
                continue
        body.append(obj.matrix_world @ v.co)
if not body:
    raise SystemExit("MDMP: the template has no reference shirt; make it again with tools/skeleton_template.py")
print("MDMP: fitting to", len(body), "body points; pelvis", round(pelvis.z, 3), "neck", round(neck.z, 3))

around = 32
gap = 0.02
bottom, top = pelvis.z + 0.02, neck.z - 0.12
heights = [bottom + (top - bottom) * i / 7 for i in range(8)]
centre_y = sum(p.y for p in body) / len(body)


def ring_radii(height):
    reach = [0.0] * around
    for p in body:
        if abs(p.z - height) > 0.025:
            continue
        dx, dy = p.x, p.y - centre_y
        a = math.atan2(dx, -dy) % (2 * math.pi)  # 0 = front (-Y), towards the left (+X)
        k = int(a / (2 * math.pi) * around + 0.5) % around
        reach[k] = max(reach[k], math.hypot(dx, dy))
    for _ in range(around):  # directions with nothing take the neighbours'
        for k in range(around):
            if reach[k] == 0.0:
                reach[k] = max(reach[k - 1], reach[(k + 1) % around])
    for _ in range(3):  # smooth, never inwards of the body
        reach = [max(reach[k], (reach[k - 1] + 2 * reach[k] + reach[(k + 1) % around]) / 4) for k in range(around)]
    return [r + gap for r in reach]


rings = [ring_radii(h) for h in heights]
vertices, faces, uvs = [], [], []
for height, radii in zip(heights, rings):
    for k in range(around + 1):  # the seam vertex twice, for the picture
        a = 2 * math.pi * k / around
        r = radii[k % around]
        vertices.append((math.sin(a) * r, -math.cos(a) * r + centre_y, height))
for r in range(len(rings) - 1):
    for k in range(around):
        a, b = r * (around + 1) + k, (r + 1) * (around + 1) + k
        faces.append((a, a + 1, b + 1, b))  # outward with the default (counter-clockwise from outside)
mesh = bpy.data.meshes.new("Kirys")
mesh.from_pydata(vertices, [], faces)
mesh.update()
layer = mesh.uv_layers.new(name="UVMap")
for poly in mesh.polygons:
    for loop in poly.loop_indices:
        v = mesh.loops[loop].vertex_index
        ring, k = divmod(v, around + 1)
        layer.data[loop].uv = (k / around, ring / (len(rings) - 1))
cuirass = bpy.data.objects.new("Kirys", mesh)
bpy.context.scene.collection.objects.link(cuirass)
cuirass.modifiers.new("Solidify", "SOLIDIFY").thickness = 0.012
bpy.context.view_layer.objects.active = cuirass
bpy.ops.object.modifier_apply(modifier="Solidify")
bpy.ops.object.shade_smooth()

# weights: each vertex to the nearest bones of the chest, by distance to the bone (as a segment to its first child)
deform = ["Pelvis", "spine_01", "spine_02", "spine_03", "clavicle_l", "clavicle_r", "upperarm_l", "upperarm_r"]
segments = {}
for name in deform:
    bone = bones[name]
    tail = world @ (bone.children[0].head_local if bone.children else bone.tail_local)
    segments[name] = (place(name), tail)
groups = {name: cuirass.vertex_groups.new(name=name) for name in deform}
for v in mesh.vertices:
    p = v.co
    near = []
    for name, (a, b) in segments.items():
        ab = b - a
        t = max(0.0, min(1.0, (p - a).dot(ab) / max(ab.length_squared, 1e-9)))
        near.append(((p - (a + ab * t)).length, name))
    near.sort()
    chosen = near[:3]
    raw = [1.0 / max(d, 0.02) ** 4 for d, _ in chosen]
    total = sum(raw)
    for (d, name), w in zip(chosen, raw):
        groups[name].add([v.index], w / total, "REPLACE")
cuirass.parent = armature
cuirass.modifiers.new("Armature", "ARMATURE").object = armature

# the picture: iron plates in bands with rivets, a little rust
size = 512
y, x = np.mgrid[0:size, 0:size] / size
band = (y * 6) % 1.0
iron = 0.42 + 0.06 * np.sin(x * 40.0) * np.sin(y * 23.0)
edge = np.clip(1.0 - np.abs(band - 0.5) * 2.0, 0, 1) ** 0.3
rivet = ((((x * 16) % 1.0 - 0.5) ** 2 + ((band - 0.12) * 3) ** 2) < 0.02).astype(float)
rust = np.clip(np.sin(x * 13.0 + y * 7.0) * np.sin(x * 5.0 - y * 17.0), 0, 1) * 0.35
r = np.clip(iron * edge + rivet * 0.35 + rust * 0.5, 0, 1)
g = np.clip(iron * edge + rivet * 0.33 + rust * 0.22, 0, 1)
b = np.clip(iron * edge * 1.05 + rivet * 0.3, 0, 1)
pixels = np.dstack([r, g, b, np.ones_like(r)]).astype(np.float32)
image = bpy.data.images.new("kirys_diffuse", size, size)
image.pixels.foreach_set(pixels.ravel())
image.file_format = "PNG"
image.pack()
material = bpy.data.materials.new("Kirys")
material.use_nodes = True
nodes = material.node_tree.nodes
texture = nodes.new("ShaderNodeTexImage")
texture.image = image
material.node_tree.links.new(texture.outputs["Color"], nodes["Principled BSDF"].inputs["Base Color"])
mesh.materials.append(material)

# only the armour goes to the server
for obj in list(bpy.context.scene.objects):
    if obj.name.startswith("Reference_"):
        bpy.data.objects.remove(obj, do_unlink=True)
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_skins=True, export_animations=False,
                          export_yup=True, export_apply=False)
print("MDMP: wrote", target, len(mesh.vertices), "vertices")
