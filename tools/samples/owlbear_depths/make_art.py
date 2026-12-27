"""Owlbear Depths art: the dungeon tiles, the sprites of the hero, the monsters and the items, the HUD icons, the title.

Writes into the folder given as argument, for Owl Nest to copy in (`asset.copy_in`):

* ``depths_tiles.png`` - 8 x 2 tiles of 32 px (floors, walls, stairs, the markers of the generator, the fog);
* ``depths_sprites.png`` - 8 x 2 sprites of 32 px (hero, monsters, items, the strike);
* ``icons/<name>.png`` - 64 px icons of the HUD;
* ``title.png`` - the name of the game.

Run with ``poetry run python -m tools.samples.owlbear_depths.make_art <folder>``.
"""

from __future__ import annotations

import random
import sys
from pathlib import Path

from PIL import Image, ImageDraw

from tools.samples import art_kit as art

PIXEL = 16
"""Side of a drawing in pixels, scaled up twice for the tiles and the sprites."""
COLUMNS = 8

PALETTE = {
    "k": (22, 16, 26),
    "s": (234, 192, 150),
    "h": (120, 72, 40),
    "b": (70, 110, 200),
    "B": (40, 60, 130),
    "g": (176, 184, 196),
    "G": (110, 112, 124),
    "w": (244, 244, 236),
    "r": (210, 48, 52),
    "R": (130, 24, 36),
    "y": (250, 210, 70),
    "Y": (190, 130, 30),
    "n": (150, 100, 62),
    "N": (96, 62, 40),
    "e": (96, 190, 80),
    "E": (50, 120, 50),
    "p": (150, 90, 190),
    "P": (90, 50, 120),
    "o": (240, 150, 50),
    "m": (236, 150, 170),
}

SPRITES: dict[str, list[str]] = {
    "hero": [
        "................",
        "......kkkk......",
        ".....khhhhk.....",
        "....khhhhhhk....",
        "....khsssshk....",
        "....kskssksk....",
        "....kssssssk....",
        ".....kssssk...g.",
        "...kkbbbbbbkk.g.",
        "..ksbbBbbBbbskg.",
        "..ksbbBbbBbbskg.",
        "..kkkbbbbbbkkyk.",
        "....knnnnnnk.k..",
        "....kBBkkBBk....",
        "....kNNk.kNNk...",
        "....kkk...kkk...",
    ],
    "rat": [
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "........kkkk....",
        "......kkGGGGk...",
        ".....kGGGGGGGkk.",
        "..kk.kGGGGGGGrkk",
        ".kmmkGGGGGGGGGmk",
        "km..kGGGGGGGGkk.",
        "k....kGkkkkGk...",
        "......kk...kk...",
        "................",
        "................",
    ],
    "bat": [
        "................",
        "................",
        "................",
        "kk............kk",
        "kPk..........kPk",
        "kPPk..k..k..kPPk",
        "kPPPkkpkkpkkPPPk",
        "kPPPPkppppkPPPPk",
        ".kPPPkprrpkPPPk.",
        ".kPPkppwwppkPPk.",
        "..kk.kppppk.kk..",
        "......kppk......",
        ".......kk.......",
        "................",
        "................",
        "................",
    ],
    "goblin": [
        "................",
        "................",
        "......kkkk......",
        "..kk.keeeek.kk..",
        "..keekeeeekeek..",
        "...kkerkkrekk...",
        ".....keeeek.....",
        ".....kewwek.....",
        "....kknnnnkk....",
        "...keknnnnkek.g.",
        "...keknnnnkekgk.",
        "....kknnnnkkk...",
        ".....kNNkNNk....",
        ".....kEEkEEk....",
        ".....kkk.kkk....",
        "................",
    ],
    "skeleton": [
        "......kkkk......",
        ".....kwwwwk.....",
        "....kwwwwwwk....",
        "....kwkwwkwk....",
        "....kwwwwwwk....",
        ".....kwkwkk.....",
        "......kwwk......",
        "...kkkwwwwkkk...",
        "..kw.kwkkwk.wk..",
        "..kw.kwwwwk.wkg.",
        "..kk.kwkkwk.kgk.",
        "......kwwk...k..",
        ".....kwkkwk.....",
        ".....kwk.kwk....",
        ".....kwk.kwk....",
        "....kkk...kkk...",
    ],
    "slime": [
        "................",
        "................",
        "................",
        "................",
        "................",
        "......kkkk......",
        "....kkeeeekk....",
        "...keeweeeeek...",
        "..keeeeeeeeeek..",
        "..keekeeeekeek..",
        ".keeeeeeeeeeeek.",
        ".keEEeeeeeeEEek.",
        ".kEEEEEEEEEEEEk.",
        "..kkkkkkkkkkkk..",
        "................",
        "................",
    ],
    "owlbear": [
        "..kk........kk..",
        ".knnk......knnk.",
        ".knnnkkkkkknnnk.",
        "..knnnnnnnnnnk..",
        ".knnwwnnnnwwnnk.",
        ".knwkwnnnnwkwnk.",
        ".knnwwnookwwnnk.",
        ".knnnnnookknnnk.",
        "knnnnnnkknnnnnnk",
        "knNnnnnnnnnnnNnk",
        "knNNnnnyynnnNNnk",
        "knNNnnyyyynnNNnk",
        ".knNnnyyyynnNnk.",
        ".kwkwnnnnnnwkwk.",
        "..k.kNNkkNNk.k..",
        "....kkk..kkk....",
    ],
    "potion": [
        "................",
        "................",
        "......kkkk......",
        "......kwwk......",
        "......knnk......",
        ".......kk.......",
        "......kwwk......",
        ".....krrrrk.....",
        "....krwrrrrk....",
        "...krrwrrrrrk...",
        "...krrrrrrrrk...",
        "...kRrrrrrrRk...",
        "....kRRRRRRk....",
        ".....kkkkkk.....",
        "................",
        "................",
    ],
    "gold": [
        "................",
        "................",
        "................",
        "................",
        "........kkkk....",
        ".......kyyyyk...",
        "......kyywyyYk..",
        "....kkkyyyyYk...",
        "...kyyyykkkkkk..",
        "..kyywyyYkyyyyk.",
        "..kkyyyyYkywyyYk",
        ".kyyykkkkkyyyyYk",
        ".kywyyYk.kkkkkk.",
        ".kkyyyYk........",
        "..kkkkk.........",
        "................",
    ],
    "sword": [
        "..............kk",
        ".............kgk",
        "............kgwk",
        "...........kgwk.",
        "..........kgwk..",
        ".........kgwk...",
        "........kgwk....",
        "..kk...kgwk.....",
        "..kyk.kgwk......",
        "...kykgwk.......",
        "....kyyk........",
        "...knkyyk.......",
        "..knk.kyk.......",
        ".knk...kk.......",
        ".kk.............",
        "................",
    ],
    "shield": [
        "................",
        "..kkkkkkkkkkkk..",
        "..kggggggggggk..",
        "..kgbbbbbbbbgk..",
        "..kgbbbyybbbgk..",
        "..kgbbbyybbbgk..",
        "..kgbyyyyyybgk..",
        "..kgbyyyyyybgk..",
        "..kgbbbyybbbgk..",
        "...kgbbyybbgk...",
        "...kgbbyybbgk...",
        "....kgbbbbgk....",
        ".....kgbbgk.....",
        "......kggk......",
        ".......kk.......",
        "................",
    ],
    "strike": [
        "................",
        "..........ww....",
        "............w...",
        ".............w..",
        "..............w.",
        ".......r......w.",
        "........r.....w.",
        ".........r...w..",
        "..........r.w...",
        "...........w....",
        "..........w.r...",
        ".........w...r..",
        "........w.......",
        "................",
        "................",
        "................",
    ],
}
SPRITE_ORDER = [
    "hero",
    "rat",
    "bat",
    "goblin",
    "skeleton",
    "slime",
    "owlbear",
    "potion",
    "gold",
    "sword",
    "shield",
    "strike",
]

ICONS: dict[str, list[str]] = {
    "heart": [
        "................",
        "................",
        "..kkkk....kkkk..",
        ".krrrrk..krrrrk.",
        "krrwwrrkkrrrrrRk",
        "krwwrrrrrrrrrrRk",
        "krrrrrrrrrrrrrRk",
        "krrrrrrrrrrrrRRk",
        ".krrrrrrrrrrRRk.",
        "..krrrrrrrrRRk..",
        "...krrrrrrRRk...",
        "....krrrrRRk....",
        ".....krrRRk.....",
        "......kRRk......",
        ".......kk.......",
        "................",
    ],
    "skull": [
        "................",
        "....kkkkkkkk....",
        "...kwwwwwwwwk...",
        "..kwwwwwwwwwwk..",
        "..kwwwwwwwwwwk..",
        "..kwkkkwwkkkwk..",
        "..kwkkkwwkkkwk..",
        "..kwwwwkkwwwwk..",
        "...kwwwkkwwwk...",
        "....kwwwwwwk....",
        "....kwkwkwwk....",
        "....kkkkkkkk....",
        "................",
        "................",
        "................",
        "................",
    ],
}


def _pixels(rows: list[str]) -> Image.Image:
    image = Image.new("RGBA", (PIXEL, PIXEL), (0, 0, 0, 0))
    for y, row in enumerate(rows[:PIXEL]):
        for x, char in enumerate(row.ljust(PIXEL, ".")[:PIXEL]):
            if char in PALETTE:
                image.putpixel((x, y), (*PALETTE[char], 255))
    return image


def _shade(colour: tuple[int, int, int], amount: int) -> tuple[int, int, int, int]:
    return (*(max(0, min(255, c + amount)) for c in colour), 255)  # type: ignore[return-value]


def _stones(seed: int, base: tuple[int, int, int], joint: tuple[int, int, int], block: int) -> Image.Image:
    """Flagstones of ``block`` pixels separated by joints, each stone of its own shade."""
    rng = random.Random(seed)
    image = Image.new("RGBA", (PIXEL, PIXEL))
    shades = {(bx, by): rng.randint(-12, 12) for bx in range(4) for by in range(4)}
    for y in range(PIXEL):
        for x in range(PIXEL):
            row = y // block
            shift = (block // 2) * (row % 2)
            column = ((x + shift) % PIXEL) // block
            edge = y % block == 0 or (x + shift) % block == 0
            colour = joint if edge else base
            image.putpixel((x, y), _shade(colour, 0 if edge else shades[(column, row)] + rng.randint(-5, 5)))
    return image


def _wall(seed: int, base: tuple[int, int, int], joint: tuple[int, int, int]) -> Image.Image:
    """Bricks lit from above, the lowest row in shadow."""
    image = _stones(seed, base, joint, 4)
    for x in range(PIXEL):
        image.putpixel((x, 0), _shade(base, 40))
        for y in (14, 15):
            r, g, b, _ = image.getpixel((x, y))  # type: ignore[misc]
            image.putpixel((x, y), (r // 2, g // 2, b // 2, 255))
    return image


def _rough(seed: int, base: tuple[int, int, int], spread: int) -> Image.Image:
    rng = random.Random(seed)
    image = Image.new("RGBA", (PIXEL, PIXEL))
    for y in range(PIXEL):
        for x in range(PIXEL):
            image.putpixel((x, y), _shade(base, rng.randint(-spread, spread)))
    return image


def _with_dot(image: Image.Image, colour: tuple[int, int, int]) -> Image.Image:
    marked = image.copy()
    ImageDraw.Draw(marked).ellipse((5, 5, 10, 10), fill=(*colour, 255), outline=(*PALETTE["k"], 255))
    return marked


def _stairs(floor: Image.Image) -> Image.Image:
    image = floor.copy()
    draw = ImageDraw.Draw(image)
    for step in range(4):
        shade = 80 - step * 22
        draw.rectangle((2 + step * 2, 2 + step * 3, 13, 4 + step * 3), fill=(shade, shade - 6, shade + 4, 255))
    draw.rectangle((2, 2, 13, 14), outline=(*PALETTE["k"], 255))
    return image


def _bones(floor: Image.Image) -> Image.Image:
    image = floor.copy()
    draw = ImageDraw.Draw(image)
    bone = (*PALETTE["w"], 255)
    draw.line((3, 11, 9, 8), fill=bone)
    draw.line((7, 12, 12, 12), fill=bone)
    draw.point((3, 10), fill=bone)
    draw.point((12, 11), fill=bone)
    return image


def _moss(floor: Image.Image, seed: int) -> Image.Image:
    rng = random.Random(seed)
    image = floor.copy()
    for _ in range(26):
        x, y = rng.randrange(PIXEL), rng.randrange(PIXEL)
        image.putpixel((x, y), (*PALETTE["E" if rng.random() < 0.5 else "e"], 255))
    return image


def _torch(wall: Image.Image) -> Image.Image:
    image = wall.copy()
    draw = ImageDraw.Draw(image)
    draw.rectangle((7, 7, 8, 12), fill=(*PALETTE["N"], 255))
    draw.ellipse((5, 2, 10, 8), fill=(*PALETTE["o"], 255))
    draw.ellipse((6, 4, 9, 7), fill=(*PALETTE["y"], 255))
    return image


def tiles() -> list[Image.Image]:
    """The tiles in tileset order (see the sample page): floors and walls of the three styles, then the fog."""
    floor = _stones(1, (92, 86, 100), (54, 48, 62), 8)
    wall = _wall(2, (112, 92, 84), (58, 44, 44))
    cave_floor = _rough(5, (96, 80, 62), 9)
    cave_wall = _rough(6, (62, 50, 44), 14)
    lair_floor = _stones(7, (92, 52, 50), (50, 24, 28), 8)
    lair_wall = _wall(8, (120, 56, 48), (60, 24, 24))
    fog = Image.new("RGBA", (PIXEL, PIXEL), (8, 6, 10, 255))
    shade = Image.new("RGBA", (PIXEL, PIXEL), (8, 6, 10, 150))
    return [
        floor,
        _stones(3, (86, 80, 94), (50, 44, 58), 8),
        wall,
        _stairs(floor),
        _with_dot(floor, PALETTE["r"]),
        _with_dot(floor, PALETTE["y"]),
        cave_floor,
        cave_wall,
        lair_floor,
        lair_wall,
        fog,
        shade,
        _bones(floor),
        _moss(floor, 9),
        _torch(wall),
        _with_dot(floor, PALETTE["p"]),
    ]


def sheet(images: list[Image.Image], scale: int) -> Image.Image:
    side = PIXEL * scale
    rows = (len(images) + COLUMNS - 1) // COLUMNS
    out = Image.new("RGBA", (COLUMNS * side, rows * side), (0, 0, 0, 0))
    for index, image in enumerate(images):
        cell = image.resize((side, side), Image.Resampling.NEAREST)
        out.paste(cell, ((index % COLUMNS) * side, (index // COLUMNS) * side))
    return out


def _cavern(image: Image.Image, _draw: ImageDraw.ImageDraw, width: int, height: int) -> None:
    """Two claw marks behind the name."""
    draw = ImageDraw.Draw(image)
    s = art.SS
    for offset in (-1, 0, 1):
        x = width * s // 2 + offset * 90 * s
        draw.line((x - 160 * s, 30 * s, x + 120 * s, (height - 30) * s), fill=(120, 30, 30, 140), width=14 * s)


def main(out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    (out / "icons").mkdir(exist_ok=True)
    sheet(tiles(), 2).save(out / "depths_tiles.png")
    sheet([_pixels(SPRITES[name]) for name in SPRITE_ORDER], 2).save(out / "depths_sprites.png")
    for name, rows in {**ICONS, **{n: SPRITES[n] for n in ("potion", "gold", "sword", "shield")}}.items():
        _pixels(rows).resize((64, 64), Image.Resampling.NEAREST).save(out / "icons" / f"{name}.png")
    _stairs(tiles()[0]).resize((64, 64), Image.Resampling.NEAREST).save(out / "icons" / "stairs.png")
    art.title_art(
        "OWLBEAR DEPTHS", "OpenSans-ExtraBold", (250, 220, 150), (190, 70, 40), (30, 12, 10), 130, _cavern, 3.0
    ).save(out / "title.png")
    print("art in", out)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
