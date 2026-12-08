#!/usr/bin/env python3
"""Makes the Sway promo videos: 4:5 for the feed and 9:16 for stories.

Runs the desktop build with --promo, which plays the whole app to one beat by a
script and hands over every picture and the sound that goes with it. Around the
screen this draws the logo, a headline per part, the mascot of the part, the
controllers while sway plays, and at the end the GitHub QR code.

    python3 tools/promo.py --out-dir promo [--frames film.frames] [--stills dir --only 100,200]
"""
import argparse
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import qrcode
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import film  # noqa: E402  the controllers of the sway film

QUICKSAND = ROOT / "assets" / "fonts" / "Quicksand-Bold.ttf"
MONO = ROOT / "assets" / "fonts" / "JetBrainsMono-ExtraBold.ttf"
HEADER = 512
URL = "https://github.com/baktakt/switch-it-up"

PAPER = (0xF3, 0xEE, 0xE3)
PAPER_DIM = (0xEA, 0xE4, 0xD6)
PUTTY = (0xDE, 0xD6, 0xC4)
PUTTY_DARK = (0xC4, 0xBA, 0xA4)
INK = (0x1C, 0x1B, 0x19)
INK_SOFT = (0x6F, 0x6A, 0x60)
WHITE = (255, 255, 255)
TOMATO = (0xFF, 0x5B, 0x3A)
SKY = (0x2F, 0xA8, 0xF5)
MUSTARD = (0xF2, 0xB8, 0x22)
MINT = (0x2F, 0xCF, 0x9A)
VIOLET = (0x8B, 0x5C, 0xF6)
PINK = (0xFF, 0x7E, 0xB6)
LIME = (0xA3, 0xD9, 0x3A)
LIME_TYPE = (0x5E, 0x8C, 0x1A)  # the darker green sway uses for type on paper
NIGHT = (0x24, 0x22, 0x3A)


def darker(color, amount=0.22):
    return tuple(round(c * (1 - amount)) for c in color)


_fonts = {}


def font(size, mono=False):
    key = (size, mono)
    if key not in _fonts:
        _fonts[key] = ImageFont.truetype(str(MONO if mono else QUICKSAND), size)
    return _fonts[key]


def ease(x):
    x = max(0.0, min(1.0, x))
    return x * x * (3 - 2 * x)


def pop(x):
    """0 -> 1 with a little overshoot, the way a pad pops and settles."""
    if x <= 0:
        return 0.0
    if x >= 1:
        return 1.0
    return 1 + 2.2 * (x - 1) ** 3 + 1.2 * (x - 1) ** 2


# ---------------------------------------------------------------------------
# The logo: a tile with four pads that sway, and the word.
# ---------------------------------------------------------------------------
PAD_COLORS = [TOMATO, SKY, PINK, LIME]  # pads, sequencer, drift, sway


def icon(size, pops=(1, 1, 1, 1), sway=0.0, scale_draw=3):
    """The tile, `size` pixels square. pops: how far each pad has popped in (0..1). sway: degrees."""
    s = size * scale_draw / 256.0
    big = round(256 * s)
    image = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)

    def b(x0, y0, x1, y1):
        return [round(x0 * s), round(y0 * s), round(x1 * s), round(y1 * s)]

    d.rounded_rectangle(b(4, 4, 252, 252), round(58 * s), fill=INK)
    d.rounded_rectangle(b(17, 17, 239, 239), round(46 * s), fill=PAPER)
    P = 86  # a pad, with its darker side
    cells = [(35, 35), (135, 35), (35, 135), (135, 135)]
    for i, (x, y) in enumerate(cells):
        p = pops[i]
        if p <= 0:
            d.rounded_rectangle(b(x, y + 7, x + P, y + P), round(18 * s), fill=PUTTY_DARK)
            d.rounded_rectangle(b(x, y, x + P, y + P - 7), round(18 * s), fill=PUTTY)
            continue
        pad = Image.new("RGBA", (round(118 * s), round(118 * s)), (0, 0, 0, 0))
        pd = ImageDraw.Draw(pad)
        o = 16
        color = PAD_COLORS[i]
        pd.rounded_rectangle([round(o * s), round((o + 7) * s), round((o + P) * s), round((o + P) * s)],
                             round(18 * s), fill=darker(color))
        pd.rounded_rectangle([round(o * s), round(o * s), round((o + P) * s), round((o + P - 7) * s)],
                             round(18 * s), fill=color)
        angle = sway * (1 if i in (0, 3) else -1)
        pad = pad.rotate(angle, resample=Image.BICUBIC)
        k = pop(p)
        if k != 1:
            w = max(1, round(pad.width * k))
            pad = pad.resize((w, w), Image.LANCZOS)
        cx, cy = (x + P / 2) * s, (y + P / 2) * s
        image.alpha_composite(pad, (round(cx - pad.width / 2), round(cy - pad.height / 2)))
    return image.resize((size, size), Image.LANCZOS)


def lockup(height, pops=(1, 1, 1, 1), sway=0.0, word=1.0, color=INK):
    """Tile and word side by side. The tile is `height` pixels tall; the word sits on a baseline near the
    bottom of the tile with its x-height centred on the tile, and the picture is tall enough for the y."""
    tile = icon(height, pops, sway)
    f = font(round(height * 0.84))
    x_top = f.getbbox("x", anchor="ls")[1]  # negative: how far the x-height reaches above the baseline
    baseline = round(height / 2 - x_top / 2)
    below = f.getbbox("y", anchor="ls")[3]  # how far the y reaches below it
    text_w = round(f.getlength("sway"))
    gap = round(height * 0.18)
    total_h = max(height, baseline + below + 4)
    image = Image.new("RGBA", (height + gap + text_w + 8, total_h), (0, 0, 0, 0))
    image.alpha_composite(tile, (0, 0))
    if word > 0:
        layer = Image.new("RGBA", image.size, (0, 0, 0, 0))
        ImageDraw.Draw(layer).text((height + gap, baseline + (1 - ease(word)) * height * 0.2), "sway",
                                   font=f, fill=color + (round(255 * ease(word)),), anchor="ls")
        image.alpha_composite(layer)
    return image


# ---------------------------------------------------------------------------
# The parts of the film
# ---------------------------------------------------------------------------
SCENES = {
    "pads": ("play 16 pads", "loud in the middle, soft at the edge", TOMATO, "morris keeps the beat"),
    "sequencer": ("paint a beat, step by step", "16 steps, 8 patterns, swing", SKY, "miso paints the rim"),
    "drift": ("drift: a pond that hums", "a drone and fireflies in your key", PINK, "morris on the pond"),
    "sway": ("sway: lean a joy-con to play", "every note fits the chord", LIME, "miso strums along"),
    "mixer": ("mix it while it plays", "a fader for every sound", MINT, "boomer rides the faders"),
    "starter": ("stuck? type an idea", "claude writes your first beat (optional)", VIOLET, None),
}
MODULES = [("pads", TOMATO), ("seq", SKY), ("drift", PINK), ("sway", LIME), ("mix", MINT)]
MODULE_OF = {"pads": 0, "sequencer": 1, "drift": 2, "sway": 3, "mixer": 4}


class Layout:
    def __init__(self, w, h):
        self.w, self.h = w, h
        tall = h > 1500
        self.tall = tall
        self.top = 250 if tall else 56           # where the brand row sits (stories keep clear of the top)
        self.head_y = 480 if tall else 200
        self.screen_w = 1000
        self.screen_h = 562
        self.screen_x = (w - self.screen_w) // 2
        self.screen_y = 630 if tall else 330
        self.bottom_y = self.screen_y + self.screen_h  # free space below the screen
        self.bottom_h = (1650 if tall else h) - self.bottom_y


class Promo:
    def __init__(self, w, h, size, rate):
        self.L = Layout(w, h)
        self.size = size
        self.rate = rate
        self.mask = Image.new("L", (self.L.screen_w, self.L.screen_h), 0)
        ImageDraw.Draw(self.mask).rounded_rectangle([0, 0, self.L.screen_w - 1, self.L.screen_h - 1], 30, fill=255)
        self.cache = {}
        self.scene = None
        self.scene_age = 0
        self.touch_start = None
        self.qr = self.make_qr()

    # -- pieces --------------------------------------------------------
    def make_qr(self):
        q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, border=0, box_size=1)
        q.add_data(URL)
        q.make(fit=True)
        m = q.get_matrix()
        n = len(m)
        module = 15 if self.L.tall else 10
        img = Image.new("RGB", (n * module, n * module), WHITE)
        d = ImageDraw.Draw(img)
        for y, row in enumerate(m):
            for x, v in enumerate(row):
                if v:
                    d.rectangle([x * module, y * module, (x + 1) * module - 1, (y + 1) * module - 1], fill=INK)
        pad = module * 3
        card = Image.new("RGBA", (img.width + 2 * pad + 12, img.height + 2 * pad + 12), (0, 0, 0, 0))
        cd = ImageDraw.Draw(card)
        cd.rounded_rectangle([0, 0, card.width - 1, card.height - 1], 30, fill=INK)
        cd.rounded_rectangle([6, 6, card.width - 7, card.height - 7], 25, fill=WHITE)
        card.paste(img, (pad + 6, pad + 6))
        return card

    def text_img(self, text, size, color, mono=False):
        key = ("t", text, size, color, mono)
        if key not in self.cache:
            f = font(size, mono)
            box = f.getbbox(text)
            img = Image.new("RGBA", (box[2] + 4, round(size * 1.6)), (0, 0, 0, 0))
            ImageDraw.Draw(img).text((0, size * 0.8), text, font=f, fill=color, anchor="lm")
            self.cache[key] = img
        return self.cache[key]

    def put_text(self, frame, text, size, color, cx, cy, alpha=1.0, mono=False, dy=0.0):
        if alpha <= 0:
            return
        img = self.text_img(text, size, color, mono)
        if alpha < 1:
            img = img.copy()
            img.putalpha(img.getchannel("A").point(lambda v: int(v * alpha)))
        frame.alpha_composite(img, (round(cx - img.width / 2), round(cy - img.height / 2 + dy)))

    def brand_row(self, frame, picture, module):
        """The lockup on the left and the five module chips on the right, the current one lit."""
        L = self.L
        sway = 5.0 * math.sin(2 * math.pi * picture / (self.rate * 0.6) * 0.5)
        logo = lockup(70, sway=sway)
        frame.alpha_composite(logo, (48, L.top))
        x = L.w - 48
        d = ImageDraw.Draw(frame)
        f = font(24)
        for i in reversed(range(len(MODULES))):
            name, color = MODULES[i]
            w = round(f.getlength(name)) + 26
            x0 = x - w
            lit = i == module
            d.rounded_rectangle([x0, L.top + 12, x, L.top + 58], 14, fill=INK)
            d.rounded_rectangle([x0 + 3, L.top + 15, x - 3, L.top + 55], 11, fill=color if lit else PAPER)
            d.text(((x0 + x) / 2, L.top + 35), name, font=f, fill=INK, anchor="mm")
            x = x0 - 8

    def mascot_crop(self, screen, scale):
        crop = screen.crop((1158, 18, 1254, 104))
        return crop.resize((crop.width * scale, crop.height * scale), Image.NEAREST).convert("RGBA")

    def stage_mascot(self, screen, i, scale):
        cx = 213 + 427 * i
        crop = screen.crop((cx - 185, 360 - 175, cx + 185, 360 + 175))
        return crop.resize((round(crop.width * scale), round(crop.height * scale)), Image.NEAREST).convert("RGBA")

    def controller(self, side, buttons, lean, lift, shake, picture, cx, cy, shown):
        key = ("c", side, buttons)
        mine = (film.ZL | film.L | film.MINUS | film.LEFT | film.UP | film.RIGHT | film.DOWN) if side == "left" \
            else (film.ZR | film.R | film.PLUS | film.A | film.B | film.X | film.Y)
        key = ("c", side, buttons & mine)
        if key not in self.cache:
            self.cache[key] = film.controller(side, buttons & mine)
        sprite = self.cache[key]
        turned = sprite.rotate(-math.degrees(lean), resample=Image.BICUBIC, expand=True)
        turned = turned.resize((round(turned.width * shown / film.KEEP), round(turned.height * shown / film.KEEP)),
                               Image.LANCZOS)
        cx += 7.0 * shake * math.sin(2.0 * math.pi * 9.0 * picture / self.rate)
        cy -= 70.0 * lift
        return turned, (round(cx - turned.width / 2), round(cy - turned.height / 2))

    # -- the frame -----------------------------------------------------
    def compose(self, picture, screen, st):
        L = self.L
        frame = Image.new("RGBA", (L.w, L.h), PAPER + (255,))
        scene = st["scene"]
        if scene != self.scene:
            self.scene = scene
            self.scene_age = 0
        age = self.scene_age
        self.scene_age += 1
        if st["stage"]:
            self.stage_frame(frame, picture, screen, st, scene, age)
        else:
            self.app_frame(frame, picture, screen, st, scene, age)
        return frame.convert("RGB")

    def app_frame(self, frame, picture, screen, st, scene, age):
        L = self.L
        title, sub, color, mascot_line = SCENES[scene]
        self.brand_row(frame, picture, MODULE_OF.get(scene, -1))
        # headline slides in
        a = ease(age / 10)
        self.put_text(frame, title, 66 if L.tall else 62, INK, L.w / 2, L.head_y, a, dy=(1 - a) * 24)
        a2 = ease((age - 4) / 10)
        self.put_text(frame, sub, 36 if L.tall else 34, INK_SOFT, L.w / 2, L.head_y + 70, a2, dy=(1 - a2) * 20)
        # the screen, with a thick ink outline and a pop when the part begins
        k = 0.94 + 0.06 * pop(age / 12)
        sw, sh = round(L.screen_w * k), round(L.screen_h * k)
        shot = screen.resize((L.screen_w, L.screen_h), Image.LANCZOS)
        # a finger on the glass
        if st["touch"]:
            if self.touch_start is None or self.touch_start[1] != (st["tx"], st["ty"]) and age >= 0:
                if self.touch_start is None or not self.touch_start[2]:
                    self.touch_start = [picture, (st["tx"], st["ty"]), True]
            fx, fy = st["tx"] * L.screen_w / 1280, st["ty"] * L.screen_h / 720
            held = picture - self.touch_start[0]
            ov = Image.new("RGBA", shot.size, (0, 0, 0, 0))
            od = ImageDraw.Draw(ov)
            r = 30
            od.ellipse([fx - r, fy - r, fx + r, fy + r], fill=INK + (90,), outline=WHITE + (230,), width=5)
            ring = 30 + held * 5
            if held < 14:
                od.ellipse([fx - ring, fy - ring, fx + ring, fy + ring], outline=WHITE + (round(200 * (1 - held / 14)),),
                           width=4)
            shot = Image.alpha_composite(shot.convert("RGBA"), ov)
        else:
            if self.touch_start is not None:
                self.touch_start[2] = False
            self.touch_start = None
        if k != 1:
            shot = shot.resize((sw, sh), Image.LANCZOS)
            mask = self.mask.resize((sw, sh), Image.LANCZOS)
        else:
            mask = self.mask
        x, y = (L.w - sw) // 2, L.screen_y + (L.screen_h - sh) // 2
        d = ImageDraw.Draw(frame)
        d.rounded_rectangle([x - 7, y - 7, x + sw + 6, y + sh + 6], 36, fill=INK)
        frame.paste(shot.convert("RGB"), (x, y), mask)

        # below the screen: the mascot of the part, and the controllers while sway plays
        if mascot_line:
            scale = 3
            m = self.mascot_crop(screen, scale)
            my = L.bottom_y + (28 if not L.tall else 70)
            frame.alpha_composite(m, (L.w // 2 - m.width // 2, my))
            self.put_text(frame, mascot_line, 36, INK_SOFT, L.w / 2, my + m.height + 30, ease((age - 8) / 10))
            if scene == "sway":
                cy = my + m.height / 2 + 20
                shown = 0.5 if not L.tall else 0.56
                for side, cx in (("left", 200), ("right", L.w - 200)):
                    lean, lift, shake = st[side]
                    img, pos = self.controller(side, st["buttons"], lean, lift, shake, picture, cx, cy, shown)
                    frame.alpha_composite(img, pos)
        else:  # the starter: a line on what it needs
            self.put_text(frame, "with your own claude api key", 32, INK_SOFT, L.w / 2, L.bottom_y + 90,
                          ease((age - 8) / 10))

    def stage_frame(self, frame, picture, screen, st, scene, age):
        L = self.L
        beat = 36  # pictures in a beat
        if scene == "intro":
            # the pads pop in on the beats, the word comes after
            pops = [max(0.0, min(1.0, (age - 8 - 18 * i) / 14)) for i in range(4)]
            sway = 6.0 * math.sin(2 * math.pi * max(0, age - 70) / (beat * 2)) * ease((age - 70) / 30)
            size = 300 if L.tall else 260
            tile = icon(size, pops, sway)
            cy = L.h / 2 - (200 if L.tall else 120)
            frame.alpha_composite(tile, (round(L.w / 2 - size / 2), round(cy - size / 2)))
            w = ease((age - 74) / 16)
            self.put_text(frame, "sway", 190 if L.tall else 170, INK, L.w / 2, cy + size / 2 + 100, w,
                          dy=(1 - w) * 30)
            t = ease((age - 104) / 14)
            self.put_text(frame, "a pocket groovebox for switch homebrew", 40 if L.tall else 38, INK_SOFT, L.w / 2,
                          cy + size / 2 + 270, t, dy=(1 - t) * 16)
            return
        if scene == "mascots":
            # the logo goes up, the band comes in, one a beat
            a = ease(age / 20)
            size = round(260 - 120 * a) if not L.tall else round(300 - 120 * a)
            sway = 6.0 * math.sin(2 * math.pi * (age + 74) / (beat * 2))
            start_cy = L.h / 2 - (200 if L.tall else 120)
            end_cy = (L.top + 140) if L.tall else 170
            cy = start_cy + (end_cy - start_cy) * a
            logo = lockup(size, sway=sway)
            frame.alpha_composite(logo, (round(L.w / 2 - logo.width / 2), round(cy - size / 2)))
            hy = cy + size / 2 + 90
            self.put_text(frame, "meet the band", 66 if L.tall else 62, INK, L.w / 2, hy, ease((age - 10) / 10))
            self.band(frame, screen, age, L.h / 2 + (120 if L.tall else 90), names=True)
            return
        # the end
        self.outro(frame, picture, screen, age)

    def band(self, frame, screen, age, cy, names=True, scale=None, alpha_names=1.0):
        L = self.L
        if scale is None:
            scale = 0.8
        names_ = [("morris", "the dog"), ("miso", "the cat"), ("boomer", "the boombox")]
        spacing = L.w / 3
        for i in range(3):
            p = pop((age - 4 - 30 * i) / 12)
            if p <= 0:
                continue
            m = self.stage_mascot(screen, i, scale * p)
            cx = spacing * (i + 0.5)
            frame.alpha_composite(m, (round(cx - m.width / 2), round(cy - m.height / 2)))
            if names:
                na = ease((age - 10 - 30 * i) / 10) * alpha_names
                self.put_text(frame, names_[i][0], 44, INK, cx, cy + 175 * scale + 34, na)
                self.put_text(frame, names_[i][1], 30, INK_SOFT, cx, cy + 175 * scale + 80, na)

    def outro(self, frame, picture, screen, age):
        L = self.L
        sway = 6.0 * math.sin(2 * math.pi * picture / 72)
        tall = L.tall
        logo = lockup(150 if tall else 120, sway=sway)
        top = (L.top + 10) if tall else 50
        frame.alpha_composite(logo, (round(L.w / 2 - logo.width / 2), top))
        line_y = top + logo.height + (60 if tall else 44)
        self.put_text(frame, "make beats anywhere", 58 if tall else 52, INK, L.w / 2, line_y, ease(age / 12))
        band_cy = line_y + (250 if tall else 160)
        self.band(frame, screen, age + 60, band_cy, names=False, scale=0.6 if not tall else 0.8)
        # the code
        q = self.qr
        a = pop((age - 20) / 14)
        if a > 0:
            qimg = q if a == 1 else q.resize((max(1, round(q.width * a)), max(1, round(q.height * a))), Image.LANCZOS)
            qy = band_cy + (230 if tall else 140)
            qcx = L.w / 2
            frame.alpha_composite(qimg, (round(qcx - qimg.width / 2), round(qy + (q.height - qimg.height) / 2)))
            ty = qy + q.height + (54 if tall else 40)
            ta = ease((age - 30) / 12)
            self.put_text(frame, "free and open source. scan to get it", 38 if tall else 34, INK, L.w / 2, ty, ta)
            self.put_text(frame, "github.com/baktakt/switch-it-up", 32 if tall else 29, LIME_TYPE, L.w / 2,
                          ty + (54 if tall else 46), ta, mono=True)


# ---------------------------------------------------------------------------
def read_exactly(stream, count):
    data = bytearray()
    while len(data) < count:
        chunk = stream.read(count - len(data))
        if not chunk:
            break
        data += chunk
    return bytes(data)


def parse(line):
    w = line.decode("utf-8", "replace").split()
    i = {w[k]: k for k in range(len(w)) if not w[k].replace(".", "").replace("-", "").isdigit()}
    return {
        "picture": int(w[i["picture"] + 1]),
        "buttons": int(w[i["buttons"] + 1]),
        "left": tuple(float(v) for v in w[i["left"] + 1: i["left"] + 4]),
        "right": tuple(float(v) for v in w[i["right"] + 1: i["right"] + 4]),
        "touch": w[i["touch"] + 1] == "1",
        "tx": float(w[i["touch"] + 2]),
        "ty": float(w[i["touch"] + 3]),
        "stage": w[i["stage"] + 1] == "1",
        "scene": w[i["scene"] + 1],
    }


FORMATS = {"feed-4x5": (1080, 1350), "story-9x16": (1080, 1920)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-dir", default="promo")
    ap.add_argument("--binary", default=str(ROOT / "build" / "desktop" / "switch-it-up"))
    ap.add_argument("--frames")
    ap.add_argument("--stills")
    ap.add_argument("--only", help="pictures to save as stills, comma separated; no video")
    ap.add_argument("--every", type=int, default=2, help="keep every n-th picture (2: 30 per second)")
    args = ap.parse_args()
    out = Path(args.out_dir)
    out.mkdir(parents=True, exist_ok=True)
    only = set(int(v) for v in args.only.split(",")) if args.only else None

    with tempfile.TemporaryDirectory() as scratch:
        scratch = Path(scratch)
        app = None
        if args.frames:
            frames_path = Path(args.frames)
            sound_path = frames_path.with_name("film.wav")
        else:
            frames_path = scratch / "film.frames"
            sound_path = scratch / "film.wav"
            os.mkfifo(frames_path)
            data = scratch / "data"
            data.mkdir()
            env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
            app = subprocess.Popen([args.binary, "--promo", str(scratch), "--data", str(data)], env=env,
                                   stdout=subprocess.DEVNULL)
        with open(frames_path, "rb") as stream:
            first = read_exactly(stream, HEADER).decode().split()
            size = (int(first[first.index("width") + 1]), int(first[first.index("height") + 1]))
            rate = int(first[first.index("rate") + 1])
            fps = rate // args.every
            promos = {name: Promo(w, h, size, rate) for name, (w, h) in FORMATS.items()}
            encoders = {}
            if only is None:
                for name, (w, h) in FORMATS.items():
                    encoders[name] = subprocess.Popen(
                        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                         "-s", f"{w}x{h}", "-r", str(fps), "-i", "-", "-c:v", "libx264", "-preset", "medium",
                         "-crf", "12", "-pix_fmt", "yuv444p", str(scratch / f"{name}.mkv")], stdin=subprocess.PIPE)
            frame_bytes = size[0] * size[1] * 3
            count = 0
            while True:
                line = read_exactly(stream, HEADER)
                if len(line) < HEADER:
                    break
                pixels = read_exactly(stream, frame_bytes)
                if len(pixels) < frame_bytes:
                    break
                st = parse(line)
                p = st["picture"]
                if only is not None:
                    # keep the per-part clocks right without drawing every picture
                    for promo in promos.values():
                        if st["scene"] != promo.scene:
                            promo.scene, promo.scene_age = st["scene"], 0
                        else:
                            promo.scene_age += 1
                    if p in only:
                        screen = Image.frombytes("RGB", size, pixels)
                        for name, promo in promos.items():
                            promo.scene_age -= 1
                            promo.compose(p, screen, st).save(Path(args.stills) / f"{name}-{p:05d}.png")
                    continue
                if p % args.every:
                    for promo in promos.values():
                        if st["scene"] != promo.scene:
                            promo.scene, promo.scene_age = st["scene"], 0
                        else:
                            promo.scene_age += 1
                    continue
                screen = Image.frombytes("RGB", size, pixels)
                for name, promo in promos.items():
                    frame = promo.compose(p, screen, st)
                    encoders[name].stdin.write(frame.tobytes())
                count += 1
            for e in encoders.values():
                e.stdin.close()
                e.wait()
        if app is not None and app.wait() != 0:
            sys.exit("the app did not finish")
        if only is not None:
            return
        seconds = count / fps
        fade = 0.8
        for name in FORMATS:
            target = out / f"sway-promo-{name}.mp4"
            subprocess.run(
                ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", str(scratch / f"{name}.mkv"),
                 "-i", str(sound_path),
                 "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                 "-af", f"loudnorm=I=-14:TP=-1.0:LRA=11,afade=t=out:st={seconds - fade:.3f}:d={fade}",
                 "-ar", "48000",
                 "-c:v", "libx264", "-preset", "slow", "-crf", "18", "-profile:v", "high", "-r", str(fps),
                 "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
                 "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", "-shortest", str(target)], check=True)
            print(f"wrote {target}: {count} pictures, {seconds:.1f} s")
        import shutil
        shutil.copy(sound_path, out / "sway-promo-music.wav")


if __name__ == "__main__":
    main()
