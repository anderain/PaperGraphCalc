#!/usr/bin/env python3
"""Regenerate app/sprites.c/h from the BMP sources in this directory.

Run this after adding or changing an icon, before building the firmware or
the SDL executable:

    python app/assets/gen_sprites.py

Set the CC environment variable if gcc is not on PATH, for example:

    set CC=C:\\path\\to\\gcc.exe
"""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TOOL_SRC = ROOT / "tool" / "sprite_1bpp.c"
OUT_C = HERE.parent / "sprites.c"
OUT_H = HERE.parent / "sprites.h"

# symbol name -> BMP file in this directory
IMAGES = [
    ("SPR_MENU_MAIN",     "main.bmp"),
    ("SPR_MENU_2D",       "2d.bmp"),
    ("SPR_MENU_3D",       "3d.bmp"),
    ("SPR_MENU_IMPLICIT", "imp.bmp"),
    ("SPR_MENU_WIN",      "win.bmp"),
    ("SPR_MENU_INFO",     "info.bmp"),
    ("SPR_MENU_PROGRAM",  "program.bmp"),
    ("SPR_MENU_SETTING",  "setting.bmp"),
    ("SPR_SET_CLEAR",     "recycle-bin.bmp"),
    ("SPR_SET_DELETE",    "card.bmp"),
    ("SPR_SET_POWER",     "shutdown.bmp"),
    ("SPR_PGC_LOG_SMALL", "pgc-log-small.bmp"),
    ("SPR_PGC_LOG_LARGE", "pgc-log-large.bmp"),
    ("SPR_POWER",         "power.bmp"),
    ("SPR_GO_BACK",       "go-back.bmp"),
    ("SPR_REFRESH",       "refresh.bmp"),
]


def compiler():
    cc = os.environ.get("CC")
    if cc:
        return cc
    for name in ("gcc", "cc"):
        path = shutil.which(name)
        if path:
            return path
    return None


def main():
    cc = compiler()
    if cc is None:
        print("error: no C compiler found; set CC (e.g. C:\\path\\to\\gcc.exe)", file=sys.stderr)
        return 1
    if not TOOL_SRC.is_file():
        print(f"error: missing {TOOL_SRC}", file=sys.stderr)
        return 1

    missing = [name for _, name in IMAGES if not (HERE / name).is_file()]
    if missing:
        print("error: missing image(s): " + ", ".join(missing), file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory(prefix="papersprites_") as tmp:
        exe = Path(tmp) / ("sprite_1bpp.exe" if os.name == "nt" else "sprite_1bpp")
        subprocess.run([cc, "-O2", str(TOOL_SRC), "-o", str(exe)], check=True)

        cmd = [str(exe), str(OUT_C), str(OUT_H)]
        for symbol, name in IMAGES:
            cmd += [str(HERE / name), symbol]
        subprocess.run(cmd, check=True, cwd=str(ROOT))

    print(f"generated {OUT_C}")
    print(f"generated {OUT_H}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
