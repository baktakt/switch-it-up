#!/usr/bin/env python3
"""Makes a video of sway being played.

Runs the desktop build with --film, which plays the instrument by a script and
hands over every picture and the sound that goes with it. Around the screen
this draws what the hands do: two controllers that lean, rise and shake, with
the buttons that are down lit up, and a line that says what is going on.

    python3 tools/film.py [--out sway.mp4] [--binary path/to/switch-it-up]

Needs Pillow (pip install pillow), ffmpeg and a desktop build
(cmake --preset desktop && cmake --build --preset desktop).
"""
import argparse
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONT = ROOT / "assets" / "fonts" / "Quicksand-Bold.ttf"

HEADER = 512  # bytes of text in front of every picture, see src/app/film.cpp
WIDTH, HEIGHT = 1920, 1080
SCREEN_AT = (320, 56)  # where the screen of the app sits in the video
SCREEN_RADIUS = 30

# The colours of the app, see src/app/theme.h
INK = (0x1C, 0x1B, 0x19)
INK_SOFT = (0x6F, 0x6A, 0x60)
PAPER = (0xF3, 0xEE, 0xE3)
PUTTY = (0xDE, 0xD6, 0xC4)
PUTTY_DARK = (0xC4, 0xBA, 0xA4)
LIME = (0xA3, 0xD9, 0x3A)
NIGHT = (0x24, 0x22, 0x3A)
NIGHT_TYPE = (0x8F, 0x8A, 0xA8)
BACKGROUND = (0x15, 0x14, 0x1F)

# Button bits, see src/app/input.h
A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, LEFT, UP, RIGHT, DOWN = (1 << n for n in range(14))

# A controller is drawn four times as large as it is shown and kept twice as
# large, so that its edges stay smooth when it is turned.
BODY_W, BODY_H = 176, 436
PAD_X, PAD_TOP, PAD_BOTTOM = 30, 60, 30  # room around the body for the shoulder buttons and the outline
DRAW = 4
KEEP = 2
SHOWN = 0.72  # of that size is how large it is shown: leaned all the way it just fits beside the screen


def font(size):
    return ImageFont.truetype(str(FONT), size)


def controller(side, buttons):
    """One controller with the buttons in `buttons` lit up, as a picture KEEP times its size."""
    s = DRAW
    w, h = BODY_W + 2 * PAD_X, BODY_H + PAD_TOP + PAD_BOTTOM
    image = Image.new("RGBA", (w * s, h * s), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    left = side == "left"

    def box(x0, y0, x1, y1):
        return [round(x0 * s), round(y0 * s), round(x1 * s), round(y1 * s)]

    def disc(cx, cy, radius, fill):
        draw.ellipse(box(cx - radius, cy - radius, cx + radius, cy + radius), fill=fill)

    def label(text, cx, cy, size, fill):
        draw.text((cx * s, cy * s), text, font=font(size * s), fill=fill, anchor="mm")

    def lit(bit):
        return buttons & bit != 0

    x0, y0 = PAD_X, PAD_TOP
    x1, y1 = x0 + BODY_W, y0 + BODY_H

    # The shoulder buttons look over the top edge: the trigger on the outside, the bumper on the inside.
    trigger, bumper = (ZL, L) if left else (ZR, R)
    names = {ZL: "zl", L: "l", ZR: "zr", R: "r"}
    slots = [(x0 + 8, x0 + 84), (x0 + 92, x1 - 8)]
    order = [trigger, bumper] if left else [bumper, trigger]
    for (from_x, to_x), bit in zip(slots, order):
        on = lit(bit)
        top = y0 - (40 if not on else 34)
        draw.rounded_rectangle(box(from_x, top, to_x, y0 + 30), radius=14 * s, fill=INK)
        draw.rounded_rectangle(box(from_x + 5, top + 5, to_x - 5, y0 + 30), radius=10 * s, fill=LIME if on else PUTTY_DARK)
        label(names[bit], (from_x + to_x) / 2, top + 19, 20, INK)

    # The body: round on the outside, almost straight where it would slide onto a console.
    def body(inset, fill):
        outer, inner = 78 - inset, 20 - inset * 0.5
        draw.rounded_rectangle(box(x0 + inset, y0 + inset, x1 - inset, y1 - inset), radius=outer * s, fill=fill)
        half = (x0 + x1) / 2
        if left:
            draw.rounded_rectangle(box(half, y0 + inset, x1 - inset, y1 - inset), radius=inner * s, fill=fill)
        else:
            draw.rounded_rectangle(box(x0 + inset, y0 + inset, half, y1 - inset), radius=inner * s, fill=fill)

    body(0, INK)
    body(6, PAPER)

    middle = (x0 + x1) / 2 + (-4 if left else 4)
    stick_y, keys_y = (y0 + 128, y0 + 276) if left else (y0 + 276, y0 + 128)

    # The stick.
    disc(middle, stick_y, 42, INK)
    disc(middle, stick_y, 31, (0x3A, 0x38, 0x33))
    disc(middle, stick_y, 22, (0x2A, 0x28, 0x25))

    # Four keys in a diamond: the d-pad on the left, a b x y on the right.
    reach = 46
    if left:
        keys = [(UP, 0, -reach, 270), (RIGHT, reach, 0, 0), (DOWN, 0, reach, 90), (LEFT, -reach, 0, 180)]
    else:
        keys = [(X, 0, -reach, "x"), (A, reach, 0, "a"), (B, 0, reach, "b"), (Y, -reach, 0, "y")]
    for bit, dx, dy, mark in keys:
        on = lit(bit)
        cx, cy = middle + dx, keys_y + dy
        if on:
            disc(cx, cy, 30, LIME + (110,))
        disc(cx, cy, 23, INK)
        if on:
            disc(cx, cy, 18.5, LIME)
        ink = INK if on else PAPER
        if isinstance(mark, str):
            label(mark, cx, cy - 1, 24, ink)
        else:
            # An arrow that points the way of the key.
            size = 9.5
            angle = math.radians(mark)
            points = []
            for turn in (0.0, 2.35, -2.35):
                points.append(((cx + size * math.cos(angle + turn)) * s, (cy + size * math.sin(angle + turn)) * s))
            draw.polygon(points, fill=ink)

    # Minus on the left controller, plus on the right one.
    bit = MINUS if left else PLUS
    on = lit(bit)
    cx, cy = (x1 - 36, y0 + 46) if left else (x0 + 36, y0 + 46)
    disc(cx, cy, 15, INK)
    if on:
        disc(cx, cy, 11, LIME)
    ink = INK if on else PAPER
    draw.rounded_rectangle(box(cx - 7, cy - 1.8, cx + 7, cy + 1.8), radius=1 * s, fill=ink)
    if not left:
        draw.rounded_rectangle(box(cx - 1.8, cy - 7, cx + 1.8, cy + 7), radius=1 * s, fill=ink)

    return image.resize((w * KEEP, h * KEEP), Image.LANCZOS)


class Stage:
    """Puts the screen of the app, the two controllers and the caption together."""

    def __init__(self, screen_size, rate):
        self.screen_size = screen_size
        self.rate = rate
        self.background = Image.new("RGB", (WIDTH, HEIGHT), BACKGROUND)
        draw = ImageDraw.Draw(self.background)
        # What each hand is for, under where its controller rests.
        small = font(26)
        draw.text((160, 704), "left hand", font=small, fill=NIGHT_TYPE, anchor="mm")
        draw.text((160, 738), "the chord", font=small, fill=INK_SOFT, anchor="mm")
        draw.text((WIDTH - 160, 704), "right hand", font=small, fill=NIGHT_TYPE, anchor="mm")
        draw.text((WIDTH - 160, 738), "the reeds", font=small, fill=INK_SOFT, anchor="mm")
        self.mask = Image.new("L", screen_size, 0)
        ImageDraw.Draw(self.mask).rounded_rectangle(
            [0, 0, screen_size[0] - 1, screen_size[1] - 1], radius=SCREEN_RADIUS, fill=255
        )
        self.sprites = {}
        self.captions = {}
        self.caption = None  # of the picture before
        self.caption_age = 0

    def sprite(self, side, buttons):
        mine = (ZL | L | MINUS | LEFT | UP | RIGHT | DOWN) if side == "left" else (ZR | R | PLUS | A | B | X | Y)
        key = (side, buttons & mine)
        if key not in self.sprites:
            self.sprites[key] = controller(side, buttons & mine)
        return self.sprites[key]

    def caption_picture(self, text):
        if text not in self.captions:
            image = Image.new("RGBA", (WIDTH, 120), (0, 0, 0, 0))
            ImageDraw.Draw(image).text((WIDTH // 2, 60), text, font=font(50), fill=PAPER, anchor="mm")
            self.captions[text] = image
        return self.captions[text]

    def place(self, frame, side, buttons, lean, lift, shake, picture):
        sprite = self.sprite(side, buttons)
        turned = sprite.rotate(-math.degrees(lean), resample=Image.BICUBIC, expand=True)
        size = (round(turned.width * SHOWN / KEEP), round(turned.height * SHOWN / KEEP))
        turned = turned.resize(size, Image.LANCZOS)
        cx = 160 if side == "left" else WIDTH - 160
        cy = 400
        # A raised hand goes up, a shaken one trembles.
        cx += 9.0 * shake * math.sin(2.0 * math.pi * 9.0 * picture / self.rate)
        cy -= 150.0 * lift
        frame.paste(turned, (round(cx - turned.width / 2), round(cy - turned.height / 2)), turned)

    def compose(self, picture, screen, state):
        frame = self.background.copy()
        frame.paste(screen, SCREEN_AT, self.mask)
        buttons = state["buttons"]
        self.place(frame, "left", buttons, *state["left"], picture)
        self.place(frame, "right", buttons, *state["right"], picture)
        text = state["caption"]
        if text != self.caption:
            # A new caption fades in. The one the film opens with is there from the first picture.
            self.caption_age = 0 if self.caption is not None else 8
            self.caption = text
        self.caption_age += 1
        if text:
            words = self.caption_picture(text)
            alpha = min(1.0, self.caption_age / 8.0)
            if alpha < 1.0:
                words = words.copy()
                words.putalpha(words.getchannel("A").point(lambda value: int(value * alpha)))
            frame.paste(words, (0, 862), words)
        return frame


def read_exactly(stream, count):
    data = bytearray()
    while len(data) < count:
        chunk = stream.read(count - len(data))
        if not chunk:
            break
        data += chunk
    return bytes(data)


def parse(line):
    """A line in front of a picture: picture N buttons N left L R S right L R S caption TEXT"""
    text = line.decode("utf-8", "replace").rstrip()
    head, _, caption = text.partition(" caption ")
    words = head.split()
    values = {words[i]: i for i in range(len(words))}
    at = values["left"]
    left = tuple(float(v) for v in words[at + 1 : at + 4])
    at = values["right"]
    right = tuple(float(v) for v in words[at + 1 : at + 4])
    return {
        "picture": int(words[values["picture"] + 1]),
        "buttons": int(words[values["buttons"] + 1]),
        "left": left,
        "right": right,
        "caption": caption.strip() if " caption " in text else "",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--out", default="sway.mp4", help="the video to write (default: sway.mp4)")
    parser.add_argument("--binary", default=str(ROOT / "build" / "desktop" / "switch-it-up"))
    parser.add_argument("--frames", help="a film.frames file that is already there, with film.wav next to it")
    parser.add_argument("--stills", help="also save every 60th picture of the video into this folder")
    args = parser.parse_args()

    binary = Path(args.binary)
    if not args.frames and not binary.exists():
        sys.exit(f"{binary} not found. Build the desktop version first: cmake --preset desktop")

    with tempfile.TemporaryDirectory() as scratch:
        scratch = Path(scratch)
        app = None
        if args.frames:
            frames_path = Path(args.frames)
            sound_path = frames_path.with_name("film.wav")
        else:
            # The app writes into a pipe and waits for us: no file of many gigabytes in between.
            frames_path = scratch / "film.frames"
            sound_path = scratch / "film.wav"
            os.mkfifo(frames_path)
            data = scratch / "data"  # empty, so the film starts from the demo beat
            data.mkdir()
            environment = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
            app = subprocess.Popen(
                [str(binary), "--film", str(scratch), "--data", str(data)], env=environment, stdout=subprocess.DEVNULL
            )

        # The pictures first, kept exactly as they are. The sound is only there once the app has finished.
        silent = scratch / "silent.mkv"
        with open(frames_path, "rb") as stream:
            first = read_exactly(stream, HEADER).decode().split()
            if first[:2] != ["switch-it-up", "film"]:
                sys.exit("this is not a film of switch-it-up")
            size = (int(first[first.index("width") + 1]), int(first[first.index("height") + 1]))
            rate = int(first[first.index("rate") + 1])
            stage = Stage(size, rate)
            encoder = subprocess.Popen(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                 "-s", f"{WIDTH}x{HEIGHT}", "-r", str(rate), "-i", "-",
                 "-c:v", "libx264rgb", "-preset", "ultrafast", "-qp", "0", str(silent)],
                stdin=subprocess.PIPE,
            )  # fmt: skip
            count = 0
            while True:
                line = read_exactly(stream, HEADER)
                if len(line) < HEADER:
                    break
                pixels = read_exactly(stream, size[0] * size[1] * 3)
                if len(pixels) < size[0] * size[1] * 3:
                    break
                state = parse(line)
                screen = Image.frombytes("RGB", size, pixels)
                frame = stage.compose(count, screen, state)
                if args.stills and count % 60 == 0:
                    Path(args.stills).mkdir(parents=True, exist_ok=True)
                    frame.save(Path(args.stills) / f"still-{count:05d}.png")
                encoder.stdin.write(frame.tobytes())
                count += 1
            encoder.stdin.close()
            if encoder.wait() != 0:
                sys.exit("ffmpeg could not write the pictures")
        if app is not None and app.wait() != 0:
            sys.exit("the app did not finish the film")
        if count == 0:
            sys.exit("the film has no pictures")

        # The sound goes under the pictures, a little below full level, and both fade out at the end.
        seconds = count / rate
        fade = 1.2
        result = subprocess.run(
            ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", str(silent), "-i", str(sound_path),
             "-vf", f"fade=t=out:st={seconds - fade:.3f}:d={fade},"
                    "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
             "-af", f"volume=-1.5dB,afade=t=out:st={seconds - fade:.3f}:d={fade}",
             "-c:v", "libx264", "-preset", "slow", "-crf", "17",
             "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
             "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", "-shortest", args.out]
        )  # fmt: skip
        if result.returncode != 0:
            sys.exit("ffmpeg could not put the video together")
        print(f"wrote {args.out}: {count} pictures, {seconds:.1f} seconds")


if __name__ == "__main__":
    main()
