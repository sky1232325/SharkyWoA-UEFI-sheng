#!/usr/bin/env python3
"""
gen_boot_menu_bg.py - Bake a crisp Bayer-dithered RGB565 background wallpaper
(762x508 = 1/4 native 3048x2032 Xiaomi Pad 6S Pro / sheng) into a zero-dependency
C header (Include/SharkyBootMenuBg.h).

Supports both:
  - Landscape wallpapers (classic aspect-cover crop + depth polish)
  - Portrait monochrome / manga character illustrations (automatic right-anchored
    full-figure editorial nocturne composition on a deep starry-midnight canvas
    so the full character stays unobstructed while bright frosted-glass UI text
    retains high contrast across the screen).

Source image: Resources/brand_bg.jpg
"""
from __future__ import annotations

import argparse
from collections import deque
import math
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter

# Standard 4x4 Bayer ordered-dither threshold matrix normalized to [-0.5, +0.5)
BAYER_4X4 = (
    ( 0,  8,  2, 10),
    (12,  4, 14,  6),
    ( 3, 11,  1,  9),
    (15,  7, 13,  5),
)


def clamp_u8(v: int) -> int:
    if v < 0:
        return 0
    if v > 255:
        return 255
    return v


def is_portrait_light_manga(im: Image.Image) -> bool:
    """Detect portrait high-key / monochrome anime line-art illustrations."""
    w, h = im.size
    if w >= h:
        return False
    small = im.convert("RGB").resize((64, 96), Image.Resampling.BILINEAR)
    px = small.load()
    border_bright = 0
    border_total = 0
    low_sat = 0
    total = 64 * 96
    for y in range(96):
        for x in range(64):
            r, g, b = px[x, y]
            if max(r, g, b) - min(r, g, b) <= 22:
                low_sat += 1
            if x < 3 or x >= 61 or y < 3 or y >= 93:
                border_total += 1
                if (r + g + b) >= 225 * 3:
                    border_bright += 1
    return (low_sat / total) >= 0.85 and (border_bright / max(1, border_total)) >= 0.55


def build_manga_fg_alpha(gray: Image.Image, thresh: int = 232) -> Image.Image:
    """Separate outer white paper via 4-edge flood-fill with clean anti-aliased fringe."""
    w, h = gray.size
    px = gray.load()
    visited = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()

    def seed(x: int, y: int) -> None:
        idx = y * w + x
        if not visited[idx] and px[x, y] >= thresh:
            visited[idx] = 1
            q.append((x, y))

    for x in range(w):
        seed(x, 0)
        seed(x, h - 1)
    for y in range(h):
        seed(0, y)
        seed(w - 1, y)

    while q:
        x, y = q.popleft()
        if x > 0:
            idx = y * w + (x - 1)
            if not visited[idx] and px[x - 1, y] >= thresh:
                visited[idx] = 1
                q.append((x - 1, y))
        if x + 1 < w:
            idx = y * w + (x + 1)
            if not visited[idx] and px[x + 1, y] >= thresh:
                visited[idx] = 1
                q.append((x + 1, y))
        if y > 0:
            idx = (y - 1) * w + x
            if not visited[idx] and px[x, y - 1] >= thresh:
                visited[idx] = 1
                q.append((x, y - 1))
        if y + 1 < h:
            idx = (y + 1) * w + x
            if not visited[idx] and px[x, y + 1] >= thresh:
                visited[idx] = 1
                q.append((x, y + 1))

    # Build hard mask, then softly de-fringe 1px bright border pixels adjacent to outer paper
    alpha = Image.new("L", (w, h), 255)
    apx = alpha.load()
    for y in range(h):
        row = y * w
        for x in range(w):
            if visited[row + x]:
                apx[x, y] = 0
            else:
                # Check if pixel sits directly on the outer paper boundary
                adj_bg = (
                    (x > 0 and visited[row + x - 1])
                    or (x + 1 < w and visited[row + x + 1])
                    or (y > 0 and visited[row - w + x])
                    or (y + 1 < h and visited[row + w + x])
                )
                if adj_bg and px[x, y] > 180:
                    # Smooth coverage based on ink darkness to eliminate white halo fringe
                    cov = int(round((255 - px[x, y]) * 255 / max(1, 255 - 140)))
                    apx[x, y] = clamp_u8(cov)

    # Slight 0.6px Gaussian feather on the outer contour for silky compositing
    soft = alpha.filter(ImageFilter.GaussianBlur(radius=0.6))
    return ImageChops.darker(alpha, soft)


def compose_portrait_manga_nocturne(im: Image.Image, out_w: int, out_h: int) -> Image.Image:
    """Compose a full-height portrait manga illustration into a 3:2 starry-midnight canvas."""
    # Render at 2x working resolution then Lanczos downsample for razor-sharp ink lines
    cw, ch = out_w * 2, out_h * 2
    canvas = Image.new("RGB", (cw, ch))
    cpx = canvas.load()

    # 1. Deep midnight-obsidian gradient with subtle indigo-violet nebula depth on the left
    #    and a cool moonlit halo centered behind the right-side character.
    aura_cx = cw * 0.80
    aura_cy = ch * 0.42
    aura_rx = cw * 0.33
    aura_ry = ch * 0.54
    left_cx = cw * 0.18
    left_cy = ch * 0.62
    mist_cx = cw * 0.32
    mist_cy = ch * 0.28

    for y in range(ch):
        ty = y / max(1, ch - 1)
        base_r = 7.0 + 11.0 * math.sin(ty * math.pi * 0.85) + 4.0 * (1.0 - abs(ty - 0.62) * 1.6)
        base_g = 11.0 + 16.0 * math.sin(ty * math.pi * 0.88) + 4.0 * (1.0 - abs(ty - 0.62) * 1.6)
        base_b = 24.0 + 30.0 * math.sin(ty * math.pi * 0.86) + 12.0 * (1.0 - abs(ty - 0.62) * 1.6)
        dy_a = (y - aura_cy) / aura_ry
        dy_a2 = dy_a * dy_a
        dy_l = (y - left_cy) / (ch * 0.42)
        dy_l2 = dy_l * dy_l
        dy_m = (y - mist_cy) / (ch * 0.34)
        dy_m2 = dy_m * dy_m
        for x in range(cw):
            dx_a = (x - aura_cx) / aura_rx
            glow_a = math.exp(-(dx_a * dx_a + dy_a2) * 1.65)

            dx_l = (x - left_cx) / (cw * 0.36)
            glow_l = math.exp(-(dx_l * dx_l + dy_l2) * 1.8)

            dx_m = (x - mist_cx) / (cw * 0.28)
            glow_m = math.exp(-(dx_m * dx_m + dy_m2) * 2.1)

            r = base_r + glow_a * 30.0 + glow_l * 16.0 + glow_m * 10.0
            g = base_g + glow_a * 46.0 + glow_l * 24.0 + glow_m * 18.0
            b = base_b + glow_a * 80.0 + glow_l * 48.0 + glow_m * 36.0
            cpx[x, y] = (clamp_u8(int(r)), clamp_u8(int(g)), clamp_u8(int(b)))

    # 2. Delicate starlight, faint diagonal shooting star on upper-left, and winter snow motes
    stars_layer = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    sdraw = ImageDraw.Draw(stars_layer)
    # Subtle shooting star on the upper-left sky (balances the right-side anime figure)
    sx0, sy0 = int(cw * 0.045), int(ch * 0.34)
    sx1, sy1 = int(cw * 0.165), int(ch * 0.22)
    steps = 90
    for s in range(steps):
        t = s / float(steps)
        px_s = int(sx0 + (sx1 - sx0) * t)
        py_s = int(sy0 + (sy1 - sy0) * t)
        al = int(((1.0 - t) ** 1.8) * 165)
        rad = 2 if s < 4 else 1
        sdraw.ellipse((px_s - rad, py_s - rad, px_s + rad, py_s + rad), fill=(210, 232, 255, al))

    rng = 0x5EED2026
    for i in range(145):
        rng = (rng * 1664525 + 1013904223) & 0xFFFFFFFF
        sx = int((rng >> 8) % cw)
        rng = (rng * 1664525 + 1013904223) & 0xFFFFFFFF
        sy = int((rng >> 8) % ch)
        rng = (rng * 1664525 + 1013904223) & 0xFFFFFFFF
        mag = (rng >> 8) % 100
        center_fade = 0.45 if (cw * 0.24 < sx < cw * 0.72 and ch * 0.24 < sy < ch * 0.72) else 1.0
        if mag > 88:
            rad = 2 if (mag > 95) else 1
            al = int(min(210, (120 + (mag - 88) * 7) * center_fade))
            sdraw.ellipse((sx - rad, sy - rad, sx + rad, sy + rad), fill=(215, 232, 255, al))
        else:
            al = int((32 + (mag % 65)) * center_fade)
            sdraw.point((sx, sy), fill=(185, 212, 248, al))
    canvas = Image.alpha_composite(canvas.convert("RGBA"), stars_layer).convert("RGB")

    # 3. Extract foreground manga figure with crisp anti-aliased alpha matte
    gray = im.convert("L")
    alpha = build_manga_fg_alpha(gray, thresh=232)

    # Cool moonlit pearl-silver tone mapping (preserves crisp ink blacks while softening
    # stark paper white into luminous silver-blue pearl that harmonizes with frosted glass)
    gpx = gray.load()
    toned = Image.new("RGB", gray.size)
    tpx = toned.load()
    gw, gh = gray.size
    for y in range(gh):
        for x in range(gw):
            v = gpx[x, y] / 255.0
            v = max(0.0, min(1.0, (v - 0.04) / 0.96))
            r = 8.0 + (212.0 * (v ** 0.95))
            g = 12.0 + (222.0 * (v ** 0.93))
            b = 24.0 + (234.0 * (v ** 0.90))
            tpx[x, y] = (clamp_u8(int(r)), clamp_u8(int(g)), clamp_u8(int(b)))

    fg_rgba = toned.convert("RGBA")
    fg_rgba.putalpha(alpha)

    # Scale full figure cleanly with gentle breathing room around SM8550 & top-right clock
    scale = (ch * 0.945) / gh
    fg_w = int(round(gw * scale))
    fg_h = int(round(gh * scale))
    fg_scaled = fg_rgba.resize((fg_w, fg_h), Image.Resampling.LANCZOS)

    pos_x = cw - fg_w + int(round(cw * 0.036))
    pos_y = ch - fg_h

    # Subtle outer cool-moonlight rim glow behind the figure so black dress edges separate crisply
    glow_mask = fg_scaled.split()[3].filter(ImageFilter.GaussianBlur(radius=18))
    glow_layer = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    glow_solid = Image.new("RGBA", (fg_w, fg_h), (125, 178, 255, 0))
    glow_alpha = glow_mask.point(lambda p: int(p * 0.32))
    glow_solid.putalpha(glow_alpha)
    glow_layer.paste(glow_solid, (pos_x, pos_y), glow_solid)

    fg_layer = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    fg_layer.paste(fg_scaled, (pos_x, pos_y), fg_scaled)

    # Smooth feather on the left edge entering center UI cards (zero hard seams!)
    fpx = fg_layer.load()
    for y in range(ch):
        for x in range(cw):
            r, g, b, a = fpx[x, y]
            if a == 0:
                continue
            if x < cw * 0.70:
                t = max(0.0, min(1.0, (x - cw * 0.50) / (cw * 0.20)))
                # Smoothstep
                s = t * t * (3.0 - 2.0 * t)
                dim = 0.45 + 0.55 * s
                fpx[x, y] = (int(r * dim), int(g * dim), int(b * dim), a)

    out_rgba = Image.alpha_composite(canvas.convert("RGBA"), glow_layer)
    out_rgba = Image.alpha_composite(out_rgba, fg_layer)

    # 4. Silky smooth top & bottom dark atmospheric scrims (zero visible edges!) so the
    #    top-right RTC clock ("20:34") and bottom keycap legend ("[D] 设为默认") pop crisply
    scrim = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    scpx = scrim.load()
    for y in range(ch):
        ty = y / float(ch)
        # Smooth top gradient behind header bar (0..13% height)
        top_a = 0.0
        if ty < 0.14:
            u = 1.0 - (ty / 0.14)
            top_a = (u * u) * 0.62
        # Smooth bottom floor gradient behind keycap legend (78%..100% height)
        bot_a = 0.0
        if ty > 0.78:
            u = (ty - 0.78) / 0.22
            bot_a = (u * u) * 0.72
        if top_a > 0.0 or bot_a > 0.0:
            for x in range(cw):
                tx = x / float(cw)
                # Slightly stronger bottom scrim in the center legend zone [0.22..0.76], lighter on far right
                a_here = top_a
                if bot_a > 0.0:
                    cx_d = max(0.0, 1.0 - abs(tx - 0.50) / 0.44)
                    b_here = bot_a * (0.45 + 0.55 * cx_d)
                    if b_here > a_here:
                        a_here = b_here
                scpx[x, y] = (7, 12, 26, clamp_u8(int(a_here * 255.0)))

    out_rgba = Image.alpha_composite(out_rgba, scrim)
    return out_rgba.convert("RGB").resize((out_w, out_h), Image.Resampling.LANCZOS)


def main() -> int:
    ap = argparse.ArgumentParser(description="Bake RGB565 background header for Sharky Boot Menu")
    ap.add_argument("--src", type=Path, default=None, help="Path to source wallpaper image")
    ap.add_argument("--width", type=int, default=762, help="Target width (default: 762 = 3048/4)")
    ap.add_argument("--height", type=int, default=508, help="Target height (default: 508 = 2032/4)")
    ap.add_argument("--mode", choices=("auto", "cover", "manga-nocturne"), default="auto")
    args = ap.parse_args()

    repo_root = Path(__file__).resolve().parents[1]
    src_path = args.src or (repo_root / "Resources" / "brand_bg.jpg")
    out_path = repo_root / "Include" / "SharkyBootMenuBg.h"
    if not src_path.is_file():
        raise FileNotFoundError(f"Background wallpaper image not found: {src_path}")

    im = Image.open(src_path).convert("RGB")
    mode = args.mode
    if mode == "auto":
        mode = "manga-nocturne" if is_portrait_light_manga(im) else "cover"

    if mode == "manga-nocturne":
        resized = compose_portrait_manga_nocturne(im, args.width, args.height)
    else:
        sw, sh = im.size
        target_ar = args.width / args.height
        src_ar = sw / sh
        if src_ar > target_ar:
            new_w = int(round(sh * target_ar))
            x0 = (sw - new_w) // 2
            im = im.crop((x0, 0, x0 + new_w, sh))
        elif src_ar < target_ar:
            new_h = int(round(sw / target_ar))
            y0 = (sh - new_h) // 2
            im = im.crop((0, y0, sw, y0 + new_h))
        resized = im.resize((args.width, args.height), Image.Resampling.LANCZOS)
        resized = ImageEnhance.Brightness(resized).enhance(0.92)
        resized = ImageEnhance.Contrast(resized).enhance(1.04)

    px = resized.load()
    rgb565: list[int] = []
    for y in range(args.height):
        brow = BAYER_4X4[y & 3]
        for x in range(args.width):
            r, g, b = px[x, y]
            # Ordered dither scaled to 1/2 quantization step (8 for 5-bit R/B, 4 for 6-bit G)
            t = (brow[x & 3] + 0.5) / 16.0 - 0.5
            rd = clamp_u8(int(round(r + t * 7.5)))
            gd = clamp_u8(int(round(g + t * 3.5)))
            bd = clamp_u8(int(round(b + t * 7.5)))
            val = ((rd >> 3) << 11) | ((gd >> 2) << 5) | (bd >> 3)
            rgb565.append(val)

    lines = [
        "// SPDX-License-Identifier: MIT",
        "// Auto-generated by scripts/gen_boot_menu_bg.py — DO NOT EDIT BY HAND.",
        f"// Source: {src_path.name} ({args.width}x{args.height} mode={mode} Bayer-dithered RGB565, {len(rgb565) * 2:,} B raw)",
        "#ifndef SHARKY_BOOT_MENU_BG_H",
        "#define SHARKY_BOOT_MENU_BG_H",
        "",
        f"#define SHARKY_BG_WIDTH   {args.width}u",
        f"#define SHARKY_BG_HEIGHT  {args.height}u",
        "",
        f"static const sharky_u16 gSharkyBgPixels[{len(rgb565)}] = {{",
    ]
    for i in range(0, len(rgb565), 14):
        chunk = ", ".join(f"0x{v:04X}u" for v in rgb565[i:i + 14])
        lines.append(f"  {chunk},")
    lines.extend([
        "};",
        "",
        "#endif /* SHARKY_BOOT_MENU_BG_H */",
        "",
    ])
    out_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"[BG] Baked {src_path.name} (mode={mode}) -> {out_path} ({args.width}x{args.height} RGB565, {len(rgb565) * 2:,} B raw)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
