#!/usr/bin/env python3
"""
gen_boot_menu_bg.py - Bake a crisp Bayer-dithered RGB565 background wallpaper
(762x508 = 1/4 native 3048x2032 Xiaomi Pad 6S Pro / sheng) into a zero-dependency
C header (Include/SharkyBootMenuBg.h).

Supports both:
  - Landscape wallpapers (classic aspect-cover crop + depth polish)
  - Portrait monochrome / manga character illustrations (automatic right-anchored
    full-figure studio monochrome composition on a matte obsidian-charcoal
    gradient canvas so the full character stays unobstructed and frosted-glass
    UI cards blur her monochrome silhouette cleanly along their right edge).

Source image: Resources/brand_bg.jpg
"""
from __future__ import annotations

import argparse
from collections import deque
import math
from pathlib import Path
from PIL import Image, ImageChops, ImageEnhance, ImageFilter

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


def build_manga_fg_alpha(gray: Image.Image, thresh: int = 224) -> Image.Image:
    """Separate outer white paper via 4-edge flood-fill, drop floating ink specks, and de-fringe."""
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

    # Drop disconnected floating ink specks/particles (small interior islands not
    # connected to the main figure and not touching any canvas edge) so the matte
    # studio backdrop stays 100% spotless with zero stray cutout debris.
    comp_seen = bytearray(w * h)
    min_island_area = max(2000, (w * h) // 300)
    for y in range(h):
        row = y * w
        for x in range(w):
            idx = row + x
            if visited[idx] or comp_seen[idx]:
                continue
            comp_seen[idx] = 1
            cq: deque[tuple[int, int]] = deque([(x, y)])
            pts: list[int] = []
            touches_edge = False
            while cq:
                cx, cy = cq.popleft()
                pts.append(cy * w + cx)
                if cx == 0 or cy == 0 or cx == w - 1 or cy == h - 1:
                    touches_edge = True
                for dy in (-1, 0, 1):
                    ny = cy + dy
                    if ny < 0 or ny >= h:
                        continue
                    nrow = ny * w
                    for dx in (-1, 0, 1):
                        if dx == 0 and dy == 0:
                            continue
                        nx = cx + dx
                        if 0 <= nx < w:
                            nidx = nrow + nx
                            if not visited[nidx] and not comp_seen[nidx]:
                                comp_seen[nidx] = 1
                                cq.append((nx, ny))
            if len(pts) < min_island_area and not touches_edge:
                for p_idx in pts:
                    visited[p_idx] = 1

    # Build hard mask, then softly de-fringe 2px bright JPEG halo pixels adjacent to outer paper
    alpha = Image.new("L", (w, h), 255)
    apx = alpha.load()
    for y in range(h):
        row = y * w
        for x in range(w):
            if visited[row + x]:
                apx[x, y] = 0
            else:
                adj_bg = (
                    (x > 0 and visited[row + x - 1])
                    or (x + 1 < w and visited[row + x + 1])
                    or (y > 0 and visited[row - w + x])
                    or (y + 1 < h and visited[row + w + x])
                )
                if adj_bg and px[x, y] > 165:
                    cov = int(round((255 - px[x, y]) * 255 / max(1, 255 - 130)))
                    apx[x, y] = clamp_u8(cov)

    # Second 1px de-fringe pass catches light JPEG mosquito pixels just inside the outer contour
    for y in range(1, h - 1):
        for x in range(1, w - 1):
            if apx[x, y] > 0 and px[x, y] > 195:
                if min(apx[x - 1, y], apx[x + 1, y], apx[x, y - 1], apx[x, y + 1]) < 96:
                    cov = int(round((255 - px[x, y]) * 255 / max(1, 255 - 150)))
                    if cov < apx[x, y]:
                        apx[x, y] = clamp_u8(cov)

    # Slight 0.6px Gaussian feather on the outer contour for silky compositing
    soft = alpha.filter(ImageFilter.GaussianBlur(radius=0.6))
    return ImageChops.darker(alpha, soft)


def compose_portrait_manga_nocturne(im: Image.Image, out_w: int, out_h: int) -> Image.Image:
    """Compose a full-height monochrome manga illustration on a matte obsidian-charcoal studio canvas."""
    # Render at 2x working resolution then Lanczos downsample for razor-sharp ink lines
    cw, ch = out_w * 2, out_h * 2
    canvas = Image.new("RGB", (cw, ch))
    cpx = canvas.load()

    # 1. Pure neutral matte obsidian-charcoal studio gradient (zero blue cast, zero stars):
    #    Soft key-light lift at top-left (#404145) falling smoothly to deep charcoal
    #    at center-top (#242527), bottom-left (#1F2022), and bottom-center (#1A1B1E).
    spot_cx = cw * 0.08
    spot_cy = ch * 0.07
    spot_rx = cw * 0.44
    spot_ry = ch * 0.62

    for y in range(ch):
        ty = y / max(1, ch - 1)
        # Subtle vertical neutral charcoal falloff: #27282A top -> #1A1B1D bottom
        base_v = 39.0 - 13.5 * (ty ** 0.85)
        dy_s = (y - spot_cy) / spot_ry
        dy_s2 = dy_s * dy_s
        for x in range(cw):
            tx = x / max(1, cw - 1)
            dx_s = (x - spot_cx) / spot_rx
            # Smooth Gaussian studio top-left key light (#404145 peak)
            spot = math.exp(-(dx_s * dx_s + dy_s2) * 1.15)
            # Gentle secondary fill along left margin so left-side dark chrome feels rich
            left_fill = max(0.0, 1.0 - tx / 0.55)
            left_fill = left_fill * left_fill * (1.0 - 0.55 * ty)
            lum = base_v + spot * 25.0 + left_fill * 6.5
            # Barely perceptible cool-neutral studio tint (+1 B at midtones, R==G) matching mockup
            r = lum
            g = lum + 0.5
            b = lum + 2.5
            cpx[x, y] = (clamp_u8(int(round(r))), clamp_u8(int(round(g))), clamp_u8(int(round(b))))

    # 2. Extract foreground manga figure with crisp anti-aliased alpha matte (zero floating specks)
    gray = im.convert("L")
    alpha = build_manga_fg_alpha(gray, thresh=224)

    # Pure crisp neutral monochrome tone mapping (R == G == B: #040404 ink -> #F4F4F4 highlights)
    gpx = gray.load()
    toned = Image.new("RGB", gray.size)
    tpx = toned.load()
    gw, gh = gray.size
    for y in range(gh):
        for x in range(gw):
            v = gpx[x, y] / 255.0
            v = max(0.0, min(1.0, (v - 0.02) / 0.96))
            # Crisp ink blacks + clean bright whites matching pure monochrome artwork
            val = clamp_u8(int(round(3.0 + 241.0 * (v ** 0.97))))
            tpx[x, y] = (val, val, val)

    fg_rgba = toned.convert("RGBA")
    fg_rgba.putalpha(alpha)

    # Scale figure to ~94.5% height anchored right so BOTH of her eyes & face clear the
    # right edge of the centered OS cards cleanly while her left hair/skirt sits smoothly
    # behind the right ~18% of the frosted-glass cards and utility capsule (exact mockup framing).
    scale = (ch * 0.945) / gh
    fg_w = int(round(gw * scale))
    fg_h = int(round(gh * scale))
    fg_scaled = fg_rgba.resize((fg_w, fg_h), Image.Resampling.LANCZOS)

    pos_x = cw - fg_w + int(round(cw * 0.044))
    pos_y = ch - fg_h + int(round(ch * 0.010))

    fg_layer = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    fg_layer.paste(fg_scaled, (pos_x, pos_y), fg_scaled)

    # Smooth feather along far-left hair tips + upper-left baton tip into the matte charcoal
    # canvas (preserving crisp full opacity across her face, torso, dress, and right side).
    fpx = fg_layer.load()
    for y in range(ch):
        ty = y / float(ch)
        for x in range(cw):
            r, g, b, a = fpx[x, y]
            if a == 0:
                continue
            tx = x / float(cw)
            alpha_mul = 1.0
            # Soft left-edge fade where trailing hair strands enter center-left
            if tx < 0.74:
                u = max(0.0, min(1.0, (tx - 0.58) / 0.16))
                s = u * u * (3.0 - 2.0 * u)
                alpha_mul *= (0.18 + 0.82 * s)
            # Gentle top-left baton tip fade near the top header bar
            if ty < 0.12 and tx < 0.80:
                u = max(0.0, min(1.0, (ty - 0.03) / 0.09))
                s = u * u * (3.0 - 2.0 * u)
                alpha_mul *= (0.28 + 0.72 * s)
            if alpha_mul < 0.999:
                fpx[x, y] = (r, g, b, clamp_u8(int(round(a * alpha_mul))))

    out_rgba = Image.alpha_composite(canvas.convert("RGBA"), fg_layer)

    # 3. Silky smooth top & bottom neutral charcoal scrims so top-right "20:34 | [ ] ⚙"
    #    and bottom keycaps "[D] 设为默认" stay effortlessly readable with zero hard edges.
    scrim = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    scpx = scrim.load()
    for y in range(ch):
        ty = y / float(ch)
        top_a = 0.0
        if ty < 0.12:
            u = 1.0 - (ty / 0.12)
            top_a = (u * u) * 0.52
        bot_a = 0.0
        if ty > 0.80:
            u = (ty - 0.80) / 0.20
            bot_a = (u * u) * 0.78
        if top_a > 0.0 or bot_a > 0.0:
            for x in range(cw):
                tx = x / float(cw)
                a_here = top_a
                if bot_a > 0.0:
                    # Focus dark floor softly under the centered keycap legend [0.24..0.76],
                    # keeping the far-right anime boot & skirt crisp and untouched.
                    cx_d = max(0.0, 1.0 - abs(tx - 0.52) / 0.34)
                    cx_s = cx_d * cx_d * (3.0 - 2.0 * cx_d)
                    b_here = bot_a * (0.12 + 0.88 * cx_s)
                    if b_here > a_here:
                        a_here = b_here
                scpx[x, y] = (24, 25, 28, clamp_u8(int(a_here * 255.0)))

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
        for x in range(args.width):
            r, g, b = px[x, y]
            # Interleaved Gradient Noise (IGN) dither eliminates periodic 4x4 grid artifacts
            # when bilinearly upscaled 4x to 3048x2032 while keeping smooth matte charcoal banding-free.
            ign = (52.9829189 * ((0.06711056 * x + 0.00583715 * y) % 1.0)) % 1.0
            t = ign - 0.5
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
