#!/usr/bin/env python3
"""Build or verify the RecompStore ZIP from an already verified local setup."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import tempfile
import zipfile
from launch_art import BACKDROPS

ROOT = Path(__file__).resolve().parents[1]
TITLE = "PPSA94042"
RUNTIME = ("eboot.bin", "sce_module/libc.prx", "sce_sys/icon0.png", "sce_sys/param.json", *BACKDROPS)
TEXT = ("README.txt", "LICENSE.txt", "THIRD-PARTY.txt")
MEMBERS = tuple(f"{TITLE}/{name}" for name in RUNTIME + TEXT)


def require(ok, message):
    if not ok:
        raise ValueError(message)


def regular(path):
    info = path.lstat()
    require(not stat.S_ISLNK(info.st_mode) and
            not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
            f"Linked input refused at {path}")
    return info


def check_tree(folder):
    require(stat.S_ISDIR(regular(folder).st_mode), "Missing setup directory")
    expected = set(RUNTIME) | {"sce_sys", "sce_module"}
    for path in folder.rglob("*"):
        name = path.relative_to(folder).as_posix()
        require(name in expected, f"Unexpected setup entry {name}")
        info = regular(path)
        if name in RUNTIME:
            require(stat.S_ISREG(info.st_mode) and info.st_size > 0, f"Invalid file {name}")
        else:
            require(stat.S_ISDIR(info.st_mode), f"Invalid directory {name}")
        expected.remove(name)
    require(not expected, f"Missing setup entries {sorted(expected)}")


def version_for(meta, wire, program):
    require(meta.get("titleId") == TITLE and meta.get("attribute3") == 524352, "Wrong title or HFR flag")
    value = meta.get("contentVersion", "")
    require(re.fullmatch(r"\d{2}\.\d{3}\.\d{3}", value), "Invalid content version")
    version = ".".join(str(int(v)) for v in value.split("."))
    require(f'#define REPORT_VERSION "{version}"' in wire, "Update REPORT_VERSION for this release")
    for marker in (f"mkdd-ps5/{version}", "kart.callmebrado.xyz", "GX OpenGL requested"):
        require(marker.encode() in program, f"Missing production marker {marker}")
    for marker in (b"PS5Bench", b"Grid19P", b"study-3ac7", b"cert19-74b", b"verify-d181",
                   b"setup-test-d181", b"172.30.0.", b"127.0.0.1:31948"):
        require(marker not in program, "Test or private network configuration in executable")
    return version


def read(path):
    return Path(path).read_text(encoding="utf-8-sig").strip()


def notices():
    # Only text licenses and attribution. Never include a toolchain directory.
    gl = Path(".local/opengl")
    parts = [
        ("GameCube runtime and recompilation tools", read("docs/GCN-LICENSE.txt")),
        ("PS5 OpenGL 1.0.2", read(gl / "THIRD_PARTY_NOTICES.md")),
        ("Mbed TLS 3.6.8", read(".local/mbedtls-3.6.8/LICENSE")),
        ("DejaVu Sans", read("src/ui/osk_font.h").split("*/", 1)[0][2:]),
        ("PS5 platform and runtime sources", read(".local/toolchain/SOURCES.txt")),
    ]
    for name in ("OpenGNM-PSBC.txt", "OpenGNM.txt", "SPIRV-Headers.txt", "Vulkan-Headers.txt",
                 "Mesa/MIT", "Mesa/BSL-1.0", "Mesa/SGI-B-2.0", "Mesa/Apache-2.0",
                 "Mesa/GPL-1.0-or-later", "Mesa/GPL-2.0-only", "Mesa/exceptions/Linux-Syscall-Note"):
        parts.append((f"LICENSES/{name}", read(gl / "LICENSES" / name)))
    for name in ("stb_image.h", "bcdec.h"):
        header = read("src/third_party/" + name)
        start = header.index("ALTERNATIVE A - MIT License")
        parts.append((name, header[start:header.index("ALTERNATIVE B", start)].rstrip("-\n ")))
    return "\n\n".join(f"{title}\n{'-'*len(title)}\n{body}" for title, body in parts) + "\n"


def inputs():
    folder = Path("build/setup") / TITLE
    check_tree(folder)
    subprocess.run([sys.executable, "-B", "build.py", "--check"], check=True)
    files = {name: (folder / name).read_bytes() for name in RUNTIME}
    require(files["sce_sys/param.json"] == Path("platform/param.json").read_bytes(),
            "Rebuild after changing PS5 metadata")
    require(files["sce_sys/icon0.png"] == Path(".local/icon0.png").read_bytes(),
            "Use a custom store icon instead of the local disc banner")
    version = version_for(json.loads(files["sce_sys/param.json"]), read("src/reports/wire.h"), files["eboot.bin"])
    files["LICENSE.txt"] = Path("LICENSE").read_bytes()
    files["THIRD-PARTY.txt"] = notices().encode()
    docs = {}
    for name in ("README.txt", "release-notes.md", "submission.md"):
        body = (read("docs/store/" + name).format(version=version) + "\n").encode()
        if name == "README.txt":
            files[name] = body
        else:
            docs[name] = body
    return version, files, docs


def write_zip(path, files):
    require(set(files) == set(RUNTIME + TEXT), "Only the port and its notices can be packaged")
    with zipfile.ZipFile(path, "w", allowZip64=False) as z:
        for name in RUNTIME + TEXT:
            item = zipfile.ZipInfo(f"{TITLE}/{name}", (1980, 1, 1, 0, 0, 0))
            item.create_system = 3
            mode = 0o755 if name.endswith((".bin", ".prx")) else 0o644
            item.external_attr = (stat.S_IFREG | mode) << 16
            z.writestr(item, files[name], zipfile.ZIP_DEFLATED, compresslevel=9)


def verify_zip(path, files):
    with zipfile.ZipFile(path) as z:
        require(tuple(z.namelist()) == MEMBERS and not z.comment, "Unexpected ZIP structure")
        for item in z.infolist():
            expected = files[item.filename.split("/", 1)[1]]
            require(item.compress_type == zipfile.ZIP_DEFLATED and stat.S_ISREG(item.external_attr >> 16)
                    and not (item.flag_bits & 1) and not item.extra and not item.comment,
                    f"Invalid ZIP metadata for {item.filename}")
            require(item.file_size == len(expected) and z.read(item) == expected,
                    f"ZIP content mismatch for {item.filename}")
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Verify existing release files only")
    args = parser.parse_args()
    os.chdir(ROOT)
    version, files, docs = inputs()
    out = Path("build/release") / version
    archive = f"{TITLE}-{version}.zip"
    if not args.check:
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            path = Path(temp) / archive
            write_zip(path, files)
            verify_zip(path, files)
            path.replace(out / archive)
    digest = verify_zip(out / archive, files)
    docs["SHA256SUMS"] = f"{digest}  {archive}\n".encode("ascii")
    for name, content in docs.items():
        path = out / name
        if not args.check:
            path.write_bytes(content)
        require(path.read_bytes() == content, f"Stale release file {name}")
    print(f"Verified {len(MEMBERS)} files in {(out / archive).resolve()}")
    print(docs["SHA256SUMS"].decode().strip())


if __name__ == "__main__":
    main()
