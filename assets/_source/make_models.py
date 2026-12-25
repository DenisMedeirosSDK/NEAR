"""Makes the models in assets/models/ that are simple enough to be code. Standard library only.

    python assets/_source/make_models.py

axes.glb   Shows where a model points and how big it is: 1 m along +X in red, 2 m along +Y in green, 3 m along +Z
           in blue, from the origin, and a white block to -Z, where an entity faces.
crate.glb  A wooden crate of 1 m, centered, with a texture that marks the upright side.
crown.glb  A golden crown 0.6 m wide and 0.36 m high, centered.
knot.glb   A ring 1 m wide tied in a knot, of 16 thousand triangles: something with details to lose.
"""

import json
import math
import struct
import zlib
from pathlib import Path

MODELS = Path(__file__).resolve().parents[1] / "models"

# Normal, then the directions of u and v of each face, with u x (-v) = normal: counterclockwise from outside, and
# the picture upright on the sides.
FACES = [
    ((1, 0, 0), (0, 0, -1), (0, -1, 0)),
    ((-1, 0, 0), (0, 0, 1), (0, -1, 0)),
    ((0, 1, 0), (1, 0, 0), (0, 0, 1)),
    ((0, -1, 0), (1, 0, 0), (0, 0, -1)),
    ((0, 0, 1), (1, 0, 0), (0, -1, 0)),
    ((0, 0, -1), (-1, 0, 0), (0, -1, 0)),
]


def box():
    """Unit cube around the origin: positions, normals, uvs, indices."""
    positions, normals, uvs, indices = [], [], [], []
    for normal, u_axis, v_axis in FACES:
        first = len(positions)
        for u, v in ((0, 0), (0, 1), (1, 1), (1, 0)):
            positions.append(tuple(0.5 * n + (u - 0.5) * a + (v - 0.5) * b
                                   for n, a, b in zip(normal, u_axis, v_axis)))
            normals.append(normal)
            uvs.append((u, v))
        indices += [first, first + 1, first + 2, first, first + 2, first + 3]
    return positions, normals, uvs, indices


def knot(along=256, around=32, thickness=0.11):
    """A tube that goes three times around its axis and twice through its middle."""
    def center(t):
        r = 0.27 + 0.12 * math.cos(3 * t)
        return (r * math.cos(2 * t), r * math.sin(2 * t), 0.14 * math.sin(3 * t))

    def unit(v):
        length = math.sqrt(sum(c * c for c in v))
        return tuple(c / length for c in v)

    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])

    positions, normals, uvs, indices = [], [], [], []
    for i in range(along + 1):
        t = 2 * math.pi * (i % along) / along
        here, ahead, behind = center(t), center(t + 0.01), center(t - 0.01)
        tangent = unit(tuple(a - b for a, b in zip(ahead, behind)))
        side = unit(cross(tangent, tuple(a + b for a, b in zip(ahead, behind))))
        out = cross(side, tangent)
        for j in range(around + 1):
            angle = 2 * math.pi * (j % around) / around
            normal = tuple(math.cos(angle) * o + math.sin(angle) * s for o, s in zip(out, side))
            positions.append(tuple(c + thickness * n for c, n in zip(here, normal)))
            normals.append(normal)
            uvs.append((16 * i / along, j / around))
    for i in range(along):
        for j in range(around):
            a = i * (around + 1) + j
            b = a + around + 1
            indices += [a, a + 1, b, a + 1, b + 1, b]
    return positions, normals, uvs, indices


def png(width, height, pixel, transparent=False):
    """`pixel` gives red, green and blue, and also alpha when it is transparent."""
    rows = b"".join(b"\0" + bytes(c for x in range(width) for c in pixel(x, y)) for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6 if transparent else 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def write_glb(path, mesh, materials, nodes, image=None):
    """One primitive per material, all sharing the mesh's data."""
    positions, normals, uvs, indices = mesh
    blobs = [
        (b"".join(struct.pack("<3f", *p) for p in positions), 34962),
        (b"".join(struct.pack("<3f", *n) for n in normals), 34962),
        (b"".join(struct.pack("<2f", *t) for t in uvs), 34962),
        (struct.pack(f"<{len(indices)}H", *indices), 34963),
    ]
    if image is not None:
        blobs.append((image, None))
    data, views = b"", []
    for blob, target in blobs:
        views.append({"buffer": 0, "byteOffset": len(data), "byteLength": len(blob),
                      **({"target": target} if target else {})})
        data += blob + b"\0" * (-len(blob) % 4)
    lowest = [min(p[i] for p in positions) for i in range(3)]
    highest = [max(p[i] for p in positions) for i in range(3)]
    gltf = {
        "asset": {"version": "2.0", "generator": "assets/_source/make_models.py"},
        "scene": 0,
        "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": [{"name": m["name"],
                    "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3,
                                    "material": i}]} for i, m in enumerate(materials)],
        "materials": materials,
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": lowest,
             "max": highest},
            {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(uvs), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": len(data)}],
    }
    if image is not None:
        gltf["images"] = [{"bufferView": 4, "mimeType": "image/png"}]
        gltf["textures"] = [{"source": 0}]
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(data))
                     + struct.pack("<II", len(text), 0x4E4F534A) + text
                     + struct.pack("<II", len(data), 0x004E4942) + data)
    print(f"{path.name}: {path.stat().st_size} bytes")


def colored(name, color):
    return {"name": name, "pbrMetallicRoughness": {"baseColorFactor": [*color, 1], "metallicFactor": 0}}


def crate_pixel(x, y):
    """Six planks inside a frame, with an arrow that points up."""
    size, frame = 128, 14
    noise = ((x * 7 + y * 131) ^ (x * y)) % 11 - 5
    if min(x, y, size - 1 - x, size - 1 - y) < frame:
        color = (128, 84, 46)
    elif 30 <= y < 98 and abs(x - 64) <= (min(y - 30, 34) * 2 // 3 if y < 62 else 8):
        color = (62, 40, 24)
    elif (y - frame) % 17 < 2:
        color = (86, 56, 32)
    else:
        color = (186, 134, 80)
    return tuple(max(0, min(255, c + noise)) for c in color)


def crown_nodes():
    """A ring of eight plates; every one has a point, and every other point is taller."""
    nodes, count, radius = [], 8, 0.27
    for i in range(count):
        turn = 2 * math.pi * i / count
        x, z = radius * math.sin(turn), radius * math.cos(turn)
        rotation = [0, math.sin(turn / 2), 0, math.cos(turn / 2)]
        nodes.append({"name": f"plate_{i}", "mesh": 0, "translation": [x, -0.1, z], "rotation": rotation,
                      "scale": [0.235, 0.16, 0.04]})
        height = 0.2 if i % 2 == 0 else 0.1
        nodes.append({"name": f"point_{i}", "mesh": 0, "translation": [x, -0.02 + height / 2, z],
                      "rotation": rotation, "scale": [0.09, height, 0.04]})
        if i % 2 == 0:
            nodes.append({"name": f"gem_{i}", "mesh": 1, "translation": [x * 1.08, -0.1, z * 1.08],
                          "rotation": rotation, "scale": [0.07, 0.07, 0.03]})
    return nodes


def main():
    arm = 0.1
    write_glb(MODELS / "axes.glb", box(),
              [colored("x", (0.8, 0.05, 0.05)), colored("y", (0.05, 0.6, 0.05)), colored("z", (0.05, 0.1, 0.8)),
               colored("front", (0.9, 0.9, 0.9))],
              [{"name": "x", "mesh": 0, "translation": [0.5, 0, 0], "scale": [1, arm, arm]},
               {"name": "y", "mesh": 1, "translation": [0, 1, 0], "scale": [arm, 2, arm]},
               {"name": "z", "mesh": 2, "translation": [0, 0, 1.5], "scale": [arm, arm, 3]},
               {"name": "front", "mesh": 3, "translation": [0, 0, -0.25], "scale": [0.3, 0.3, 0.5]}])
    write_glb(MODELS / "crate.glb", box(),
              [{"name": "wood", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0}}],
              [{"name": "crate", "mesh": 0}], png(128, 128, crate_pixel))
    write_glb(MODELS / "crown.glb", box(), [colored("gold", (0.95, 0.6, 0.08)), colored("gem", (0.7, 0.03, 0.08))],
              crown_nodes())
    write_glb(MODELS / "knot.glb", knot(), [colored("clay", (0.55, 0.22, 0.14))], [{"name": "knot", "mesh": 0}])


if __name__ == "__main__":
    main()
