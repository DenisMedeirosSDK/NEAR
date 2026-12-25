"""Makes the textures in assets/textures/ that are simple enough to be code. Standard library only.

    python assets/_source/make_textures.py

The end of the name says what a texture holds (engine/assets/material.h): _normal are directions, with green up;
_surface is occlusion in red, roughness in green and metallic in blue; any other name is a color.

crown   For the interface: gold with nothing around it. The others repeat.
tiles   Four square tiles with worn edges and rough joints between them.
bricks  Four rows of two stone blocks, each row half a block after the one below.
planks  Four boards with the grain along them, ends that do not line up, and a gap between boards.
"""

import math
from pathlib import Path

from make_models import png

TEXTURES = Path(__file__).resolve().parents[1] / "textures"
SIZE = 256


def noise(x, y, cells, seed, rows=None):
    """Smooth, 0 to 1, and repeats with the texture. `rows` are the cells down it, when not as many as across."""
    rows = rows or cells
    def corner(i, j):
        value = math.sin((i % cells) * 127.1 + (j % rows) * 311.7 + seed * 74.7) * 43758.5453
        return value - math.floor(value)

    x, y = x * cells / SIZE, y * rows / SIZE
    i, j = math.floor(x), math.floor(y)
    u, v = (t * t * (3 - 2 * t) for t in (x - i, y - j))
    top = corner(i, j) * (1 - u) + corner(i + 1, j) * u
    bottom = corner(i, j + 1) * (1 - u) + corner(i + 1, j + 1) * u
    return top * (1 - v) + bottom * v


def grain(x, y):
    return 0.5 * noise(x, y, 8, 1) + 0.3 * noise(x, y, 24, 2) + 0.2 * noise(x, y, 64, 3)


def tile_height(x, y):
    """0 in the joints, 1 on top of a tile."""
    half = SIZE // 2
    edge = min((x % half) + 0.5, half - (x % half) - 0.5, (y % half) + 0.5, half - (y % half) - 0.5)
    return max(0.0, min(1.0, (edge - 3 - 2 * noise(x, y, 32, 4)) / 4))


def tiles_color(x, y):
    height, shade = tile_height(x, y), 0.82 + 0.18 * grain(x, y)
    which = noise(x // (SIZE // 2) * 97 + 5, y // (SIZE // 2) * 61 + 9, 8, 5)
    tile = 205 * shade * (0.94 + 0.06 * which)
    return tuple(int(round(j + (t - j) * height)) for j, t in zip((88, 82, 76), (tile, tile * 0.985, tile * 0.95)))


def block(x, y, width, height):
    """Which block of a running bond, and the distance to its edge."""
    row = y // height
    x = (x + (row % 2) * width // 2) % SIZE
    inside_x, inside_y = x % width + 0.5, y % height + 0.5
    return (x // width) + row * 7, min(inside_x, width - inside_x, inside_y, height - inside_y)


def brick_height(x, y):
    _, edge = block(x, y, SIZE // 2, SIZE // 4)
    return max(0.0, min(1.0, (edge - 2 - 3 * noise(x, y, 32, 6)) / 5))


def bricks_color(x, y):
    which, _ = block(x, y, SIZE // 2, SIZE // 4)
    height = brick_height(x, y)
    stone = 200 * (0.72 + 0.28 * grain(x, y)) * (0.86 + 0.14 * noise(which * 53, 40, 16, 7))
    return tuple(int(round(j + (t - j) * height)) for j, t in zip((92, 88, 84), (stone, stone * 0.98, stone * 0.94)))


def bricks_relief(x, y):
    return 4.0 * brick_height(x, y) + 1.6 * grain(x, y)


def bricks_surface(x, y):
    height = brick_height(x, y)
    return int(round(255 * (0.5 + 0.5 * height))), int(round(255 * (0.95 - 0.25 * height * grain(x, y)))), 0


def board(x, y):
    """Which board, the distance to its edge, and where along it."""
    width = SIZE // 4
    which = x // width
    along = (y + which * 97) % SIZE
    side = x % width + 0.5
    return which, min(side, width - side, along + 0.5, SIZE - along - 0.5), along


def wood_grain(x, y):
    which, _, _ = board(x, y)
    # Long and narrow: many cells across for few along.
    fine = noise(x, y, 64, 8 + which, rows=4)
    rings = 0.5 + 0.5 * math.sin((x + 9 * noise(x, y, 4, 12 + which)) * 2 * math.pi / 16)
    return 0.6 * rings + 0.4 * fine


def planks_color(x, y):
    which, edge, _ = board(x, y)
    shade = (0.78 + 0.22 * wood_grain(x, y)) * (0.86 + 0.14 * noise(which * 61, 9, 8, 13)) * min(1.0, 0.25 + edge / 4)
    return int(round(196 * shade)), int(round(150 * shade)), int(round(104 * shade))


def planks_relief(x, y):
    _, edge, _ = board(x, y)
    return 3.0 * min(1.0, edge / 4) + 0.7 * wood_grain(x, y)


def planks_surface(x, y):
    _, edge, _ = board(x, y)
    return int(round(255 * min(1.0, 0.5 + edge / 8))), int(round(255 * (0.75 - 0.2 * wood_grain(x, y)))), 0


def tiles_relief(x, y):
    return 3.0 * tile_height(x, y) + 0.5 * grain(x, y)


def normal_of(relief):
    """The directions of a surface that rises by `relief` pixels."""
    def pixel(x, y):
        def height(i, j):
            return relief(i % SIZE, j % SIZE)

        right = (height(x - 1, y) - height(x + 1, y)) / 2
        up = (height(x, y + 1) - height(x, y - 1)) / 2  # rows go down
        length = math.sqrt(right * right + up * up + 1)
        return tuple(int(round((c / length * 0.5 + 0.5) * 255)) for c in (right, up, 1))
    return pixel


def tiles_surface(x, y):
    height = tile_height(x, y)
    roughness = 0.95 + (0.3 + 0.35 * grain(x, y) - 0.95) * height
    return int(round(255 * (0.55 + 0.45 * height))), int(round(255 * roughness)), 0


def crown(x, y):
    """Three points with a ball on each, over a band. The edge fades along one pixel."""
    u, v = (x + 0.5) / 128 - 1, 1 - (y + 0.5) / 128  # -1 to 1, up
    side = abs(u)
    # The top goes from a tip in the middle to a valley, and up again to a tip at each side.
    top = 0.5 - side * 1.25 if side < 0.42 else -0.025 + (side - 0.42) * 1.1
    body = min(top - v, v + 0.62, 0.78 + 0.1 * (v + 0.6) - side)
    balls = max(0.13 - math.hypot(u, v - 0.6), 0.11 - math.hypot(side - 0.8, v - 0.48))
    inside = max(body, balls)
    gem = 0.09 - math.hypot(u, v + 0.42)
    color = (214, 58, 58) if gem > 0 else (255, 224, 110) if v > -0.24 else (255, 196, 46)
    return *color, int(round(255 * max(0.0, min(1.0, inside * 128 + 0.5))))


def main():
    TEXTURES.mkdir(parents=True, exist_ok=True)
    for name, pixel in (("tiles", tiles_color), ("tiles_normal", normal_of(tiles_relief)),
                        ("tiles_surface", tiles_surface),
                        ("bricks", bricks_color), ("bricks_normal", normal_of(bricks_relief)),
                        ("bricks_surface", bricks_surface),
                        ("planks", planks_color), ("planks_normal", normal_of(planks_relief)),
                        ("planks_surface", planks_surface)):
        path = TEXTURES / f"{name}.png"
        path.write_bytes(png(SIZE, SIZE, pixel))
        print(f"{path.name}: {path.stat().st_size} bytes")
    path = TEXTURES / "crown.png"
    path.write_bytes(png(SIZE, SIZE, crown, transparent=True))
    print(f"{path.name}: {path.stat().st_size} bytes")


if __name__ == "__main__":
    main()
