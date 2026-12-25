"""Build and verify the local PS5 test folder. Never contacts a console."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import sys
import shutil
from tools import launch_art

ROOT = Path(__file__).resolve().parent
TITLE = Path("build/title/PPSA94042")
SETUP = Path("build/setup/PPSA94042")
CONFIG = Path(".local/guest.json")


def python(*args):
    subprocess.run([sys.executable, "-B", *map(str, args)], check=True)


def check(verify_only):
    cfg = json.loads(CONFIG.read_text(encoding="utf-8-sig"))
    sdk = Path(cfg["sdk"])
    native = Path(cfg.get("native_tool", sdk.parent / "ps5-native-tool.exe"))
    manifest = json.loads(Path("build/recomp.json").read_text())
    runtime = ["eboot.bin", "sce_sys/param.json", "sce_sys/icon0.png", "sce_module/libc.prx"]
    if launch_art.SOURCE.is_file() or any((TITLE / f).exists() for f in launch_art.BACKDROPS):
        launch_art.validate(TITLE)
        runtime.extend(launch_art.BACKDROPS)
    files = [*runtime, "game/game.iso"]
    digests = {}
    for name in files:
        path = TITLE / name
        if not path.is_file() or not path.stat().st_size:
            raise SystemExit(f"Missing or empty {path}")
        with path.open("rb") as f:
            digests[name] = hashlib.file_digest(f, "sha256").hexdigest()
        if name != "game/game.iso":
            target = SETUP / name
            if not verify_only:
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(path, target)
            with target.open("rb") as f:
                if hashlib.file_digest(f, "sha256").hexdigest() != digests[name]:
                    raise SystemExit(f"Setup build differs from the full build at {name}")
    if any(path.is_file() and path.relative_to(SETUP).as_posix() not in runtime
           for path in SETUP.rglob("*")):
        raise SystemExit("Unexpected file in the ISO-free setup folder")
    if digests["game/game.iso"] != manifest["sha256"]:
        raise SystemExit("Staged disc differs from the verified image")
    params = json.loads((TITLE / "sce_sys/param.json").read_text())
    if params["titleId"] != TITLE.name or params["attribute3"] != 524352:
        raise SystemExit("Unexpected title ID or HFR metadata")
    with (TITLE / "sce_sys/icon0.png").open("rb") as f:
        if f.read(24) != bytes.fromhex("89504e470d0a1a0a0000000d494844520000020000000200"):
            raise SystemExit("Missing 512 x 512 PNG")
    info = subprocess.check_output([native, "self", "--inspect", "--file", TITLE / "eboot.bin"],
                                   text=True, stderr=subprocess.STDOUT)
    if "integrity: valid" not in info:
        raise SystemExit("SELF verification failed\n" + info)
    out = Path("build/PPSA94042.sha256")
    checksums = "".join(f"{value}  {name}\n" for name, value in digests.items())
    if verify_only:
        if not out.exists() or out.read_text() != checksums:
            raise SystemExit("Title folder differs from its recorded build checksums.")
    else:
        out.write_text(checksums, encoding="ascii")
    print(f"Verified {len(files)} files, disc SHA-256 and SELF integrity.\n{TITLE.resolve()}")
    print(f"Verified browser setup build without an ISO.\n{SETUP.resolve()}")


if __name__ == "__main__":
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iso", type=Path)
    parser.add_argument("--check", action="store_true", help="Verify an existing build only")
    backend = parser.add_mutually_exclusive_group()
    backend.add_argument("--opengl", action="store_true", help="Require the PS5 OpenGL SDK")
    backend.add_argument("--software", action="store_true", help="Use only the CPU renderer and VideoOut")
    parser.add_argument("-j", type=int, default=min(12, os.cpu_count() or 4))
    args = parser.parse_args()
    if not CONFIG.exists():
        raise SystemExit("See README.md for the local PS5 toolchain paths.")
    if not args.check:
        installed = Path(".local/opengl/sdk/lib/libPS5OpenGL.a").is_file()
        if args.opengl and not installed:
            parser.error("Install the PS5 OpenGL SDK with python -B tools/opengl.py")
        graphics = ["--opengl"] if installed and not args.software else []
        print("PS5 graphics:", "OpenGL + software fallback" if graphics else "software only", flush=True)
        python("tools/guest.py", "prepare", *(["--iso", args.iso] if args.iso else []))
        python("tools/icon.py")
        if launch_art.SOURCE.is_file():
            python("tools/launch_art.py")
        python("tools/embed_setup.py")
        python("tools/guest.py", "ps5", "-j", args.j, *graphics)
        python("tools/ps5.py", "--guest", "build/ps5/guest.a", *graphics)
    check(args.check)
