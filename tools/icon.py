"""Pack the local PS5 tile, falling back to the staged GM4E01 disc banner."""
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
TITLE = ROOT / "build/title/PPSA94042"
CUSTOM = ROOT / ".local/icon0.png"
SIZE, SCALE = 512, 5
WIDTH, HEIGHT = 96, 32
MATTE = bytes((24, 32, 80))


def read_banner(iso):
    with iso.open("rb") as disc:
        header = disc.read(0x430)
        if len(header) < 0x430 or header[:6] != b"GM4E01":
            raise ValueError("Expected the staged GM4E01 disc")
        offset, size = struct.unpack_from(">II", header, 0x424)
        if not 12 <= size <= 0x100000:
            raise ValueError("Invalid disc file table size")
        disc.seek(offset)
        table = disc.read(size)
        if len(table) != size:
            raise ValueError("Truncated disc file table")
        count = struct.unpack_from(">I", table, 8)[0]
        if not 1 <= count <= size // 12:
            raise ValueError("Invalid disc file count")
        for i in range(1, count):
            name, offset, length = struct.unpack_from(">III", table, 12 * i)
            if name >> 24 or not table.startswith(b"opening.bnr\0", 12 * count + name):
                continue
            if length != 0x1960:
                raise ValueError("Unexpected opening.bnr length")
            disc.seek(offset)
            banner = disc.read(length)
            if len(banner) != length or banner[:4] != b"BNR1":
                raise ValueError("Invalid North American GameCube banner")
            return struct.unpack_from(">3072H", banner, 32)
    raise ValueError("No opening.bnr in the staged ISO")


def icon_png(texels):
    # GM4E01's RGB5A3 banner consists entirely of opaque 4x4 tiles. Expand
    # each texel by an integer factor, preserving the 3:1 aspect ratio.
    def pixel(x, y):
        tile = (y // 4) * (WIDTH // 4) + x // 4
        word = texels[16 * tile + 4 * (y % 4) + x % 4]
        if not word & 0x8000:
            raise ValueError("Unexpected translucent texel in GM4E01 banner")
        return bytes(((word >> shift) & 31) * 255 // 31 for shift in (10, 5, 0))

    # PNG filter byte zero on every scanline, 8-bit RGB.
    side = MATTE * ((SIZE - WIDTH * SCALE) // 2)
    blank = (b"\0" + MATTE * SIZE) * ((SIZE - HEIGHT * SCALE) // 2)
    data = bytearray(blank)
    for y in range(HEIGHT):
        line = b"".join(pixel(x, y) * SCALE for x in range(WIDTH))
        data.extend((b"\0" + side + line + side) * SCALE)
    data.extend(blank)

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload)))

    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(data, 9)) + chunk(b"IEND", b""))


def main():
    output = TITLE / "sce_sys/icon0.png"
    output.parent.mkdir(parents=True, exist_ok=True)
    if CUSTOM.is_file():
        data = CUSTOM.read_bytes()
        expected = b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIB", 13, b"IHDR", SIZE, SIZE, 8)
        if (not data.startswith(expected) or data[25:26] not in (b"\x02", b"\x06")
                or not data.endswith(b"\0\0\0\0IEND\xaeB\x60\x82")):
            raise ValueError(f"Expected a {SIZE} x {SIZE} 8-bit RGB or RGBA PNG at {CUSTOM}")
        source = "local title art"
    else:
        data = icon_png(read_banner(TITLE / "game/game.iso"))
        source = "local disc banner"
    output.write_bytes(data)
    print(f"Packed {output.name} from {source} ({SIZE} x {SIZE}).")


if __name__ == "__main__":
    main()
