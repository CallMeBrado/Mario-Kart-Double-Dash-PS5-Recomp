# SPDX-License-Identifier: GPL-3.0-or-later
"""Opt-in real guest test. Run python3 -B tests/net_race.py in WSL after building host.

By default two game instances use a private loopback relay. With --peer IP PORT,
leave one seat for an external client. Override the local client count with --count.
"""
import argparse
from contextlib import ExitStack
import ipaddress
import os
from pathlib import Path
import socket
import shutil
import subprocess
import sys
import tempfile
import time


def build(root, env):
    for unit in sorted(Path("src").glob("*.c")):
        subprocess.run(["clang", "-std=gnu11", "-O2", "-DMKDD_GUEST", "-Isrc",
                        "-c", unit, "-o", root / (unit.stem + ".o")], env=env, check=True)
    exe = root / "net_race"
    subprocess.run(["clang++", "-std=c++20", "-O2", "-pthread", "-fuse-ld=lld",
                    "-Isrc", "-I.local/dd/gcn-recomp/runtime", "tests/net_race.cpp",
                    "-Wl,--gc-sections,--wrap=fn_8000A260,--wrap=net_grid,@tools/guest_hooks.txt",
                    *sorted(root.glob("*.o")), "build/host/guest.a", "-o", exe],
                   env=env, check=True)
    return exe


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def test(root, peer, racers, count, ticks, drop, mode, private, mod_zip=None):
    game = Path("build/title/PPSA94042/game").resolve()
    if not (game / "game.iso").is_file():
        raise SystemExit("Stage the local game image before running the race test.")
    env = dict(os.environ, TMPDIR=str(root))
    exe = build(root, env)
    with ExitStack() as stack:
        if peer:
            host, port = str(ipaddress.IPv4Address(peer[0])), int(peer[1])
        else:
            host = "127.0.0.1"
            with socket.socket() as sock:
                sock.bind((host, 0))
                port = sock.getsockname()[1]
            server = subprocess.Popen([sys.executable, "-B", "online/server.py", "--host", host,
                                       "--port", str(port), "--db", root / "profiles.sqlite3"],
                                      env=env, stdout=subprocess.PIPE, text=True)
            stack.callback(stop, server)
            if not server.stdout.readline().startswith("Listening on "):
                raise RuntimeError("Relay failed to start")
        clients = {}
        for index in range(count):
            name = f"Racer{index+1}"
            data = root / name
            data.mkdir()
            if index==0 and mod_zip:
                shutil.copyfile(mod_zip,data/"local-mod.zip")
            (data / "port-settings.ini").write_text(
                "render_height = 448\nresolution_chosen = 1\nframe_cap = 60\nfps_counter = 0\nanonymous_logs = 0\n")
            (data / "online-server.txt").write_text(f"{host} {port} {name}\n")
            cmd = [exe, game, name, "1" if peer else "0", str(racers), str(ticks), str(int(drop)), str(mode)]
            if private:
                cmd.append("host" if index == 0 else "join")
            client = subprocess.Popen(cmd, cwd=data, env=env)
            stack.callback(stop, client)
            clients[data] = client

        deadline = time.monotonic() + 185 + ticks / 40
        remaining = {d: p for d,p in clients.items() if not drop or d.name != "Racer1"}
        while not all((data / "ready").exists() for data in remaining):
            if any(p.poll() is not None for p in remaining.values()):
                raise RuntimeError(f"A client exited before all racers reached tick {ticks}")
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Race did not reach tick {ticks}")
            time.sleep(0.025)
        (root / "stop").touch()
        for p in clients.values():
            if p.wait(10):
                raise RuntimeError("Disconnected before all clients were ready")
        print(f"{len(remaining)} local client(s) reached tick {ticks} with {racers} karts.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--peer", nargs=2, metavar=("IP", "PORT"))
    modes = ["vs", "balloon", "shine", "bomb"]
    parser.add_argument("--mode", choices=modes, default="vs")
    parser.add_argument("--racers", "--players", type=int, choices=range(2, 9))
    parser.add_argument("--count", type=int, help="Number of local opponents when using --peer")
    parser.add_argument("--ticks", type=int, default=850)
    parser.add_argument("--private", action="store_true", help="Create a room and enter the invitation on each peer")
    parser.add_argument("--mod-zip", type=Path, help="Install a local course pack for player one and verify stock online play")
    parser.add_argument("--drop", action="store_true", help="Disconnect one peer at tick 600 and verify CPU handoff")
    args = parser.parse_args()
    if args.private and args.peer:
        parser.error("--private runs a self-contained loopback test")
    if args.racers is None:
        args.racers = 2 if args.mode == "vs" else 4
    if args.mode != "vs" and args.racers>4:
        parser.error("Battle Mode supports two to four players")
    if args.count is None:
        args.count = args.racers - int(bool(args.peer))
    elif not args.peer or not 1 <= args.count < args.racers:
        parser.error("--count requires --peer and must leave at least one open seat")
    if not 1 <= args.ticks <= 2**31-1:
        parser.error("--ticks must be a positive 32-bit integer")
    if args.drop and (args.count<2 or args.ticks<750):
        parser.error("--drop requires two local clients and at least 750 ticks")
    out = Path("build/net-race").resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as work:
        test(Path(work), args.peer, args.racers, args.count, args.ticks, args.drop, modes.index(args.mode), args.private, args.mod_zip)
