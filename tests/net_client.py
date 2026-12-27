# SPDX-License-Identifier: GPL-3.0-or-later
"""Run from the project root with python3 -B tests/net_client.py in WSL."""
import asyncio
from contextlib import closing
import hashlib
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from online.server import Relay


async def run_clients(root, handler, racers, done, mode=3):
    async with await asyncio.start_server(handler, "127.0.0.1", 0, limit=128) as listener:
        port = listener.sockets[0].getsockname()[1]
        peers = []
        try:
            for racer in racers:
                peers.append(await asyncio.create_subprocess_exec(
                    root / "client", str(port), str(racer), str(done), str(mode), cwd=root))
            codes = await asyncio.wait_for(asyncio.gather(*(p.wait() for p in peers)), 15)
            if any(codes):
                raise RuntimeError(f"Client exit codes {codes}")
        finally:
            for peer in peers:
                if peer.returncode is None:
                    peer.kill()
                    await peer.wait()


async def handoff(root, relay):
    async with await asyncio.start_server(relay.client, "127.0.0.1", 0, limit=128) as listener:
        peer, writer = await asyncio.open_connection(*listener.sockets[0].getsockname())
        try:
            writer.write(b"HELLO 7 00000000000000000000000000000000 4669727374 8 1 2 3 3\n")
            state = await peer.readline()
            assert state.startswith(b"STATE 2 0 0 8 1 ")
            fourth = state.split()[11]
            client = asyncio.create_task(run_clients(root, relay.client, [1], 3))
            try:
                assert (await peer.readline()).startswith(b"STATE 2 60 0 8 2 ")
                assert (await peer.readline()).endswith(b"526163657230303030303031 1 0 4 7 8 0\n")
                room, = relay.rooms
                room.deadline = -1
                room.heartbeat()
                assert (await peer.readline()).startswith(b"STATE 3 120 0 2 2 " + fourth + b" ")
                writer.write(b"READY\n")
                assert (await peer.readline()).startswith(b"STATE 4 ")
                writer.write(b"PAD 0 10\nPAD 1 11\nPAD 2 12\n")
                for t in range(3):
                    assert (await peer.readline()).startswith(f"FRAME {t} ".encode())
            finally:
                writer.close()
                await client
        finally:
            writer.close()


async def follow(root, relay):
    async with await asyncio.start_server(relay.client, "127.0.0.1", 0, limit=128) as listener:
        reader, writer = await asyncio.open_connection(*listener.sockets[0].getsockname())
        try:
            writer.write(b"HELLO 7 " + b"a"*32 + b" 416e6e 8 7 8 0 3 HOST STATS RULES CUPS L A\n")
            assert (await reader.readline()).startswith(b"ROOM ")
            room, = relay.rooms
            guest = hashlib.sha256(b"%032x" % 1).digest()
            relay.people.register(guest, "Racer0000001")
            (root / "friend").write_text(str(relay.people.register(room.players[0].key, "Ann")))
            with relay.db:
                relay.db.executemany("INSERT INTO contacts VALUES(?,?,1)",
                                     [(guest, room.players[0].key), (room.players[0].key, guest)])
            await run_clients(root, relay.client, [1], 9)
        finally:
            writer.close()


async def test(root):
    subprocess.run(["clang", "-std=gnu11", "-pthread", "-O2", "-Isrc",
                    "tests/net_client.c", "src/net_client.c", "-o", root / "client"],
                   env=dict(os.environ, TMPDIR=str(root)), check=True)
    # Reopen the DB and change connection order to check identity across races.
    for done, racers in enumerate((range(1, 9), range(8, 0, -1), [8])):
        with closing(sqlite3.connect(root / "relay.sqlite3")) as db:
            await run_clients(root, Relay(db).client, racers, done)
    with closing(sqlite3.connect(root / "relay.sqlite3")) as db:
        relay = Relay(db)
        await run_clients(root, relay.client, [1,8], 6)
        assert not relay.keys and not relay.rooms and not db.total_changes
    for mode in (4, 7, 6):  # Balloon Battle, Shine Thief, Bob-omb Blast
        with closing(sqlite3.connect(":memory:")) as db:
            await run_clients(root, Relay(db).client, range(1, 5), 0, mode)
    async def rematch(mode, cup=False):
        sub = root / ("grand-prix" if cup else str(mode))
        sub.mkdir()
        os.link(root / "client", sub / "client")
        with closing(sqlite3.connect(":memory:")) as db:
            relay = Relay(db)
            async def heartbeat():
                while True:
                    await asyncio.sleep(.1)
                    for room in relay.rooms:
                        if room.phase:
                            room.heartbeat()
            ticker = asyncio.create_task(heartbeat())
            try:
                if cup:
                    await run_clients(sub, relay.client, [1], 7)
                else:
                    await run_clients(sub, relay.client, [1, 2], 5, mode)
            finally:
                ticker.cancel()
                await asyncio.gather(ticker, return_exceptions=True)

    async def public_rounds(mode):
        with closing(sqlite3.connect(":memory:")) as db:
            relay=Relay(db)
            async def sequence():
                while not relay.rooms:
                    await asyncio.sleep(.01)
                room,=relay.rooms
                for count in (2,3):
                    while len(room.players)!=count or not all(p.vote for p in room.players):
                        await asyncio.sleep(.01)
                    room.deadline=-1
                    room.heartbeat()
                    if count==2:
                        while room.phase!=5:
                            await asyncio.sleep(.01)
                        late=asyncio.create_task(run_clients(root,relay.client,[3],10,mode))
                        while not room.waiting:
                            await asyncio.sleep(.01)
                        await asyncio.sleep(.2)
                        room.deadline=-1
                        room.heartbeat()
                await late
            await asyncio.wait_for(asyncio.gather(run_clients(root,relay.client,[1,2],10,mode),
                                                  sequence()),12)
    await asyncio.gather(*(public_rounds(mode) for mode in (3,4,6,7)))
    await asyncio.gather(rematch(3,cup=True), *(rematch(mode) for mode in (3,4,6,7)))
    with closing(sqlite3.connect(":memory:")) as db:
        await asyncio.wait_for(handoff(root, Relay(db)), 15)
    with closing(sqlite3.connect(":memory:")) as db:
        await run_clients(root, Relay(db).client, [1], 4)
    with closing(sqlite3.connect(":memory:")) as db:
        relay = Relay(db)
        await run_clients(root, relay.client, [1], 8)
        assert not relay.rooms and not relay.keys
    with closing(sqlite3.connect(":memory:")) as db:
        await follow(root, Relay(db))

    async def bad_count(reader, writer):
        assert await reader.readline() == b"COUNT\n"
        writer.write(b"ONLINE 9999\n")
        writer.close()

    await run_clients(root, bad_count, [0], 4)

    async def invalid(reader, writer):
        await reader.readline()
        # The roster claims a level inconsistent with the reported XP.
        writer.write(b"STATE 2 0 0 8 1 0 0 13 4 9 7 526163657230303030303030 100 0 0 7 8 0\n")
        writer.close()

    async def timeout(reader, writer):
        await reader.readline()
        writer.write(b"ERROR TIMEOUT\n")
        writer.close()

    await run_clients(root, invalid, [0], 0)
    await run_clients(root, timeout, [0], 1)
    await run_clients(root, invalid, [0], 6)
    for bad in [b"CAREER 0 1 1", b"MY_STATS 10000 1 1", b"MY_STATS 25 1 2"]:
        async def invalid_stats(reader, writer):
            assert await reader.readline() == b"PROFILE " + b"0"*32 + b"\n"
            writer.write(b"PROFILE 0 0 0 0 1 0 0 0 0 0 0\n")
            writer.write(bad + b" 0"*10 + b"\n")
            writer.close()

        await run_clients(root, invalid_stats, [0], 6)

    # V6 requires arena IDs in 1–6 and a matching mode suffix.
    for last, suffix in [(7, " 4"), (6, " 7"), (6, "")]:
        async def invalid_battle(reader, writer):
            hello = (await reader.readline()).split()
            writer.write(b"STATE 2 0 0 4 1 0 0 1 3 5 %d %s 1 0 0 7 8 0%s\n"
                         % (last, hello[3], suffix.encode()))
            writer.close()

        await run_clients(root, invalid_battle, [0], 0, 4)
    print("Native relay tests passed for eight racers, custom Grand Prix, all three battles, XP reload, partial grid, CPU handoff and errors.")


if __name__ == "__main__":
    out = Path("build/tests").resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        asyncio.run(test(Path(tmp)))
