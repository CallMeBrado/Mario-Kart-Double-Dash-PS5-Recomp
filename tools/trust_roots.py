"""Prepare a pinned Mozilla CA snapshot for the console TLS client."""
# SPDX-License-Identifier: GPL-3.0-or-later
import hashlib
from pathlib import Path
import re
import urllib.request

SOURCE = "https://curl.se/ca/cacert-2026-12-03.pem"
SHA256 = "e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12"


def header(folder, pem):
    certs = re.findall(rb"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", pem, re.S)
    if not certs:
        raise ValueError("Empty trust store")
    folder.mkdir(parents=True, exist_ok=True)
    lines = ["static const unsigned char race_roots[] ="]
    for cert in certs:
        for line in cert.decode("ascii").splitlines():
            lines.append(f'"{line}\\n"')
    (folder / "race_roots.h").write_text("\n".join(lines) + ";\n", encoding="ascii")


def prepare():
    folder = Path("build/tls/roots")
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / "cacert.pem"
    if path.exists():
        pem = path.read_bytes()
    else:
        with urllib.request.urlopen(SOURCE, timeout=30) as f:
            pem = f.read(1024 * 1024)
    if hashlib.sha256(pem).hexdigest() != SHA256:
        raise ValueError("Unexpected CA snapshot checksum")
    if not path.exists():
        path.write_bytes(pem)
    header(folder, pem)
    return folder


if __name__ == "__main__":
    print(prepare())
