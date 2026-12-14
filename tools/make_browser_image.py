#!/usr/bin/env python3
"""Render the MPC plugin-browser image: assets/browser_images/soundsmode.png, 270 x 110 px.

The SDK build copies assets/ into "Plugin Skins/", and the MPC shows
Plugin Skins/browser_images/soundsmode.png in its plugin browser (same file BBrigadier uses).

    python3 tools/make_browser_image.py <MusicCat logo PNG (cat + wordmark, white on transparent)>
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 270, 110
SCALE = 4  # draw big, downsample once for clean edges
CAT_BOTTOM = 623  # in the 703 x 782 logo: cat above this row, "MusicCat" wordmark below
CLEF_TAIL = (195, 0, 255, 10)  # tip of the treble clef that dips into the wordmark rows (wordmark coords)
BG_TOP, BG_BOTTOM = (0x1C, 0x1C, 0x22), (0x0D, 0x0D, 0x0F)  # theme.css --bg3 -> --bg
ACCENT = (0x7C, 0x5C, 0xFC)  # theme.css --accent
FONT = "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf"


def fit(img, box_w, box_h):
    img = img.crop(img.getchannel("A").getbbox())
    r = min(box_w / img.width, box_h / img.height)
    return img.resize((max(1, round(img.width * r)), max(1, round(img.height * r))), Image.LANCZOS)


def main(logo_path, out_path):
    logo = Image.open(logo_path).convert("RGBA")
    cat = logo.crop((0, 0, logo.width, CAT_BOTTOM))
    word = logo.crop((0, CAT_BOTTOM, logo.width, logo.height))
    word.paste((0, 0, 0, 0), CLEF_TAIL)

    w, h = W * SCALE, H * SCALE
    img = Image.new("RGBA", (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / (h - 1)
        d.line([(0, y), (w, y)], fill=tuple(round(a + (b - a) * t) for a, b in zip(BG_TOP, BG_BOTTOM)) + (255,))

    # violet glow behind the cat
    glow = Image.new("RGBA", (w, h))
    ImageDraw.Draw(glow).ellipse((-30 * SCALE, -10 * SCALE, 120 * SCALE, 125 * SCALE), fill=ACCENT + (110,))
    img.alpha_composite(glow.filter(ImageFilter.GaussianBlur(22 * SCALE)))

    c = fit(cat, 96 * SCALE, 98 * SCALE)
    img.alpha_composite(c, (8 * SCALE, (h - c.height) // 2))

    x0 = 112 * SCALE
    wm = fit(word, 150 * SCALE, 40 * SCALE)
    img.alpha_composite(wm, (x0, 22 * SCALE))

    font = ImageFont.truetype(FONT, 13 * SCALE)
    ty = 22 * SCALE + wm.height + 10 * SCALE
    d = ImageDraw.Draw(img)
    d.text((x0 + 2 * SCALE, ty), "PROJECT SYNC", font=font, fill=(0xC8, 0xC8, 0xD4, 255))
    d.rounded_rectangle((x0 + 2 * SCALE, ty + 20 * SCALE, x0 + 60 * SCALE, ty + 23 * SCALE),
                        radius=2 * SCALE, fill=ACCENT + (255,))
    d.rounded_rectangle((0, 0, w - 1, h - 1), radius=8 * SCALE, outline=(0x3A, 0x3A, 0x48, 255), width=2 * SCALE)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    img.resize((W, H), Image.LANCZOS).convert("RGB").save(out_path, optimize=True)
    print("wrote", out_path)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    here = os.path.dirname(os.path.abspath(__file__))
    main(sys.argv[1], os.path.join(here, "..", "assets", "browser_images", "soundsmode.png"))
