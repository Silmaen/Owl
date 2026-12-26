"""Diamond Isle block atlas: the 16 faces of the voxel demo plus ores, bedrock, the altar, a lantern and diamond.

Writes into the folder given as argument, for Owl Nest to copy in (`asset.copy_in`):

* ``isle_blocks.png``, ``isle_blocks_normal.png``, ``isle_blocks_roughness.png`` - a 5x5 atlas of 128 px tiles;
* ``icons/<tile>.png`` - a 64 px icon of each tile for the hotbar and the crafting panel.

Run with ``poetry run python -m tools.samples.diamond_isle.make_atlas <folder>``.
"""

from __future__ import annotations

import math
import random
import sys
from pathlib import Path

from PIL import Image

from tools.demo import generate_atlases as kit

S = kit.S
COLUMNS = 5
TILES = [*kit.VOXEL_TILES, "coal_ore", "diamond_ore", "bedrock", "altar_top", "altar_side", "lantern", "diamond"]


def _ore(seed: int, gem: tuple, glint: tuple, count: int) -> kit.Tile:
    t = kit.BUILDERS["stone"](seed)
    rng = random.Random(seed + 77)
    for _ in range(count):
        cx, cy, r = rng.randrange(S), rng.randrange(S), rng.randint(9, 15)
        for y in range(-r, r + 1):
            for x in range(-r, r + 1):
                d = abs(x) + abs(y)
                if d <= r:
                    c = glint if d < r * 0.4 else gem
                    t.put(cx + x, cy + y, c, 0.75 - 0.3 * d / r, 60)
    return t


def _bedrock(seed: int) -> kit.Tile:
    t = kit.Tile()
    noise = kit._fbm(seed, 6, 3)
    rng = random.Random(seed)

    def px(x: int, y: int):
        v = noise[y * S + x]
        j = rng.randint(-6, 6)
        g = int(28 + 50 * v) + j
        return ((g, g, g + 4), 0.2 + 0.6 * v, 200)

    t.fill(px)
    t.bake_light(0.5)
    return t


def _altar(seed: int, top: bool) -> kit.Tile:
    t = kit.Tile()
    noise = kit._fbm(seed, 8, 2)
    gold, deep = (222, 176, 64), (120, 84, 30)

    def px(x: int, y: int):
        v = noise[y * S + x]
        c = kit._shade((196, 192, 182), 0.85 + 0.25 * v)
        edge = min(x, y, S - 1 - x, S - 1 - y)
        if edge < 8:
            return (gold if edge > 2 else deep, 0.8, 50)
        if top:
            d = abs(x - S // 2) + abs(y - S // 2)
            if 26 < d < 34:
                return (gold, 0.7, 50)
            if d <= 26:
                return ((48, 52, 60), 0.3, 120)
        elif (x // 16 + y // 32) % 3 == 0 and 30 < y < 98 and 20 < x < 108 and (x + y) % 16 < 4:
            return (gold, 0.7, 50)
        return (c, 0.5, 90)

    t.fill(px)
    t.bake_light(0.3)
    return t


def _lantern(seed: int) -> kit.Tile:
    t = kit.Tile()
    wood = kit.BUILDERS["planks"](seed)

    def px(x: int, y: int):
        edge = min(x, y, S - 1 - x, S - 1 - y)
        if edge < 14 or abs(x - S // 2) < 5:
            return (wood.col[y * S + x][:3], 0.8, 160)
        d = math.hypot(x - S / 2, y - S / 2) / (S / 2)
        c = kit._mix((255, 236, 170), (240, 150, 40), d)
        return (c, 0.4, 40)

    t.fill(px)
    return t


def _diamond(seed: int) -> kit.Tile:
    t = kit.Tile()
    rng = random.Random(seed)

    def px(x: int, y: int):
        facet = ((x // 32) + (y // 32)) % 2
        u, v = (x % 32) / 32, (y % 32) / 32
        shine = 1.0 - abs(u - v) if facet else abs(u + v - 1.0)
        c = kit._mix((40, 150, 190), (190, 250, 255), shine)
        j = rng.randint(-4, 4)
        return ((c[0] + j, c[1] + j, c[2]), 0.5 + 0.3 * shine, 30)

    t.fill(px)
    return t


BUILDERS = {
    **kit.BUILDERS,
    "coal_ore": lambda seed: _ore(seed, (34, 32, 34), (78, 72, 78), 8),
    "diamond_ore": lambda seed: _ore(seed, (40, 170, 200), (200, 250, 255), 6),
    "bedrock": _bedrock,
    "altar_top": lambda seed: _altar(seed, True),
    "altar_side": lambda seed: _altar(seed, False),
    "lantern": _lantern,
    "diamond": _diamond,
}
STRENGTH = {
    **kit.NORMAL_STRENGTH,
    "coal_ore": 5.0,
    "diamond_ore": 5.0,
    "bedrock": 6.0,
    "altar_top": 3.0,
    "altar_side": 3.0,
    "lantern": 3.0,
    "diamond": 2.5,
}


def main(out: Path) -> None:
    (out / "icons").mkdir(parents=True, exist_ok=True)
    rows = math.ceil(len(TILES) / COLUMNS)
    size = (COLUMNS * S, rows * S)
    color = Image.new("RGBA", size, (0, 0, 0, 0))
    normal = Image.new("RGBA", size, (128, 128, 255, 255))
    rough = Image.new("RGBA", size, (128, 128, 128, 255))
    for i, name in enumerate(TILES):
        t = BUILDERS[name](1000 + i)
        pos = ((i % COLUMNS) * S, (i // COLUMNS) * S)
        tile = Image.new("RGBA", (S, S))
        tile.putdata(t.col)
        color.paste(tile, pos)
        tile.resize((64, 64), Image.Resampling.BOX).save(out / "icons" / f"{name}.png")
        tn = Image.new("RGBA", (S, S))
        tn.putdata(kit._normal_pixels(t, STRENGTH[name]))
        normal.paste(tn, pos)
        tr = Image.new("RGBA", (S, S))
        tr.putdata([(g, g, g, 255) for g in (int(kit._clamp(v, 0, 255)) for v in t.ro)])
        rough.paste(tr, pos)
    color.save(out / "isle_blocks.png")
    normal.save(out / "isle_blocks_normal.png")
    rough.save(out / "isle_blocks_roughness.png")
    for i, name in enumerate(TILES):
        print(i, name)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
