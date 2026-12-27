# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from the root in WSL after building the host guest archive and staging the ISO.

python3 -B tests/save_boot.py
"""
import os
from pathlib import Path
import subprocess
import tempfile


def test(root):
    game = Path("build/title/PPSA94042/game").resolve()
    iso = game / "game.iso"
    assert iso.is_file()
    env = dict(os.environ, TMPDIR=str(root))
    exe = root / "save_boot"
    for unit in sorted(Path("src").glob("*.c")):
        subprocess.run(["clang", "-std=gnu11", "-O2", "-DMKDD_GUEST", "-Isrc",
                        "-c", unit, "-o", root / (unit.stem + ".o")], env=env, check=True)
    subprocess.run(["clang++", "-std=c++20", "-O2", "-pthread", "-fuse-ld=lld",
                    "-Isrc", "-I.local/dd/gcn-recomp/runtime", "tests/save_boot.cpp",
                    "-Wl,--gc-sections,--wrap=fn_8000A260,--wrap=fn_801D5A60,--wrap=fn_801D5CBC,@tools/guest_hooks.txt",
                    *sorted(root.glob("*.o")), "build/host/guest.a", "-o", exe],
                   env=env, check=True)

    def launch(user, mask, expected=None):
        action = "create" if expected is None else "load"
        subprocess.run([exe, str(user), str(mask), action, game], cwd=root,
                       env=env, check=True, timeout=60)
        card = root / "data/profiles" / f"{user:08x}" / "memcard_a.raw"
        raw = card.read_bytes()
        assert len(raw) == 524288 and b"GM4E01" in raw[0x2000:0x6000]
        if expected is not None:
            assert raw == expected
        return raw

    def fresh_data():
        data = root / "data"
        data.mkdir()
        (data / "port-settings.ini").write_text(
            "render_height = 448\nresolution_chosen = 1\nframe_cap = 60\nfps_counter = 0\nanonymous_logs = 0\n")
        return data

    # Produce a legacy fixture using a real game save in an isolated directory.
    data = fresh_data()
    original = launch(1, 1)
    data.rename(root / "fixture")
    data = fresh_data()
    legacy = data / "memcard_a.raw"
    legacy.write_bytes(original)
    launch(101, 1, original)
    second = launch(202, 2)
    assert second != original
    launch(101, 1, original)

    # Replace the title with an ISO-free installation. Only the persistent
    # data directory carries forward, including the browser-installed ISO.
    game = root / "updated-title/game"
    game.mkdir(parents=True)
    os.link(iso, data / "game.iso")
    launch(202, 2, second)
    launch(101, 1, original)
    assert legacy.read_bytes() == original
    print("Guest saves, legacy migration, separate unlocks and ISO-free update passed.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path("build").resolve(), prefix="save-test-") as out:
        test(Path(out))
