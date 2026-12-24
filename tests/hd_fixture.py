# SPDX-License-Identifier: GPL-3.0-or-later
"""Create a tiny Dolphin archive of solid colors for the native loader tests."""
from pathlib import Path
import struct
import sys
from zipfile import ZipFile, ZIP_DEFLATED
import zlib


def png(side, rgba):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">2I5B", side, side, 8, 6, 0, 0, 0)
    image = (b"\0" + bytes(rgba) * side) * side
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(image)) + chunk(b"IEND", b""))


def dds():
    # BC7 mode 6, equal endpoints with zero p-bits and all indices zero.
    def block(red):
        bits = 1 << 6
        for i, channel in enumerate((red, 32, 48, 254)):
            bits |= (channel >> 1) * 129 << (7 + i * 14)
        return bits.to_bytes(16, "little")

    header = [0] * 37
    header[0:8] = [0x20534444, 124, 0xa1007, 4, 8, 32, 1, 4]
    header[19:22] = [32, 4, 0x30315844]
    header[27] = 0x401008
    header[32:37] = [98, 3, 0, 1, 0]
    # 8x4 has two distinct blocks. 4x2, 2x1, and 1x1 each have a partial block.
    return struct.pack("<37I", *header) + b"".join(block(i) for i in (16, 18, 20, 22, 24))


def main(directory):
    directory.mkdir(exist_ok=True, parents=True)
    with ZipFile(directory / "textures.zip", "w", ZIP_DEFLATED) as pack:
        stem = "tex1_2x2_m_0123456789abcdef_14"
        pack.writestr(f"GM4/AiUpscaled/{stem}.png", png(4, (0, 0, 0, 0)))
        for level, suffix in enumerate(("", "_mip1", "_mip2")):
            pack.writestr(f"GM4/A_ReRendered/{stem}_arb{suffix}.png",
                          png(4 >> level, (1 + level, 2, 3, 128)))
        pack.writestr("GM4/tex1_4x2_m_fedcba9876543210_14.dds", dds())


if __name__ == "__main__":
    main(Path(sys.argv[1]))
