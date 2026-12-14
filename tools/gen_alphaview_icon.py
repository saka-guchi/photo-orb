#!/usr/bin/env python3
"""Generate 112x112 ARGB8888 launcher icon for AlphaView (fisheye viewfinder motif)."""

import math
import os

W = 112
H = 112
CX = (W - 1) / 2.0
CY = (H - 1) / 2.0

OUT_PATH = os.path.join(
    os.path.dirname(__file__),
    "..",
    "examples",
    "esp-idf",
    "03_esp-brookesia",
    "components",
    "brookesia_app_alphaview",
    "assets",
    "icon_alphaview_112_112.c",
)


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else (hi if v > hi else v)


def blend(dst, src, a):
    a = clamp(a)
    return (
        dst[0] * (1.0 - a) + src[0] * a,
        dst[1] * (1.0 - a) + src[1] * a,
        dst[2] * (1.0 - a) + src[2] * a,
    )


def render_pixel(x, y):
    dx = x - CX
    dy = y - CY
    r = math.hypot(dx, dy)

    # Outer circular badge (R = 52) with anti-aliased edge
    badge_r = 52.0
    if r > badge_r + 1.0:
        return (0, 0, 0, 0)
    alpha = clamp(badge_r + 0.5 - r)

    # Base dark lens barrel (#18181B) with subtle radial depth
    t = clamp(r / badge_r)
    col = (24.0 + 10.0 * (1.0 - t), 24.0 + 10.0 * (1.0 - t), 27.0 + 14.0 * (1.0 - t))

    # Outer metallic ring (r ~ 46..49)
    ring_outer = clamp(1.5 - abs(r - 47.0))
    col = blend(col, (63.0, 63.0, 70.0), ring_outer * 0.85)

    # Fisheye Sky Blue optic ring (r ~ 34..37.5)
    sky_ring = clamp(2.0 - abs(r - 35.5))
    col = blend(col, (14.0, 165.0, 233.0), sky_ring * 0.95)

    # Inner deep glass element (r < 32)
    if r < 33.0:
        glass_a = clamp(33.0 - r)
        # Subtle blue-tinted fisheye glass gradient
        gt = clamp(r / 32.0)
        glass_col = (
            6.0 + 12.0 * (1.0 - gt),
            12.0 + 26.0 * (1.0 - gt),
            24.0 + 42.0 * (1.0 - gt),
        )
        col = blend(col, glass_col, glass_a)

    # Inner aperture ring (r ~ 19..21)
    ap_ring = clamp(1.4 - abs(r - 20.0))
    col = blend(col, (56.0, 189.0, 248.0), ap_ring * 0.9)

    # Center pupil (r < 10)
    if r < 10.5:
        p_a = clamp(10.5 - r)
        col = blend(col, (3.0, 7.0, 14.0), p_a)

    # Curved lens specular highlight (upper-left arc)
    hl_r = math.hypot(dx + 10.0, dy + 11.0)
    if hl_r < 9.0:
        hl_a = clamp((9.0 - hl_r) / 9.0) ** 2 * 0.72
        col = blend(col, (224.0, 242.0, 254.0), hl_a)

    # Small secondary reflection dot (lower-right)
    hl2_r = math.hypot(dx - 9.0, dy - 10.0)
    if hl2_r < 4.0:
        hl2_a = clamp((4.0 - hl2_r) / 4.0) ** 2 * 0.55
        col = blend(col, (56.0, 189.0, 248.0), hl2_a)

    # Viewfinder corner ticks (4 diagonal brackets at r ~ 26..30)
    ax = abs(dx)
    ay = abs(dy)
    on_bracket_h = (15.0 <= ax <= 24.0) and (21.5 <= ay <= 24.5)
    on_bracket_v = (15.0 <= ay <= 24.0) and (21.5 <= ax <= 24.5)
    if on_bracket_h or on_bracket_v:
        col = blend(col, (255.0, 255.0, 255.0), 0.9)

    return (
        int(clamp(col[0], 0, 255)),
        int(clamp(col[1], 0, 255)),
        int(clamp(col[2], 0, 255)),
        int(clamp(alpha * 255.0, 0, 255)),
    )


def main():
    os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
    data = bytearray()
    for y in range(H):
        for x in range(W):
            r, g, b, a = render_pixel(x, y)
            # LV_COLOR_FORMAT_ARGB8888 on little-endian: B, G, R, A
            data.extend((b, g, r, a))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as f:
        f.write('#include "lvgl.h"\n\n')
        f.write("const uint8_t icon_alphaview_112_112_map[] = {\n")
        for i in range(0, len(data), 24):
            chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 24])
            f.write(f"    {chunk},\n")
        f.write("};\n\n")
        f.write("const lv_image_dsc_t icon_alphaview_112_112 = {\n")
        f.write("    .header = {\n")
        f.write("        .magic = LV_IMAGE_HEADER_MAGIC,\n")
        f.write("        .cf = LV_COLOR_FORMAT_ARGB8888,\n")
        f.write("        .flags = 0,\n")
        f.write(f"        .w = {W},\n")
        f.write(f"        .h = {H},\n")
        f.write(f"        .stride = {W * 4},\n")
        f.write("    },\n")
        f.write(f"    .data_size = {len(data)},\n")
        f.write("    .data = icon_alphaview_112_112_map,\n")
        f.write("};\n")
    print(f"Generated {OUT_PATH} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
