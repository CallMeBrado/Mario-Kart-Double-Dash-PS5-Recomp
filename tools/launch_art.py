#!/usr/bin/env python3
"""Pack a local 16:9 JPEG as the two PS5 launch backdrops."""
# SPDX-License-Identifier: GPL-3.0-or-later
# DDS layout follows CallMeBrado/Pokopia-PS5-Recomp's make-backdrop.py.
from pathlib import Path
import struct
import subprocess

SOURCE = Path(".local/mkdd-launch-source.jpg")
BACKDROPS = ("sce_sys/pic0.dds", "sce_sys/pic1.dds")
WIDTH, HEIGHT = 3840, 2160
BLOCK_BYTES = (WIDTH // 4) * (HEIGHT // 4) * 16


def header():
    # One BC7_UNORM surface, 2D, with straight alpha and no mip chain.
    return struct.pack("<4s36I", b"DDS ", 124, 0xa1007, HEIGHT, WIDTH, BLOCK_BYTES, 1, 1,
                       *([0] * 11), 32, 4, int.from_bytes(b"DX10", "little"),
                       *([0] * 5), 0x1000, 0, 0, 0, 0, 98, 3, 0, 1, 1)


def validate(folder):
    first, second = (folder / name for name in BACKDROPS)
    if not first.is_file() or not second.is_file():
        raise ValueError("Both launch backdrops must be present")
    data = first.read_bytes()
    if len(data) != 148 + BLOCK_BYTES or data[:148] != header() or data != second.read_bytes():
        raise ValueError("Expected identical 3840x2160 BC7 launch backdrops")


def pack(source, folder):
    import etcpak

    # FFmpeg performs the full-frame scale. Reject mismatched aspect ratios
    # instead of cropping or stretching the supplied artwork.
    rgba = subprocess.check_output([
        "ffmpeg", "-nostdin", "-v", "error", "-i", str(source), "-frames:v", "1",
        "-vf", f"scale={WIDTH}:{HEIGHT}:flags=lanczos+accurate_rnd+full_chroma_int:"
               "force_original_aspect_ratio=decrease,setsar=1",
        "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1",
    ])
    if len(rgba) != WIDTH * HEIGHT * 4:
        raise ValueError("Use a 16:9 image for the PS5 splash")
    blocks = etcpak.compress_bc7(rgba, WIDTH, HEIGHT)
    if len(blocks) != BLOCK_BYTES:
        raise ValueError("Invalid BC7 output size")
    dds = header() + blocks
    for name in BACKDROPS:
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        temp = target.with_suffix(".dds.part")
        temp.write_bytes(dds)
        temp.replace(target)
    validate(folder)
    print(f"Packed PS5 launch art at {WIDTH}x{HEIGHT}")


if __name__ == "__main__":
    pack(SOURCE, Path("build/title/PPSA94042"))
