#!/usr/bin/env python3
"""Draws the ClipForge launcher icon and writes every size Android asks for.

A clapperboard: the hinged stick above the board, tilted, light on a dark ground,
with one amber line where the two meet so it stays readable at 48 px. The same
drawing is written as:

  mipmap-*/ic_launcher.png             the legacy icon, every density
  mipmap-*/ic_launcher_round.png       the same, cut in a circle
  mipmap-*/ic_launcher_foreground.png  the adaptive foreground, content inside the
                                       safe zone so launchers can crop it
  mipmap-*/ic_launcher_monochrome.png  one colour on transparent, for themed icons
  drawable/ic_launcher_background.xml  the adaptive background
  mipmap-anydpi-v26/ic_launcher*.xml   the adaptive icon itself
  assets/icon/clipforge-512.png         the store icon

Everything is drawn at four times the target size and reduced, so the edges stay
clean without needing a vector renderer. Re-run it after changing anything here:
    python3 tools/make_icon.py
"""
import pathlib

from PIL import Image, ImageChops, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
ANDROID = ROOT / "android"
STORE = ROOT / "assets" / "icon"

GROUND_TOP = (26, 33, 48, 255)
GROUND_BOTTOM = (12, 15, 20, 255)
BOARD = (243, 246, 250, 255)
INK = (16, 20, 27, 255)
AMBER = (255, 176, 32, 255)

DENSITIES = {"mdpi": 1.0, "hdpi": 1.5, "xhdpi": 2.0, "xxhdpi": 3.0, "xxxhdpi": 4.0}
LEGACY_DP = 48
ADAPTIVE_DP = 108
SUPERSAMPLE = 4

# The drawing, in fractions of the canvas. Content sits inside 0.16..0.84 so it
# survives both the adaptive safe zone and a circular crop.
BOARD_BOX = (0.16, 0.475, 0.84, 0.795)
BOARD_RADIUS = 0.035
STICK_TILT_DEGREES = -7.0
STICK_CENTER_Y = 0.395
STICK_THICKNESS = 0.115
HINGE_BAR = (0.16, 0.448, 0.84, 0.472)


def vertical_gradient(size, top, bottom):
    image = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(image)
    for y in range(size):
        t = y / max(size - 1, 1)
        colour = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(4))
        draw.line([(0, y), (size, y)], fill=colour)
    return image


def rotate(point, origin, degrees):
    from math import cos, radians, sin

    x, y = point[0] - origin[0], point[1] - origin[1]
    a = radians(degrees)
    return (origin[0] + x * cos(a) - y * sin(a), origin[1] + x * sin(a) + y * cos(a))


def stick_polygon(size, scale=1.0, offset=(0.5, 0.5)):
    """The hinged stick as a tilted band, in pixels."""
    def place(fx, fy):
        return ((offset[0] + (fx - 0.5) * scale) * size,
                (offset[1] + (fy - 0.5) * scale) * size)

    left, right = 0.17, 0.83
    top_y = STICK_CENTER_Y - STICK_THICKNESS / 2
    bottom_y = STICK_CENTER_Y + STICK_THICKNESS / 2
    corners = [place(left, top_y), place(right, top_y), place(right, bottom_y), place(left, bottom_y)]
    pivot = place(left, STICK_CENTER_Y)
    return [rotate(c, pivot, STICK_TILT_DEGREES) for c in corners]


def draw_mark(image, size, scale=1.0, offset=(0.5, 0.5), mono=False):
    """The clapperboard itself, without the ground behind it.

    The stripes are drawn on their own layer and cut to the stick's shape, because
    a stripe drawn as a plain band runs past the edge of the stick and the mark stops
    reading as a clapperboard - which is exactly what the first attempt looked like.
    """
    draw = ImageDraw.Draw(image)

    def place(fx, fy):
        return ((offset[0] + (fx - 0.5) * scale) * size,
                (offset[1] + (fy - 0.5) * scale) * size)

    ink = (255, 255, 255, 255) if mono else INK
    paper = (255, 255, 255, 255) if mono else BOARD

    # The board.
    box = [place(BOARD_BOX[0], BOARD_BOX[1])[0], place(BOARD_BOX[0], BOARD_BOX[1])[1],
           place(BOARD_BOX[2], BOARD_BOX[3])[0], place(BOARD_BOX[2], BOARD_BOX[3])[1]]
    draw.rounded_rectangle(box, radius=BOARD_RADIUS * size * scale, fill=paper)

    # The stick: filled, then the stripes are composited through its own mask.
    stick = stick_polygon(size, scale, offset)
    stick_mask = Image.new("L", image.size, 0)
    ImageDraw.Draw(stick_mask).polygon(stick, fill=255)
    draw.polygon(stick, fill=paper)

    stripes = Image.new("RGBA", image.size, (0, 0, 0, 0))
    stripe_draw = ImageDraw.Draw(stripes)
    count = 4
    for i in range(1, count + 1):
        fx = 0.17 + (0.83 - 0.17) * i / (count + 1)
        band = [place(fx - 0.014, STICK_CENTER_Y - STICK_THICKNESS),
                place(fx + 0.006, STICK_CENTER_Y - STICK_THICKNESS),
                place(fx + 0.014, STICK_CENTER_Y + STICK_THICKNESS),
                place(fx - 0.006, STICK_CENTER_Y + STICK_THICKNESS)]
        pivot = place(0.17, STICK_CENTER_Y)
        stripe_draw.polygon([rotate(c, pivot, STICK_TILT_DEGREES) for c in band],
                            fill=ink if not mono else (0, 0, 0, 255))
    stripes.putalpha(ImageChops.multiply(stripes.getchannel("A"), stick_mask))
    if mono:
        # Themed icons are one colour on transparent: the stripes are holes.
        alpha = ImageChops.subtract(image.getchannel("A"), stripes.getchannel("A"))
        image.putalpha(alpha)
    else:
        image.alpha_composite(stripes)

    # The amber hinge: a strip along the stick's own bottom edge, tilted with it.
    # Drawn as a separate horizontal bar it left a wedge of background between the
    # stick and the board, which read as a mistake rather than as a hinge.
    if not mono:
        bottom = STICK_CENTER_Y + STICK_THICKNESS / 2
        pivot = place(0.17, STICK_CENTER_Y)
        left = rotate(place(0.17, bottom), pivot, STICK_TILT_DEGREES)
        right = rotate(place(0.83, bottom), pivot, STICK_TILT_DEGREES)
        depth = 0.024 * size * scale
        ImageDraw.Draw(image).polygon(
            [left, right, (right[0], right[1] + depth), (left[0], left[1] + depth)], fill=AMBER)


def render_legacy(size, round_corners=False):
    big = size * SUPERSAMPLE
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ground = vertical_gradient(big, GROUND_TOP, GROUND_BOTTOM)
    mask = Image.new("L", (big, big), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, big - 1, big - 1],
                                           radius=big * (0.5 if round_corners else 0.22), fill=255)
    image.paste(ground, (0, 0), mask)
    draw_mark(image, big, scale=0.94)
    return image.resize((size, size), Image.LANCZOS)


def render_adaptive_foreground(size):
    big = size * SUPERSAMPLE
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    # The launcher shows 72 of the 108: the drawing is 0.68 wide on its own, so 0.96
    # of that puts it just inside the safe zone instead of floating in the middle of
    # a lot of empty space, which is what the first attempt did.
    draw_mark(image, big, scale=0.96)
    return image.resize((size, size), Image.LANCZOS)


def render_monochrome(size):
    big = size * SUPERSAMPLE
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    draw_mark(image, big, scale=0.96, mono=True)
    return image.resize((size, size), Image.LANCZOS)


ADAPTIVE_XML = """<?xml version="1.0" encoding="utf-8"?>
<!-- Generated by tools/make_icon.py. -->
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@drawable/ic_launcher_background" />
    <foreground android:drawable="@mipmap/ic_launcher_foreground" />
    <monochrome android:drawable="@mipmap/ic_launcher_monochrome" />
</adaptive-icon>
"""

BACKGROUND_XML = """<?xml version="1.0" encoding="utf-8"?>
<!-- Generated by tools/make_icon.py: the adaptive background. -->
<shape xmlns:android="http://schemas.android.com/apk/res/android" android:shape="rectangle">
    <gradient android:angle="270" android:startColor="#1A2130" android:endColor="#0C0F14" />
</shape>
"""


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def main():
    for name, factor in DENSITIES.items():
        folder = ANDROID / "res" / f"mipmap-{name}"
        legacy = int(LEGACY_DP * factor)
        adaptive = int(ADAPTIVE_DP * factor)

        folder.mkdir(parents=True, exist_ok=True)
        path = folder / "ic_launcher.png"
        render_legacy(legacy).save(path)
        render_legacy(legacy, round_corners=True).save(folder / "ic_launcher_round.png")
        render_adaptive_foreground(adaptive).save(folder / "ic_launcher_foreground.png")
        render_monochrome(adaptive).save(folder / "ic_launcher_monochrome.png")
        print(f"{folder.name}: launcher {legacy}px, adaptive {adaptive}px")

    adaptive_dir = ANDROID / "res" / "mipmap-anydpi-v26"
    write(adaptive_dir / "ic_launcher.xml", ADAPTIVE_XML.encode())
    write(adaptive_dir / "ic_launcher_round.xml", ADAPTIVE_XML.encode())
    write(ANDROID / "res" / "drawable" / "ic_launcher_background.xml", BACKGROUND_XML.encode())

    STORE.mkdir(parents=True, exist_ok=True)
    render_legacy(512).save(STORE / "clipforge-512.png")
    render_legacy(1024).save(STORE / "clipforge-1024.png")
    print("store: 512 and 1024")


if __name__ == "__main__":
    main()
