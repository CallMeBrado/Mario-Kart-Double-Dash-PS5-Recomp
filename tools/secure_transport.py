"""Fetch and compile the same Mbed TLS client for the PS5 and Linux tests."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
RELEASE = "mbedtls-3.6.8"
URL = f"https://github.com/Mbed-TLS/mbedtls/releases/download/{RELEASE}/{RELEASE}.tar.bz2"
SHA256 = "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b"
SOURCE = Path(".local") / RELEASE
PORT = Path("tools/tls")


def flags():
    """These options must also be used by any C file including TLS headers."""
    return [f"-I{SOURCE}/include", f"-I{PORT}", '-DMBEDTLS_USER_CONFIG_FILE="mkdd_tls.h"']


def prepare():
    SOURCE.parent.mkdir(parents=True, exist_ok=True)
    package = Path(f"{SOURCE}.tar.bz2")
    if not package.is_file():
        with urllib.request.urlopen(URL, timeout=60) as response:
            content = response.read(8 * 1024 * 1024)
        if hashlib.sha256(content).hexdigest() != SHA256:
            raise ValueError("Mbed TLS release download failed its checksum")
        with tempfile.TemporaryDirectory(dir=SOURCE.parent) as stage:
            archive = Path(stage) / package.name
            archive.write_bytes(content)
            archive.replace(package)
    if hashlib.sha256(package.read_bytes()).hexdigest() != SHA256:
        raise ValueError(f"Unexpected checksum for {package}")
    stamp = SOURCE / ".verified"
    if stamp.is_file() and stamp.read_text() == SHA256:
        return
    with tarfile.open(package, "r:bz2") as archive:
        for member in archive:
            if member.isfile() and member.name.startswith(
                    (f"{RELEASE}/include/", f"{RELEASE}/library/", f"{RELEASE}/LICENSE")):
                archive.extract(member, SOURCE.parent, filter="data")
    stamp.write_text(SHA256)


def build(target="ps5", config=Path(".local/guest.json"), jobs=None):
    """Run from the repository root. Return a single archive for the link group."""
    if target not in ("ps5", "host"):
        raise ValueError(f"Unknown TLS target {target}")
    prepare()
    out = Path("build/tls") / target
    out.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    for key in ("TEMP", "TMP", "TMPDIR", "ZIG_LOCAL_CACHE_DIR", "ZIG_GLOBAL_CACHE_DIR"):
        path = ROOT / ".local" / key.lower()
        path.mkdir(exist_ok=True)
        env[key] = str(path)

    if target == "ps5":
        cfg = json.loads(Path(config).read_text(encoding="utf-8-sig"))
        sdk, zig = (Path(cfg[key]).resolve() for key in ("sdk", "zig"))
        cc = [zig, "clang", "-resource-dir", zig.parent / "lib",
              "-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default",
              "-isysroot", sdk, "-isystem", sdk / "target/include",
              "-fno-stack-protector", "-fno-plt", "-femulated-tls", "-march=znver2",
              "-D__ORBIS__", "-D__PROSPERO__", "-D_BSD_SOURCE=1", "-D_XOPEN_SOURCE=700"]
        ar = [zig, "ar"]
    else:
        cc, ar = ["clang"], ["ar"]
    cc += ["-std=gnu11", "-O2", "-ffunction-sections", "-fdata-sections", "-fPIC",
           "-Isrc", *flags()]
    sources = sorted((SOURCE / "library").glob("*.c")) + [PORT / "game_platform.c"]
    archive = out / "libmbedtls.a"
    stamp = out / "compile.json"
    signature = json.dumps([SHA256, *map(str, cc)])
    if stamp.is_file() and stamp.read_text() == signature and archive.is_file():
        inputs = [Path(__file__), PORT / "mkdd_tls.h", Path("src/random_bytes.h"), *sources]
        if archive.stat().st_mtime_ns >= max(p.stat().st_mtime_ns for p in inputs):
            return archive

    def compile_one(source):
        obj = out / (source.stem + ".o")
        subprocess.run([*cc, "-c", source, "-o", obj], env=env, check=True)
        return obj

    with concurrent.futures.ThreadPoolExecutor(jobs or min(os.cpu_count() or 4, 12)) as pool:
        objects = list(pool.map(compile_one, sources))
    part = out / "libmbedtls.part"
    part.unlink(missing_ok=True)
    subprocess.run([*ar, "rcs", part, *objects], env=env, check=True)
    part.replace(archive)
    stamp.write_text(signature)
    return archive


if __name__ == "__main__":
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("ps5", "host"), default="ps5")
    parser.add_argument("--config", type=Path, default=Path(".local/guest.json"))
    parser.add_argument("-j", type=int)
    args = parser.parse_args()
    print(build(args.target, args.config, args.j))
