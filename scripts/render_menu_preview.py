#!/usr/bin/env python3
"""
render_menu_preview.py - Compile and run tests/test_sharky_menu_host.c under
ASan+UBSan, then convert the native 3048x2032 PPM previews to crisp PNGs.

Usage:
  uv run --with pillow python3 scripts/render_menu_preview.py --out-dir <dir>
"""
from __future__ import annotations

import argparse
import subprocess
import tempfile
from pathlib import Path
from PIL import Image


def main() -> int:
    ap = argparse.ArgumentParser(description="Build/run host menu test & export 3048x2032 PNG previews")
    ap.add_argument("--out-dir", type=Path, required=True, help="Directory to write PNG previews")
    ap.add_argument("--no-sanitize", action="store_true", help="Compile without ASan/UBSan")
    args = ap.parse_args()

    repo_root = Path(__file__).resolve().parents[1]
    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="sharky_menu_preview_") as td:
        tdir = Path(td)
        exe = tdir / "test_sharky_menu_host"
        cmd = [
            "clang",
            "-O2" if args.no_sanitize else "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{repo_root / 'Include'}",
            str(repo_root / "tests" / "test_sharky_menu_host.c"),
            "-o",
            str(exe),
        ]
        if not args.no_sanitize:
            cmd.insert(1, "-fsanitize=address,undefined")
        print("[BUILD]", " ".join(cmd))
        subprocess.check_call(cmd)
        subprocess.check_call([str(exe), str(tdir)])

        for ppm_name in (
            "preview_12g_512g_zh.ppm",
            "preview_16g_1tb_zh_hyperos.ppm",
            "preview_16g_1tb_en.ppm",
            "preview_12g_512g_win_macos_zh.ppm",
            "preview_12g_512g_win_sel_macos_zh.ppm",
            "preview_16g_1tb_win_macos_en.ppm",
        ):
            src = tdir / ppm_name
            dst = out_dir / ppm_name.replace(".ppm", ".png")
            with Image.open(src) as im:
                im.save(dst, format="PNG", optimize=True)
            print(f"[PNG] Wrote {dst} ({im.size[0]}x{im.size[1]}, {dst.stat().st_size:,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
