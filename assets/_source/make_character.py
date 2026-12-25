"""Makes assets/models/player.glb: who the players are, with a skeleton and clips. Standard library only.

    python assets/_source/make_character.py

1.8 m high, centered as the capsule of the simulation is, and facing -Z. Everything is close to white, because the
game multiplies it by the color of the player; only the gloves, the boots, the belt and the eyes are dark.

Clips: idle, walk and run repeat, and one cycle of the last two covers WALK_METERS and RUN_METERS, which
game/present/animation.h has to agree with; jump stays at its end; fall and win repeat; push is only for the upper
body.
"""

import json
import math
import struct
from pathlib import Path

TARGET = Path(__file__).resolve().parents[1] / "models" / "player.glb"

FLOOR = -0.9  # of the model; what follows counts from the ground up
FRAMES = 30  # keys per second
WALK_METERS = 1.95
RUN_METERS = 3.0

# Name, parent, place in meters from the ground.
JOINTS = [
    ("root", None, (0, 0, 0)),
    ("hips", "root", (0, 0.88, 0)),
    ("spine", "hips", (0, 1.00, 0)),
    ("chest", "spine", (0, 1.16, 0)),
    ("head", "chest", (0, 1.42, 0)),
]
for side, x in (("l", -1), ("r", 1)):
    JOINTS += [
        (f"upper_arm_{side}", "chest", (0.245 * x, 1.32, 0)),
        (f"lower_arm_{side}", f"upper_arm_{side}", (0.255 * x, 1.06, 0)),
        (f"hand_{side}", f"lower_arm_{side}", (0.26 * x, 0.82, 0)),
        (f"upper_leg_{side}", "hips", (0.1 * x, 0.86, 0)),
        (f"lower_leg_{side}", f"upper_leg_{side}", (0.1 * x, 0.47, 0)),
        (f"foot_{side}", f"lower_leg_{side}", (0.1 * x, 0.1, 0)),
    ]
INDEX = {name: i for i, (name, _, _) in enumerate(JOINTS)}
PLACE = {name: place for name, _, place in JOINTS}
THIGH = 0.39
SHIN = 0.37

MATERIALS = {"cloth": (0.8, 0.8, 0.8), "face": (1.0, 1.0, 1.0), "trousers": (0.3, 0.3, 0.32), "dark": (0.03, 0.03, 0.035)}


# --- Shape ---


def smooth(low, high, value):
    t = min(1, max(0, (value - low) / (high - low)))
    return t * t * (3 - 2 * t)


def chain(*joints):
    """Weights along a limb: each joint takes over from the one before it around its own height, in a stretch."""
    def weights(point):
        left, result = 1.0, []
        for name, stretch in reversed(joints[1:]):
            y = PLACE[name][1]
            up = name in ("spine", "chest", "head")
            share = smooth(-stretch, stretch, point[1] - y if up else y - point[1]) * left
            result.append((INDEX[name], share))
            left -= share
        result.append((INDEX[joints[0][0]], left))
        return [r for r in result if r[1] > 0.001]
    return weights


def whole(name):
    return lambda point: [(INDEX[name], 1.0)]


class Shape:
    def __init__(self):
        self.parts = {name: ([], [], [], []) for name in MATERIALS}  # positions, normals, skin, indices

    def lathe(self, material, rings, weights, around=20):
        """Rings of (center, radius to the side, radius to the front), closed at both ends, from the bottom up."""
        positions = [rings[0][0]]
        for (cx, cy, cz), rx, rz in rings[1:-1]:
            for i in range(around):
                turn = 2 * math.pi * i / around
                positions.append((cx + rx * math.sin(turn), cy, cz + rz * math.cos(turn)))
        positions.append(rings[-1][0])
        count, last = len(rings) - 2, len(positions) - 1
        triangles = []
        for i in range(around):
            j = (i + 1) % around
            triangles.append((0, 1 + j, 1 + i))
            for ring in range(count - 1):
                a, b = 1 + ring * around + i, 1 + ring * around + j
                triangles += [(a, b, a + around), (b, b + around, a + around)]
            top = 1 + (count - 1) * around
            triangles.append((top + i, top + j, last))
        self.add(material, positions, triangles, weights)

    def ball(self, material, center, radii, weights, rings=10, around=20, floor=None):
        cx, cy, cz = center
        rows = [((cx, cy - radii[1], cz), 0, 0)]
        for i in range(1, rings):
            angle = math.pi * i / rings
            rows.append(((cx, cy - radii[1] * math.cos(angle), cz), radii[0] * math.sin(angle), radii[2] * math.sin(angle)))
        rows.append(((cx, cy + radii[1], cz), 0, 0))
        if floor is not None:  # flat below
            rows = [((x, max(floor, y), z), a, b) for (x, y, z), a, b in rows]
        self.lathe(material, rows, weights, around)

    def add(self, material, positions, triangles, weights):
        normals = [[0, 0, 0] for _ in positions]
        for a, b, c in triangles:
            u = [positions[b][k] - positions[a][k] for k in range(3)]
            v = [positions[c][k] - positions[a][k] for k in range(3)]
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            for i in (a, b, c):
                for k in range(3):
                    normals[i][k] += n[k]
        to_positions, to_normals, to_skin, to_indices = self.parts[material]
        first = len(to_positions)
        for position, normal in zip(positions, normals):
            length = math.sqrt(sum(c * c for c in normal)) or 1
            to_positions.append((position[0], position[1] + FLOOR, position[2]))
            to_normals.append(tuple(c / length for c in normal))
            to_skin.append(weights(position))
        to_indices += [first + i for triangle in triangles for i in triangle]


def body():
    shape = Shape()
    torso = chain(("hips", 0), ("spine", 0.07), ("chest", 0.08))
    shape.lathe("cloth", [((0, y, 0), a, b) for y, a, b in (
        (0.80, 0, 0), (0.81, 0.09, 0.08), (0.85, 0.15, 0.125), (0.92, 0.168, 0.135), (0.98, 0.163, 0.13), (1.04, 0.16, 0.125),
        (1.10, 0.172, 0.13), (1.16, 0.19, 0.138), (1.22, 0.205, 0.142), (1.28, 0.21, 0.14), (1.34, 0.195, 0.128),
        (1.39, 0.15, 0.105), (1.43, 0.085, 0.08), (1.47, 0.065, 0.065), (1.48, 0, 0))], torso, 28)
    shape.lathe("dark", [((0, y, 0), a, b) for y, a, b in (
        (0.905, 0, 0), (0.905, 0.172, 0.139), (0.92, 0.18, 0.147), (0.95, 0.18, 0.147), (0.965, 0.172, 0.139), (0.965, 0, 0))],
        whole("hips"), 28)
    shape.ball("cloth", (0, 1.605, 0.01), (0.185, 0.19, 0.185), whole("head"), 16, 28)
    shape.ball("face", (0, 1.59, -0.055), (0.145, 0.14, 0.15), whole("head"), 14, 24)
    for x in (-1, 1):
        shape.ball("dark", (0.055 * x, 1.61, -0.187), (0.022, 0.04, 0.02), whole("head"), 8, 12)
    for side, x in (("l", -1), ("r", 1)):
        arm = chain((f"upper_arm_{side}", 0), (f"lower_arm_{side}", 0.05), (f"hand_{side}", 0.03))
        shape.lathe("cloth", [((c * x, y, 0), r, r) for c, y, r in (
            (0.26, 0.80, 0), (0.26, 0.805, 0.044), (0.259, 0.86, 0.049), (0.258, 0.93, 0.055), (0.257, 0.99, 0.056),
            (0.256, 1.03, 0.055), (0.255, 1.06, 0.055), (0.254, 1.09, 0.056), (0.252, 1.14, 0.06), (0.249, 1.21, 0.066),
            (0.246, 1.28, 0.074), (0.243, 1.33, 0.074), (0.238, 1.37, 0.055), (0.232, 1.392, 0.025), (0.23, 1.395, 0))], arm, 16)
        shape.ball("dark", (0.262 * x, 0.775, -0.005), (0.056, 0.078, 0.064), whole(f"hand_{side}"), 10, 16)
        leg = chain((f"upper_leg_{side}", 0), (f"lower_leg_{side}", 0.06), (f"foot_{side}", 0.03))
        shape.lathe("trousers", [((0.1 * x, y, z), r, r) for y, r, z in (
            (0.13, 0, 0), (0.135, 0.055, 0), (0.20, 0.063, 0.004), (0.29, 0.07, 0.008), (0.37, 0.07, 0.004), (0.43, 0.069, 0),
            (0.47, 0.07, -0.003), (0.51, 0.073, -0.002), (0.58, 0.081, 0), (0.68, 0.091, 0), (0.78, 0.098, 0), (0.85, 0.095, 0),
            (0.90, 0.07, 0), (0.92, 0, 0))], leg, 18)
        shape.lathe("dark", [((0.1 * x, y, 0), r, r) for y, r in (
            (0.06, 0), (0.06, 0.07), (0.12, 0.071), (0.17, 0.074), (0.215, 0.082), (0.225, 0.076), (0.225, 0))],
            chain((f"lower_leg_{side}", 0), (f"foot_{side}", 0.03)), 18)
        shape.ball("dark", (0.1 * x, 0.06, -0.045), (0.074, 0.075, 0.135), whole(f"foot_{side}"), 10, 20, floor=0)
    return shape.parts


# --- Movement. Degrees around X, Y and Z. A limb goes forward with a positive X, and knees bend with a negative one; a
# trunk leans forward with a negative X. The right arm goes out with a positive Z, and the left with a negative one. ---


def turn(x=0, y=0, z=0):
    def multiply(a, b):
        ax, ay, az, aw = a
        bx, by, bz, bw = b
        return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)

    def around(axis, degrees):
        half = math.radians(degrees) / 2
        return tuple(math.sin(half) if i == axis else 0 for i in range(3)) + (math.cos(half),)

    return multiply(multiply(around(1, y), around(0, x)), around(2, z))


def pose(up=None, **turns):
    """`up` lifts the hips from where the lower foot stands on the ground; None leaves them where they are."""
    result = {name: turn(*angles) for name, angles in turns.items()}
    lift = 0
    if up is not None:
        def reach(side):
            thigh = turns.get(f"upper_leg_{side}", (0,))[0]
            shin = thigh + turns.get(f"lower_leg_{side}", (0,))[0]
            return THIGH * math.cos(math.radians(thigh)) + SHIN * math.cos(math.radians(shin))
        lift = max(reach("l"), reach("r")) - THIGH - SHIN + up
    return result, lift


def idle(p):
    breath = math.sin(2 * math.pi * p)
    return pose(up=0, spine=(-1 + breath, 0, 0), chest=(-1 + 1.5 * breath, 0, 0), head=(2 - 2 * breath, 0, 0),
                upper_arm_l=(3, 0, -9 - 1.5 * breath), upper_arm_r=(3, 0, 9 + 1.5 * breath),
                lower_arm_l=(16, 0, 0), lower_arm_r=(16, 0, 0),
                upper_leg_l=(5, 0, -4), upper_leg_r=(3, 0, 4), lower_leg_l=(-8, 0, 0), lower_leg_r=(-6, 0, 0),
                foot_l=(3, 0, 4), foot_r=(3, 0, -4))


def stride(p, swing, forward, bend, least, arms, elbows, lean, twist, up, steady):
    """`steady`, up to 1, keeps the speed of the legs the same from one end to the other, as the ground does."""
    s, c = math.sin(2 * math.pi * p), math.cos(2 * math.pi * p)
    leg = math.asin(steady * s) / math.asin(steady)
    legs = {}
    for side, sign in (("l", 1), ("r", -1)):
        thigh = forward + swing * leg * sign
        knee = -(least + bend * max(0, c * sign) ** 1.5)  # while it comes to the front
        legs |= {f"upper_leg_{side}": (thigh, 0, 0), f"lower_leg_{side}": (knee, 0, 0),
                 f"foot_{side}": (-0.6 * (thigh + knee), 0, 0)}
    return pose(up=up, hips=(lean * 0.4, twist * 0.5 * s, 0), spine=(lean * 0.3, -twist * 0.6 * s, 0),
                chest=(lean * 0.3, -twist * 0.9 * s, 0), head=(-lean * 0.7, twist * s, 0),
                upper_arm_l=(-arms * s, 0, -8), upper_arm_r=(arms * s, 0, 8),
                lower_arm_l=(elbows - 0.4 * arms * s, 0, 0), lower_arm_r=(elbows + 0.4 * arms * s, 0, 0), **legs)


def walk(p):
    return stride(p, 36, 2, 48, 6, 32, 30, -7, 9, 0, 0.96)


def run(p):
    # In the air when the legs are the farthest apart.
    return stride(p, 46, 8, 85, 14, 48, 80, -18, 12, 0.05 * (1 - math.cos(4 * math.pi * p)), 0.8)


def jump(p):
    q = smooth(0, 1, p)
    return pose(chest=(-6 * q, 0, 0), head=(8 * q, 0, 0),
                upper_arm_l=(20 + 115 * q, 0, -14 - 14 * q), upper_arm_r=(20 + 115 * q, 0, 14 + 14 * q),
                lower_arm_l=(40 - 10 * q, 0, 0), lower_arm_r=(40 - 10 * q, 0, 0),
                upper_leg_l=(10 + 50 * q, 0, 0), upper_leg_r=(5 - 20 * q, 0, 0),
                lower_leg_l=(-20 - 60 * q, 0, 0), lower_leg_r=(-15 - 25 * q, 0, 0),
                foot_l=(-10 * q, 0, 0), foot_r=(-25 * q, 0, 0))


def fall(p):
    s, c = math.sin(2 * math.pi * p), math.cos(2 * math.pi * p)
    return pose(chest=(5, 0, 6 * s), head=(-10, 0, -5 * s),
                upper_arm_l=(15 * c, 0, -115 - 28 * s), upper_arm_r=(-15 * c, 0, 115 - 28 * s),
                lower_arm_l=(25, 0, 0), lower_arm_r=(25, 0, 0),
                upper_leg_l=(18 + 24 * s, 0, -8), upper_leg_r=(18 - 24 * s, 0, 8),
                lower_leg_l=(-45 + 15 * c, 0, 0), lower_leg_r=(-45 - 15 * c, 0, 0),
                foot_l=(-20, 0, 0), foot_r=(-20, 0, 0))


def push(p):
    back = smooth(0, 0.15, p) * (1 - smooth(0.15, 0.32, p))
    out = smooth(0.15, 0.32, p) * (1 - smooth(0.65, 1, p))
    arm = 3 + 87 * out - 5 * back
    elbow = 16 + 90 * back - 10 * out
    return pose(spine=(4 * back - 10 * out, 0, 0), chest=(4 * back - 12 * out, 0, 0), head=(14 * out, 0, 0),
                upper_arm_l=(arm, 0, -9 + 5 * out), upper_arm_r=(arm, 0, 9 - 5 * out),
                lower_arm_l=(elbow, 0, 0), lower_arm_r=(elbow, 0, 0), hand_l=(60 * out, 0, 0), hand_r=(60 * out, 0, 0))


def win(p):
    air = max(0, math.sin(2 * math.pi * p))
    crouch = max(0, -math.sin(2 * math.pi * p))
    wave = math.sin(4 * math.pi * p)
    return pose(up=0.16 * air, spine=(2 * air - 8 * crouch, 0, 0), chest=(6 * air - 6 * crouch, 0, 0), head=(12 * air, 0, 0),
                upper_arm_l=(0, 0, -150 + 12 * wave + 35 * crouch), upper_arm_r=(0, 0, 150 + 12 * wave - 35 * crouch),
                lower_arm_l=(20, 0, -15), lower_arm_r=(20, 0, 15),
                upper_leg_l=(38 * crouch + 6, 0, -6), upper_leg_r=(38 * crouch + 6, 0, 6),
                lower_leg_l=(-72 * crouch - 10, 0, 0), lower_leg_r=(-72 * crouch - 10, 0, 0),
                foot_l=(34 * crouch + 4 - 20 * air, 0, 0), foot_r=(34 * crouch + 4 - 20 * air, 0, 0))


CLIPS = {"idle": (idle, 2.4), "walk": (walk, 0.8), "run": (run, 0.6), "jump": (jump, 0.3), "fall": (fall, 0.8),
         "push": (push, 0.5), "win": (win, 1.0)}


# --- File ---


class Writer:
    def __init__(self):
        self.data, self.views, self.accessors = b"", [], []

    def add(self, code, component, kind, rows, **more):
        blob = b"".join(struct.pack("<" + code, *row) for row in rows)
        self.views.append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(blob)})
        self.accessors.append({"bufferView": len(self.views) - 1, "componentType": component, "count": len(rows),
                               "type": kind, **more})
        self.data += blob + b"\0" * (-len(blob) % 4)
        return len(self.accessors) - 1


def write():
    out = Writer()
    primitives, triangles = [], 0
    for material, (positions, normals, skin, indices) in enumerate(body().values()):
        joints, weights = [], []
        for vertex in skin:
            vertex = sorted(vertex, key=lambda pair: -pair[1])[:4]
            vertex += [(0, 0.0)] * (4 - len(vertex))
            total = sum(weight for _, weight in vertex)
            joints.append([joint for joint, _ in vertex])
            weights.append([weight / total for _, weight in vertex])
        primitives.append({"material": material, "attributes": {
            "POSITION": out.add("3f", 5126, "VEC3", positions, min=[min(p[k] for p in positions) for k in range(3)],
                                max=[max(p[k] for p in positions) for k in range(3)]),
            "NORMAL": out.add("3f", 5126, "VEC3", normals), "JOINTS_0": out.add("4B", 5121, "VEC4", joints),
            "WEIGHTS_0": out.add("4f", 5126, "VEC4", weights)},
            "indices": out.add("H", 5123, "SCALAR", [(i,) for i in indices])})
        triangles += len(indices) // 3

    def place(name):
        x, y, z = PLACE[name]
        return (x, y + FLOOR, z)

    nodes = []
    for name, parent, _ in JOINTS:
        above = place(parent) if parent else (0, 0, 0)
        node = {"name": name, "translation": [round(a - b, 6) for a, b in zip(place(name), above)]}
        children = [INDEX[other] for other, over, _ in JOINTS if over == name]
        if children:
            node["children"] = children
        nodes.append(node)
    nodes.append({"name": "player", "mesh": 0, "skin": 0})
    inverse = []
    for name, _, _ in JOINTS:
        x, y, z = place(name)
        inverse.append((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1))

    animations = []
    for name, (at, seconds) in CLIPS.items():
        count = round(seconds * FRAMES) + 1
        times = out.add("f", 5126, "SCALAR", [(i / FRAMES,) for i in range(count)], min=[0], max=[(count - 1) / FRAMES])
        poses = [at(i / (count - 1)) for i in range(count)]
        samplers, channels = [], []

        def track(node, path, accessor):
            channels.append({"sampler": len(samplers), "target": {"node": node, "path": path}})
            samplers.append({"input": times, "output": accessor})

        for joint in poses[0][0]:
            track(INDEX[joint], "rotation", out.add("4f", 5126, "VEC4", [turns[joint] for turns, _ in poses]))
        if any(lift for _, lift in poses):
            rest = nodes[INDEX["hips"]]["translation"]
            track(INDEX["hips"], "translation",
                  out.add("3f", 5126, "VEC3", [(rest[0], rest[1] + lift, rest[2]) for _, lift in poses]))
        animations.append({"name": name, "samplers": samplers, "channels": channels})

    gltf = {
        "asset": {"version": "2.0", "generator": "assets/_source/make_character.py"},
        "scene": 0, "scenes": [{"nodes": [0, len(nodes) - 1]}], "nodes": nodes,
        "meshes": [{"name": "player", "primitives": primitives}],
        "skins": [{"joints": list(range(len(JOINTS))), "skeleton": 0,
                   "inverseBindMatrices": out.add("16f", 5126, "MAT4", inverse)}],
        "materials": [{"name": name, "pbrMetallicRoughness": {
            "baseColorFactor": [*color, 1], "metallicFactor": 0, "roughnessFactor": 0.35 if name == "dark" else 0.7}}
            for name, color in MATERIALS.items()],
        "animations": animations, "accessors": out.accessors, "bufferViews": out.views,
        "buffers": [{"byteLength": len(out.data)}],
    }
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    TARGET.write_bytes(struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(out.data))
                       + struct.pack("<II", len(text), 0x4E4F534A) + text
                       + struct.pack("<II", len(out.data), 0x004E4942) + out.data)
    print(f"{TARGET.name}: {TARGET.stat().st_size} bytes, {triangles} triangles")


if __name__ == "__main__":
    write()
