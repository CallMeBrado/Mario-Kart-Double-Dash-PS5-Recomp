# SPDX-License-Identifier: GPL-3.0-or-later
"""Independent single-key packs for OpenGL streaming and readback checks."""
from pathlib import Path
import struct
import sys
from zipfile import ZipFile, ZIP_DEFLATED
import zlib


def png(w, h, level):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">2I5B", w, h, 8, 6, 0, 0, 0)
    rows = b"".join(b"\0" + bytes((y & 255, y >> 8, level, 255)) * w for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main(root):
    # Odd edges stress BC7 partial blocks. Both top levels exceed 1 MiB.
    width, height = 1027, 1025
    levels = width.bit_length()
    stem = "GM4/HUD/tex1_128x128_m_123456789abcdef0_14"
    header = [0] * 37
    top_bytes = ((width + 3) // 4) * ((height + 3) // 4) * 16
    header[:8] = [0x20534444, 124, 0xa1007, height, width, top_bytes, 1, levels]
    header[19:22] = [32, 4, 0x30315844]
    header[27] = 0x401008
    header[32:] = [98, 3, 0, 1, 0]
    dds = bytearray(struct.pack("<37I", *header))
    for folder in ("png", "dds"):
        (root / folder).mkdir(parents=True, exist_ok=True)
    with ZipFile(root / "png/textures.zip", "w", ZIP_DEFLATED) as pack:
        for level in range(levels):
            w, h = max(1, width >> level), max(1, height >> level)
            suffix = f"_mip{level}" if level else ""
            pack.writestr(f"{stem}{suffix}.png", png(w, h, level))
            for row in range((h + 3) // 4):
                # BC7 mode 6, with a distinct byte pattern per row and mip.
                dds.extend(struct.pack("<4I", 0x40, row, level, 0) * ((w + 3) // 4))
    with ZipFile(root / "dds/textures.zip", "w", ZIP_DEFLATED) as pack:
        pack.writestr(stem + ".dds", dds)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
