#!/usr/bin/env python3
"""Draws assets/icon.jpg, the 256x256 picture the Homebrew Menu shows.

Run it again after changing the design:  python3 tools/make_icon.py
Needs Pillow (pip install pillow).
"""
import os

from PIL import Image, ImageDraw

SCALE = 4  # draw big, then shrink for smooth edges
SIZE = 256 * SCALE

TOMATO = (255, 91, 58)
PAPER = (243, 238, 227)
PUTTY = (222, 214, 196)
PUTTY_DARK = (196, 186, 164)
INK = (28, 27, 25)
SKY = (47, 168, 245)
MUSTARD = (242, 184, 34)
MINT = (47, 207, 154)
WHITE = (255, 255, 255)


def px(value):
    return int(round(value * SCALE))


def pad(draw, x, y, size, color, side):
    radius = px(16)
    draw.rounded_rectangle([px(x), px(y + 6), px(x + size), px(y + size)], radius, fill=side)
    draw.rounded_rectangle([px(x), px(y), px(x + size), px(y + size - 6)], radius, fill=color)


def main():
    image = Image.new("RGB", (SIZE, SIZE), TOMATO)
    draw = ImageDraw.Draw(image)

    # The body of the device
    draw.rounded_rectangle([px(14), px(14), px(242), px(242)], px(34), fill=PAPER)

    # Four pads, one of them lit
    size, gap, left, top = 92, 12, 30, 30
    pad(draw, left, top, size, MUSTARD, (190, 140, 20))
    pad(draw, left + size + gap, top, size, PUTTY, PUTTY_DARK)
    pad(draw, left, top + size + gap, size, PUTTY, PUTTY_DARK)
    pad(draw, left + size + gap, top + size + gap, size, SKY, (30, 120, 185))

    # The blob sits on the lit pad
    cx, cy, r = left + size + gap + size / 2, top + size + gap + size / 2 - 3, 30
    draw.ellipse([px(cx - r), px(cy - r), px(cx + r), px(cy + r)], fill=TOMATO)
    for side in (-1, 1):
        ex, ey = cx + side * 12, cy - 6
        draw.ellipse([px(ex - 8.5), px(ey - 8.5), px(ex + 8.5), px(ey + 8.5)], fill=WHITE)
        draw.ellipse([px(ex - 4.3 + 1.5), px(ey - 4.3 + 1), px(ex + 4.3 + 1.5), px(ey + 4.3 + 1)], fill=INK)
    draw.ellipse([px(cx - 5), px(cy + 11), px(cx + 5), px(cy + 16)], fill=INK)

    image = image.resize((256, 256), Image.LANCZOS)
    target = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "icon.jpg")
    # Baseline JPEG without extra metadata, as the Homebrew Menu expects.
    image.save(target, "JPEG", quality=92, progressive=False, optimize=False, subsampling=0)
    print("wrote", os.path.normpath(target), os.path.getsize(target), "bytes")


if __name__ == "__main__":
    main()
