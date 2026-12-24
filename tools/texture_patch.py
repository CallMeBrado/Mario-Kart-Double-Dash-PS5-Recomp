#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Add Dolphin pack matching to a build-local copy of the pinned GX decoder."""
from pathlib import Path
import sys


def generate(output):
    runtime = Path(__file__).resolve().parents[1] / ".local/dd/gcn-recomp/runtime"
    code = (runtime / "gx/texture.cpp").read_text(encoding="utf-8")

    def patch(old, new):
        nonlocal code
        if code.count(old) != 1:
            raise SystemExit(f"Unexpected GX texture source near {old!r}. Check the pinned revision.")
        code = code.replace(old, new)

    patch('#include "../runtime.h"', '#include "runtime.h"\n#include "texnames.h"')
    for name in ("gx.h", "texture.h", "render.h"):
        patch(f'#include "{name}"', f'#include "gx/{name}"')
    # At this point src has advanced past the last mip. Only run on a
    # cache miss for a RAM texture, never on an EFB copy or its palette.
    anchor = "    e.variants.push_back({pal_hash, td});"
    patch(anchor, """    if (hd::enabled()) {
        char stem[64];
        if (hd::texture_name(stem, p, src - total, texture_size_bytes(p.fmt, p.width, p.height),
                             pal, tlut_entries))
            hd::replace(*td, stem);
    }
""" + anchor)

    output.parent.mkdir(parents=True, exist_ok=True)
    data = code.encode()
    if not output.exists() or output.read_bytes() != data:
        output.write_bytes(data)


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
