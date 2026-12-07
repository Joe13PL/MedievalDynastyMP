"""The template for making clothes and armour in Blender: the skeleton of the game's character, with its reference body.

Reads the skeleton.json the research client writes (`do model.skeleton 0`: the bones of the character's body in their
reference pose and, where the game keeps them, the meshes of the body with their weights) and writes a GLB that Blender
imports as an armature with the body skinned to it:

    python tools/skeleton_template.py [skeleton.json] [mdmp_skeleton.glb]

Coordinates: the engine's are centimetres, Z up, left-handed; glTF's are metres, Y up, right-handed. A point (x, y, z) of
the engine is (x, z, y) / 100 in glTF (Blender's importer then shows it Z up again), and the same mapping undone is what
the client applies to a model made on this template (client/game/glb.cpp). The mapping is a mirror, so a rotation keeps
its angle about the mirrored axis turned the other way: quaternion (x, y, z, w) becomes (-x, -z, -y, w).
"""
import json
import math
import os
import struct
import sys


def to_gltf_point(p):
    return [p[0] / 100.0, p[2] / 100.0, p[1] / 100.0]


def to_gltf_quat(q):
    return [-q[0], -q[2], -q[1], q[3]]


def quat_mul(a, b):  # a * b: b first, then a
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz]


def quat_rotate(q, v):
    x, y, z, w = q
    tx, ty, tz = 2 * (y * v[2] - z * v[1]), 2 * (z * v[0] - x * v[2]), 2 * (x * v[1] - y * v[0])
    return [v[0] + w * tx + (y * tz - z * ty), v[1] + w * ty + (z * tx - x * tz), v[2] + w * tz + (x * ty - y * tx)]


def world_transforms(bones, convert):
    """(rotation, translation) of every bone in the space of the mesh; with `convert`, in glTF's space."""
    out = []
    for bone in bones:
        q = to_gltf_quat(bone["q"]) if convert else bone["q"]
        t = to_gltf_point(bone["t"]) if convert else bone["t"]
        parent = bone["parent"]
        if parent < 0:
            out.append((q, t))
            continue
        pq, pt = out[parent]
        moved = quat_rotate(pq, t)
        out.append((quat_mul(pq, q), [pt[i] + moved[i] for i in range(3)]))
    return out


def matrix_of(q, t):
    """Column-major 4x4 of a rotation and translation."""
    x, y, z, w = q
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [r[0][0], r[1][0], r[2][0], 0, r[0][1], r[1][1], r[2][1], 0, r[0][2], r[1][2], r[2][2], 0, t[0], t[1], t[2], 1]


def inverse_of(q, t):
    qi = [-q[0], -q[1], -q[2], q[3]]
    ti = quat_rotate(qi, [-t[0], -t[1], -t[2]])
    return matrix_of(qi, ti)


class Builder:
    def __init__(self):
        self.blob = bytearray()
        self.views, self.accessors = [], []

    def add(self, data, component, kind, count, target=None, normalized=False, minmax=None):
        while len(self.blob) % 4:
            self.blob.append(0)
        view = {"buffer": 0, "byteOffset": len(self.blob), "byteLength": len(data)}
        if target:
            view["target"] = target
        self.blob += data
        self.views.append(view)
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": count, "type": kind}
        if normalized:
            accessor["normalized"] = True
        if minmax:
            accessor["min"], accessor["max"] = minmax
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def main():
    source = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ["LOCALAPPDATA"], "MDMP", "skeleton.json")
    target = sys.argv[2] if len(sys.argv) > 2 else "mdmp_skeleton.glb"
    data = json.load(open(source, encoding="utf-8"))
    bones = data["bones"]

    # the conversion of local transforms must give the same places as converting the bones' places in the mesh
    engine, gltf = world_transforms(bones, False), world_transforms(bones, True)
    worst = max(math.dist(to_gltf_point(e[1]), g[1]) for e, g in zip(engine, gltf))
    if worst > 1e-4:
        raise SystemExit(f"the conversion of the bones is off by {worst} m")

    build = Builder()
    nodes = []
    for i, bone in enumerate(bones):
        node = {"name": bone["name"], "rotation": to_gltf_quat(bone["q"]), "translation": to_gltf_point(bone["t"])}
        if bone["s"] != [1, 1, 1]:
            s = bone["s"]
            node["scale"] = [s[0], s[2], s[1]]
        children = [k for k, other in enumerate(bones) if other["parent"] == i]
        if children:
            node["children"] = children
        nodes.append(node)
    roots = [i for i, bone in enumerate(bones) if bone["parent"] < 0]

    inverse = b"".join(struct.pack("<16f", *inverse_of(q, t)) for q, t in gltf)
    skin = {"name": "MDMP_Skeleton", "joints": list(range(len(bones))),
            "inverseBindMatrices": build.add(inverse, 5126, "MAT4", len(bones)), "skeleton": roots[0]}

    meshes, mesh_nodes = [], []
    for part in data.get("parts", []):
        positions = part["positions"]
        count = len(positions) // 3
        points = [to_gltf_point(positions[i * 3:i * 3 + 3]) for i in range(count)]
        flat = [c for p in points for c in p]
        low = [min(p[k] for p in points) for k in range(3)]
        high = [max(p[k] for p in points) for k in range(3)]
        position = build.add(struct.pack(f"<{len(flat)}f", *flat), 5126, "VEC3", count, 34962, minmax=(low, high))
        uv = build.add(struct.pack(f"<{len(part['uv'])}f", *part["uv"]), 5126, "VEC2", count, 34962)
        joints = build.add(struct.pack(f"<{len(part['joints'])}H", *part["joints"]), 5123, "VEC4", count, 34962)
        weights = []
        for v in range(count):
            w = part["weights"][v * 4:v * 4 + 4]
            total = sum(w) or 1
            weights += [x / total for x in w]
        weight = build.add(struct.pack(f"<{len(weights)}f", *weights), 5126, "VEC4", count, 34962)
        indices = part["indices"]
        index = build.add(struct.pack(f"<{len(indices)}I", *indices), 5125, "SCALAR", len(indices), 34963)
        meshes.append({"name": "Reference_" + part["part"], "primitives": [{
            "attributes": {"POSITION": position, "TEXCOORD_0": uv, "JOINTS_0": joints, "WEIGHTS_0": weight},
            "indices": index, "material": 0}]})
        nodes.append({"name": "Reference_" + part["part"], "mesh": len(meshes) - 1, "skin": 0})
        mesh_nodes.append(len(nodes) - 1)

    gltf_json = {
        "asset": {"version": "2.0", "generator": "MDMP skeleton_template.py"},
        "scene": 0,
        "scenes": [{"name": "MDMP character", "nodes": roots + mesh_nodes}],
        "nodes": nodes,
        "skins": [skin],
        "meshes": meshes,
        "materials": [{"name": "Reference (not exported)",
                       "pbrMetallicRoughness": {"baseColorFactor": [0.6, 0.55, 0.5, 1], "metallicFactor": 0,
                                                "roughnessFactor": 0.8}}],
        "buffers": [{"byteLength": len(build.blob)}],
        "bufferViews": build.views,
        "accessors": build.accessors,
        "extras": {"mdmp": "template", "source": data.get("mesh", "")},
    }
    text = json.dumps(gltf_json, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    blob = bytes(build.blob) + b"\0" * (-len(build.blob) % 4)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(blob))
    out += struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(blob), 0x004E4942) + blob
    with open(target, "wb") as f:
        f.write(out)
    print(f"{target}: {len(bones)} bones, {len(meshes)} reference mesh(es), {len(out)} bytes")


if __name__ == "__main__":
    main()
