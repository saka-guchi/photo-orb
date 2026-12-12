#!/usr/bin/env python3
"""
Generate high-resolution 466x466 antique pocket watch assets for brookesia_app_watch:
  - watch_dial_front.jpg       (466x466 Baseline JPEG: OMEGA Chronotachymetre Kirby Beard & Co. Ltd.)
  - watch_movement_back.jpg    (466x466 Baseline JPEG: Cal.19''' engraved brass bridges & rubies)
  - watch_sprites.c            (LVGL 9 ARGB8888 rotating hands & mechanical movement sprites)
  - watch_assets_layout.h      (Shared C/C++ layout & pivot constants)
  - icon_watch_112_112.c       (112x112 ARGB8888 circular launcher icon)
"""

import argparse
import math
import os
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = (
    REPO_ROOT
    / "examples"
    / "esp-idf"
    / "03_esp-brookesia"
    / "components"
    / "brookesia_app_watch"
    / "assets"
)

SIZE = 466
CX = 233
CY = 233
SS = 4  # 4x supersampling (1864x1864 -> 466x466 Lanczos)

# Layout coordinates (in 466x466 display pixels)
SUBDIAL_CX, SUBDIAL_CY, SUBDIAL_R = 233, 128, 36
BALANCE_CX, BALANCE_CY = 233, 332
ESCAPE_CX, ESCAPE_CY = 148, 296
FOURTH_CX, FOURTH_CY = 136, 218
CHRONO_CX, CHRONO_CY = 233, 224
COLWHEEL_CX, COLWHEEL_CY = 233, 116
COLWHEEL_HIT_R = 56
LEVER_PIVOT_X, LEVER_PIVOT_Y = 304, 152


def load_font(candidates, px_size):
    win_fonts = Path("C:/Windows/Fonts")
    for name in candidates:
        p = win_fonts / name
        if p.exists():
            return ImageFont.truetype(str(p), int(round(px_size)))
    return ImageFont.load_default()


def font_serif_reg(px):
    return load_font(["georgia.ttf", "times.ttf", "palatino.ttf", "DejaVuSerif.ttf"], px)


def font_serif_bold(px):
    return load_font(["georgiab.ttf", "timesbd.ttf", "DejaVuSerif-Bold.ttf"], px)


def font_serif_italic(px):
    return load_font(["georgiai.ttf", "timesi.ttf", "DejaVuSerif-Italic.ttf"], px)


def font_serif_bold_italic(px):
    return load_font(["georgiaz.ttf", "timesbi.ttf", "DejaVuSerif-BoldItalic.ttf"], px)


def polar(cx, cy, r, deg_cw_from_12):
    rad = math.radians(deg_cw_from_12 - 90.0)
    return cx + r * math.cos(rad), cy + r * math.sin(rad)


def draw_rotated_text(base_img, text, font, fill, x, y, angle_deg_cw):
    """Draw anti-aliased text centered at (x, y) rotated clockwise by angle_deg_cw."""
    bbox = font.getbbox(text)
    tw = max(1, bbox[2] - bbox[0])
    th = max(1, bbox[3] - bbox[1])
    pad = max(tw, th) // 2 + 12
    tmp = Image.new("RGBA", (tw + pad * 2, th + pad * 2), (0, 0, 0, 0))
    td = ImageDraw.Draw(tmp)
    td.text((pad - bbox[0], pad - bbox[1]), text, font=font, fill=fill)
    rot = tmp.rotate(-angle_deg_cw, resample=Image.BICUBIC, expand=True)
    rw, rh = rot.size
    base_img.alpha_composite(rot, (int(round(x - rw / 2)), int(round(y - rh / 2))))


def draw_centered_text(draw, text, font, fill, x, y):
    bbox = font.getbbox(text)
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    draw.text((x - tw / 2 - bbox[0], y - th / 2 - bbox[1]), text, font=font, fill=fill)


def draw_omega_symbol(draw, cx, cy, r, fill, width):
    """Draw a crisp classical Omega symbol using arcs and serif feet."""
    bbox = [cx - r, cy - r, cx + r, cy + r]
    # Open horseshoe from 125 deg to 415 deg (PIL angles: 0=3 o'clock, clockwise)
    draw.arc(bbox, start=128, end=412, fill=fill, width=width)
    # Two horizontal feet at the bottom
    foot_y = cy + r * 0.86
    inner_x = r * 0.42
    outer_x = r * 1.02
    draw.line([(cx - outer_x, foot_y), (cx - inner_x, foot_y)], fill=fill, width=width)
    draw.line([(cx + inner_x, foot_y), (cx + outer_x, foot_y)], fill=fill, width=width)
    # Small vertical serif ticks on outer ends
    draw.line([(cx - outer_x, foot_y - width * 1.2), (cx - outer_x, foot_y + width * 0.4)], fill=fill, width=max(1, width // 2))
    draw.line([(cx + outer_x, foot_y - width * 1.2), (cx + outer_x, foot_y + width * 0.4)], fill=fill, width=max(1, width // 2))


def render_front_dial():
    W = SIZE * SS
    cx = CX * SS
    cy = CY * SS

    # Off-white enamel base (#F8F6F0) with subtle warm radial vignette & enamel sheen
    yy, xx = np.mgrid[0:W, 0:W].astype(np.float32)
    dx = (xx - cx) / (233.0 * SS)
    dy = (yy - cy) / (233.0 * SS)
    r_norm = np.sqrt(dx * dx + dy * dy)

    # Subtle dome shading (slightly brighter upper-left, gently darker near bezel rim)
    highlight = np.clip(1.0 - np.hypot(dx + 0.28, dy + 0.30) * 0.65, 0.0, 1.0)
    edge_shade = np.clip((r_norm - 0.90) / 0.12, 0.0, 1.0) ** 1.6

    r_ch = 248.0 + highlight * 5.0 - edge_shade * 26.0
    g_ch = 246.0 + highlight * 5.0 - edge_shade * 27.0
    b_ch = 240.0 + highlight * 4.0 - edge_shade * 28.0

    rgb = np.stack([
        np.clip(r_ch, 0, 255),
        np.clip(g_ch, 0, 255),
        np.clip(b_ch, 0, 255),
        np.full_like(r_ch, 255.0),
    ], axis=-1).astype(np.uint8)

    # Clip outside circular display to pure black
    outside = r_norm > 1.002
    rgb[outside] = [0, 0, 0, 255]

    img = Image.fromarray(rgb, mode="RGBA")
    d = ImageDraw.Draw(img)

    # Delicate dark gold/bronze inner bezel line at R=231.5
    d.ellipse(
        [cx - 231.5 * SS, cy - 231.5 * SS, cx + 231.5 * SS, cy + 231.5 * SS],
        outline=(54, 48, 38, 255),
        width=int(2.2 * SS),
    )

    # 1. Outer 5-ring concentric tachymeter (R = 228 .. 188, ~8px per ring)
    ring_sep_radii = [228, 220, 212, 204, 196, 188]
    for rr in ring_sep_radii:
        R = rr * SS
        d.ellipse([cx - R, cy - R, cx + R, cy + R], outline=(165, 158, 145, 220), width=max(1, int(0.8 * SS)))

    tachy_rings = [
        # (center_r, color_rgba, sec_offset, values)
        (224.0, (26, 26, 26, 255),   0.0, [60, 65, 70, 75, 80, 85, 90, 95, 100, 110, 120, 130, 140, 150, 160, 170, 180]),
        (216.0, (178, 34, 34, 255), 60.0, [30, 32, 34, 36, 38, 40, 42, 45, 48, 50, 52, 55, 58]),
        (208.0, (30, 77, 140, 255), 120.0, [20, 21, 22, 23, 24, 25, 26, 27, 28, 29]),
        (200.0, (46, 111, 64, 255), 180.0, [15, 15.5, 16, 16.5, 17, 17.5, 18, 18.5, 19, 19.5]),
        (192.0, (156, 107, 48, 255), 240.0, [10.5, 11, 11.5, 12, 12.5, 13, 13.5, 14, 14.5]),
    ]
    f_tachy = font_serif_bold(6.2 * SS)
    for r_mid, col, sec_off, vals in tachy_rings:
        r_outer_t = (r_mid + 3.6) * SS
        r_tick_in = (r_mid + 2.0) * SS
        for v in vals:
            sec = 3600.0 / float(v) - sec_off
            if sec < 0.0 or sec > 60.001:
                continue
            deg = (sec % 60.0) * 6.0
            # Small radial tick mark on outer edge of ring
            p1 = polar(cx, cy, r_outer_t, deg)
            p2 = polar(cx, cy, r_tick_in, deg)
            d.line([p1, p2], fill=col, width=max(1, int(0.85 * SS)))
            # Label text aligned tangentially
            tx, ty = polar(cx, cy, (r_mid - 0.3) * SS, deg)
            label = str(int(v)) if float(v).is_integer() else f"{v:.1f}"
            rot = deg if (deg <= 90 or deg >= 270) else (deg + 180.0)
            draw_rotated_text(img, label, f_tachy, col, tx, ty, rot)

    # 2. Railway minute track (R = 182 .. 174)
    for rr, lw in [(182.0, 1.3), (174.0, 1.3)]:
        R = rr * SS
        d.ellipse([cx - R, cy - R, cx + R, cy + R], outline=(26, 26, 26, 255), width=max(1, int(lw * SS)))

    # 300 fine 1/5-second ticks and 60 minute ticks
    for i in range(300):
        deg = i * 1.2
        is_min = (i % 5 == 0)
        is_5min = (i % 25 == 0)
        r1 = 182.0 * SS
        r2 = (174.0 if is_min else 177.2) * SS
        w = int((2.1 if is_5min else (1.15 if is_min else 0.55)) * SS)
        d.line([polar(cx, cy, r1, deg), polar(cx, cy, r2, deg)], fill=(24, 24, 24, 255), width=max(1, w))

    # 5-minute small numerals (5, 10, 15, 20, 25, 35, 40, 45, 50, 55)
    f_5min = font_serif_reg(7.2 * SS)
    for m in [5, 10, 15, 20, 25, 35, 40, 45, 50, 55]:
        deg = m * 6.0
        tx, ty = polar(cx, cy, 166.5 * SS, deg)
        draw_centered_text(d, str(m), f_5min, (28, 28, 28, 255), tx, ty)

    # 3. Breguet italic serif hour numerals 1..11 at R = 150 (12 omitted for subdial)
    f_breguet = font_serif_bold_italic(22.5 * SS)
    for h in range(1, 12):
        deg = h * 30.0
        # Slight optical radius adjustment so 10/11 & 1/2 sit gracefully around subdial
        r_num = 148.0 if h not in (1, 11) else 150.0
        tx, ty = polar(cx, cy, r_num * SS, deg)
        draw_centered_text(d, str(h), f_breguet, (20, 20, 20, 255), tx, ty)

    # 4. 12 o'clock 15-minute sub-dial at (233, 128), R = 36
    scx, scy, sr = SUBDIAL_CX * SS, SUBDIAL_CY * SS, SUBDIAL_R * SS
    # Subtle sunken dish shadow
    d.ellipse([scx - sr - 1 * SS, scy - sr - 1 * SS, scx + sr + 1 * SS, scy + sr + 1 * SS],
              fill=(242, 239, 231, 255), outline=(145, 138, 126, 255), width=int(1.2 * SS))
    # Subtle concentric guilloche rings inside subdial
    for frac in (0.82, 0.65, 0.45):
        rr = sr * frac
        d.ellipse([scx - rr, scy - rr, scx + rr, scy + rr], outline=(224, 220, 210, 255), width=max(1, int(0.6 * SS)))

    # Color-coded 0..5 min sectors (each minute = 24 deg, matching 5 tachymeter rings)
    sector_colors = [
        (0, (26, 26, 26, 210)),     # 0-1 Black
        (1, (178, 34, 34, 215)),    # 1-2 Red
        (2, (30, 77, 140, 215)),    # 2-3 Blue
        (3, (46, 111, 64, 215)),    # 3-4 Green
        (4, (156, 107, 48, 215)),   # 4-5 Ochre
    ]
    arc_r_out = sr * 0.94
    arc_w = int(sr * 0.22)
    for idx, scol in sector_colors:
        a0 = -90 + idx * 24
        a1 = a0 + 24
        d.arc([scx - arc_r_out, scy - arc_r_out, scx + arc_r_out, scy + arc_r_out],
              start=a0, end=a1, fill=scol, width=arc_w)

    # Subdial outer border & 15 minute ticks
    d.ellipse([scx - sr, scy - sr, scx + sr, scy + sr], outline=(35, 35, 35, 255), width=max(1, int(1.0 * SS)))
    for m in range(15):
        deg = m * 24.0
        is_maj = (m % 3 == 0)
        p1 = polar(scx, scy, sr * 0.96, deg)
        p2 = polar(scx, scy, sr * (0.70 if is_maj else 0.78), deg)
        d.line([p1, p2], fill=(24, 24, 24, 255), width=max(1, int((1.4 if is_maj else 0.85) * SS)))

    f_sub = font_serif_bold(7.2 * SS)
    for m in (3, 6, 9, 12, 15):
        deg = (m % 15) * 24.0
        tx, ty = polar(scx, scy, sr * 0.52, deg)
        draw_centered_text(d, str(m), f_sub, (24, 24, 24, 255), tx, ty)

    # 5. 6 o'clock signature block (y = 298 .. 354)
    ink = (22, 22, 22, 255)
    draw_omega_symbol(d, cx, 300 * SS, 7.5 * SS, ink, max(1, int(1.7 * SS)))
    draw_centered_text(d, "OMEGA", font_serif_bold(12.0 * SS), ink, cx, 316 * SS)
    draw_centered_text(d, "KIRBY BEARD & Co LD.", font_serif_reg(8.4 * SS), ink, cx, 329 * SS)
    draw_centered_text(d, "CADRAN", font_serif_reg(7.4 * SS), ink, cx, 340 * SS)
    draw_centered_text(d, "BREVETÉ S.G.D.G.", font_serif_reg(7.6 * SS), ink, cx, 350 * SS)

    # Tiny center pin shadow dot
    d.ellipse([cx - 3 * SS, cy - 3 * SS, cx + 3 * SS, cy + 3 * SS], fill=(80, 80, 80, 255))

    out = img.convert("RGB").resize((SIZE, SIZE), Image.LANCZOS)
    return out


def draw_ruby_jewel(d, x, y, r, ss=SS):
    """Draw a gold chaton + pigeon-blood ruby jewel (#C81D4E) with specular glint."""
    rc = r * 1.38
    d.ellipse([x - rc, y - rc, x + rc, y + rc], fill=(214, 179, 102, 255), outline=(105, 78, 32, 255), width=max(1, int(0.8 * ss)))
    d.ellipse([x - r, y - r, x + r, y + r], fill=(200, 29, 78, 255), outline=(120, 12, 42, 255), width=max(1, int(0.7 * ss)))
    # Inner lighter ruby core
    ri = r * 0.62
    d.ellipse([x - ri * 0.85, y - ri * 0.85, x + ri * 1.05, y + ri * 1.05], fill=(235, 62, 112, 255))
    # Specular highlight
    rh = max(1.0, r * 0.28)
    d.ellipse([x - r * 0.48 - rh, y - r * 0.48 - rh, x - r * 0.48 + rh, y - r * 0.48 + rh], fill=(255, 220, 232, 255))
    # Center pivot hole
    rp = max(1.0, r * 0.22)
    d.ellipse([x - rp, y - rp, x + rp, y + rp], fill=(168, 172, 180, 255))


def draw_screw(d, x, y, r, angle_deg=35.0, blued=False, ss=SS):
    """Draw a realistic slotted watch screw (steel or heat-blued #1D4E89)."""
    if blued:
        fill = (29, 78, 137, 255)
        hi = (78, 138, 205, 255)
        edge = (12, 34, 68, 255)
        slot = (10, 24, 48, 255)
    else:
        fill = (188, 194, 202, 255)
        hi = (232, 236, 240, 255)
        edge = (76, 80, 88, 255)
        slot = (58, 62, 68, 255)
    d.ellipse([x - r, y - r, x + r, y + r], fill=fill, outline=edge, width=max(1, int(0.9 * ss)))
    d.arc([x - r * 0.82, y - r * 0.82, x + r * 0.82, y + r * 0.82], start=200, end=330, fill=hi, width=max(1, int(1.0 * ss)))
    p1 = polar(x, y, r * 0.85, angle_deg)
    p2 = polar(x, y, r * 0.85, angle_deg + 180.0)
    d.line([p1, p2], fill=slot, width=max(1, int(1.4 * ss)))


def draw_arabesque_scroll(d, x0, y0, scale, angle_deg, flip=1, ss=SS):
    """Draw a delicate etched floral arabesque curl on a brass bridge."""
    rad = math.radians(angle_deg)
    ca, sa = math.cos(rad), math.sin(rad)

    def xform(lx, ly):
        lx *= scale * ss
        ly *= scale * ss * flip
        return (x0 + lx * ca - ly * sa, y0 + lx * sa + ly * ca)

    # Main logarithmic spiral vine
    pts = []
    for i in range(42):
        t = i / 41.0
        ang = t * 2.55 * math.pi
        rr = 1.0 - 0.72 * t
        lx = (t * 1.15) + rr * 0.42 * math.cos(ang)
        ly = rr * 0.42 * math.sin(ang)
        pts.append(xform(lx, ly))
    d.line(pts, fill=(92, 66, 26, 200), width=max(1, int(1.25 * ss)))
    # Bright etched highlight slightly offset
    pts_hi = [(px + 0.6 * ss, py + 0.6 * ss) for (px, py) in pts]
    d.line(pts_hi, fill=(228, 200, 134, 150), width=max(1, int(0.75 * ss)))

    # Secondary leaf tendril
    pts2 = []
    for i in range(24):
        t = i / 23.0
        ang = -t * 1.75 * math.pi
        rr = 0.55 * (1.0 - 0.65 * t)
        lx = 0.45 + rr * math.cos(ang)
        ly = -0.25 + rr * math.sin(ang)
        pts2.append(xform(lx, ly))
    d.line(pts2, fill=(96, 70, 28, 190), width=max(1, int(1.0 * ss)))


def make_brass_plate_image(W, cx, cy):
    """Generate rich metallic champagne gold/brass gradient texture (#C5A059 -> #8C6D32)."""
    yy, xx = np.mgrid[0:W, 0:W].astype(np.float32)
    nx = (xx - cx) / (233.0 * SS)
    ny = (yy - cy) / (233.0 * SS)
    # Diagonal brushed metallic sheen + subtle Geneva stripes
    diag = np.clip(0.55 - 0.35 * nx - 0.35 * ny, 0.0, 1.0)
    stripes = 0.5 + 0.5 * np.sin((xx * 0.045) + (yy * 0.015))
    t = np.clip(diag * 0.78 + stripes * 0.14 + 0.08, 0.0, 1.0)
    # Interpolate #8C6D32 (140,109,50) -> #D8B770 (216,183,112)
    r = 140.0 + t * 76.0
    g = 109.0 + t * 74.0
    b = 50.0 + t * 62.0
    rgba = np.stack([r, g, b, np.full_like(r, 255.0)], axis=-1).astype(np.uint8)
    return Image.fromarray(rgba, mode="RGBA")


def render_back_movement():
    W = SIZE * SS
    cx, cy = CX * SS, CY * SS

    # 1. Dark recessed perlage mainplate base
    yy, xx = np.mgrid[0:W, 0:W].astype(np.float32)
    r_px = np.hypot(xx - cx, yy - cy)
    r_norm = r_px / (233.0 * SS)

    base_r = np.clip(112.0 - r_norm * 24.0, 0, 255)
    base_g = np.clip(88.0 - r_norm * 20.0, 0, 255)
    base_b = np.clip(46.0 - r_norm * 12.0, 0, 255)
    rgba = np.stack([base_r, base_g, base_b, np.full_like(base_r, 255.0)], axis=-1).astype(np.uint8)
    rgba[r_norm > 1.002] = [0, 0, 0, 255]
    img = Image.fromarray(rgba, mode="RGBA")
    d = ImageDraw.Draw(img)

    # Perlage engine-turning circles across mainplate
    step = int(14 * SS)
    pr = int(9.5 * SS)
    for py in range(int(20 * SS), W - int(20 * SS), step):
        for px in range(int(20 * SS), W - int(20 * SS), step):
            if math.hypot(px - cx, py - cy) < 218 * SS:
                d.ellipse([px - pr, py - pr, px + pr, py + pr], outline=(146, 118, 66, 95), width=max(1, int(0.8 * SS)))

    # 2. Brass bridges layer (masked with Cal.19''' open-work bridge geometry)
    brass_tex = make_brass_plate_image(W, cx, cy)
    bridge_mask = Image.new("L", (W, W), 0)
    bm = ImageDraw.Draw(bridge_mask)

    # Outer main ring bridge
    bm.ellipse([cx - 216 * SS, cy - 216 * SS, cx + 216 * SS, cy + 216 * SS], fill=255)
    # Carve out circular recessed mechanical wells so the gears/balance wheel sit visibly in the movement
    wells = [
        (BALANCE_CX * SS, BALANCE_CY * SS, 62 * SS),   # Balance wheel well
        (ESCAPE_CX * SS, ESCAPE_CY * SS, 27 * SS),     # Escape wheel well
        (FOURTH_CX * SS, FOURTH_CY * SS, 36 * SS),     # Fourth wheel well
        (CHRONO_CX * SS, CHRONO_CY * SS, 40 * SS),     # Center chrono wheel well
        (COLWHEEL_CX * SS, COLWHEEL_CY * SS, 30 * SS), # Column wheel well
    ]
    for wx, wy, wr in wells:
        bm.ellipse([wx - wr, wy - wr, wx + wr, wy + wr], fill=0)

    # Drop shadow under bridges
    shadow = Image.new("RGBA", (W, W), (28, 20, 8, 175))
    shadow_mask = bridge_mask.filter(ImageFilter.GaussianBlur(radius=3.5 * SS))
    img.paste(shadow, (int(2 * SS), int(3 * SS)), shadow_mask)

    # Composite brass bridges
    img.paste(brass_tex, (0, 0), bridge_mask)

    # Re-draw crisp chamfered bevel rims around wells and bridge division lines
    d = ImageDraw.Draw(img)
    for wx, wy, wr in wells:
        # Dark recessed interior shadow ring
        d.ellipse([wx - wr, wy - wr, wx + wr, wy + wr], outline=(58, 42, 16, 220), width=int(2.2 * SS))
        # Bright brass bevel lip
        d.ellipse([wx - wr - 1.8 * SS, wy - wr - 1.8 * SS, wx + wr + 1.8 * SS, wy + wr + 1.8 * SS],
                  outline=(232, 204, 138, 210), width=max(1, int(1.1 * SS)))

    # Bridge seam lines (classic Cal.19''' split barrel / train / chronograph bridges)
    seams = [
        [(62 * SS, 146 * SS), (156 * SS, 152 * SS), (195 * SS, 130 * SS)],
        [(272 * SS, 128 * SS), (336 * SS, 162 * SS), (412 * SS, 175 * SS)],
        [(295 * SS, 248 * SS), (355 * SS, 275 * SS), (415 * SS, 295 * SS)],
        [(65 * SS, 298 * SS), (128 * SS, 315 * SS), (168 * SS, 336 * SS)],
    ]
    for seam in seams:
        d.line(seam, fill=(64, 46, 18, 235), width=int(2.0 * SS))
        seam_hi = [(px, py + 1.4 * SS) for (px, py) in seam]
        d.line(seam_hi, fill=(235, 208, 142, 180), width=max(1, int(1.0 * SS)))

    # 3. Floral arabesque scrollwork engravings on the champagne brass bridges
    scrolls = [
        (110 * SS, 108 * SS, 26, -28, 1),
        (146 * SS, 82 * SS, 22, 12, -1),
        (338 * SS, 102 * SS, 26, 152, -1),
        (372 * SS, 138 * SS, 22, 110, 1),
        (364 * SS, 228 * SS, 26, 78, 1),
        (352 * SS, 338 * SS, 24, -140, -1),
        (114 * SS, 354 * SS, 24, -40, 1),
        (78 * SS, 225 * SS, 20, -88, -1),
    ]
    for sx, sy, sc, ang, fl in scrolls:
        draw_arabesque_scroll(d, sx, sy, sc, ang, fl, SS)

    # Engraved movement markings ("OMEGA" / "CAL. 19'''") on upper-left & upper-right bridges
    draw_rotated_text(img, "OMEGA", font_serif_bold(11.5 * SS), (68, 48, 18, 230), 132 * SS, 122 * SS, -26)
    draw_rotated_text(img, "19''' CHRO", font_serif_reg(8.5 * SS), (68, 48, 18, 220), 342 * SS, 200 * SS, 22)

    # 4. Satin steel fixed chronograph bridge & jumper levers (#B8BEC4)
    steel_fill = (184, 190, 196, 255)
    steel_edge = (82, 88, 96, 255)
    steel_hi = (228, 232, 236, 255)

    # Upper-left satin steel chronograph blocking lever
    lever_pts = [
        (148 * SS, 168 * SS), (186 * SS, 142 * SS), (206 * SS, 118 * SS),
        (200 * SS, 110 * SS), (176 * SS, 134 * SS), (138 * SS, 158 * SS),
    ]
    d.polygon(lever_pts, fill=steel_fill, outline=steel_edge)
    d.line(lever_pts[:3], fill=steel_hi, width=max(1, int(1.0 * SS)))

    # Lower-right satin steel heart-cam reset hammer arm
    hammer_pts = [
        (324 * SS, 258 * SS), (288 * SS, 246 * SS), (266 * SS, 235 * SS),
        (270 * SS, 225 * SS), (296 * SS, 236 * SS), (334 * SS, 248 * SS),
    ]
    d.polygon(hammer_pts, fill=steel_fill, outline=steel_edge)
    d.line(hammer_pts[:3], fill=steel_hi, width=max(1, int(1.0 * SS)))

    # Blued steel return springs (#1D4E89)
    spring1 = [(118 * SS, 192 * SS), (130 * SS, 174 * SS), (154 * SS, 162 * SS)]
    d.line(spring1, fill=(29, 78, 137, 255), width=int(2.6 * SS))
    spring2 = [(302 * SS, 86 * SS), (284 * SS, 98 * SS), (266 * SS, 112 * SS)]
    d.line(spring2, fill=(29, 78, 137, 255), width=int(2.6 * SS))
    spring3 = [(342 * SS, 294 * SS), (332 * SS, 272 * SS), (322 * SS, 256 * SS)]
    d.line(spring3, fill=(29, 78, 137, 255), width=int(2.4 * SS))

    # 5. Ruby jewels (#C81D4E) & screws (steel + blued steel)
    rubies = [
        (174 * SS, 178 * SS, 7.2 * SS),
        (292 * SS, 198 * SS, 6.8 * SS),
        (134 * SS, 304 * SS, 6.2 * SS),
        (308 * SS, 304 * SS, 6.2 * SS),
        (196 * SS, 66 * SS, 6.0 * SS),
        (278 * SS, 68 * SS, 6.0 * SS),
    ]
    for rx, ry, rr in rubies:
        draw_ruby_jewel(d, rx, ry, rr, SS)

    screws = [
        (96 * SS, 148 * SS, 8.5 * SS, 25, False),
        (168 * SS, 88 * SS, 7.5 * SS, 70, True),
        (306 * SS, 86 * SS, 7.5 * SS, 115, True),
        (376 * SS, 164 * SS, 8.5 * SS, 40, False),
        (368 * SS, 286 * SS, 8.5 * SS, 15, False),
        (322 * SS, 256 * SS, 6.5 * SS, 85, True),
        (146 * SS, 164 * SS, 6.5 * SS, 140, True),
        (92 * SS, 272 * SS, 7.8 * SS, 55, False),
        (148 * SS, 372 * SS, 7.5 * SS, 105, True),
        (318 * SS, 372 * SS, 7.5 * SS, 30, True),
    ]
    for sx, sy, sr, ang, blued in screws:
        draw_screw(d, sx, sy, sr, ang, blued, SS)

    # 6. Outer antique bronze/gunmetal case rim (R = 216..233)
    d.ellipse([cx - 224 * SS, cy - 224 * SS, cx + 224 * SS, cy + 224 * SS],
              outline=(72, 62, 46, 255), width=int(16 * SS))
    d.ellipse([cx - 216 * SS, cy - 216 * SS, cx + 216 * SS, cy + 216 * SS],
              outline=(175, 148, 96, 255), width=int(2.5 * SS))
    d.ellipse([cx - 231 * SS, cy - 231 * SS, cx + 231 * SS, cy + 231 * SS],
              outline=(42, 36, 28, 255), width=int(3.0 * SS))

    out = img.convert("RGB").resize((SIZE, SIZE), Image.LANCZOS)
    return out


# ---------------- Transparent ARGB8888 Sprite Builders ----------------

def ss_canvas(w, h):
    return Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))


def down_rgba(img, w, h):
    return img.resize((w, h), Image.LANCZOS)


def make_breguet_hand(w, h, pivot_y, tip_y, moon_y, moon_r, tail_y, shaft_w):
    """Blued-steel (#102038) Breguet moon-tip hand pointing straight UP (12 o'clock)."""
    img = ss_canvas(w, h)
    d = ImageDraw.Draw(img)
    cx = (w / 2.0) * SS
    py = pivot_y * SS
    ty = tip_y * SS
    my = moon_y * SS
    mr = moon_r * SS
    tail = tail_y * SS
    sw = shaft_w * SS

    blue = (16, 32, 56, 255)
    hi = (52, 88, 138, 255)
    edge = (8, 16, 30, 255)

    # Subtle drop shadow
    sh = (0, 0, 0, 65)
    d.polygon([
        (cx - sw * 0.72 + 1.5 * SS, py + 1.5 * SS),
        (cx - sw * 0.35 + 1.5 * SS, my + mr + 1.5 * SS),
        (cx + sw * 0.35 + 1.5 * SS, my + mr + 1.5 * SS),
        (cx + sw * 0.72 + 1.5 * SS, py + 1.5 * SS),
    ], fill=sh)

    # Tail counterweight
    d.polygon([
        (cx - sw * 0.65, py),
        (cx + sw * 0.65, py),
        (cx + sw * 0.45, tail),
        (cx, tail + 3 * SS),
        (cx - sw * 0.45, tail),
    ], fill=blue, outline=edge)

    # Main tapered shaft up to Breguet moon ring
    d.polygon([
        (cx - sw * 0.72, py),
        (cx - sw * 0.36, my + mr * 0.85),
        (cx + sw * 0.36, my + mr * 0.85),
        (cx + sw * 0.72, py),
    ], fill=blue, outline=edge)

    # Breguet eccentric moon ring (pomme)
    d.ellipse([cx - mr, my - mr, cx + mr, my + mr], fill=blue, outline=edge, width=max(1, int(0.8 * SS)))
    # Cut out inner eccentric circle (transparent moon hole!)
    hole_r = mr * 0.54
    hole_y = my + mr * 0.14
    d.ellipse([cx - hole_r, hole_y - hole_r, cx + hole_r, hole_y + hole_r], fill=(0, 0, 0, 0))

    # Needle tip above moon ring
    d.polygon([
        (cx - sw * 0.34, my - mr * 0.80),
        (cx, ty),
        (cx + sw * 0.34, my - mr * 0.80),
    ], fill=blue, outline=edge)

    # Center metallic highlight ridge
    d.line([(cx - sw * 0.12, py - 2 * SS), (cx - sw * 0.08, my + mr)], fill=hi, width=max(1, int(0.8 * SS)))

    # Center hub boss
    hr = max(sw * 1.15, 4.5 * SS)
    d.ellipse([cx - hr, py - hr, cx + hr, py + hr], fill=blue, outline=edge, width=max(1, int(0.8 * SS)))
    d.ellipse([cx - hr * 0.42, py - hr * 0.42, cx + hr * 0.42, py + hr * 0.42], fill=(168, 174, 184, 255))

    return down_rgba(img, w, h)


def make_chrono_sec_hand(w, h, pivot_y, tip_y, tail_y):
    """Ultra-thin blued-steel chronograph seconds hand with teardrop counterweight."""
    img = ss_canvas(w, h)
    d = ImageDraw.Draw(img)
    cx = (w / 2.0) * SS
    py = pivot_y * SS
    ty = tip_y * SS
    tail = tail_y * SS

    blue = (16, 32, 56, 255)
    hi = (56, 98, 152, 255)

    # Ultra-thin needle from pivot to tip
    d.polygon([
        (cx - 1.35 * SS, py),
        (cx - 0.45 * SS, ty),
        (cx + 0.45 * SS, ty),
        (cx + 1.35 * SS, py),
    ], fill=blue)
    d.line([(cx, py), (cx, ty + 6 * SS)], fill=hi, width=max(1, int(0.5 * SS)))

    # Tail & pear-shaped counterweight
    d.polygon([
        (cx - 1.4 * SS, py),
        (cx + 1.4 * SS, py),
        (cx + 2.8 * SS, tail - 7 * SS),
        (cx, tail),
        (cx - 2.8 * SS, tail - 7 * SS),
    ], fill=blue)
    # Teardrop pear bulb
    br = 3.8 * SS
    d.ellipse([cx - br, tail - 11 * SS - br, cx + br, tail - 11 * SS + br], fill=blue)

    # Center cap
    cr = 4.6 * SS
    d.ellipse([cx - cr, py - cr, cx + cr, py + cr], fill=blue, outline=(8, 16, 30, 255), width=max(1, int(0.7 * SS)))
    d.ellipse([cx - 2.0 * SS, py - 2.0 * SS, cx + 2.0 * SS, py + 2.0 * SS], fill=(205, 184, 134, 255))

    return down_rgba(img, w, h)


def make_subdial_hand(w, h, pivot_y, tip_y, tail_y):
    """Small blued-steel 15-minute register hand."""
    img = ss_canvas(w, h)
    d = ImageDraw.Draw(img)
    cx = (w / 2.0) * SS
    py = pivot_y * SS
    ty = tip_y * SS
    tail = tail_y * SS
    blue = (16, 32, 56, 255)

    d.polygon([
        (cx - 1.5 * SS, py),
        (cx, ty),
        (cx + 1.5 * SS, py),
        (cx + 1.1 * SS, tail),
        (cx - 1.1 * SS, tail),
    ], fill=blue)
    cr = 2.8 * SS
    d.ellipse([cx - cr, py - cr, cx + cr, py + cr], fill=blue)
    d.ellipse([cx - 1.1 * SS, py - 1.1 * SS, cx + 1.1 * SS, py + 1.1 * SS], fill=(180, 186, 196, 255))
    return down_rgba(img, w, h)


def make_balance_wheel(size):
    """Bimetallic split gold compensation balance wheel with timing screws."""
    img = ss_canvas(size, size)
    d = ImageDraw.Draw(img)
    cx = cy = (size / 2.0) * SS
    R = (size * 0.42) * SS

    gold = (212, 174, 92, 255)
    gold_hi = (244, 218, 146, 255)
    gold_dark = (128, 96, 38, 255)
    steel_in = (182, 188, 196, 255)

    # Outer gold rim + inner steel bi-metallic lamination (split at 2 opposite cuts)
    rim_w = int(4.6 * SS)
    d.arc([cx - R, cy - R, cx + R, cy + R], start=8, end=172, fill=gold, width=rim_w)
    d.arc([cx - R, cy - R, cx + R, cy + R], start=188, end=352, fill=gold, width=rim_w)
    r_in = R - 3.6 * SS
    d.arc([cx - r_in, cy - r_in, cx + r_in, cy + r_in], start=8, end=172, fill=steel_in, width=int(2.0 * SS))
    d.arc([cx - r_in, cy - r_in, cx + r_in, cy + r_in], start=188, end=352, fill=steel_in, width=int(2.0 * SS))

    # Central horizontal crossbar
    d.line([(cx - R + 2 * SS, cy), (cx + R - 2 * SS, cy)], fill=gold_dark, width=int(4.2 * SS))
    d.line([(cx - R + 2 * SS, cy), (cx + R - 2 * SS, cy)], fill=gold_hi, width=int(2.2 * SS))

    # Poising / timing screws around the outer rim
    for i in range(16):
        deg = i * 22.5 + 11.25
        if abs((deg % 180) - 90) < 8:
            continue
        p1 = polar(cx, cy, R + 1.0 * SS, deg)
        p2 = polar(cx, cy, R + 5.2 * SS, deg)
        d.line([p1, p2], fill=gold_hi, width=int(2.4 * SS))
        d.ellipse([p2[0] - 1.6 * SS, p2[1] - 1.6 * SS, p2[0] + 1.6 * SS, p2[1] + 1.6 * SS], fill=gold)

    # Center collet
    cr = 7.5 * SS
    d.ellipse([cx - cr, cy - cr, cx + cr, cy + cr], fill=gold, outline=gold_dark, width=int(1.0 * SS))
    return down_rgba(img, size, size)


def make_hairspring(size):
    """Blued-steel Breguet overcoil spiral hairspring."""
    img = ss_canvas(size, size)
    d = ImageDraw.Draw(img)
    cx = cy = (size / 2.0) * SS
    pts = []
    turns = 5.5
    steps = 360
    r_min = 4.5 * SS
    r_max = (size * 0.44) * SS
    for i in range(steps):
        t = i / (steps - 1)
        ang = t * turns * 2.0 * math.pi
        rr = r_min + (r_max - r_min) * t
        pts.append((cx + rr * math.cos(ang), cy + rr * math.sin(ang)))
    d.line(pts, fill=(32, 92, 168, 235), width=max(1, int(1.35 * SS)))
    return down_rgba(img, size, size)


def make_balance_cock(w, h, jewel_x, jewel_y):
    """Static engraved brass balance cock bridge sitting over the balance wheel center."""
    img = ss_canvas(w, h)
    d = ImageDraw.Draw(img)
    jx = jewel_x * SS
    jy = jewel_y * SS

    brass = (198, 160, 86, 255)
    hi = (238, 212, 144, 255)
    edge = (84, 62, 24, 255)

    # Curved foot extending to right + circular jewel head
    poly = [
        (jx, jy - 12 * SS),
        (jx + 44 * SS, jy - 16 * SS),
        (jx + 68 * SS, jy - 8 * SS),
        (jx + 68 * SS, jy + 14 * SS),
        (jx + 42 * SS, jy + 16 * SS),
        (jx, jy + 12 * SS),
    ]
    d.polygon(poly, fill=brass, outline=edge)
    d.ellipse([jx - 14 * SS, jy - 14 * SS, jx + 14 * SS, jy + 14 * SS], fill=brass, outline=edge, width=int(1.3 * SS))
    d.line(poly[:3], fill=hi, width=max(1, int(1.1 * SS)))

    # Regulator index pointer (Avance / Retard)
    d.line([(jx, jy), (jx - 32 * SS, jy - 14 * SS)], fill=(196, 202, 210, 255), width=int(2.2 * SS))
    # Engraved scroll on foot
    draw_arabesque_scroll(d, jx + 28 * SS, jy, 14, 0, 1, SS)
    # Ruby jewel & blued mounting screw
    draw_ruby_jewel(d, jx, jy, 6.2 * SS, SS)
    draw_screw(d, jx + 54 * SS, jy + 2 * SS, 5.2 * SS, 45, True, SS)

    return down_rgba(img, w, h)


def make_gear(size, teeth, spokes, color_main, color_hi, color_dark, ratchet=False, jewel=False):
    """Procedural brass or steel watch gear with involute/ratchet teeth and spoked interior."""
    img = ss_canvas(size, size)
    d = ImageDraw.Draw(img)
    cx = cy = (size / 2.0) * SS
    r_tip = (size * 0.47) * SS
    r_root = (size * 0.39) * SS
    r_inner = (size * 0.32) * SS
    r_hub = (size * 0.13) * SS

    # Build gear teeth polygon
    pts = []
    for i in range(teeth):
        a0 = (i / teeth) * 360.0
        step = 360.0 / teeth
        if ratchet:
            pts.append(polar(cx, cy, r_root, a0))
            pts.append(polar(cx, cy, r_tip, a0 + step * 0.22))
            pts.append(polar(cx, cy, r_root, a0 + step * 0.45))
        else:
            pts.append(polar(cx, cy, r_root, a0))
            pts.append(polar(cx, cy, r_tip, a0 + step * 0.20))
            pts.append(polar(cx, cy, r_tip, a0 + step * 0.52))
            pts.append(polar(cx, cy, r_root, a0 + step * 0.72))
    d.polygon(pts, fill=color_main, outline=color_dark)

    # Cut out circular spoked windows (transparent!)
    if spokes > 0:
        d.ellipse([cx - r_inner, cy - r_inner, cx + r_inner, cy + r_inner], fill=(0, 0, 0, 0), outline=color_dark, width=max(1, int(0.8 * SS)))
        for s in range(spokes):
            deg = s * (360.0 / spokes)
            p1 = polar(cx, cy, r_hub * 0.8, deg)
            p2 = polar(cx, cy, r_inner + 1.5 * SS, deg)
            d.line([p1, p2], fill=color_main, width=int(2.6 * SS))
            d.line([p1, p2], fill=color_hi, width=max(1, int(0.9 * SS)))

    # Rim highlight & center hub
    d.ellipse([cx - r_root, cy - r_root, cx + r_root, cy + r_root], outline=color_hi, width=max(1, int(0.8 * SS)))
    d.ellipse([cx - r_hub, cy - r_hub, cx + r_hub, cy + r_hub], fill=color_main, outline=color_dark, width=max(1, int(0.9 * SS)))
    if jewel:
        draw_ruby_jewel(d, cx, cy, r_hub * 0.65, SS)
    else:
        d.ellipse([cx - r_hub * 0.42, cy - r_hub * 0.42, cx + r_hub * 0.42, cy + r_hub * 0.42], fill=(168, 174, 184, 255))

    return down_rgba(img, size, size)


def make_column_wheel(size):
    """9-pillar blued/polished steel chronograph column wheel."""
    img = ss_canvas(size, size)
    d = ImageDraw.Draw(img)
    cx = cy = (size / 2.0) * SS
    r_tooth = (size * 0.47) * SS
    r_base = (size * 0.37) * SS
    r_pillar = (size * 0.28) * SS

    # 9 ratchet teeth base
    pts = []
    n = 9
    for i in range(n):
        a0 = i * (360.0 / n)
        step = 360.0 / n
        pts.append(polar(cx, cy, r_base, a0))
        pts.append(polar(cx, cy, r_tooth, a0 + step * 0.25))
        pts.append(polar(cx, cy, r_tooth, a0 + step * 0.55))
        pts.append(polar(cx, cy, r_base, a0 + step * 0.78))
    d.polygon(pts, fill=(142, 152, 166, 255), outline=(42, 48, 58, 255))

    # Inner recessed blued dish
    d.ellipse([cx - r_base * 0.9, cy - r_base * 0.9, cx + r_base * 0.9, cy + r_base * 0.9],
              fill=(29, 78, 137, 255), outline=(14, 38, 72, 255), width=max(1, int(0.9 * SS)))

    # 9 vertical steel columns (pillars) seen from above
    for i in range(n):
        deg = i * (360.0 / n) + 18.0
        px, py = polar(cx, cy, r_pillar, deg)
        pr = 3.2 * SS
        d.ellipse([px - pr, py - pr, px + pr, py + pr], fill=(224, 230, 238, 255), outline=(56, 62, 72, 255), width=max(1, int(0.8 * SS)))

    # Center blued cap screw
    draw_screw(d, cx, cy, 7.2 * SS, 20, True, SS)
    return down_rgba(img, size, size)


def make_chrono_lever(w, h, pivot_x, pivot_y):
    """Satin-finished steel chronograph coupling lever extending from column wheel toward center."""
    img = ss_canvas(w, h)
    d = ImageDraw.Draw(img)
    px, py = pivot_x * SS, pivot_y * SS

    steel = (188, 194, 202, 255)
    hi = (234, 238, 244, 255)
    edge = (68, 74, 82, 255)

    # Angled L-arm: beak toward column wheel (upper-left) & clutch arm toward center (lower-left)
    pts = [
        (px + 8 * SS, py - 4 * SS),
        (px - 24 * SS, py - 24 * SS),
        (px - 44 * SS, py - 30 * SS),
        (px - 40 * SS, py - 22 * SS),
        (px - 18 * SS, py - 12 * SS),
        (px - 14 * SS, py + 8 * SS),
        (px - 52 * SS, py + 44 * SS),
        (px - 44 * SS, py + 50 * SS),
        (px - 2 * SS, py + 14 * SS),
        (px + 10 * SS, py + 6 * SS),
    ]
    d.polygon(pts, fill=steel, outline=edge)
    d.line([pts[0], pts[1], pts[2]], fill=hi, width=max(1, int(1.0 * SS)))
    draw_screw(d, px, py, 5.5 * SS, 60, True, SS)
    return down_rgba(img, w, h)


def make_launcher_icon(front_dial_rgb):
    """112x112 ARGB8888 circular antique pocket watch launcher icon."""
    S = 112
    # Resize front dial into 94px circle with gold pocket-watch case bezel & bow crown
    img = Image.new("RGBA", (S * SS, S * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    icx, icy = (S / 2.0) * SS, (S / 2.0 + 3.0) * SS
    R_case = 46.0 * SS
    R_dial = 40.5 * SS

    # Pocket watch top crown & bow ring
    bow_r = 9.0 * SS
    d.ellipse([icx - bow_r, icy - R_case - 10 * SS, icx + bow_r, icy - R_case + 8 * SS],
              outline=(206, 170, 96, 255), width=int(2.8 * SS))
    d.rounded_rectangle([icx - 5.5 * SS, icy - R_case - 5.5 * SS, icx + 5.5 * SS, icy - R_case + 3 * SS],
                        radius=2 * SS, fill=(218, 182, 106, 255), outline=(112, 84, 34, 255), width=int(1.0 * SS))

    # Gold case rim
    d.ellipse([icx - R_case, icy - R_case, icx + R_case, icy + R_case],
              fill=(196, 158, 84, 255), outline=(110, 82, 34, 255), width=int(2.0 * SS))
    d.arc([icx - R_case + 2 * SS, icy - R_case + 2 * SS, icx + R_case - 2 * SS, icy + R_case - 2 * SS],
          start=200, end=340, fill=(242, 218, 152, 255), width=int(2.2 * SS))

    # Miniature dial inside
    dial_sz = int(round(R_dial * 2))
    dial_small = front_dial_rgb.resize((dial_sz, dial_sz), Image.LANCZOS).convert("RGBA")
    mask = Image.new("L", (dial_sz, dial_sz), 0)
    ImageDraw.Draw(mask).ellipse([0, 0, dial_sz - 1, dial_sz - 1], fill=255)
    img.paste(dial_small, (int(round(icx - R_dial)), int(round(icy - R_dial))), mask)

    # Classic 10:10 blued hands on icon
    blue = (16, 32, 56, 255)
    d.line([(icx, icy), polar(icx, icy, R_dial * 0.52, 300)], fill=blue, width=int(3.2 * SS))
    d.line([(icx, icy), polar(icx, icy, R_dial * 0.74, 60)], fill=blue, width=int(2.4 * SS))
    d.line([(icx, icy), polar(icx, icy, R_dial * 0.80, 180)], fill=(178, 34, 34, 255), width=int(1.2 * SS))
    d.ellipse([icx - 3.0 * SS, icy - 3.0 * SS, icx + 3.0 * SS, icy + 3.0 * SS], fill=blue)

    return img.resize((S, S), Image.LANCZOS)


def rgba_to_lvgl_argb8888_bytes(img_rgba):
    """Convert PIL RGBA image to LVGL 9 little-endian ARGB8888 byte array (B, G, R, A)."""
    arr = np.array(img_rgba, dtype=np.uint8)
    bgra = arr[:, :, [2, 1, 0, 3]]
    return bgra.tobytes()


def format_c_byte_array(name, data_bytes):
    lines = [f"static const uint8_t {name}_map[] = {{"]
    for i in range(0, len(data_bytes), 24):
        chunk = data_bytes[i : i + 24]
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def format_lv_image_dsc(name, w, h, data_size, static_map=True):
    return (
        f"const lv_image_dsc_t {name} = {{\n"
        f"    .header = {{\n"
        f"        .magic = LV_IMAGE_HEADER_MAGIC,\n"
        f"        .cf = LV_COLOR_FORMAT_ARGB8888,\n"
        f"        .flags = 0,\n"
        f"        .w = {w},\n"
        f"        .h = {h},\n"
        f"        .stride = {w * 4},\n"
        f"    }},\n"
        f"    .data_size = {data_size},\n"
        f"    .data = {name}_map,\n"
        f"}};\n"
    )


def main():
    parser = argparse.ArgumentParser(description="Generate Watch app assets")
    parser.add_argument("--verify", action="store_true", help="Run asset verification checks")
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)

    print("Rendering 466x466 front enamel dial (4x supersampled)...")
    front_img = render_front_dial()
    front_jpg = OUT_DIR / "watch_dial_front.jpg"
    front_img.save(front_jpg, format="JPEG", quality=92, subsampling="4:2:0", progressive=False, optimize=True)

    print("Rendering 466x466 back Cal.19''' movement (4x supersampled)...")
    back_img = render_back_movement()
    back_jpg = OUT_DIR / "watch_movement_back.jpg"
    back_img.save(back_jpg, format="JPEG", quality=92, subsampling="4:2:0", progressive=False, optimize=True)

    print("Rendering transparent ARGB8888 sprites...")
    # Sprite specs: (name, pil_image, pivot_x, pivot_y, anchor_screen_x, anchor_screen_y)
    sprites = [
        # Front hands
        ("spr_hand_hour", make_breguet_hand(26, 138, 108, 6, 36, 8.5, 130, 5.4), 13, 108, CX, CY),
        ("spr_hand_minute", make_breguet_hand(22, 198, 166, 5, 36, 7.2, 190, 4.2), 11, 166, CX, CY),
        ("spr_hand_chrono_sec", make_chrono_sec_hand(18, 224, 178, 4, 218), 9, 178, CX, CY),
        ("spr_hand_sub_min", make_subdial_hand(12, 42, 31, 3, 39), 6, 31, SUBDIAL_CX, SUBDIAL_CY),

        # Back mechanical parts
        ("spr_balance_wheel", make_balance_wheel(118), 59, 59, BALANCE_CX, BALANCE_CY),
        ("spr_hairspring", make_hairspring(52), 26, 26, BALANCE_CX, BALANCE_CY),
        ("spr_balance_cock", make_balance_cock(118, 44, 42, 22), 42, 22, BALANCE_CX, BALANCE_CY),
        ("spr_escape_wheel", make_gear(50, 15, 3, (216, 176, 88, 255), (246, 220, 146, 255), (112, 82, 30, 255), ratchet=True), 25, 25, ESCAPE_CX, ESCAPE_CY),
        ("spr_gear_fourth", make_gear(68, 28, 5, (208, 168, 82, 255), (242, 214, 140, 255), (108, 78, 28, 255), jewel=True), 34, 34, FOURTH_CX, FOURTH_CY),
        ("spr_gear_chrono", make_gear(76, 36, 5, (192, 196, 204, 255), (234, 238, 244, 255), (76, 82, 92, 255), jewel=True), 38, 38, CHRONO_CX, CHRONO_CY),
        ("spr_column_wheel", make_column_wheel(56), 28, 28, COLWHEEL_CX, COLWHEEL_CY),
        ("spr_chrono_lever", make_chrono_lever(86, 94, 62, 36), 62, 36, LEVER_PIVOT_X, LEVER_PIVOT_Y),
    ]

    # Write watch_sprites.c and watch_assets_layout.h
    c_parts = ['#include "lvgl.h"\n']
    h_parts = [
        "#pragma once",
        '#include "lvgl.h"',
        "",
        "// Auto-generated by tools/gen_watch_assets.py — do not edit manually.",
        f"#define WATCH_SCREEN_SIZE   {SIZE}",
        f"#define WATCH_CENTER_X      {CX}",
        f"#define WATCH_CENTER_Y      {CY}",
        f"#define WATCH_SUBDIAL_CX    {SUBDIAL_CX}",
        f"#define WATCH_SUBDIAL_CY    {SUBDIAL_CY}",
        f"#define WATCH_BALANCE_CX    {BALANCE_CX}",
        f"#define WATCH_BALANCE_CY    {BALANCE_CY}",
        f"#define WATCH_ESCAPE_CX     {ESCAPE_CX}",
        f"#define WATCH_ESCAPE_CY     {ESCAPE_CY}",
        f"#define WATCH_FOURTH_CX     {FOURTH_CX}",
        f"#define WATCH_FOURTH_CY     {FOURTH_CY}",
        f"#define WATCH_CHRONO_CX     {CHRONO_CX}",
        f"#define WATCH_CHRONO_CY     {CHRONO_CY}",
        f"#define WATCH_COLWHEEL_CX   {COLWHEEL_CX}",
        f"#define WATCH_COLWHEEL_CY   {COLWHEEL_CY}",
        f"#define WATCH_COLWHEEL_HIT_R {COLWHEEL_HIT_R}",
        "",
        "LV_IMG_DECLARE(icon_watch_112_112);",
    ]

    total_sprite_bytes = 0
    for name, simg, px, py, ax, ay in sprites:
        raw = rgba_to_lvgl_argb8888_bytes(simg)
        total_sprite_bytes += len(raw)
        w, h = simg.size
        pos_x = ax - px
        pos_y = ay - py
        c_parts.append(format_c_byte_array(name, raw))
        c_parts.append(format_lv_image_dsc(name, w, h, len(raw)))
        macro = name.upper()
        h_parts.append(f"LV_IMG_DECLARE({name});")
        h_parts.append(f"#define {macro}_W       {w}")
        h_parts.append(f"#define {macro}_H       {h}")
        h_parts.append(f"#define {macro}_PIVOT_X {px}")
        h_parts.append(f"#define {macro}_PIVOT_Y {py}")
        h_parts.append(f"#define {macro}_POS_X   {pos_x}")
        h_parts.append(f"#define {macro}_POS_Y   {pos_y}")

    sprites_c = OUT_DIR / "watch_sprites.c"
    sprites_c.write_text("\n".join(c_parts) + "\n", encoding="utf-8")

    layout_h = OUT_DIR / "watch_assets_layout.h"
    layout_h.write_text("\n".join(h_parts) + "\n", encoding="utf-8")

    # Launcher icon
    icon_img = make_launcher_icon(front_img)
    icon_raw = rgba_to_lvgl_argb8888_bytes(icon_img)
    icon_c = OUT_DIR / "icon_watch_112_112.c"
    icon_c.write_text(
        '#include "lvgl.h"\n\n'
        + format_c_byte_array("icon_watch_112_112", icon_raw)
        + "\n\n"
        + format_lv_image_dsc("icon_watch_112_112", 112, 112, len(icon_raw)),
        encoding="utf-8",
    )

    f_sz = front_jpg.stat().st_size
    b_sz = back_jpg.stat().st_size
    total_flash = f_sz + b_sz + total_sprite_bytes + len(icon_raw)
    print(f"Generated assets in {OUT_DIR}:")
    print(f"  watch_dial_front.jpg   : {f_sz:,} B")
    print(f"  watch_movement_back.jpg: {b_sz:,} B")
    print(f"  watch_sprites.c (raw)  : {total_sprite_bytes:,} B ({len(sprites)} sprites)")
    print(f"  icon_watch_112_112.c   : {len(icon_raw):,} B")
    print(f"  TOTAL Flash footprint  : {total_flash:,} B ({total_flash / 1024:.1f} KB)")

    if args.verify:
        for jp in (front_jpg, back_jpg):
            data = jp.read_bytes()
            assert data[:2] == b"\xff\xd8", f"{jp.name} missing SOI"
            assert b"\xff\xc0" in data, f"{jp.name} is not Baseline JPEG (SOF0 missing)"
            assert b"\xff\xc2" not in data, f"{jp.name} must not be Progressive JPEG (SOF2 found)"
            with Image.open(jp) as im:
                assert im.size == (466, 466), f"{jp.name} wrong size {im.size}"
        for name, simg, *_ in sprites:
            alpha = np.array(simg)[:, :, 3]
            assert alpha.max() == 255 and alpha.min() == 0, f"{name} must have both opaque and transparent pixels"
        assert total_flash < 500_000, f"Total asset size {total_flash} exceeds 500 KB budget"
        print("VERIFY PASS: All Baseline JPEGs, sprites, and Flash budget checks passed.")


if __name__ == "__main__":
    main()
