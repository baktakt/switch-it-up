#!/usr/bin/env python3
"""Refreshes the screenshots in docs/images.

Runs the scripted tour of the desktop build without a window and converts the
pictures the README uses to PNG.

    python3 tools/screenshots.py [path/to/switch-it-up]

Needs Pillow (pip install pillow) and a desktop build (cmake --preset desktop).
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent

# Picture from the tour -> name in docs/images
PICTURES = {
    "02-pads-playing": "pads",
    "17-mascot-picker": "mascots",
    "04-sequencer-playing": "sequencer",
    "10-help": "help",
    "11-pads-recording": "recording",
    "11b-sound-browser": "sounds",
    "12-drift": "drift",
    "14b-sway-playing": "sway",
    "15-mixer": "mixer",
    "20-songs": "songs",
    "20c-song-starter-writing-cat": "song-writing",
    "21-song-starter": "song-starter",
    "21b-sample-prompt": "sample-prompt",
}


def main():
    binary = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build" / "desktop" / "switch-it-up"
    if not binary.exists():
        sys.exit(f"{binary} not found. Build the desktop version first: cmake --preset desktop")

    with tempfile.TemporaryDirectory() as scratch:
        tour = Path(scratch) / "tour"
        data = Path(scratch) / "data"  # empty, so the tour starts from the demo beat
        environment = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        subprocess.run([str(binary), "--tour", str(tour), "--data", str(data)], check=True, env=environment)

        target = ROOT / "docs" / "images"
        target.mkdir(parents=True, exist_ok=True)
        for source, name in PICTURES.items():
            Image.open(tour / f"{source}.bmp").convert("RGB").save(target / f"{name}.png", optimize=True)
            print(f"wrote docs/images/{name}.png")


if __name__ == "__main__":
    main()
