"""Makes the textures in assets/textures/ that are simple enough to be code. Standard library only.

    python assets/_source/make_textures.py

The end of the name says what a texture holds (engine/assets/material.h): _normal are directions, with green up;
_surface is occlusion in red, roughness in green and metallic in blue; any other name is a color.

tiles   Four square tiles with worn edges and rough joints between them. Repeats.
"""

import math
from pathlib import Path

from make_models import png

TEXTURES = Path(__file__).resolve().parents[1] / "textures"
SIZE = 256


def noise(x, y, cells, seed):
    """Smooth, 0 to 1, and repeats with the texture."""
    def corner(i, j):
        value = math.sin((i % cells) * 127.1 + (j % cells) * 311.7 + seed * 74.7) * 43758.5453
        return value - math.floor(value)

    x, y = x * cells / SIZE, y * cells / SIZE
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


def tiles_normal(x, y):
    def height(i, j):
        return 3.0 * tile_height(i % SIZE, j % SIZE) + 0.5 * grain(i % SIZE, j % SIZE)

    right = (height(x - 1, y) - height(x + 1, y)) / 2
    up = (height(x, y + 1) - height(x, y - 1)) / 2  # rows go down
    length = math.sqrt(right * right + up * up + 1)
    return tuple(int(round((c / length * 0.5 + 0.5) * 255)) for c in (right, up, 1))


def tiles_surface(x, y):
    height = tile_height(x, y)
    roughness = 0.95 + (0.3 + 0.35 * grain(x, y) - 0.95) * height
    return int(round(255 * (0.55 + 0.45 * height))), int(round(255 * roughness)), 0


def main():
    TEXTURES.mkdir(parents=True, exist_ok=True)
    for name, pixel in (("tiles", tiles_color), ("tiles_normal", tiles_normal), ("tiles_surface", tiles_surface)):
        path = TEXTURES / f"{name}.png"
        path.write_bytes(png(SIZE, SIZE, pixel))
        print(f"{path.name}: {path.stat().st_size} bytes")


if __name__ == "__main__":
    main()
