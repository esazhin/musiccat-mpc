#!/usr/bin/env python3
"""Render the MPC screen for MusicCat Catalog Sync in MusicCat's own look (Garuda Glass, theme.css of the web app).

Writes skins/ (the SDK build copies it verbatim to "Plugin Skins/" and skips gen_ui.py) and src/page_logo.h (the
cat for the phone page). Run it after changing the layout, the words or the art:

    python3 tools/make_skin.py [--preview <dir>]

The screen follows parameter 4 (Mode, set by the plugin): each mode shows its own buttons and help lines.

    0 Not signed in      Sign in
    1 Waiting for sign-in  Sign in (shows the address again)
    2 Signed in          Sync now · Sign out
    3 On another track   no buttons

Colours and icons are the web app's: theme.css tokens (--bg, --accent, --act-*), the glass surface recipe and the
g-vrg icon gradient (musiccat/docs/design/icons-glass.svg). The MPC can only draw Titillium Web, Roboto and Nexa,
so live text uses Titillium Web; text baked into images uses Open Sans, the closest local match to the app's
Segoe UI / system-ui.
"""
import argparse
import base64
import io
import json
import os
import subprocess

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SKINS = os.path.join(ROOT, "skins")
LOGO = os.path.join(HERE, "art", "musiccat-logo.png")
CAT_BOTTOM = 623            # in the 703 x 782 logo: cat above, "MusicCat" wordmark below
CLEF_TAIL = (195, 0, 255, 10)  # the clef tip that dips into the wordmark rows (wordmark coordinates)

W, H = 1280, 628            # a tab's content area
S = 2                        # draw at 2x, downsample once

# theme.css (Garuda Glass v2)
BG = (0x0D, 0x0D, 0x0F)
TEXT = (0xE8, 0xE8, 0xF0)
TEXT2 = (0x88, 0x88, 0xA8)
TEXT3 = (0x55, 0x55, 0x70)
ACCENT = (0x7C, 0x5C, 0xFC)
ACCENT2 = (0xFC, 0x5C, 0x7D)
ACCENT3 = (0x5C, 0xF8, 0xC8)
COMMIT = (0x8E, 0xC8, 0xFF)   # --act-commit (Cubase blue): the one primary action
WORK = (0xC8, 0xB0, 0xFF)     # --act-work fg on violet
DANGER = (0xFF, 0x8A, 0x8A)   # --act-danger fg
AMBER = (0xFF, 0xD8, 0x6B)    # g-vrg yellow stop

FONT_DIR = "/usr/share/fonts/TTF"


def font(style, px):
    return ImageFont.truetype(os.path.join(FONT_DIR, "OpenSans-%s.ttf" % style), int(px * S))


# ---- layout (content-area pixels) -------------------------------------------------------------------------------
CARD = (40, 150, 770, 236)          # glass status card x y w h
CHIP = (72, 176)                     # mode chip, top-left
STATUS = (72, 214, 720, 76)          # the live status line
HELP = [(72, 300, 720, 34), (72, 334, 720, 34)]
ROW_Y = 420
BTN_H = 112
SIGN_IN = (40, ROW_Y, 420, BTN_H)
SYNC = (40, ROW_Y, 420, BTN_H)
SIGN_OUT = (484, ROW_Y, 280, BTN_H)

MODES = ["Not signed in", "Waiting for sign-in", "Signed in", "On another track"]
HELP_TEXT = [
    ("New to MusicCat? Signing in creates your free account.",
     "Tap Sign in, then open the address on a phone or computer."),
    ("On a phone or computer on the same Wi-Fi, open the",
     "address above and sign in or sign up with Google."),
    ("Syncs your projects and mixdowns each time it loads.",
     "Saved something new? Tap Sync now."),
    ("Catalog Sync is already running on another track.",
     "One copy is enough: you can remove this one."),
]
CHIP_COLOURS = [TEXT2, AMBER, ACCENT3, TEXT3]


# ---- drawing helpers ---------------------------------------------------------------------------------------------
def sc(box):
    return tuple(int(v * S) for v in box)


def rrect(size, radius, fill, outline=None, width=1):
    img = Image.new("RGBA", size)
    ImageDraw.Draw(img).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), radius=radius, fill=fill,
                                          outline=outline, width=width)
    return img


def glow(size, box, radius, colour, alpha, blur):
    g = Image.new("RGBA", size)
    ImageDraw.Draw(g).rounded_rectangle(box, radius=radius, fill=colour + (alpha,))
    return g.filter(ImageFilter.GaussianBlur(blur))


def radial(size, cx, cy, rx, ry, colour, alpha):
    """theme.css --nebula: one radial-gradient(ellipse ...) layer."""
    w, h = size
    small = Image.new("L", (w // 8, h // 8))
    px = small.load()
    for y in range(small.height):
        for x in range(small.width):
            d = ((x * 8 - cx) / rx) ** 2 + ((y * 8 - cy) / ry) ** 2
            px[x, y] = int(max(0.0, 1.0 - d ** 0.5) * alpha)
    mask = small.resize(size, Image.BICUBIC)
    layer = Image.new("RGBA", size, colour + (0,))
    layer.putalpha(mask)
    return layer


def logo_parts():
    logo = Image.open(LOGO).convert("RGBA")
    cat = logo.crop((0, 0, logo.width, CAT_BOTTOM))
    word = logo.crop((0, CAT_BOTTOM, logo.width, logo.height))
    word.paste((0, 0, 0, 0), CLEF_TAIL)
    return cat.crop(cat.getbbox()), word.crop(word.getbbox())


def fit_h(img, h):
    return img.resize((max(1, round(img.width * h / img.height)), int(h)), Image.LANCZOS)


def tint(img, colour, alpha=1.0):
    """A white-on-transparent image in one colour."""
    out = Image.new("RGBA", img.size, colour + (0,))
    out.putalpha(img.getchannel("A").point(lambda a: int(a * alpha)))
    return out


ICONS = {
    # musiccat/docs/design/icons-glass.svg, geometry unchanged
    "refresh": '<path d="M37 24 a13 13 0 1 1 -3.8 -9.2"/><polyline points="36 10 36 16 30 16"/>',
    "unlock": '<path d="M16 22 V18 a8 8 0 0 1 14.5 -4.5"/><rect x="13" y="22" width="22" height="16" rx="2"/>'
              '<line x1="24" y1="28" x2="24" y2="32"/>',
    "user": '<circle cx="24" cy="19" r="6"/><path d="M13 37 a11 11 0 0 1 22 0"/>',
    # same pen and grid, drawn for the plugin (unused since the button says Sign in)
    "phone": '<rect x="15" y="8" width="18" height="32" rx="3.5"/><line x1="21" y1="34" x2="27" y2="34"/>',
}
GRADIENT = ('<linearGradient id="g" x1="0" y1="0" x2="48" y2="48" gradientUnits="userSpaceOnUse">'
            '<stop offset="0%" stop-color="#7c5cfc"/><stop offset="32%" stop-color="#b49aff"/>'
            '<stop offset="48%" stop-color="#ffffff"/><stop offset="64%" stop-color="#ffd86b"/>'
            '<stop offset="88%" stop-color="#e0a59a"/><stop offset="100%" stop-color="#cf8f96"/></linearGradient>')


def icon(name, px, colour=None):
    stroke = "url(#g)" if colour is None else "#%02x%02x%02x" % colour
    svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48" width="%d" height="%d"><defs>%s</defs>'
           '<g fill="none" stroke="%s" stroke-width="2.6" stroke-linecap="round" stroke-linejoin="round">%s</g></svg>'
           % (px, px, GRADIENT, stroke, ICONS[name]))
    png = subprocess.run(["rsvg-convert", "-f", "png"], input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA")


def text_w(d, s, f):
    return d.textbbox((0, 0), s, font=f)[2]


# ---- the background ----------------------------------------------------------------------------------------------
def background(cat, word):
    size = (W * S, H * S)
    img = Image.new("RGBA", size, BG + (255,))
    # --nebula, a little stronger than the web page: the MPC screen is small and seen from further away
    img.alpha_composite(radial(size, 0.20 * size[0], 0.10 * size[1], 0.70 * size[0], 0.80 * size[1], ACCENT, 60))
    img.alpha_composite(radial(size, 0.80 * size[0], 0.15 * size[1], 0.60 * size[0], 0.80 * size[1], ACCENT2, 30))
    img.alpha_composite(radial(size, 0.50 * size[0], 1.00 * size[1], 0.80 * size[0], 0.60 * size[1], ACCENT3, 22))

    # the cat, right: decorative (the Q-Link sidebar may cover it), on a violet glow
    c = fit_h(cat, 450 * S)
    cx, cy = (W - 24) * S - c.width, (H - 20) * S - c.height
    halo = Image.new("RGBA", size)
    ImageDraw.Draw(halo).ellipse((cx - 40 * S, cy + 40 * S, cx + c.width + 40 * S, cy + c.height), fill=ACCENT + (90,))
    img.alpha_composite(halo.filter(ImageFilter.GaussianBlur(60 * S)))
    img.alpha_composite(tint(c, TEXT, 0.92), (cx, cy))

    d = ImageDraw.Draw(img)
    # header: the wordmark and what this is
    wm = fit_h(word, 60 * S)
    img.alpha_composite(wm, (44 * S, 34 * S))
    d.text((48 * S, 104 * S), "CATALOG SYNC FOR MPC", font=font("Bold", 15), fill=TEXT2, spacing=0)

    # the glass status card (--glass-bg, --glass-border, --glass-edge, --r-5, --elev-2)
    x, y, w, h = sc(CARD)
    img.alpha_composite(glow(size, (x, y + 8 * S, x + w, y + h + 8 * S), 16 * S, (0, 0, 0), 120, 18 * S))
    img.alpha_composite(rrect((w, h), 16 * S, (20, 20, 24, 184), (255, 255, 255, 22), 2 * S), (x, y))
    edge = Image.new("RGBA", size)                                   # top edge light, blended (a plain line
    ImageDraw.Draw(edge).line((x + 18 * S, y + S, x + w - 18 * S, y + S),  # would overwrite: full white once flat)
                              fill=(255, 255, 255, 34), width=S)
    img.alpha_composite(edge)

    # footer
    f = font("Regular", 17)
    d.text((48 * S, 584 * S), "musiccat.studio  ·  audio passes through untouched", font=f, fill=TEXT3)
    return img.resize((W, H), Image.LANCZOS)


# ---- buttons (.act-btn: tinted fill, 1px tinted border, soft glow; brighter when pressed) -----------------------
def button(w, h, label, icon_name, colour, fill_alpha, border_alpha, pressed, label_colour=None):
    pad = 18                         # room for the glow inside the image (images are drawn at native size)
    size = ((w + 2 * pad) * S, (h + 2 * pad) * S)
    img = Image.new("RGBA", size)
    box = (pad * S, pad * S, (pad + w) * S - 1, (pad + h) * S - 1)
    img.alpha_composite(glow(size, box, 12 * S, colour, 150 if pressed else 70, (16 if pressed else 10) * S))
    body = Image.new("RGBA", size)
    ImageDraw.Draw(body).rounded_rectangle(box, radius=12 * S, fill=(20, 20, 24, 235))
    img.alpha_composite(body)
    fill = int(fill_alpha * (2.2 if pressed else 1.0))
    ImageDraw.Draw(img).rounded_rectangle(box, radius=12 * S, fill=colour + (min(fill, 255),),
                                          outline=colour + (min(int(border_alpha * (1.4 if pressed else 1.0)), 255),),
                                          width=2 * S)
    d = ImageDraw.Draw(img)
    f = font("SemiBold", 30)
    ic = icon(icon_name, 52 * S)
    tw = text_w(d, label, f)
    gap = 16 * S
    total = ic.width + gap + tw
    x0 = (size[0] - total) // 2
    img.alpha_composite(ic, (x0, (size[1] - ic.height) // 2))
    lc = label_colour or colour
    if pressed:
        lc = tuple(min(255, int(v * 0.85 + 255 * 0.15)) for v in lc)
    asc, desc = f.getmetrics()
    d.text((x0 + ic.width + gap, (size[1] - (asc + desc)) // 2), label, font=f, fill=lc)
    return img.resize((w + 2 * pad, h + 2 * pad), Image.LANCZOS), pad


# ---- the mode strip: chip + two help lines, one frame per mode (a film strip that follows parameter 4) -----------
# Text is baked into images, as BBrigadier does; no fixed-text Label and no per-line visibility rules.
STRIP = (CHIP[0], CHIP[1], 720, HELP[1][1] + HELP[1][3] - CHIP[1])   # x y w h; the status line draws over its middle


def mode_strip():
    fw, fh = STRIP[2], STRIP[3]
    frames = []
    for mode, (name, colour) in enumerate(zip(MODES, CHIP_COLOURS)):
        img = Image.new("RGBA", (fw * S, fh * S))
        d = ImageDraw.Draw(img)
        f = font("Bold", 14)
        label = name.upper()
        ch = 34
        w = text_w(d, label, f) + 46 * S
        d.rounded_rectangle((0, 0, w, ch * S - 1), radius=ch * S // 2, fill=colour + (30,), outline=colour + (110,),
                            width=S + 1)
        d.ellipse((14 * S, (ch * S) // 2 - 5 * S, 24 * S, (ch * S) // 2 + 5 * S), fill=colour + (255,))
        asc, desc = f.getmetrics()
        d.text((32 * S, (ch * S - (asc + desc)) // 2), label, font=f, fill=colour)
        fh_ = font("Regular", 23)
        for i, line in enumerate(HELP_TEXT[mode]):
            d.text((0, (HELP[i][1] - CHIP[1] + 2) * S), line, font=fh_, fill=TEXT2)
        frames.append(img.resize((fw, fh), Image.LANCZOS))
    strip = Image.new("RGBA", (fw, fh * len(frames)))
    for i, fr in enumerate(frames):
        strip.alpha_composite(fr, (0, i * fh))
    return strip


# ---- TUI.json ------------------------------------------------------------------------------------------------------
# Shapes copied from skins proven on the MPC Live III (BBrigadier, gen_ui): every image, label and button sits in a
# local component; visibility uses IndexedEnabling; the tab has qlinkBoundsData (required: without it the MPC drops
# the whole file and the plugin shows an empty screen, which the SDK's validate.py does not catch).
def bounds(rect, focus="No", show_invalid="Show", visible_in_mode=None):
    b = {"version": 2 if visible_in_mode is not None else 1, "acceptsHWFocus": focus,
         "showWhenDataModelInvalid": show_invalid, "whenVisible": "Always", "boundsType": "Absolute",
         "bounds": " ".join(str(int(v)) for v in rect)}
    if visible_in_mode is not None:
        b["additionalInvalidatingHandles"] = ["IndexedEnabling/%d/%d/Parameter 4" % (visible_in_mode, len(MODES))]
    return b


def entry(name, type_, data, rect, remap=None, **kw):
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": type_, "data": data},
            "handle remapping": {"version": 1, "map": remap or []}, "bounds": bounds(rect, **kw)}


def text_style(fontname, style, height, colour, just="left verticallyCentred"):
    return {"version": 1, "font": {"version": 1, "name": fontname, "style": style, "height": float(height)},
            "colour": "ff%02x%02x%02x" % colour, "justification": just, "case": "Original"}


def component(children):
    return {"version": 2, "actions": [],
            "backgroundData": {"version": 1, "focussed": {"version": 1, "colour": "0", "image": ""},
                               "unfocussed": {"version": 1, "colour": "0", "image": ""}},
            "ignoreMousePresses": False, "disableCoarseDataWheel": False, "componentsData": children}


def tap_button_def(on, off, w, h):
    """A focusable button bound to Data: focus ring + Button, like gen_ui's toggle, with our art."""
    focus = entry("focus", "Focus", {"version": 1, "backgroundColour": "0", "outlineColour": "ff7c5cfc",
                                     "backgroundInset": 14.0, "outlineThickness": 2.0}, (0, 0, w, h))
    focus["bounds"]["whenVisible"] = "WhenFocussed"
    return component([focus, entry("button", "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": 1,
                                                        "numButtonsInGroup": 1, "handleName": "Data",
                                                        "gestureBehaviour": "Instant"}, (0, 0, w, h))])


def tui(buttons):
    defs = {key: tap_button_def(on, off, w, h) for key, (on, off, w, h) in buttons.items()}
    defs["modeStrip"] = component([entry("strip", "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0",
                                                            "image": "mode.png", "numFrames": len(MODES),
                                                            "handleName": "Data"}, (0, 0, STRIP[2], STRIP[3]))])
    defs["statusLine"] = component([entry("value", "Label", {"version": 1, "textStyle": text_style(
        "Titillium Web", "SemiBold", 54, TEXT), "type": "Value", "handleName": "Data"}, (0, 0, STATUS[2], STATUS[3]))])

    def param(n):
        return [{"key": "Data", "value": "Parameter %d" % n}]

    comps = [entry("mode", "modeStrip", {"version": 1, "handleName": "Data"}, STRIP, remap=param(4)),
             entry("status", "statusLine", {"version": 1, "handleName": "Data"}, STATUS, remap=param(0))]

    def place(name, key, n, rect, mode):
        x, y, w, h = rect
        _, _, iw, ih = buttons[key]
        pad = (iw - w) // 2
        comps.append(entry(name, key, {"version": 1, "handleName": "Data"}, (x - pad, y - pad, iw, ih),
                           remap=param(n), focus="Yes", show_invalid="Hide", visible_in_mode=mode))

    place("sign in", "signInButton", 1, SIGN_IN, 0)
    place("sign in again", "signInButton", 1, SIGN_IN, 1)      # same button while waiting: shows the address again
    place("sync now", "syncButton", 2, SYNC, 2)
    place("sign out", "signOutButton", 3, SIGN_OUT, 2)
    page = {"pageData": {
        "version": 1,
        "componentDefinitions": {"version": 2, "importFiles": [],
                                 "localComponentDefinitions": [{"key": k, "value": v} for k, v in defs.items()]},
        "replacementStrings": [{"key": "Parameter 4", "value": MODES}],
        "info": {"version": 1, "type": "CompleteDescription"},
        "tabs": [{"version": 1, "tabName": "MUSICCAT", "fnKeyIndex": 0, "fnKeySubIndex": 0,
                  "componentDefinition": component(comps) | {
                      "backgroundData": {"version": 1,
                                         "focussed": {"version": 1, "colour": "ff0d0d0f", "image": "bg.png"},
                                         "unfocussed": {"version": 1, "colour": "ff0d0d0f", "image": "bg.png"}}},
                  "qlinkBoundsData": []}],
    }}
    check_page(page)
    return page


def check_page(page):
    """The rules the SDK validator misses and the MPC enforces (or that we hold ourselves to)."""
    pd = page["pageData"]
    local = {d["key"] for d in pd["componentDefinitions"]["localComponentDefinitions"]}
    for tab in pd["tabs"]:
        assert list(tab) == ["version", "tabName", "fnKeyIndex", "fnKeySubIndex", "componentDefinition",
                             "qlinkBoundsData"], "tab keys / order: %s" % list(tab)
        cd = tab["componentDefinition"]
        assert list(cd) == ["version", "actions", "backgroundData", "ignoreMousePresses", "disableCoarseDataWheel",
                            "componentsData"], list(cd)
        for c in cd["componentsData"]:
            assert c["componentData"]["type"] in local, "only local components on a page: %s" % c["componentData"]
            for h in c["bounds"].get("additionalInvalidatingHandles", []):
                assert h.startswith("IndexedEnabling/"), h


def qlinks():
    """No knob drives a button: a nudged Q-Link must never sync or sign out."""
    none = {"Q-Link %d" % i: -1 for i in range(1, 17)}
    return {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
            "Screen Mode Q-Links": {"version": 4, "map": [
                {"Tab": 1, "SubTab": 1, "Bank Direction": "Column", "Q-Links": dict(none)}]},
            "Program Mode Q-Links": dict(none)}


# ---- the phone page's logo ---------------------------------------------------------------------------------------
def page_logo_header(cat):
    small = fit_h(tint(cat, TEXT), 120)
    buf = io.BytesIO()
    small.save(buf, "PNG", optimize=True)
    b64 = base64.b64encode(buf.getvalue()).decode()
    lines = [b64[i:i + 110] for i in range(0, len(b64), 110)]
    body = "\n".join('    "%s"' % l for l in lines)
    return ("// SPDX-License-Identifier: MIT\n// Generated by tools/make_skin.py: the MusicCat cat for the phone page "
            "(PNG, base64). Do not edit.\n#pragma once\nnamespace mcs {\nconstexpr const char* kPageLogoPng =\n"
            + body + ";\n}  // namespace mcs\n")


def preview(out_dir, bg, buttons, strip):
    """Composite one PNG per mode as the MPC would draw it (live text in Open Sans for the preview)."""
    os.makedirs(out_dir, exist_ok=True)
    status = ["Not signed in", "Open 192.168.50.158:8095", "Synced 57 projects", "Running on another track"]
    layouts = {0: [("signInButton", SIGN_IN)], 1: [("signInButton", SIGN_IN)],
               2: [("syncButton", SYNC), ("signOutButton", SIGN_OUT)], 3: []}
    for mode in range(len(MODES)):
        img = Image.new("RGBA", (W, 800), BG + (255,))
        img.alpha_composite(bg, (0, 110))
        d = ImageDraw.Draw(img)
        d.text((24, 40), "MusicCat  Catalog Sync", font=ImageFont.truetype(os.path.join(FONT_DIR, "OpenSans-SemiBold.ttf"), 30),
               fill=TEXT2)   # stands in for the MPC's own header
        img.alpha_composite(strip.crop((0, mode * STRIP[3], STRIP[2], (mode + 1) * STRIP[3])),
                            (STRIP[0], STRIP[1] + 110))
        f = ImageFont.truetype(os.path.join(FONT_DIR, "OpenSans-SemiBold.ttf"), 50)
        d.text((STATUS[0], STATUS[1] + 110 + 2), status[mode], font=f, fill=TEXT)
        for key, rect in layouts[mode]:
            on, off, iw, ih = buttons[key]
            pad = (iw - rect[2]) // 2
            img.alpha_composite(Image.open(os.path.join(SKINS, off)), (rect[0] - pad, rect[1] - pad + 110))
        img.convert("RGB").save(os.path.join(out_dir, "mode%d.png" % mode))
    print("previews in", out_dir)


def screenshot(path, bg, buttons, strip, mode=2, status="Syncing 23 of 151"):
    """The screen as the MPC draws it (tab area only, 1280 x 628), for the README and the release.

    Live text (the status line) is drawn in Open Sans; on the MPC it is Titillium Web."""
    img = bg.convert("RGBA")
    img.alpha_composite(strip.crop((0, mode * STRIP[3], STRIP[2], (mode + 1) * STRIP[3])), (STRIP[0], STRIP[1]))
    d = ImageDraw.Draw(img)
    d.text((STATUS[0], STATUS[1] + 2), status, font=ImageFont.truetype(os.path.join(FONT_DIR, "OpenSans-SemiBold.ttf"),
                                                                       50), fill=TEXT)
    layouts = {0: [("signInButton", SIGN_IN)], 1: [("signInButton", SIGN_IN)],
               2: [("syncButton", SYNC), ("signOutButton", SIGN_OUT)], 3: []}
    for key, rect in layouts[mode]:
        on, off, iw, ih = buttons[key]
        pad = (iw - rect[2]) // 2
        img.alpha_composite(Image.open(os.path.join(SKINS, off)).convert("RGBA"), (rect[0] - pad, rect[1] - pad))
    # rounded corners, like a screen
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, img.width - 1, img.height - 1), radius=18, fill=255)
    out = Image.new("RGBA", img.size)
    out.paste(img, (0, 0), mask)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    out.save(path, optimize=True)
    print("wrote", path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--preview", help="also write mode0..3.png screen previews here")
    ap.add_argument("--no-screenshot", action="store_true", help="skip docs/catalog-sync-screen.png")
    a = ap.parse_args()
    os.makedirs(SKINS, exist_ok=True)
    cat, word = logo_parts()

    bg = background(cat, word)
    bg.convert("RGB").save(os.path.join(SKINS, "bg.png"), optimize=True)

    buttons = {}
    specs = {
        # key: (file stem, rect, label, icon, colour, fill alpha, border alpha, label colour)
        "signInButton": ("btn_sign_in", SIGN_IN, "Sign in", "user", COMMIT, 36, 140, None),
        "syncButton": ("btn_sync", SYNC, "Sync now", "refresh", ACCENT, 36, 153, WORK),
        "signOutButton": ("btn_sign_out", SIGN_OUT, "Sign out", "unlock", (0xE0, 0x55, 0x55), 20, 110, DANGER),
    }
    for key, (stem, rect, label, ic, colour, fa, ba, lc) in specs.items():
        for pressed in (False, True):
            img, pad = button(rect[2], rect[3], label, ic, colour, fa, ba, pressed, lc)
            img.save(os.path.join(SKINS, "%s_%s.png" % (stem, "on" if pressed else "off")), optimize=True)
        buttons[key] = ("%s_on.png" % stem, "%s_off.png" % stem, img.width, img.height)

    strip = mode_strip()
    strip.save(os.path.join(SKINS, "mode.png"), optimize=True)

    with open(os.path.join(SKINS, "TUI.json"), "w") as f:
        json.dump(tui(buttons), f, indent=1)
    with open(os.path.join(SKINS, "Q-Links.json"), "w") as f:
        json.dump(qlinks(), f, indent=1)
    with open(os.path.join(ROOT, "src", "page_logo.h"), "w") as f:
        f.write(page_logo_header(cat))
    print("wrote", SKINS, "and src/page_logo.h")
    if a.preview:
        preview(a.preview, bg, buttons, strip)
    if not a.no_screenshot:
        screenshot(os.path.join(ROOT, "docs", "catalog-sync-screen.png"), bg, buttons, strip)


if __name__ == "__main__":
    main()
