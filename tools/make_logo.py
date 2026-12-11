#!/usr/bin/env python3
"""Draws the Sway logo: the tile with four pads, and the word "sway".

    python3 tools/make_logo.py <folder>

writes into <folder>:

    sway-icon.png            the tile alone, 1024x1024, transparent
    sway-logo.png            tile and word, 400 pixels tall, transparent
    sway-logo-on-paper.png   tile and word on the paper colour, 1704x700

The word is set in Fredoka SemiBold (assets/fonts). Its letters are placed
by hand, not by the font's spacing: at this size the font leaves s and w
further apart than w, a and y. LETTERS holds where each letter starts so the
space between the letters looks even. src/app/splash.cpp uses the same
numbers, so the splash on the console matches the pictures.

Needs Pillow (pip install pillow).
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FREDOKA = ROOT / "assets" / "fonts" / "Fredoka-SemiBold.ttf"

PAPER = (0xF3, 0xEE, 0xE3)
PAPER_TILE = (0xF1, 0xED, 0xE2)
INK = (0x1C, 0x1B, 0x19)
TOMATO = (0xFF, 0x5B, 0x3A)
SKY = (0x2F, 0xA8, 0xF5)
PINK = (0xFF, 0x7E, 0xB6)
LIME = (0xA3, 0xD9, 0x3A)
PADS = [TOMATO, SKY, PINK, LIME]  # pads, sequencer, drift, sway

WORD = "sway"
# Where each letter of the word starts, as a part of the font size. Found by
# moving each letter until the mean gap to the one before, across the x-height,
# is 0.16 of the font size (gaps counted up to 0.25, so open shapes like the
# arms of w and y do not push letters apart). Keep in step with src/app/splash.cpp.
LETTERS = [0.0, 0.4545, 1.2068, 1.7591]
WORD_SIZE = 0.74  # the word's font size, as a part of the tile's height
GAP = 0.20  # between tile and word, as a part of the tile's height


def darker(color, amount=0.22):
    return tuple(round(c * (1 - amount)) for c in color)


def icon(size, supersample=4):
    """The tile, `size` pixels square, drawn on a 256 grid."""
    s = size * supersample / 256.0
    big = round(256 * s)
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)

    def b(x0, y0, x1, y1):
        return [round(x0 * s), round(y0 * s), round(x1 * s), round(y1 * s)]

    d.rounded_rectangle(b(4, 4, 252, 252), round(58 * s), fill=INK)
    d.rounded_rectangle(b(17, 17, 239, 239), round(46 * s), fill=PAPER_TILE)
    pad = 86
    for color, (x, y) in zip(PADS, [(35, 35), (135, 35), (35, 135), (135, 135)]):
        d.rounded_rectangle(b(x, y + 7, x + pad, y + pad), round(18 * s), fill=darker(color))
        d.rounded_rectangle(b(x, y, x + pad, y + pad - 7), round(18 * s), fill=color)
    return image.resize((size, size), Image.LANCZOS)


def word_image(size, color=INK):
    """The word alone at font size `size`. Returns the picture, cropped left and right, and the baseline's y."""
    font = ImageFont.truetype(str(FREDOKA), size)
    ascent, descent = font.getmetrics()
    image = Image.new("RGBA", (round(size * (LETTERS[-1] + 1)), ascent + descent), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    for ch, x in zip(WORD, LETTERS):
        d.text((x * size, ascent), ch, font=font, fill=color, anchor="ls")
    bbox = image.getbbox()
    return image.crop((bbox[0], 0, bbox[2], image.height)), ascent


def lockup(height, color=INK):
    """Tile and word side by side. The tile is `height` tall; the word's x-height is centred on the tile."""
    size = round(height * WORD_SIZE)
    word, ascent = word_image(size, color)
    x_height = -ImageFont.truetype(str(FREDOKA), size).getbbox("x", anchor="ls")[1]
    baseline = round(height / 2 + x_height / 2)
    gap = round(height * GAP)
    pad = height  # room above and below; cropped away at the end
    image = Image.new("RGBA", (height + gap + word.width, height + 2 * pad), (0, 0, 0, 0))
    image.alpha_composite(icon(height), (0, pad))
    image.alpha_composite(word, (height + gap, pad + baseline - ascent))
    return image.crop(image.getbbox())


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    out.mkdir(parents=True, exist_ok=True)

    icon(1024).save(out / "sway-icon.png")

    logo = lockup(386)
    canvas = Image.new("RGBA", (logo.width + 14, logo.height + 14), (0, 0, 0, 0))
    canvas.alpha_composite(logo, (7, 7))
    canvas.save(out / "sway-logo.png")

    paper = Image.new("RGBA", (1704, 700), PAPER + (255,))
    logo = lockup(388)
    # Centred on the tile, not on the y's tail.
    paper.alpha_composite(logo, ((paper.width - logo.width) // 2, (paper.height - 388) // 2))
    paper.convert("RGB").save(out / "sway-logo-on-paper.png")


if __name__ == "__main__":
    main()
