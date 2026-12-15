#!/usr/bin/env python3
"""Generates ODRYSS brand assets: logo PNGs (multi-size), Windows .ico, SVG.

Design: dark disc, orange ring, purple core, orange orbit node — matching
the ODRYSS palette (#08090D, #FF8738, #A66BFF).
"""
import math
import os

from PIL import Image, ImageDraw

OUT = os.path.join(os.path.dirname(__file__), "..", "assets", "branding")
os.makedirs(OUT, exist_ok=True)

ORANGE = (255, 135, 56, 255)
ORANGE_DIM = (255, 135, 56, 220)
PURPLE = (166, 107, 255, 255)
BG_DARK = (8, 9, 13, 255)
TRANSPARENT = (0, 0, 0, 0)

SS = 8  # Supersampling factor for anti-aliasing.
BASE = 512


def draw_logo(size: int, with_background: bool) -> Image.Image:
    """Renders the ODRYSS mark at |size| px (with supersampling)."""
    big = size * SS
    img = Image.new("RGBA", (big, big), BG_DARK if with_background else TRANSPARENT)
    d = ImageDraw.Draw(img)
    cx = cy = big // 2

    ring_r = int(big * 0.36)
    ring_w = max(2, int(big * 0.055))
    core_r = int(big * 0.155)
    node_r = int(big * 0.075)
    node_dist = int(big * 0.30)
    node_angle = math.radians(-47)

    if with_background:
        d.ellipse([cx - ring_r - ring_w * 2, cy - ring_r - ring_w * 2,
                   cx + ring_r + ring_w * 2, cy + ring_r + ring_w * 2],
                  fill=BG_DARK)

    d.ellipse([cx - ring_r, cy - ring_r, cx + ring_r, cy + ring_r],
              outline=ORANGE, width=ring_w)
    d.ellipse([cx - core_r, cy - core_r, cx + core_r, cy + core_r],
              fill=PURPLE)
    nx = cx + int(node_dist * math.cos(node_angle))
    ny = cy + int(node_dist * math.sin(node_angle))
    d.ellipse([nx - node_r, ny - node_r, nx + node_r, ny + node_r],
              fill=ORANGE_DIM)
    return img.resize((size, size), Image.LANCZOS)


def main():
    # Full-square logo (background included) for window icons.
    sizes = [16, 24, 32, 48, 64, 128, 256, 512]
    frames = {}
    for s in sizes:
        img = draw_logo(s, with_background=True)
        img.save(os.path.join(OUT, f"logo_{s}.png"))
        frames[s] = img

    # Transparent mark for docs / web.
    mark = draw_logo(512, with_background=False)
    mark.save(os.path.join(OUT, "mark_512.png"))

    # Windows .ico (16..256).
    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    frames[512].save(
        os.path.join(OUT, "odryss.ico"),
        format="ICO",
        sizes=[(s, s) for s in ico_sizes],
    )
    print("assets written to", os.path.abspath(OUT))


if __name__ == "__main__":
    main()
