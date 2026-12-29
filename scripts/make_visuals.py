#!/usr/bin/env python3
"""Regenerate every CineIris visual asset in docs/images/ from real plugin renders.

Pipeline
--------
* Python + Pillow, 2x supersampled compositing for all raster cards.
* Mixed-script typography: SF NS (variable weights) for Latin/symbols,
  Hiragino Sans GB (W6/W3) for Simplified Chinese, Menlo for technical mono.
  Every run is baseline-aligned so CJK and Latin never drift or tofu.
* `logo.svg` is generated from exact iris-blade geometry and rasterized at
  1024px via macOS `sips` (with a pure-Pillow fallback if `sips` is absent).
* All optical imagery comes from real renders in `work/renders/`,
  `work/renders_final/` and `work/ae_host/`. Plates receive a tonal/chromatic
  grade only (curves + split-tone ramp); bokeh geometry is never synthesized,
  warped or blurred.

Usage
-----
    python3 scripts/make_visuals.py --name "CineIris" --zh-name "电影光学景深"
    python3 scripts/make_visuals.py --only hero,social   # fast partial rebuild
"""

import argparse
import base64
import io
import math
import random
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent

REPO_URL = "github.com/luoboruodai/cineiris"

# ---------------------------------------------------------------------------
# Palette — dark optical instrument (cinema lens barrel + grading suite)
# ---------------------------------------------------------------------------
BG = (6, 8, 12)            # #06080c cinema black
BG_LIFT = (15, 20, 28)     # #0f141c radial center lift
PANEL = (13, 17, 23)       # #0d1117 card body
PANEL_HI = (19, 24, 32)    # #131820 raised row / active layer
BORDER = (31, 38, 48)      # #1f2630 hairline
BORDER_HI = (48, 58, 71)   # #303a47 stronger hairline
TEXT = (243, 246, 249)     # #f3f6f9 primary
TEXT_2 = (166, 177, 189)   # #a6b1bd secondary
TEXT_3 = (110, 121, 134)   # #6e7986 tertiary / mono meta
AMBER = (240, 178, 107)    # #f0b26b tungsten bokeh
AMBER_HI = (255, 219, 165) # #ffdba5 hot highlight
AMBER_DIM = (184, 128, 66) # #b88042 dim rule
CYAN = (99, 210, 230)      # #63d2e6 lens coating cyan
MAGENTA = (222, 108, 158)  # #de6c9e chromatic aberration fringe

SS = 2  # supersampling factor

# ---------------------------------------------------------------------------
# Fonts — verified on macOS; every candidate list degrades gracefully
# ---------------------------------------------------------------------------
SFNS_PATH = "/System/Library/Fonts/SFNS.ttf"
FONT_CANDIDATES = {
    "bold":     [(SFNS_PATH, 0, "Bold"),     ("/System/Library/Fonts/Avenir Next.ttc", 0, None)],
    "semibold": [(SFNS_PATH, 0, "Semibold"), ("/System/Library/Fonts/Avenir Next.ttc", 2, None)],
    "medium":   [(SFNS_PATH, 0, "Medium"),   ("/System/Library/Fonts/Avenir Next.ttc", 5, None)],
    "regular":  [(SFNS_PATH, 0, "Regular"),  ("/System/Library/Fonts/Avenir Next.ttc", 7, None)],
    "mono":     [("/System/Library/Fonts/Menlo.ttc", 0, None)],
    "mono_b":   [("/System/Library/Fonts/Menlo.ttc", 1, None)],
    "cjk_b":    [("/System/Library/Fonts/Hiragino Sans GB.ttc", 2, None),
                 ("/System/Library/Fonts/STHeiti Medium.ttc", 0, None),
                 ("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0, None)],
    "cjk_r":    [("/System/Library/Fonts/Hiragino Sans GB.ttc", 0, None),
                 ("/System/Library/Fonts/STHeiti Light.ttc", 0, None),
                 ("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0, None)],
}

_FONT_CACHE = {}
_ACTIVE_FONTS = {}


def font(kind: str, size: int) -> ImageFont.FreeTypeFont:
    size = max(1, int(round(size)))
    key = (kind, size)
    if key in _FONT_CACHE:
        return _FONT_CACHE[key]
    for path, index, variation in FONT_CANDIDATES[kind]:
        if not Path(path).is_file():
            continue
        try:
            f = ImageFont.truetype(path, size, index=index)
            if variation:
                try:
                    f.set_variation_by_name(variation)
                except (OSError, ValueError):
                    pass
            _FONT_CACHE[key] = f
            _ACTIVE_FONTS[kind] = f"{Path(path).name}" + (f" ({variation})" if variation else "")
            return f
        except OSError:
            continue
    f = ImageFont.load_default()
    _FONT_CACHE[key] = f
    _ACTIVE_FONTS[kind] = "Pillow default"
    return f


def is_cjk(ch: str) -> bool:
    o = ord(ch)
    return (0x2E80 <= o <= 0x9FFF) or (0xF900 <= o <= 0xFAFF) or (0xFF00 <= o <= 0xFFEF)


def _runs(text: str):
    """Split `text` into contiguous (is_cjk, chunk) runs."""
    if not text:
        return []
    out = []
    cur_cjk = is_cjk(text[0])
    buf = [text[0]]
    for ch in text[1:]:
        c = is_cjk(ch)
        if c == cur_cjk:
            buf.append(ch)
        else:
            out.append((cur_cjk, "".join(buf)))
            cur_cjk = c
            buf = [ch]
    out.append((cur_cjk, "".join(buf)))
    return out


def _cjk_for(latin_kind: str) -> str:
    return "cjk_b" if latin_kind in ("bold", "semibold", "mono_b") else "cjk_r"


def measure(draw: ImageDraw.ImageDraw, text: str, kind: str, size: float,
            tracking: float = 0.0) -> float:
    lf = font(kind, size)
    cf = font(_cjk_for(kind), size)
    total = 0.0
    n = len(text)
    for idx, (cjk, chunk) in enumerate(_runs(text)):
        f = cf if cjk else lf
        total += draw.textlength(chunk, font=f)
        if tracking and idx < len(_runs(text)) - 1:
            total += tracking
    if tracking and n > 1:
        # apply per-character tracking uniformly (matches draw_text below)
        total = 0.0
        for i, ch in enumerate(text):
            f = cf if is_cjk(ch) else lf
            total += draw.textlength(ch, font=f)
            if i < n - 1:
                total += tracking
    return total


def cap_height(draw: ImageDraw.ImageDraw, kind: str, size: float) -> float:
    box = draw.textbbox((0, 0), "H", font=font(kind, size), anchor="ls")
    return float(-box[1])


def draw_text(draw: ImageDraw.ImageDraw, xy, text: str, kind: str, size: float,
              fill, tracking: float = 0.0, anchor: str = "ls") -> float:
    """Draw mixed Latin/CJK text with exact baseline alignment.

    `xy` is the baseline origin when anchor="ls" (default), or the right
    baseline origin when anchor="rs", or horizontal center when anchor="ms".
    Returns the advance width in pixels.
    """
    lf = font(kind, size)
    cf = font(_cjk_for(kind), size)
    w = measure(draw, text, kind, size, tracking)
    x, y = xy
    if anchor == "rs":
        x -= w
    elif anchor == "ms":
        x -= w / 2.0
    if tracking:
        for ch in text:
            f = cf if is_cjk(ch) else lf
            draw.text((x, y), ch, font=f, fill=fill, anchor="ls")
            x += draw.textlength(ch, font=f) + tracking
    else:
        for cjk, chunk in _runs(text):
            f = cf if cjk else lf
            draw.text((x, y), chunk, font=f, fill=fill, anchor="ls")
            x += draw.textlength(chunk, font=f)
    return w


def draw_text_mid(draw: ImageDraw.ImageDraw, cx: float, cy: float, text: str,
                  kind: str, size: float, fill, tracking: float = 0.0,
                  align: str = "left") -> float:
    """Vertically center `text` on `cy` using the Latin cap height."""
    ch = cap_height(draw, kind, size)
    baseline = cy + ch / 2.0
    anchor = {"left": "ls", "center": "ms", "right": "rs"}[align]
    return draw_text(draw, (cx, baseline), text, kind, size, fill, tracking, anchor)


# ---------------------------------------------------------------------------
# Canvas & compositing helpers (pure Pillow)
# ---------------------------------------------------------------------------
_NOISE_TILE = None


def _noise_tile() -> Image.Image:
    """Deterministic 160x160 Gaussian-ish dither tile (prevents 8-bit banding)."""
    global _NOISE_TILE
    if _NOISE_TILE is None:
        rng = random.Random(20261228)
        n = 160
        tile = Image.new("L", (n, n))
        tile.putdata([max(0, min(255, int(rng.gauss(128, 26)))) for _ in range(n * n)])
        _NOISE_TILE = tile
    return _NOISE_TILE


def add_grain(img: Image.Image, strength: float = 0.030) -> Image.Image:
    """Overlay subtle deterministic luminance dither on an RGB/RGBA canvas."""
    mode = img.mode
    rgb = img.convert("RGB")
    w, h = rgb.size
    tile = _noise_tile()
    noise = Image.new("L", (w, h))
    for y in range(0, h, tile.height):
        for x in range(0, w, tile.width):
            noise.paste(tile, (x, y))
    noise_rgb = Image.merge("RGB", (noise, noise, noise))
    out = Image.blend(rgb, ImageChops.overlay(rgb, noise_rgb), strength)
    return out.convert(mode)


def dark_canvas(w: int, h: int, cx_ratio: float = 0.34, cy_ratio: float = 0.36,
                lift=BG_LIFT, base=BG, power: float = 1.25) -> Image.Image:
    """Deep charcoal canvas with an off-center radial lift + fine dither."""
    small_w, small_h = max(2, w // 4), max(2, h // 4)
    grad = Image.new("L", (small_w, small_h))
    px = grad.load()
    cx, cy = small_w * cx_ratio, small_h * cy_ratio
    max_d = math.hypot(max(cx, small_w - cx), max(cy, small_h - cy))
    for y in range(small_h):
        for x in range(small_w):
            t = min(1.0, math.hypot(x - cx, y - cy) / max_d)
            px[x, y] = int(255 * (t ** power))
    grad = grad.resize((w, h), Image.BICUBIC)
    canvas = Image.composite(Image.new("RGB", (w, h), base), Image.new("RGB", (w, h), lift), grad)
    return add_grain(canvas, 0.045).convert("RGBA")


def cover_resize(img: Image.Image, w: int, h: int, focus_x: float = 0.5,
                 focus_y: float = 0.5) -> Image.Image:
    """Scale + crop `img` to exactly (w, h) without distortion."""
    img = img.convert("RGB")
    sw, sh = img.size
    scale = max(w / sw, h / sh)
    nw, nh = max(w, int(round(sw * scale))), max(h, int(round(sh * scale)))
    resized = img.resize((nw, nh), Image.LANCZOS)
    left = int(round((nw - w) * min(1.0, max(0.0, focus_x))))
    top = int(round((nh - h) * min(1.0, max(0.0, focus_y))))
    return resized.crop((left, top, left + w, top + h))


def crop_resize(img: Image.Image, box, w: int, h: int) -> Image.Image:
    return cover_resize(img.convert("RGB").crop(box), w, h)


def rounded_mask(w: int, h: int, radius: int, corners=(True, True, True, True)) -> Image.Image:
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, w - 1, h - 1), radius=radius,
                                        fill=255, corners=corners)
    return m


def smoothstep(t: float) -> float:
    t = 0.0 if t < 0 else (1.0 if t > 1 else t)
    return t * t * (3.0 - 2.0 * t)


def feather_mask(w: int, h: int, left: int = 0, right: int = 0, top: int = 0,
                 bottom: int = 0, peak: int = 255) -> Image.Image:
    """Smoothstep edge feather mask built from 1D ramps (fast, no numpy)."""
    def ramp(length: int, fade_in: int, fade_out: int) -> Image.Image:
        vals = []
        for i in range(length):
            v = 1.0
            if fade_in > 0 and i < fade_in:
                v = min(v, smoothstep(i / float(fade_in)))
            if fade_out > 0 and i >= length - fade_out:
                v = min(v, smoothstep((length - 1 - i) / float(fade_out)))
            vals.append(int(round(peak * v)))
        line = Image.new("L", (length, 1))
        line.putdata(vals)
        return line

    hx = ramp(w, left, right).resize((w, h), Image.BILINEAR)
    vy = ramp(h, top, bottom).rotate(90, expand=True).resize((w, h), Image.BILINEAR)
    return ImageChops.multiply(hx, vy)


def drop_shadow(canvas: Image.Image, box, radius: int, blur: int = 18,
                offset_y: int = 10, alpha: int = 165) -> Image.Image:
    x, y, w, h = box
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    ImageDraw.Draw(layer).rounded_rectangle(
        (x, y + offset_y, x + w, y + h + offset_y), radius=radius, fill=(0, 0, 0, alpha)
    )
    return Image.alpha_composite(canvas, layer.filter(ImageFilter.GaussianBlur(blur)))


def draw_pill(draw: ImageDraw.ImageDraw, x: int, y: int, label: str, accent,
              scale: int = SS, height: int = 36, size: float = 14.5,
              pad_x: int = 16) -> int:
    """Hairline glass pill with a glowing accent dot. Returns right edge x."""
    h = height * scale
    px = pad_x * scale
    dot_r = 4 * scale
    gap = 10 * scale
    tw = measure(draw, label, "medium", size * scale)
    w = int(px * 2 + dot_r * 2 + gap + tw)
    fill = tuple(int(PANEL_HI[i] * 0.86 + accent[i] * 0.14) for i in range(3))
    edge = tuple(int(BORDER_HI[i] * 0.62 + accent[i] * 0.38) for i in range(3))
    draw.rounded_rectangle((x, y, x + w, y + h), radius=h // 2, fill=fill, outline=edge,
                           width=max(1, scale))
    cx, cy = x + px + dot_r, y + h // 2
    draw.ellipse((cx - dot_r, cy - dot_r, cx + dot_r, cy + dot_r), fill=accent)
    draw_text_mid(draw, cx + dot_r + gap, cy, label, "medium", size * scale, TEXT)
    return x + w


def draw_tag(draw: ImageDraw.ImageDraw, right_x: int, cy: int, label: str, color,
             scale: int = SS) -> int:
    """Compact monospace badge right-aligned at `right_x`, centered on `cy`."""
    size = 11.0 * scale
    tracking = 1.4 * scale
    tw = measure(draw, label, "mono_b", size, tracking)
    pad_x = 9 * scale
    h = 23 * scale
    w = int(tw + pad_x * 2)
    x = right_x - w
    y = int(cy - h // 2)
    bg = tuple(int(PANEL[i] * 0.72 + color[i] * 0.28) for i in range(3))
    bd = tuple(int(BORDER_HI[i] * 0.45 + color[i] * 0.55) for i in range(3))
    draw.rounded_rectangle((x, y, x + w, y + h), radius=5 * scale, fill=bg, outline=bd,
                           width=max(1, scale))
    draw_text_mid(draw, x + pad_x, y + h / 2.0, label, "mono_b", size, color,
                  tracking=tracking)
    return x


def hairline(draw: ImageDraw.ImageDraw, x0: int, x1: int, y: int,
             accent_w: int = 132, scale: int = SS):
    draw.line((x0, y, x1, y), fill=BORDER, width=max(1, scale))
    draw.line((x0, y, x0 + accent_w * scale, y), fill=AMBER_DIM, width=2 * scale)


# ---------------------------------------------------------------------------
# Tonal / chromatic grading of real renders (geometry is never modified)
# ---------------------------------------------------------------------------
def _ramp_lut(stops):
    """Build a 256-entry RGB LUT from [(pos0..1, (r,g,b)), ...] stops."""
    lut = [[], [], []]
    for i in range(256):
        t = i / 255.0
        for j in range(len(stops) - 1):
            p0, c0 = stops[j]
            p1, c1 = stops[j + 1]
            if t <= p1 or j == len(stops) - 2:
                u = 0.0 if p1 == p0 else min(1.0, max(0.0, (t - p0) / (p1 - p0)))
                u = smoothstep(u)
                for k in range(3):
                    lut[k].append(int(round(c0[k] + (c1[k] - c0[k]) * u)))
                break
    return lut[0] + lut[1] + lut[2]


_CINE_RAMP = _ramp_lut([
    (0.00, (5, 7, 12)),
    (0.22, (13, 22, 34)),
    (0.52, (74, 62, 58)),
    (0.78, (216, 152, 82)),
    (1.00, (255, 241, 214)),
])

_GALLERY_RAMP = _ramp_lut([
    (0.00, (10, 14, 20)),
    (0.28, (26, 34, 46)),
    (0.58, (96, 92, 96)),
    (0.84, (206, 178, 146)),
    (1.00, (250, 240, 224)),
])


def grade_plate(img: Image.Image, black: int = 66, white: int = 170,
                gamma: float = 0.94, ramp=None, chroma: float = 0.18) -> Image.Image:
    """Map a neutral test-scene render through a filmic split-tone ramp.

    Purely tonal/chromatic: every pixel keeps its exact position and bokeh
    silhouette. `chroma` blends a little of the original scene hue back in.
    """
    ramp = ramp or _CINE_RAMP
    rgb = img.convert("RGB")
    lum = rgb.convert("L")
    span = max(1, white - black)
    norm = []
    for i in range(256):
        t = (i - black) / float(span)
        t = 0.0 if t < 0 else (1.0 if t > 1 else t)
        norm.append(int(round(255 * (t ** gamma))))
    lum = lum.point(norm)
    toned = lum.convert("RGB").point(ramp)
    if chroma > 0:
        base = rgb.point([int(round(255 * (((i - black) / float(span)) ** gamma)))
                          if i > black else 0 for i in range(256)] * 3)
        toned = Image.blend(toned, base, chroma)
    return toned


def tint_gradient(img: Image.Image, left_rgb, right_rgb, strength: float = 0.22) -> Image.Image:
    """Subtle horizontal cool->warm wash (mixed practical lighting feel)."""
    w, h = img.size
    ramp = Image.new("RGB", (w, 1))
    px = ramp.load()
    for x in range(w):
        t = x / max(1, w - 1)
        px[x, 0] = tuple(int(left_rgb[k] + (right_rgb[k] - left_rgb[k]) * t) for k in range(3))
    wash = ramp.resize((w, h), Image.BILINEAR)
    return Image.blend(img.convert("RGB"), ImageChops.soft_light(img.convert("RGB"), wash), strength)


def lift_ae(img: Image.Image, black: int = 7, gamma: float = 0.62,
            gain: float = 1.18) -> Image.Image:
    """Exposure-lift a dark AE host render so dim bokeh discs read clearly."""
    lut = []
    for i in range(256):
        t = max(0.0, (i - black) / float(255 - black))
        lut.append(min(255, int(round(255 * ((t ** gamma) * gain)))))
    return img.convert("RGB").point(lut * 3)


def dim_plate(img: Image.Image, factor: float = 0.55, gamma: float = 1.0) -> Image.Image:
    """Hue-preserving exposure trim for grey-background diagnostic charts."""
    lut = [min(255, int(round(255 * (((i / 255.0) ** gamma) * factor)))) for i in range(256)]
    return img.convert("RGB").point(lut * 3)


# ---------------------------------------------------------------------------
# Logo — exact 6-blade iris geometry -> SVG -> 1024px PNG via sips
# ---------------------------------------------------------------------------
def _polar(cx: float, cy: float, r: float, deg: float):
    a = math.radians(deg)
    return (cx + r * math.cos(a), cy - r * math.sin(a))


def build_logo_svg(plugin_name: str, size: int = 512) -> str:
    """Six overlapping iris blades, tungsten bokeh pupil, cyan/magenta CA rim.

    Legible from 32px (bold glowing hexagon + two-tone rim) to 512px+
    (directional per-blade metallic shading and coating reflections), on both
    light and dark backgrounds thanks to the self-contained dark squircle.
    """
    cx = cy = 256.0
    r_rim = 196.0
    r_housing = 166.0
    r_hex = 88.0
    V = [_polar(cx, cy, r_hex, 90 + 60 * i) for i in range(6)]

    def chord_circle(p0, p1):
        dx, dy = p1[0] - p0[0], p1[1] - p0[1]
        length = math.hypot(dx, dy)
        ux, uy = dx / length, dy / length
        px, py = p0[0] - cx, p0[1] - cy
        b = 2 * (px * ux + py * uy)
        c = px * px + py * py - r_housing * r_housing
        disc = math.sqrt(b * b - 4 * c)
        t1, t2 = (-b - disc) / 2, (-b + disc) / 2
        return (p0[0] + t1 * ux, p0[1] + t1 * uy), (p0[0] + t2 * ux, p0[1] + t2 * uy)

    def arc_path(r, a0, a1):
        p0, p1 = _polar(cx, cy, r, a0), _polar(cx, cy, r, a1)
        large = 1 if abs(a1 - a0) > 180 else 0
        sweep = 0 if a1 > a0 else 1
        return (f"M {p0[0]:.2f} {p0[1]:.2f} A {r:.2f} {r:.2f} 0 {large} {sweep} "
                f"{p1[0]:.2f} {p1[1]:.2f}")

    blade_defs, blade_paths = [], []
    for i in range(6):
        v0, v1 = V[i], V[(i + 1) % 6]
        A, B = chord_circle(v0, v1)
        d = (f"M {A[0]:.2f} {A[1]:.2f} A {r_housing:.2f} {r_housing:.2f} 0 0 0 "
             f"{B[0]:.2f} {B[1]:.2f} Z")
        mid_ang = 120 + 60 * i
        lit = math.cos(math.radians(mid_ang - 135))  # key light from upper-left
        mix = 0.5 + 0.5 * lit
        hi = "#%02x%02x%02x" % tuple(int(a + (b - a) * mix) for a, b in
                                     zip((36, 45, 57), (78, 92, 110)))
        lo = "#%02x%02x%02x" % tuple(int(a + (b - a) * mix) for a, b in
                                     zip((15, 20, 27), (40, 50, 63)))
        mx, my = (v0[0] + v1[0]) / 2, (v0[1] + v1[1]) / 2
        ox, oy = _polar(cx, cy, r_housing, mid_ang)
        blade_defs.append(
            f'    <linearGradient id="blade{i}" gradientUnits="userSpaceOnUse" '
            f'x1="{mx:.1f}" y1="{my:.1f}" x2="{ox:.1f}" y2="{oy:.1f}">'
            f'<stop offset="0%" stop-color="{hi}"/><stop offset="100%" stop-color="{lo}"/>'
            f'</linearGradient>'
        )
        blade_paths.append(
            f'      <path d="{d}" fill="url(#blade{i})" stroke="#0b1016" '
            f'stroke-width="3" stroke-linejoin="round"/>'
        )

    hex_pts = " ".join(f"{x:.2f},{y:.2f}" for x, y in V)
    ca_cyan = arc_path(r_rim, 122, 206)
    ca_mag = arc_path(r_rim, -58, 26)
    esc = plugin_name.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 512 512" role="img" aria-labelledby="title desc">
  <title id="title">{esc} — Optical Lens DoF for After Effects</title>
  <desc id="desc">Six-blade cinema aperture iris with a glowing tungsten bokeh pupil and a cyan/magenta chromatic-aberration coating rim.</desc>
  <defs>
    <linearGradient id="tile" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#1d2531"/>
      <stop offset="55%" stop-color="#10151c"/>
      <stop offset="100%" stop-color="#080b0f"/>
    </linearGradient>
    <radialGradient id="glow" cx="50%" cy="50%" r="50%">
      <stop offset="0%" stop-color="#f8c37c" stop-opacity="0.55"/>
      <stop offset="50%" stop-color="#e09a4a" stop-opacity="0.18"/>
      <stop offset="100%" stop-color="#e09a4a" stop-opacity="0"/>
    </radialGradient>
    <radialGradient id="pupil" cx="43%" cy="35%" r="72%">
      <stop offset="0%" stop-color="#fff8e8"/>
      <stop offset="40%" stop-color="#f9cb8b"/>
      <stop offset="78%" stop-color="#e69e4c"/>
      <stop offset="100%" stop-color="#c4762b"/>
    </radialGradient>
    <clipPath id="housingClip"><circle cx="256" cy="256" r="{r_housing:.0f}"/></clipPath>
    <clipPath id="pupilClip"><polygon points="{hex_pts}"/></clipPath>
{chr(10).join(blade_defs)}
  </defs>

  <!-- Anodized lens-barrel tile (reads on light and dark backgrounds) -->
  <rect x="0" y="0" width="512" height="512" rx="112" fill="url(#tile)"/>
  <rect x="2" y="2" width="508" height="508" rx="110" fill="none" stroke="#ffffff" stroke-opacity="0.10" stroke-width="4"/>

  <!-- Multi-coated front rim with lateral chromatic aberration -->
  <circle cx="256" cy="256" r="{r_rim:.0f}" fill="none" stroke="#27313e" stroke-width="11"/>
  <path d="{ca_cyan}" fill="none" stroke="#63d2e6" stroke-opacity="0.92" stroke-width="10" stroke-linecap="round"/>
  <path d="{ca_mag}" fill="none" stroke="#de6c9e" stroke-opacity="0.86" stroke-width="10" stroke-linecap="round"/>

  <!-- Iris cavity and six overlapping blades -->
  <circle cx="256" cy="256" r="{r_housing:.0f}" fill="#06090d" stroke="#1e2732" stroke-width="3"/>
  <g clip-path="url(#housingClip)">
{chr(10).join(blade_paths)}
  </g>

  <!-- Tungsten bokeh pupil -->
  <circle cx="256" cy="256" r="{r_hex * 1.85:.1f}" fill="url(#glow)"/>
  <polygon points="{hex_pts}" fill="url(#pupil)" stroke="#ffe4b3" stroke-width="5" stroke-linejoin="round"/>
  <g clip-path="url(#pupilClip)">
    <ellipse cx="222" cy="212" rx="54" ry="30" transform="rotate(-32 222 212)" fill="#ffffff" fill-opacity="0.20"/>
  </g>
</svg>
'''


def _rasterize_svg(svg_text: str, px: int, tmp_dir: Path, stem: str):
    sips = shutil.which("sips")
    if not sips:
        return None
    sized = svg_text.replace('width="512" height="512"', f'width="{px}" height="{px}"', 1)
    svg_path = tmp_dir / f"{stem}.svg"
    png_path = tmp_dir / f"{stem}.png"
    svg_path.write_text(sized, encoding="utf-8")
    proc = subprocess.run([sips, "-s", "format", "png", str(svg_path), "--out", str(png_path)],
                          capture_output=True, text=True)
    if proc.returncode == 0 and png_path.is_file():
        return Image.open(png_path).convert("RGBA")
    return None


def _fallback_logo(size: int) -> Image.Image:
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, size - 1, size - 1), radius=int(size * 0.22), fill=(16, 21, 28, 255))
    r_out = int(size * 0.38)
    d.ellipse((size // 2 - r_out, size // 2 - r_out, size // 2 + r_out, size // 2 + r_out),
              outline=CYAN + (200,), width=max(1, size // 48))
    r_hex = size * 0.17
    pts = [_polar(size / 2, size / 2, r_hex, 90 + 60 * i) for i in range(6)]
    d.polygon(pts, fill=AMBER + (255,))
    return im


def load_logo(svg_text: str, tmp_dir: Path, px: int = 1024) -> Image.Image:
    im = _rasterize_svg(svg_text, px, tmp_dir, "logo_mark")
    return im if im is not None else _fallback_logo(px)


# ---------------------------------------------------------------------------
# Render library (read-only inputs)
# ---------------------------------------------------------------------------
class RenderLibrary:
    def __init__(self, renders_dir: Path, ae_dir: Path, hires_dir: Path = None):
        self.renders_dir = renders_dir
        self.ae_dir = ae_dir
        self.hires_dir = hires_dir
        self._cache = {}

    def offline(self, stem: str) -> Image.Image:
        if stem in self._cache:
            return self._cache[stem].copy()
        candidates = []
        if self.hires_dir:
            candidates += [self.hires_dir / f"{stem}.png", self.hires_dir / f"{stem}.ppm"]
        candidates += [
            self.renders_dir.parent / "renders_final" / f"{stem}.png",
            self.renders_dir / f"{stem}.png",
            self.renders_dir / f"{stem}.ppm",
        ]
        if stem == "__hex__":
            # The 6-blade polygon render is the `03_*` frame in the render suite.
            found = sorted(self.renders_dir.glob("03_*.png")) + sorted(self.renders_dir.glob("03_*.ppm"))
            candidates = found + candidates
        for c in candidates:
            if c.is_file():
                im = Image.open(c).convert("RGB")
                self._cache[stem] = im
                return im.copy()
        raise FileNotFoundError(f"Offline render not found for '{stem}' (searched {candidates})")

    def ae(self, stem: str) -> Image.Image:
        key = f"ae:{stem}"
        if key in self._cache:
            return self._cache[key].copy()
        p = self.ae_dir / f"{stem}.png"
        if not p.is_file():
            raise FileNotFoundError(f"AE host render not found: {p}")
        im = Image.open(p).convert("RGB")
        self._cache[key] = im
        return im.copy()


# ---------------------------------------------------------------------------
# 1. Hero banner — 1600x640
# ---------------------------------------------------------------------------
def compose_hero(lib: RenderLibrary, logo: Image.Image, plugin_name: str,
                 zh_name: str, width: int = 1600, height: int = 640) -> Image.Image:
    W, H = width * SS, height * SS
    canvas = dark_canvas(W, H, cx_ratio=0.30, cy_ratio=0.34)

    # --- Right-hand cinematic plate: real Petzval swirl render, filmic grade ---
    plate_w = int(W * 0.56)
    swirl = lib.offline("05_petzval_swirl")
    graded = grade_plate(swirl, black=68, white=158, gamma=0.88, chroma=0.12)
    graded = tint_gradient(graded, (70, 120, 150), (255, 190, 120), strength=0.28)
    plate = cover_resize(graded, plate_w, H, focus_x=0.55)
    mask = feather_mask(plate_w, H, left=int(plate_w * 0.46), right=int(plate_w * 0.04),
                        top=int(H * 0.10), bottom=int(H * 0.10), peak=248)
    canvas.paste(plate, (W - plate_w, 0), mask)

    # --- Optical-axis reticle etched over the plate ---
    overlay = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    rcx, rcy = int(W * 0.775), int(H * 0.49)
    r_outer = int(H * 0.365)
    r_inner = int(H * 0.225)
    od.ellipse((rcx - r_outer, rcy - r_outer, rcx + r_outer, rcy + r_outer),
               outline=CYAN + (64,), width=SS)
    od.ellipse((rcx - r_inner, rcy - r_inner, rcx + r_inner, rcy + r_inner),
               outline=AMBER + (52,), width=SS)
    tick = 14 * SS
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        od.line((rcx + dx * (r_outer - tick), rcy + dy * (r_outer - tick),
                 rcx + dx * (r_outer + tick), rcy + dy * (r_outer + tick)),
                fill=CYAN + (130,), width=SS)
    # Chromatic-aberration rim accents on the reticle (echoes the logo)
    od.arc((rcx - r_outer, rcy - r_outer, rcx + r_outer, rcy + r_outer),
           start=140, end=212, fill=CYAN + (190,), width=2 * SS)
    od.arc((rcx - r_outer, rcy - r_outer, rcx + r_outer, rcy + r_outer),
           start=-40, end=32, fill=MAGENTA + (175,), width=2 * SS)
    canvas = Image.alpha_composite(canvas, overlay)

    draw = ImageDraw.Draw(canvas)
    left = 88 * SS

    # --- Top identity row ---
    mark_sz = 68 * SS
    top = 60 * SS
    mark = logo.resize((mark_sz, mark_sz), Image.LANCZOS)
    canvas.paste(mark, (left, top), mark)

    ex = left + mark_sz + 22 * SS
    draw_text(draw, (ex, top + 25 * SS),
              "ADOBE AFTER EFFECTS  ·  NATIVE C++  ·  macOS UNIVERSAL",
              "semibold", 13.5 * SS, CYAN, tracking=2.1 * SS)
    draw_text(draw, (ex, top + 53 * SS),
              "8 / 16 / 32-bpc float   ·   MFR threadsafe   ·   EN / 中文 / Bilingual UI",
              "mono", 12.5 * SS, TEXT_3)

    # --- Wordmark + Chinese subtitle (baseline locked) ---
    wm_size = 96 * SS
    wm_base = 258 * SS
    wm_w = draw_text(draw, (left, wm_base), plugin_name, "bold", wm_size, TEXT,
                     tracking=-2.2 * SS)
    if zh_name:
        zh_x = left + wm_w + 28 * SS
        # slim vertical divider between Latin wordmark and Chinese subtitle
        div_top = wm_base - 34 * SS
        draw.line((zh_x - 14 * SS, div_top, zh_x - 14 * SS, wm_base - 2 * SS),
                  fill=BORDER_HI, width=SS)
        draw_text(draw, (zh_x + 4 * SS, wm_base - 3 * SS), zh_name, "cjk_b", 34 * SS, AMBER)

    # --- Bilingual tagline ---
    draw_text(draw, (left, 322 * SS),
              "Physically modeled optical lens depth of field, bokeh & aberrations.",
              "regular", 23.5 * SS, TEXT_2)
    draw_text(draw, (left, 360 * SS),
              "物理建模镜头景深、焦外光斑与光学像差，原生支持调整图层工作流。",
              "cjk_r", 19.5 * SS, TEXT_3)

    # --- Feature pills (single confident row) ---
    pills = [
        ("7 Apertures + Custom Map", AMBER),
        ("Petzval Swirl", CYAN),
        ("Coma · Astigmatism · CA", MAGENTA),
        ("2:1 Anamorphic + Breathing", AMBER),
    ]
    px, py = left, 402 * SS
    for label, col in pills:
        px = draw_pill(draw, px, py, label, col, height=36, size=14.0, pad_x=15) + 12 * SS

    # --- Footer hairline + meta ---
    line_y = H - 62 * SS
    hairline(draw, left, W - left, line_y, accent_w=148)
    draw_text(draw, (left, line_y + 34 * SS), REPO_URL, "mono", 13 * SS, TEXT_3)
    # HUD readout chip so the render caption stays legible over bright bokeh
    hud = "REAL RENDER  ·  PETZVAL SWIRL 1.4  ·  CAT'S-EYE 0.55"
    hud_w = measure(draw, hud, "mono", 11.5 * SS) + 26 * SS
    hud_h = 28 * SS
    hud_x = W - left - hud_w
    hud_y = line_y + 20 * SS - hud_h // 2
    hud_layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(hud_layer).rounded_rectangle(
        (hud_x, hud_y, hud_x + hud_w, hud_y + hud_h), radius=6 * SS,
        fill=(6, 8, 12, 205), outline=BORDER_HI + (220,), width=SS)
    canvas = Image.alpha_composite(canvas, hud_layer)
    draw = ImageDraw.Draw(canvas)
    draw_text_mid(draw, hud_x + 13 * SS, hud_y + hud_h / 2.0, hud, "mono", 11.5 * SS, TEXT_2)

    return canvas.convert("RGB").resize((width, height), Image.LANCZOS)


# ---------------------------------------------------------------------------
# 2. GitHub Social Preview — exactly 1280x640
# ---------------------------------------------------------------------------
def compose_social(lib: RenderLibrary, logo: Image.Image, plugin_name: str,
                   zh_name: str, width: int = 1280, height: int = 640) -> Image.Image:
    W, H = width * SS, height * SS
    canvas = dark_canvas(W, H, cx_ratio=0.26, cy_ratio=0.32)
    draw = ImageDraw.Draw(canvas)

    left = 64 * SS

    # --- Left brand block (huge, readable in a 400px Slack/X card) ---
    mark_sz = 78 * SS
    mark = logo.resize((mark_sz, mark_sz), Image.LANCZOS)
    canvas.paste(mark, (left, 64 * SS), mark)
    draw_text(draw, (left + mark_sz + 20 * SS, 64 * SS + 34 * SS),
              "AFTER EFFECTS PLUGIN", "semibold", 13.5 * SS, CYAN, tracking=2.4 * SS)
    draw_text(draw, (left + mark_sz + 20 * SS, 64 * SS + 62 * SS),
              "macOS Universal  ·  32-bpc float", "mono", 12.5 * SS, TEXT_3)

    wm_base = 272 * SS
    draw_text(draw, (left, wm_base), plugin_name, "bold", 90 * SS, TEXT, tracking=-2.0 * SS)
    if zh_name:
        draw_text(draw, (left + 2 * SS, wm_base + 54 * SS), zh_name, "cjk_b", 34 * SS, AMBER)

    draw_text(draw, (left, 392 * SS), "Physically modeled optical lens DoF,",
              "regular", 21.5 * SS, TEXT_2)
    draw_text(draw, (left, 424 * SS), "bokeh & aberrations for After Effects.",
              "regular", 21.5 * SS, TEXT_2)

    hairline(draw, left, 556 * SS, 476 * SS, accent_w=96)
    draw_text(draw, (left, 512 * SS), "物理建模光学景深 · 焦外光斑 · 像差",
              "cjk_r", 16.5 * SS, TEXT_3)
    draw_text(draw, (left, 546 * SS), REPO_URL, "mono", 13.5 * SS, AMBER)

    # --- Right triptych: three real bokeh shapes, graded as one family ---
    trip_x = 604 * SS
    trip_w = W - trip_x - 64 * SS
    gap = 20 * SS
    card_w = (trip_w - gap * 2) // 3
    card_h = 476 * SS
    card_y = (H - card_h) // 2
    cap_h = 78 * SS
    img_h = card_h - cap_h

    heart_src = grade_plate(lib.offline("04_heart_foreground_background"),
                            black=46, white=170, gamma=0.86, chroma=0.10)
    hex_src = grade_plate(lib.offline("__hex__"), black=67, white=170, gamma=0.90, chroma=0.14)
    swirl_src = grade_plate(lib.offline("05_petzval_swirl"), black=67, white=162,
                            gamma=0.90, chroma=0.14)

    tiles = [
        ("HEX 6-BLADE", "blades=6 · rot=15°", hex_src, (166, 0, 320, 320), CYAN),
        ("HEART", "FG 180° flip", heart_src, (0, 62, 92, 253), MAGENTA),
        ("PETZVAL SWIRL", "swirl=1.4", swirl_src, (306, 0, 460, 320), AMBER),
    ]

    for i, (label, sub, src, crop_box, accent) in enumerate(tiles):
        x = trip_x + i * (card_w + gap)
        radius = 14 * SS
        canvas = drop_shadow(canvas, (x, card_y, card_w, card_h), radius,
                             blur=16 * SS, offset_y=8 * SS, alpha=170)
        draw = ImageDraw.Draw(canvas)
        draw.rounded_rectangle((x, card_y, x + card_w - 1, card_y + card_h - 1),
                               radius=radius, fill=PANEL, outline=BORDER_HI, width=SS)
        tile_img = crop_resize(src, crop_box, card_w - 2 * SS, img_h)
        tile_img = tint_gradient(tile_img, (70, 120, 150), (255, 190, 120), strength=0.18)
        tmask = rounded_mask(card_w - 2 * SS, img_h, radius - SS, corners=(True, True, False, False))
        canvas.paste(tile_img, (x + SS, card_y + SS), tmask)
        draw = ImageDraw.Draw(canvas)
        acc = tuple(int(PANEL[k] * 0.45 + accent[k] * 0.55) for k in range(3))
        draw.line((x + SS, card_y + img_h + SS, x + card_w - SS, card_y + img_h + SS),
                  fill=acc, width=SS)
        draw_text(draw, (x + 16 * SS, card_y + img_h + 34 * SS), label,
                  "semibold", 15.5 * SS, TEXT, tracking=0.6 * SS)
        draw_text(draw, (x + 16 * SS, card_y + img_h + 60 * SS), sub,
                  "mono", 11.5 * SS, accent)

    return canvas.convert("RGB").resize((width, height), Image.LANCZOS)


# ---------------------------------------------------------------------------
# 3. Gallery sheets — 1600px wide, consistent 3x2 grid
# ---------------------------------------------------------------------------
def _draw_magnifier(canvas: Image.Image, src: Image.Image, tile_box, mag_src_box,
                    accent, zoom_label: str = "1.8× EDGE"):
    """Overlay a lens-test-chart magnifier of the frame corner on a tile."""
    tx, ty, tw, th = tile_box
    sw, sh = src.size
    # Marker rectangle on the tile showing which region is magnified
    mx0 = tx + int(mag_src_box[0] / sw * tw)
    my0 = ty + int(mag_src_box[1] / sh * th)
    mx1 = tx + int(mag_src_box[2] / sw * tw)
    my1 = ty + int(mag_src_box[3] / sh * th)
    draw = ImageDraw.Draw(canvas)
    draw.rectangle((mx0, my0, mx1, my1), outline=accent + (220,), width=SS)

    # Magnified inset directly below the source marker (short vertical connector)
    iw, ih = 152 * SS, 108 * SS
    ix = mx0 + 10 * SS
    iy = ty + th - ih - 12 * SS
    inset = crop_resize(src, mag_src_box, iw, ih)
    canvas.paste(inset, (ix, iy))
    draw = ImageDraw.Draw(canvas)
    draw.rectangle((ix, iy, ix + iw - 1, iy + ih - 1), outline=accent + (235,), width=SS)
    # Elbow connector from the source marker down to the inset
    draw.line((mx0, my1, mx0, iy + ih // 2, ix, iy + ih // 2), fill=accent + (150,), width=SS)
    # Label chip on the inset
    lw = measure(draw, zoom_label, "mono_b", 10.0 * SS) + 14 * SS
    lh = 19 * SS
    lx, ly = ix + 6 * SS, iy + 6 * SS
    draw.rounded_rectangle((lx, ly, lx + lw, ly + lh), radius=4 * SS, fill=(6, 8, 12, 215))
    draw_text_mid(draw, lx + 7 * SS, ly + lh / 2.0, zoom_label, "mono_b", 10.0 * SS, accent)


def render_gallery(index_label: str, title: str, subtitle: str, cards: list,
                   logo: Image.Image, plugin_name: str, zh_name: str,
                   cols: int = 3, width: int = 1600) -> Image.Image:
    """Render a labeled comparison grid of real renders.

    Each card dict: {img, title, params, tag(optional), accent,
                     graded(bool), mag(optional (box, label))}
    """
    W = width * SS
    margin = 48 * SS
    gutter = 20 * SS
    header_h = 134 * SS
    footer_h = 64 * SS
    card_w = (W - margin * 2 - gutter * (cols - 1)) // cols
    img_h = int(round(card_w * 2 / 3.0))  # 3:2 matches the 480x320 optical-core renders
    cap_h = 80 * SS
    card_h = img_h + cap_h
    rows = math.ceil(len(cards) / cols)
    H = header_h + rows * card_h + (rows - 1) * gutter + footer_h

    canvas = dark_canvas(W, H, cx_ratio=0.22, cy_ratio=0.12)
    draw = ImageDraw.Draw(canvas)

    # --- Header ---
    mark_sz = 46 * SS
    mark = logo.resize((mark_sz, mark_sz), Image.LANCZOS)
    canvas.paste(mark, (margin, 36 * SS), mark)
    draw = ImageDraw.Draw(canvas)
    hx = margin + mark_sz + 18 * SS
    brand_w = draw_text(draw, (hx, 62 * SS), plugin_name, "bold", 22 * SS, AMBER,
                        tracking=-0.4 * SS)
    draw_text(draw, (hx + brand_w + 12 * SS, 62 * SS), "/  " + title,
              "semibold", 24 * SS, TEXT, tracking=-0.3 * SS)
    draw_text(draw, (hx, 94 * SS), subtitle, "regular", 16 * SS, TEXT_2)

    draw_text(draw, (W - margin, 56 * SS), index_label, "mono_b", 13 * SS, AMBER_DIM,
              tracking=1.6 * SS, anchor="rs")
    draw_text(draw, (W - margin, 80 * SS), f"{len(cards):02d} REAL RENDERS",
              "mono", 11.5 * SS, TEXT_3, tracking=1.4 * SS, anchor="rs")

    hairline(draw, margin, W - margin, header_h - 18 * SS, accent_w=124)

    # --- Cards ---
    for idx, card in enumerate(cards):
        r, c = divmod(idx, cols)
        x = margin + c * (card_w + gutter)
        y = header_h + r * (card_h + gutter)
        radius = 12 * SS
        accent = card["accent"]

        draw.rounded_rectangle((x, y, x + card_w - 1, y + card_h - 1), radius=radius,
                               fill=PANEL, outline=BORDER, width=SS)

        src = card["img"]
        if card.get("graded", True):
            src = grade_plate(src, black=64, white=182, gamma=0.96,
                              ramp=_GALLERY_RAMP, chroma=0.22)
        if card.get("lift"):
            src = lift_ae(src, gamma=card["lift"])
        if card.get("dim"):
            src = dim_plate(src, factor=card["dim"])
        if card.get("crop"):
            fitted = crop_resize(src, card["crop"], card_w - 2 * SS, img_h)
        else:
            fitted = cover_resize(src, card_w - 2 * SS, img_h)
        imask = rounded_mask(card_w - 2 * SS, img_h, radius - SS,
                             corners=(True, True, False, False))
        canvas.paste(fitted, (x + SS, y + SS), imask)

        if card.get("mag"):
            mag_box, mag_label = card["mag"]
            _draw_magnifier(canvas, src, (x + SS, y + SS, card_w - 2 * SS, img_h),
                            mag_box, accent, mag_label)

        draw = ImageDraw.Draw(canvas)
        acc_soft = tuple(int(PANEL[i] * 0.55 + accent[i] * 0.45) for i in range(3))
        draw.line((x + SS, y + img_h + SS, x + card_w - SS, y + img_h + SS),
                  fill=acc_soft, width=SS)

        cap_x = x + 18 * SS
        cap_y = y + img_h + 32 * SS
        title_text = card["title"]
        tag = card.get("tag")
        if tag:
            tag_left = draw_tag(draw, x + card_w - 18 * SS, cap_y - 7 * SS, tag, accent)
            max_title_w = tag_left - cap_x - 12 * SS
        else:
            max_title_w = card_w - 36 * SS
        t_size = 18.0 * SS
        while measure(draw, title_text, "semibold", t_size) > max_title_w and t_size > 13 * SS:
            t_size -= 0.5 * SS
        draw_text(draw, (cap_x, cap_y), title_text, "semibold", t_size, TEXT)
        draw_text(draw, (cap_x, cap_y + 28 * SS), card["params"], "mono", 12.2 * SS, AMBER)

    # --- Footer ---
    fy = H - footer_h + 16 * SS
    draw.line((margin, fy, W - margin, fy), fill=BORDER, width=SS)
    foot_left = (f"{plugin_name} {zh_name}  ·  Real optical-core & After Effects 2026 renders"
                 f"  ·  tonal grade only, bokeh geometry unmodified")
    draw_text(draw, (margin, fy + 28 * SS), foot_left, "regular", 12.5 * SS, TEXT_3)
    draw_text(draw, (W - margin, fy + 28 * SS), REPO_URL, "mono", 12 * SS, TEXT_3, anchor="rs")

    return canvas.convert("RGB").resize((W // SS, H // SS), Image.LANCZOS)


# ---------------------------------------------------------------------------
# 4. Adjustment Layer workflow — 1600x1170 PNG (Pillow) + matching SVG
# ---------------------------------------------------------------------------
ADJ_W, ADJ_H = 1600, 1170
ADJ_PANEL_Y, ADJ_PANEL_H = 200, 814
ADJ_STRIP_Y = 1068
ADJ_ROW_H, ADJ_ROW_GAP = 98, 14
ADJ_PARAMS = [
    ("Aperture 光圈", "Hex 6-Blade"),
    ("Petzval Swirl 旋焦", "1.40"),
    ("Chromatic Aberration 色散", "0.35"),
    ("Focus Distance 对焦距离", "2.40 m"),
    ("Bit Depth 位深", "32-bpc float"),
    ("Multi-Frame Rendering", "ON"),
]

ADJ_LAYERS = [
    ("1", "Adjustment Layer 1", "调整图层 · 作用于下方全部图层", "FX", AMBER, True, True),
    ("2", "FG_Subject.mov", "前景主体素材", "FOOTAGE", CYAN, False, True),
    ("3", "BG_CityLights.mov", "背景城市光斑素材", "FOOTAGE", CYAN, False, True),
    ("4", "BG_Particles.mov", "背景粒子素材", "FOOTAGE", CYAN, False, True),
    ("5", "Depth_Pass.exr", "Z 深度参考层（眼睛关闭）", "DEPTH GUIDE", MAGENTA, False, False),
]

ADJ_BENEFITS = [
    ("NO PRE-COMPOSE  ·  无需预合成", "Every footage layer stays editable  保留原始图层可编辑性", AMBER),
    ("ONE-CLICK A/B  ·  一键对比", "Toggle the layer eye to compare  开关小眼睛即可对比原片", CYAN),
    ("PER-LAYER TOO  ·  亦支持单图层", "Apply directly to any footage layer  也可直接作用于素材层", MAGENTA),
]


def _draw_eye(draw: ImageDraw.ImageDraw, cx: int, cy: int, on: bool, color):
    rx, ry = 9 * SS, 6 * SS
    if on:
        draw.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=color, width=SS)
        draw.ellipse((cx - 3 * SS, cy - 3 * SS, cx + 3 * SS, cy + 3 * SS), fill=color)
    else:
        draw.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=TEXT_3, width=SS)
        draw.line((cx - rx - 2 * SS, cy + ry + 2 * SS, cx + rx + 2 * SS, cy - ry - 2 * SS),
                  fill=TEXT_3, width=SS)


def _draw_layer_icon(draw: ImageDraw.ImageDraw, x: int, y: int, sz: int,
                     is_adj: bool, accent):
    draw.rounded_rectangle((x, y, x + sz, y + sz), radius=8 * SS,
                           fill=BG, outline=accent, width=SS)
    if is_adj:
        # AE adjustment-layer half-circle glyph
        cx, cy = x + sz // 2, y + int(sz * 0.60)
        r = int(sz * 0.26)
        draw.pieslice((cx - r, cy - r, cx + r, cy + r), start=180, end=360, fill=accent)
        draw.line((cx - r, cy, cx + r, cy), fill=accent, width=SS)
    else:
        pad = int(sz * 0.28)
        draw.rounded_rectangle((x + pad, y + pad, x + sz - pad, y + sz - pad),
                               radius=3 * SS, outline=accent, width=SS)


def compose_adjustment_png(lib: RenderLibrary, logo: Image.Image, plugin_name: str,
                           zh_name: str) -> Image.Image:
    W, H = ADJ_W * SS, ADJ_H * SS
    canvas = dark_canvas(W, H, cx_ratio=0.28, cy_ratio=0.16)
    draw = ImageDraw.Draw(canvas)

    margin = 48 * SS

    # --- Header ---
    mark_sz = 46 * SS
    mark = logo.resize((mark_sz, mark_sz), Image.LANCZOS)
    canvas.paste(mark, (margin, 38 * SS), mark)
    draw = ImageDraw.Draw(canvas)
    hx = margin + mark_sz + 18 * SS
    draw_text(draw, (hx, 62 * SS), "AFTER EFFECTS WORKFLOW  ·  调整图层工作流",
              "semibold", 13 * SS, CYAN, tracking=2.0 * SS)
    draw_text(draw, (hx, 106 * SS), f"Drop {plugin_name} on an Adjustment Layer",
              "bold", 36 * SS, TEXT, tracking=-0.8 * SS)
    draw_text(draw, (margin, 150 * SS),
              f"一层调整图层，为下方所有素材统一施加 {plugin_name} {zh_name} — 无需预合成，随时开关对比",
              "regular", 18.5 * SS, TEXT_2)
    draw_text(draw, (W - margin, 62 * SS), "LAYER STACK  →  UNIFIED OPTICAL DoF",
              "mono_b", 12 * SS, TEXT_3, tracking=1.4 * SS, anchor="rs")
    hairline(draw, margin, W - margin, 176 * SS, accent_w=148)

    # --- Geometry of the two panels ---
    panel_y = ADJ_PANEL_Y * SS
    panel_h = ADJ_PANEL_H * SS
    left_x, left_w = margin, 792 * SS
    right_w = 636 * SS
    right_x = W - margin - right_w

    # Left panel: AE-style timeline
    draw.rounded_rectangle((left_x, panel_y, left_x + left_w, panel_y + panel_h),
                           radius=14 * SS, fill=PANEL, outline=BORDER, width=SS)
    # Timeline column header strip
    hdr_h = 38 * SS
    draw.rounded_rectangle((left_x + SS, panel_y + SS, left_x + left_w - SS, panel_y + hdr_h),
                           radius=13 * SS, fill=PANEL_HI, corners=(True, True, False, False))
    draw.line((left_x + SS, panel_y + hdr_h, left_x + left_w - SS, panel_y + hdr_h),
              fill=BORDER, width=SS)
    draw_text_mid(draw, left_x + 26 * SS, panel_y + hdr_h / 2.0 + SS, "#",
                  "mono_b", 11.5 * SS, TEXT_3)
    draw_text_mid(draw, left_x + 62 * SS, panel_y + hdr_h / 2.0 + SS, "LAYER NAME  ·  图层名称",
                  "mono_b", 11.5 * SS, TEXT_3, tracking=1.2 * SS)
    draw_text_mid(draw, left_x + left_w - 26 * SS, panel_y + hdr_h / 2.0 + SS,
                  "EFFECT / ROLE", "mono_b", 11.5 * SS, TEXT_3, tracking=1.2 * SS,
                  align="right")

    stack_x = left_x + 20 * SS
    stack_w = left_w - 40 * SS
    row_h, row_gap = ADJ_ROW_H * SS, ADJ_ROW_GAP * SS
    stack_y = panel_y + hdr_h + 22 * SS

    row_tops = []
    for i, (num, name, zh, kind, accent, is_adj, eye_on) in enumerate(ADJ_LAYERS):
        y = stack_y + i * (row_h + row_gap)
        row_tops.append(y)
        fill = PANEL_HI if is_adj else (11, 15, 20)
        draw.rounded_rectangle((stack_x, y, stack_x + stack_w, y + row_h), radius=10 * SS,
                               fill=fill, outline=accent if is_adj else BORDER_HI,
                               width=2 * SS if is_adj else SS)
        if is_adj:
            # Amber active-layer bar on the leading edge
            draw.rounded_rectangle((stack_x + SS, y + 12 * SS, stack_x + 6 * SS, y + row_h - 12 * SS),
                                   radius=2 * SS, fill=AMBER)
        draw_text_mid(draw, stack_x + 26 * SS, y + row_h / 2.0, num, "mono_b", 14 * SS,
                      AMBER if is_adj else TEXT_3)
        _draw_eye(draw, stack_x + 58 * SS, y + row_h // 2, eye_on,
                  accent if eye_on else TEXT_3)
        _draw_layer_icon(draw, stack_x + 82 * SS, y + (row_h - 42 * SS) // 2, 42 * SS,
                         is_adj, accent)
        draw_text(draw, (stack_x + 142 * SS, y + 43 * SS), name, "semibold", 19.5 * SS,
                  TEXT if eye_on else TEXT_2)
        draw_text(draw, (stack_x + 142 * SS, y + 71 * SS), zh, "cjk_r", 14.5 * SS, TEXT_3)

        # Right-side role / effect badge
        badge = f"fx   {plugin_name} {zh_name}" if is_adj else kind
        b_kind = "semibold" if is_adj else "mono_b"
        b_size = 13.0 * SS
        bw = measure(draw, badge, b_kind, b_size) + 36 * SS
        bh = 36 * SS
        bx = stack_x + stack_w - 18 * SS - bw
        by = y + (row_h - bh) // 2
        b_bg = tuple(int(BG[k] * 0.68 + accent[k] * 0.32) for k in range(3))
        draw.rounded_rectangle((bx, by, bx + bw, by + bh), radius=7 * SS, fill=b_bg,
                               outline=accent, width=SS)
        draw_text_mid(draw, bx + 18 * SS, by + bh / 2.0, badge, b_kind, b_size,
                      AMBER_HI if is_adj else accent)

    # --- Effect Controls readout (balances the panel, mirrors AE's EC panel) ---
    ec_y = row_tops[-1] + row_h + 22 * SS
    ec_h = 148 * SS
    draw.rounded_rectangle((stack_x, ec_y, stack_x + stack_w, ec_y + ec_h), radius=10 * SS,
                           fill=(10, 14, 19), outline=BORDER, width=SS)
    draw_text(draw, (stack_x + 18 * SS, ec_y + 30 * SS), "EFFECT CONTROLS  ·  效果控件",
              "mono_b", 11.5 * SS, AMBER_DIM, tracking=1.3 * SS)
    draw_text(draw, (stack_x + stack_w - 18 * SS, ec_y + 30 * SS),
              f"{plugin_name} {zh_name}", "semibold", 12.5 * SS, TEXT_3, anchor="rs")
    draw.line((stack_x + 14 * SS, ec_y + 42 * SS, stack_x + stack_w - 14 * SS, ec_y + 42 * SS),
              fill=BORDER, width=SS)
    col_w = (stack_w - 36 * SS) // 2
    for i, (k, v) in enumerate(ADJ_PARAMS):
        pr, pc = divmod(i, 2)
        px0 = stack_x + 18 * SS + pc * col_w
        py0 = ec_y + (70 + pr * 32) * SS
        draw_text(draw, (px0, py0), k, "regular", 13.5 * SS, TEXT_3)
        draw_text(draw, (px0 + col_w - 22 * SS, py0), v, "mono_b", 13.0 * SS,
                  AMBER if v in ("ON", "32-bpc float") else TEXT, anchor="rs")

    foot_y = panel_y + panel_h - 20 * SS
    draw_text(draw, (stack_x, foot_y),
              "Timeline 时间轴  ·  top → bottom composite order  自上而下合成",
              "regular", 13.0 * SS, TEXT_3)

    # --- Scope bracket + arrow between panels ---
    br_top = row_tops[1] + 8 * SS
    br_bot = row_tops[-1] + row_h - 8 * SS
    br_x = left_x + left_w + 18 * SS
    mid_y = (br_top + br_bot) // 2
    draw.line((br_x - 10 * SS, br_top, br_x, br_top, br_x, br_bot, br_x - 10 * SS, br_bot),
              fill=AMBER, width=2 * SS)
    arr_x1 = right_x - 16 * SS
    draw.line((br_x, mid_y, arr_x1 - 10 * SS, mid_y), fill=AMBER, width=2 * SS)
    draw.polygon([(arr_x1 - 12 * SS, mid_y - 7 * SS), (arr_x1, mid_y),
                  (arr_x1 - 12 * SS, mid_y + 7 * SS)], fill=AMBER)
    # Small chip above the arrow
    chip = "SCOPE"
    cw = measure(draw, chip, "mono_b", 10.5 * SS, tracking=1.2 * SS) + 14 * SS
    cx0 = (br_x + arr_x1) // 2 - int(cw // 2)
    draw.rounded_rectangle((cx0, mid_y - 34 * SS, cx0 + cw, mid_y - 14 * SS), radius=4 * SS,
                           fill=BG, outline=AMBER_DIM, width=SS)
    draw_text_mid(draw, (br_x + arr_x1) / 2.0, mid_y - 24 * SS, chip, "mono_b",
                  10.5 * SS, AMBER, tracking=1.2 * SS, align="center")

    # --- Right panel: real AE host before -> after ---
    draw.rounded_rectangle((right_x, panel_y, right_x + right_w, panel_y + panel_h),
                           radius=14 * SS, fill=PANEL, outline=BORDER, width=SS)
    rx = right_x + 28 * SS
    img_w = right_w - 56 * SS          # 580 * SS
    img_h = int(round(img_w * 9 / 16))  # 326 * SS

    draw_text(draw, (rx, panel_y + 34 * SS), "1 · BEFORE  下方图层合成输入",
              "semibold", 15.5 * SS, TEXT_2)
    draw_text(draw, (rx + img_w, panel_y + 34 * SS), "AE 2026  ·  640×360",
              "mono", 11.5 * SS, TEXT_3, anchor="rs")
    img1_y = panel_y + 48 * SS
    before = cover_resize(lib.ae("ae_01_adj_identity"), img_w, img_h)
    canvas.paste(before, (rx, img1_y))
    draw = ImageDraw.Draw(canvas)
    draw.rectangle((rx, img1_y, rx + img_w - 1, img1_y + img_h - 1), outline=BORDER_HI, width=SS)

    # Transition chip + down arrow
    arr_top = img1_y + img_h + 12 * SS
    arr_bot = arr_top + 34 * SS
    ax = rx + img_w // 2
    draw.line((ax, arr_top, ax, arr_bot - 8 * SS), fill=AMBER, width=2 * SS)
    draw.polygon([(ax - 6 * SS, arr_bot - 10 * SS), (ax, arr_bot), (ax + 6 * SS, arr_bot - 10 * SS)],
                 fill=AMBER)
    fx_chip = f"{plugin_name}  ·  Hex 6-Blade + Petzval Swirl + CA"
    fw = measure(draw, fx_chip, "mono", 12.0 * SS) + 24 * SS
    draw.rounded_rectangle((ax + 16 * SS, arr_top + 5 * SS, ax + 16 * SS + fw, arr_top + 31 * SS),
                           radius=6 * SS, fill=PANEL_HI, outline=AMBER_DIM, width=SS)
    draw_text_mid(draw, ax + 28 * SS, arr_top + 18 * SS, fx_chip, "mono", 12.0 * SS, AMBER)

    sec2_y = arr_bot + 28 * SS
    draw_text(draw, (rx, sec2_y), f"2 · AFTER  {plugin_name} 光学成像输出",
              "semibold", 15.5 * SS, TEXT)
    draw_text(draw, (rx + img_w, sec2_y), "32-BPC FLOAT  ·  MFR",
              "mono", 11.5 * SS, AMBER_DIM, anchor="rs")
    img2_y = sec2_y + 14 * SS
    assert img2_y + img_h <= panel_y + panel_h - 12 * SS, (
        f"AFTER frame ({(img2_y + img_h) // SS}) overflows right panel "
        f"({(panel_y + panel_h) // SS})"
    )
    after = cover_resize(lift_ae(lib.ae("ae_02_adj_petzval_hex_swirl"), gamma=0.58), img_w, img_h)
    canvas.paste(after, (rx, img2_y))
    draw = ImageDraw.Draw(canvas)
    draw.rectangle((rx, img2_y, rx + img_w - 1, img2_y + img_h - 1), outline=AMBER_DIM, width=SS)

    # --- Bottom benefit strip ---
    strip_y = ADJ_STRIP_Y * SS
    assert strip_y - 22 * SS > panel_y + panel_h, "benefit strip overlaps panels"
    hairline(draw, margin, W - margin, strip_y - 22 * SS, accent_w=148)
    gap = 20 * SS
    bw = (W - margin * 2 - gap * 2) // 3
    for i, (head, body, accent) in enumerate(ADJ_BENEFITS):
        bx = margin + i * (bw + gap)
        draw.rounded_rectangle((bx, strip_y, bx + bw, strip_y + 78 * SS), radius=11 * SS,
                               fill=PANEL, outline=BORDER_HI, width=SS)
        draw.rounded_rectangle((bx + SS, strip_y + 14 * SS, bx + 5 * SS, strip_y + 64 * SS),
                               radius=2 * SS, fill=accent)
        draw_text(draw, (bx + 24 * SS, strip_y + 32 * SS), head, "semibold", 13.5 * SS, accent)
        draw_text(draw, (bx + 24 * SS, strip_y + 58 * SS), body, "regular", 14.0 * SS, TEXT_2)

    return canvas.convert("RGB").resize((ADJ_W, ADJ_H), Image.LANCZOS)


def _png_data_uri(img: Image.Image, w: int, h: int) -> str:
    buf = io.BytesIO()
    cover_resize(img, w, h).save(buf, format="PNG", optimize=True)
    return "data:image/png;base64," + base64.b64encode(buf.getvalue()).decode("ascii")


def build_adjustment_svg(lib: RenderLibrary, plugin_name: str, zh_name: str) -> str:
    """Self-contained vector twin of adjustment-layer-demo.png (same layout)."""
    def esc(s: str) -> str:
        return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

    def hx(c):
        return "#%02x%02x%02x" % c

    width, height = ADJ_W, ADJ_H
    margin = 48
    panel_y, panel_h = ADJ_PANEL_Y, ADJ_PANEL_H
    left_x, left_w = margin, 792
    right_w = 636
    right_x = width - margin - right_w
    img_w = right_w - 56
    img_h = round(img_w * 9 / 16)

    in_uri = _png_data_uri(lib.ae("ae_01_adj_identity"), img_w, img_h)
    out_uri = _png_data_uri(lift_ae(lib.ae("ae_02_adj_petzval_hex_swirl"), gamma=0.58), img_w, img_h)

    stack_x, stack_w = left_x + 20, left_w - 40
    hdr_h, row_h, row_gap = 38, ADJ_ROW_H, ADJ_ROW_GAP
    stack_y = panel_y + hdr_h + 22

    rows = []
    tops = []
    for i, (num, name, zh, kind, accent, is_adj, eye_on) in enumerate(ADJ_LAYERS):
        y = stack_y + i * (row_h + row_gap)
        tops.append(y)
        ac = hx(accent)
        fill = hx(PANEL_HI) if is_adj else "#0b0f14"
        stroke = ac if is_adj else hx(BORDER_HI)
        sw = 2 if is_adj else 1
        bar = (f'<rect x="{stack_x + 1}" y="{y + 12}" width="5" height="{row_h - 24}" rx="2" fill="{hx(AMBER)}"/>'
               if is_adj else "")
        ix, iy = stack_x + 82, y + (row_h - 42) // 2
        if is_adj:
            icon = (f'<path d="M {ix + 10} {iy + 25} A 11 11 0 0 1 {ix + 32} {iy + 25} Z" fill="{ac}"/>')
        else:
            icon = (f'<rect x="{ix + 12}" y="{iy + 12}" width="18" height="18" rx="3" '
                    f'fill="none" stroke="{ac}" stroke-width="1.6"/>')
        badge = esc(f"fx   {plugin_name} {zh_name}") if is_adj else kind
        bw = 268 if is_adj else 140
        bx, by = stack_x + stack_w - 18 - bw, y + (row_h - 36) // 2
        eye_col = ac if eye_on else hx(TEXT_3)
        badge_fill = hx(tuple(int(BG[k] * 0.68 + accent[k] * 0.32) for k in range(3)))
        eye_slash = ("" if eye_on else
                     f'<line x1="{stack_x + 47}" y1="{y + row_h // 2 + 8}" x2="{stack_x + 69}" y2="{y + row_h // 2 - 8}" stroke="{eye_col}" stroke-width="1.4"/>')
        rows.append(f'''
  <rect x="{stack_x}" y="{y}" width="{stack_w}" height="{row_h}" rx="10" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"/>
  {bar}
  <text x="{stack_x + 26}" y="{y + row_h // 2 + 5}" fill="{hx(AMBER) if is_adj else hx(TEXT_3)}" font-family="Menlo, monospace" font-size="14" font-weight="700" text-anchor="middle">{num}</text>
  <ellipse cx="{stack_x + 58}" cy="{y + row_h // 2}" rx="9" ry="6" fill="none" stroke="{eye_col}" stroke-width="1.3"/>{eye_slash}
  <rect x="{ix}" y="{iy}" width="42" height="42" rx="8" fill="{hx(BG)}" stroke="{ac}" stroke-width="1.2"/>
  {icon}
  <text x="{stack_x + 142}" y="{y + 43}" fill="{hx(TEXT) if eye_on else hx(TEXT_2)}" font-family="-apple-system, 'Helvetica Neue', 'PingFang SC', sans-serif" font-size="19.5" font-weight="600">{esc(name)}</text>
  <text x="{stack_x + 142}" y="{y + 71}" fill="{hx(TEXT_3)}" font-family="-apple-system, 'PingFang SC', 'Hiragino Sans GB', sans-serif" font-size="14.5">{esc(zh)}</text>
  <rect x="{bx}" y="{by}" width="{bw}" height="36" rx="7" fill="{badge_fill}" stroke="{ac}" stroke-width="1"/>
  <text x="{bx + bw / 2}" y="{by + 23}" fill="{hx(AMBER_HI) if is_adj else ac}" font-family="Menlo, 'PingFang SC', monospace" font-size="13" font-weight="600" text-anchor="middle">{badge}</text>''')

    # Effect Controls readout (mirrors the PNG twin)
    ec_y = tops[-1] + row_h + 22
    ec_h = 148
    col_w = (stack_w - 36) // 2
    ec_rows = []
    for i, (k, v) in enumerate(ADJ_PARAMS):
        pr, pc = divmod(i, 2)
        px0 = stack_x + 18 + pc * col_w
        py0 = ec_y + 70 + pr * 32
        vcol = hx(AMBER) if v in ("ON", "32-bpc float") else hx(TEXT)
        ec_rows.append(
            f'\n  <text x="{px0}" y="{py0}" fill="{hx(TEXT_3)}" '
            f'font-family="-apple-system, \'PingFang SC\', sans-serif" font-size="13.5">{esc(k)}</text>'
            f'\n  <text x="{px0 + col_w - 22}" y="{py0}" fill="{vcol}" '
            f'font-family="Menlo, monospace" font-size="13" font-weight="700" text-anchor="end">{esc(v)}</text>'
        )

    br_top, br_bot = tops[1] + 8, tops[-1] + row_h - 8
    br_x = left_x + left_w + 18
    mid_y = (br_top + br_bot) // 2
    arr_x1 = right_x - 16

    rx = right_x + 28
    img1_y = panel_y + 48
    arr_top = img1_y + img_h + 12
    arr_bot = arr_top + 34
    ax = rx + img_w // 2
    sec2_y = arr_bot + 28
    img2_y = sec2_y + 14

    strip_y = ADJ_STRIP_Y
    assert img2_y + img_h <= panel_y + panel_h - 12, "SVG AFTER frame overflows right panel"
    gap = 20
    bw3 = (width - margin * 2 - gap * 2) // 3
    cards_svg = []
    for i, (head, body, accent) in enumerate(ADJ_BENEFITS):
        bx = margin + i * (bw3 + gap)
        ac = hx(accent)
        cards_svg.append(f'''
  <rect x="{bx}" y="{strip_y}" width="{bw3}" height="78" rx="11" fill="{hx(PANEL)}" stroke="{hx(BORDER_HI)}" stroke-width="1"/>
  <rect x="{bx + 1}" y="{strip_y + 14}" width="4" height="50" rx="2" fill="{ac}"/>
  <text x="{bx + 24}" y="{strip_y + 32}" fill="{ac}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="13.5" font-weight="600">{esc(head)}</text>
  <text x="{bx + 24}" y="{strip_y + 58}" fill="{hx(TEXT_2)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="14">{esc(body)}</text>''')

    return f'''<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink"
     width="{width}" height="{height}" viewBox="0 0 {width} {height}" role="img">
  <title>{esc(plugin_name)} {esc(zh_name)} — Adjustment Layer Workflow / 调整图层工作流</title>
  <defs>
    <radialGradient id="bgLift" cx="28%" cy="16%" r="80%">
      <stop offset="0%" stop-color="{hx(BG_LIFT)}"/>
      <stop offset="100%" stop-color="{hx(BG)}"/>
    </radialGradient>
  </defs>
  <rect width="{width}" height="{height}" fill="url(#bgLift)"/>

  <text x="{margin + 64}" y="62" fill="{hx(CYAN)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="13" font-weight="600" letter-spacing="2">AFTER EFFECTS WORKFLOW  ·  调整图层工作流</text>
  <text x="{margin + 64}" y="106" fill="{hx(TEXT)}" font-family="-apple-system, 'Helvetica Neue', sans-serif" font-size="36" font-weight="700">Drop {esc(plugin_name)} on an Adjustment Layer</text>
  <text x="{margin}" y="150" fill="{hx(TEXT_2)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="18.5">一层调整图层，为下方所有素材统一施加 {esc(plugin_name)} {esc(zh_name)} — 无需预合成，随时开关对比</text>
  <line x1="{margin}" y1="176" x2="{width - margin}" y2="176" stroke="{hx(BORDER)}" stroke-width="1"/>
  <line x1="{margin}" y1="176" x2="{margin + 148}" y2="176" stroke="{hx(AMBER_DIM)}" stroke-width="2"/>

  <rect x="{left_x}" y="{panel_y}" width="{left_w}" height="{panel_h}" rx="14" fill="{hx(PANEL)}" stroke="{hx(BORDER)}" stroke-width="1"/>
  <rect x="{left_x + 1}" y="{panel_y + 1}" width="{left_w - 2}" height="{hdr_h - 1}" rx="13" fill="{hx(PANEL_HI)}"/>
  <line x1="{left_x + 1}" y1="{panel_y + hdr_h}" x2="{left_x + left_w - 1}" y2="{panel_y + hdr_h}" stroke="{hx(BORDER)}" stroke-width="1"/>
  <text x="{left_x + 26}" y="{panel_y + 24}" fill="{hx(TEXT_3)}" font-family="Menlo, monospace" font-size="11.5" font-weight="700">#</text>
  <text x="{left_x + 62}" y="{panel_y + 24}" fill="{hx(TEXT_3)}" font-family="Menlo, 'PingFang SC', monospace" font-size="11.5" font-weight="700" letter-spacing="1.2">LAYER NAME  ·  图层名称</text>
  <text x="{left_x + left_w - 26}" y="{panel_y + 24}" fill="{hx(TEXT_3)}" font-family="Menlo, monospace" font-size="11.5" font-weight="700" letter-spacing="1.2" text-anchor="end">EFFECT / ROLE</text>
{"".join(rows)}
  <rect x="{stack_x}" y="{ec_y}" width="{stack_w}" height="{ec_h}" rx="10" fill="#0a0e13" stroke="{hx(BORDER)}" stroke-width="1"/>
  <text x="{stack_x + 18}" y="{ec_y + 30}" fill="{hx(AMBER_DIM)}" font-family="Menlo, 'PingFang SC', monospace" font-size="11.5" font-weight="700" letter-spacing="1.3">EFFECT CONTROLS  ·  效果控件</text>
  <text x="{stack_x + stack_w - 18}" y="{ec_y + 30}" fill="{hx(TEXT_3)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="12.5" font-weight="600" text-anchor="end">{esc(plugin_name)} {esc(zh_name)}</text>
  <line x1="{stack_x + 14}" y1="{ec_y + 42}" x2="{stack_x + stack_w - 14}" y2="{ec_y + 42}" stroke="{hx(BORDER)}" stroke-width="1"/>{"".join(ec_rows)}
  <text x="{stack_x}" y="{panel_y + panel_h - 20}" fill="{hx(TEXT_3)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="13">Timeline 时间轴  ·  top → bottom composite order  自上而下合成</text>

  <path d="M {br_x - 10} {br_top} L {br_x} {br_top} L {br_x} {br_bot} L {br_x - 10} {br_bot}" fill="none" stroke="{hx(AMBER)}" stroke-width="2"/>
  <line x1="{br_x}" y1="{mid_y}" x2="{arr_x1 - 10}" y2="{mid_y}" stroke="{hx(AMBER)}" stroke-width="2"/>
  <polygon points="{arr_x1 - 12},{mid_y - 7} {arr_x1},{mid_y} {arr_x1 - 12},{mid_y + 7}" fill="{hx(AMBER)}"/>

  <rect x="{right_x}" y="{panel_y}" width="{right_w}" height="{panel_h}" rx="14" fill="{hx(PANEL)}" stroke="{hx(BORDER)}" stroke-width="1"/>
  <text x="{rx}" y="{panel_y + 34}" fill="{hx(TEXT_2)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="15.5" font-weight="600">1 · BEFORE  下方图层合成输入</text>
  <text x="{rx + img_w}" y="{panel_y + 34}" fill="{hx(TEXT_3)}" font-family="Menlo, monospace" font-size="11.5" text-anchor="end">AE 2026  ·  640×360</text>
  <image x="{rx}" y="{img1_y}" width="{img_w}" height="{img_h}" xlink:href="{in_uri}"/>
  <rect x="{rx}" y="{img1_y}" width="{img_w}" height="{img_h}" fill="none" stroke="{hx(BORDER_HI)}" stroke-width="1"/>

  <line x1="{ax}" y1="{arr_top}" x2="{ax}" y2="{arr_bot - 8}" stroke="{hx(AMBER)}" stroke-width="2"/>
  <polygon points="{ax - 6},{arr_bot - 10} {ax},{arr_bot} {ax + 6},{arr_bot - 10}" fill="{hx(AMBER)}"/>
  <text x="{ax + 18}" y="{arr_top + 23}" fill="{hx(AMBER)}" font-family="Menlo, monospace" font-size="12">{esc(plugin_name)}  ·  Hex 6-Blade + Petzval Swirl + CA</text>

  <text x="{rx}" y="{sec2_y}" fill="{hx(TEXT)}" font-family="-apple-system, 'PingFang SC', sans-serif" font-size="15.5" font-weight="600">2 · AFTER  {esc(plugin_name)} 光学成像输出</text>
  <text x="{rx + img_w}" y="{sec2_y}" fill="{hx(AMBER_DIM)}" font-family="Menlo, monospace" font-size="11.5" text-anchor="end">32-BPC FLOAT  ·  MFR</text>
  <image x="{rx}" y="{img2_y}" width="{img_w}" height="{img_h}" xlink:href="{out_uri}"/>
  <rect x="{rx}" y="{img2_y}" width="{img_w}" height="{img_h}" fill="none" stroke="{hx(AMBER_DIM)}" stroke-width="1"/>

  <line x1="{margin}" y1="{strip_y - 22}" x2="{width - margin}" y2="{strip_y - 22}" stroke="{hx(BORDER)}" stroke-width="1"/>
  <line x1="{margin}" y1="{strip_y - 22}" x2="{margin + 148}" y2="{strip_y - 22}" stroke="{hx(AMBER_DIM)}" stroke-width="2"/>
{"".join(cards_svg)}
</svg>
'''


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------
def main() -> int:
    ap = argparse.ArgumentParser(description="Regenerate CineIris docs/images visual assets from real renders")
    ap.add_argument("--name", default="CineIris", help="Plugin display name (default: CineIris)")
    ap.add_argument("--zh-name", default="电影光学景深", help="Chinese plugin name (default: 电影光学景深)")
    ap.add_argument("--out-dir", type=Path, default=REPO_ROOT / "docs" / "images")
    ap.add_argument("--renders-dir", type=Path, default=REPO_ROOT / "work" / "renders")
    ap.add_argument("--ae-dir", type=Path, default=REPO_ROOT / "work" / "ae_host")
    ap.add_argument("--hires-dir", type=Path, default=None,
                    help="Optional directory of higher-resolution renders")
    ap.add_argument("--logo-svg", type=Path, default=REPO_ROOT / "docs" / "images" / "logo.svg",
                    help="Where the generated vector logo mark is written")
    ap.add_argument("--only", default="",
                    help="Comma-separated subset: logo,hero,social,galleries,adjustment")
    args = ap.parse_args()

    targets = {t.strip() for t in args.only.split(",") if t.strip()} or {
        "logo", "hero", "social", "galleries", "adjustment"
    }

    out_dir: Path = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    lib = RenderLibrary(args.renders_dir, args.ae_dir, args.hires_dir)

    written = []
    with tempfile.TemporaryDirectory(prefix="make_visuals_") as td:
        tmp = Path(td)
        svg_text = build_logo_svg(args.name)
        if "logo" in targets:
            args.logo_svg.parent.mkdir(parents=True, exist_ok=True)
            args.logo_svg.write_text(svg_text, encoding="utf-8")
            written.append((args.logo_svg, (512, 512)))
        logo = load_logo(svg_text, tmp, px=1024)

        if "hero" in targets:
            hero = compose_hero(lib, logo, args.name, args.zh_name)
            p = out_dir / "hero-banner.png"
            hero.save(p, optimize=True)
            written.append((p, hero.size))

        if "social" in targets:
            social = compose_social(lib, logo, args.name, args.zh_name)
            assert social.size == (1280, 640), f"social-preview must be 1280x640, got {social.size}"
            p = out_dir / "social-preview.png"
            social.save(p, optimize=True)
            written.append((p, social.size))

        if "galleries" in targets:
            swirl_clean = lib.offline("05_petzval_swirl")
            hex_img = lib.offline("__hex__")
            shape_crop = (105, 45, 345, 205)  # identical 2.0x window for apples-to-apples shapes
            g1 = render_gallery(
                "01 / 03", "Bokeh Shapes & Aperture Control",
                "From the source point-light grid to round, 6-blade polygon and custom heart apertures",
                [
                    dict(img=lib.offline("01_identity"), title="Source Point-Light Grid",
                         tag="REFERENCE", params="radius=0 · unblurred test scene",
                         accent=TEXT_3, graded=False, dim=0.64),
                    dict(img=lib.offline("02_round_bokeh"), title="Round Bokeh", tag="2.0× CROP",
                         params="aperture=round · radius=20 px", accent=AMBER,
                         crop=shape_crop),
                    dict(img=hex_img, title="Hex 6-Blade", tag="2.0× CROP",
                         params="blades=6 · rotation=15° · soft=0.015", accent=CYAN,
                         crop=shape_crop),
                    dict(img=lib.offline("04_heart_foreground_background"),
                         title="Heart · FG 180° Flip", tag="2.0× CROP",
                         params="aperture=heart · spread FG+BG · gain=2.4", accent=MAGENTA,
                         crop=(0, 15, 240, 175)),
                    dict(img=lib.ae("ae_07_layer_heart_near_breathing"),
                         title="Heart Bokeh in AE", tag="AE HOST",
                         params="AE 2026 · regular layer · near focus", accent=MAGENTA,
                         graded=False, lift=0.62),
                    dict(img=lib.offline("12_aperture_preview"), title="Aperture Iris Preview",
                         tag="DIAGNOSTIC", params="display=aperture · blades=6 · round=0.15",
                         accent=AMBER, graded=False),
                ],
                logo=logo, plugin_name=args.name, zh_name=args.zh_name,
            )
            p = out_dir / "gallery-bokeh-shapes.png"
            g1.save(p, optimize=True)
            written.append((p, g1.size))

            edge_box = (0, 0, 104, 74)
            g2 = render_gallery(
                "02 / 03", "Petzval Swirl, Coma & Astigmatism",
                "Field-dependent optical aberrations — each edge frame carries a 2.1× corner magnifier",
                [
                    dict(img=swirl_clean, title="Petzval Swirl",
                         params="swirl=1.4 · catEye=0.55 · rim=0.85", accent=AMBER,
                         mag=(edge_box, "2.1× EDGE")),
                    dict(img=lib.offline("06_coma_positive"), title="Coma +",
                         params="coma=+32 px · outward flare", accent=CYAN,
                         mag=(edge_box, "2.1× EDGE")),
                    dict(img=lib.offline("07_coma_negative"), title="Coma −",
                         params="coma=-32 px · inward flare", accent=CYAN,
                         mag=(edge_box, "2.1× EDGE")),
                    dict(img=lib.offline("08_astigmatism"), title="Astigmatism",
                         params="astigmatism=30 px · sagittal / tangential", accent=MAGENTA,
                         mag=(edge_box, "2.1× EDGE")),
                    dict(img=lib.ae("ae_02_adj_petzval_hex_swirl"), title="Petzval + Hex + Swirl",
                         tag="AE HOST", params="AE 2026 · adjustment layer · 32-bpc",
                         accent=AMBER, graded=False, lift=0.58),
                    dict(img=lib.offline("11_coc_debug"), title="Circle of Confusion View",
                         tag="DIAGNOSTIC", params="display=CoC · near / focus / far",
                         accent=CYAN, graded=False, dim=0.80),
                ],
                logo=logo, plugin_name=args.name, zh_name=args.zh_name,
            )
            p = out_dir / "gallery-swirl-aberration.png"
            g2.save(p, optimize=True)
            written.append((p, g2.size))

            g3 = render_gallery(
                "03 / 03", "Focus Breathing & Anamorphic Bokeh",
                "Rack-focus field-of-view breathing and 2.0x oval squeeze — offline core and live AE host",
                [
                    dict(img=lib.offline("10_breathing_near_vs_far"), title="Focus Breathing · Near / Far",
                         params="breathing=0.35 · focus 0.85 m ↔ 8.0 m", accent=CYAN,
                         graded=False, dim=0.56),
                    dict(img=lib.offline("09_anamorphic"), title="2:1 Anamorphic Oval",
                         params="preset=Anamorphic 40 · squeeze=2.0x", accent=AMBER),
                    dict(img=lib.offline("09_anamorphic"), title="Oval CoC Detail", tag="2.2× CROP",
                         params="vertical oval CoC · highlightGain=2.2", accent=AMBER,
                         crop=(150, 40, 368, 185)),
                    dict(img=lib.ae("ae_06_layer_heart_far"), title="AE Rack Focus · Far",
                         tag="AE HOST", params="AE 2026 · heart · focus=far", accent=MAGENTA,
                         graded=False, lift=0.62),
                    dict(img=lib.ae("ae_07_layer_heart_near_breathing"), title="AE Near + Breathing",
                         tag="AE HOST", params="AE 2026 · heart · near + breath 0.35", accent=AMBER,
                         graded=False, lift=0.62),
                    dict(img=lib.ae("ae_07_layer_heart_near_breathing"),
                         title="AE Near-Focus Bokeh Detail", tag="2.1× AE",
                         params="AE 2026 · heart CoC enlarged by near focus", accent=MAGENTA,
                         graded=False, lift=0.46, crop=(314, 24, 614, 224)),
                ],
                logo=logo, plugin_name=args.name, zh_name=args.zh_name,
            )
            p = out_dir / "gallery-breathing-anamorphic.png"
            g3.save(p, optimize=True)
            written.append((p, g3.size))

        if "adjustment" in targets:
            adj = compose_adjustment_png(lib, logo, args.name, args.zh_name)
            p = out_dir / "adjustment-layer-demo.png"
            adj.save(p, optimize=True)
            written.append((p, adj.size))

            svg_out = out_dir / "adjustment-layer-demo.svg"
            svg_out.write_text(build_adjustment_svg(lib, args.name, args.zh_name), encoding="utf-8")
            written.append((svg_out, (ADJ_W, ADJ_H)))

    print(f"=== Visual assets regenerated for {args.name} / {args.zh_name} -> {out_dir} ===")
    total = 0
    for path, (w, h) in written:
        size_b = path.stat().st_size
        total += size_b
        print(f"  [OK] {path.name:36s} {w:4d}x{h:<4d}  {size_b / 1024.0:8.1f} KB")
    print(f"  Total written: {total / 1024.0:.1f} KB")
    print("  Fonts: " + ", ".join(f"{k}={v}" for k, v in sorted(_ACTIVE_FONTS.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
