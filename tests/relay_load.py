# SPDX-License-Identifier: GPL-3.0-or-later
"""Bounded loopback benchmark of the real WebSocket gateway, with disposable XP.

From the project root: python3 -B tests/relay_load.py
Or send this file on stdin to python -B - inside the relay image with --network none.
No external address, existing database or credentials are accepted.
"""
import argparse
import asyncio
import contextlib
import json
import math
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
from time import monotonic

from websockets.asyncio.client import connect
from websockets.exceptions import InvalidStatus

if Path("online/review.py").is_file():
    sys.path.insert(0, str(Path("online").resolve()))
from review import MANIFEST


def percent(values, fraction):
    return round(sorted(values)[math.ceil(len(values)*fraction)-1], 2)


async def message(ws, keyword, phase=None, next_frame=None):
    while True:
        line = (await asyncio.wait_for(ws.recv(), 4)).decode().strip().split()
        if line[0] == keyword and (phase is None or int(line[1]) == phase):
            return line
        if line[0] == "CAREER" and len(line)==14 and phase in (2,3,5):
            continue
        # The room clock continues until the last FINISH arrives. Still
        # enforce ordering for frames crossing the results broadcast.
        if next_frame is not None and line[:2] == ["FRAME", str(next_frame)] and len(line) == 10:
            next_frame += 1
            continue
        if line[0] != "STATE" or (phase is not None and int(line[1]) > phase):
            raise RuntimeError(f"Unexpected {line[0]} while waiting for {keyword} {phase}")


async def join(stack, address, group):
    async def player(i):
        ws = await stack.enter_async_context(connect(address, proxy=None, compression=None,
                                                     open_timeout=3, close_timeout=1))
        name = f"Test{group:02d}{i}".encode().hex()
        await ws.send(f"HELLO 8 {secrets.token_hex(16)} {name} 8 7 8 0 3 "
                      f"{secrets.token_hex(16)}\nDATA {MANIFEST} STATS\n".encode())
        await message(ws, "STATE", 2)
        await ws.send(b"VOTE 1\n")
        load = await message(ws, "STATE", 3)
        if load[4:6] != ["8", "8"] or load[6] != load[8]:
            raise RuntimeError("Incomplete race or incorrect vote")
        return int(load[3]), ws, load[7]

    room = sorted(await asyncio.gather(*(player(i) for i in range(8))))
    if [p[0] for p in room] != list(range(8)) or len({p[2] for p in room}) != 1:
        raise RuntimeError("Seats or seeds do not match")
    return [p[1] for p in room]


async def run_player(ws, group, seat, start, ticks, expected):
    pending = []
    window = asyncio.Semaphore(3)
    latency, gaps = [], []
    received, first, previous = 0, None, None

    async def drain():
        nonlocal previous, first, received
        while True:
            data = await ws.recv()
            if data.startswith(b"STATE 4 "):
                continue
            if data != expected[received]:
                raise RuntimeError(f"Wrong payload, peer loss or reordered tick in room {group}, tick {received}")
            break
        now = monotonic()
        latency.append((now-pending[received])*1000)
        window.release()
        if first is None:
            first = now
        if previous is not None:
            gaps.append((now-previous)*1000)
        previous = now
        received += 1

    async def receive():
        # Timestamp arrival independently of the simulated client's next
        # display deadline. The two buffered inputs aren't network delay.
        while received < ticks:
            await drain()

    async with asyncio.TaskGroup() as group_tasks:
        group_tasks.create_task(receive())
        for tick in range(ticks):
            # Two neutral frames, then the next input before consuming one.
            when = start + max(0, tick-2)/60
            if when > monotonic():
                await asyncio.sleep(when-monotonic())
            await window.acquire()
            value = 0 if tick < 2 else (tick*257+group*97+seat*13) & 0xff7f
            payload = f"PAD {tick} {value}\n"
            if tick % 30 == 0:
                payload += f"SYNC {tick} {group*100000+tick} {tick} {seat} {seat+1}\n"
            pending.append(monotonic())
            await ws.send(payload.encode())
    elapsed = previous - first
    await ws.send(b"FINISH 0\n")
    result = await message(ws, "STATE", 5, next_frame=ticks)
    if [int(v) for v in result[14::7]] != [50]+[25]*7:
        raise RuntimeError("Unexpected XP after finish")
    return elapsed, latency, gaps


def usage(pid):
    # The child runs the gateway only. The load generator is a separate process.
    path = Path("/proc") / str(pid)
    if not (path / "stat").is_file():
        return None, None
    fields = (path / "stat").read_text().split()
    seconds = (int(fields[13])+int(fields[14])) / os.sysconf("SC_CLK_TCK")
    peak = int((path / "status").read_text().split("VmHWM:")[1].split()[0])
    return seconds, round(peak/1024, 1)


async def stage(count, seconds, address, pid, limit):
    async with contextlib.AsyncExitStack() as stack:
        rooms = [await join(stack, address, n) for n in range(count)]
        overflow = None
        if count*8 == limit:
            try:
                async with connect(address, proxy=None, compression=None, open_timeout=3):
                    raise RuntimeError(f"Unexpected admission of client {limit+1}")
            except InvalidStatus as exc:
                overflow = exc.response.status_code
                if overflow != 503:
                    raise
        ticks = seconds*60
        expected = []
        for g in range(count):
            room = []
            for t in range(ticks):
                values = " ".join(str(0 if t < 2 else (t*257+g*97+i*13) & 0xff7f) for i in range(8))
                room.append(f"FRAME {t} {values}\n".encode())
            expected.append(room)

        async def ready(ws):
            await ws.send(b"READY\n")
            await message(ws, "STATE", 4)

        await asyncio.gather(*(ready(ws) for room in rooms for ws in room))
        before, _ = usage(pid)
        start = monotonic()
        # Stagger room clocks within one 60 Hz period as independent consoles do.
        tasks = [run_player(ws, g, seat, start+g/(count*60), ticks, expected[g])
                 for g, room in enumerate(rooms) for seat, ws in enumerate(room)]
        data = await asyncio.wait_for(asyncio.gather(*tasks), seconds*2+8)
        elapsed = monotonic()-start
        after, peak = usage(pid)
        latencies = [v for _, values, _ in data for v in values[6:]]
        gaps = [v for _, _, values in data for v in values[6:]]
        rates = [round((ticks-1)/max(row[0] for row in data[i:i+8]), 2)
                 for i in range(0, len(data), 8)]
        return dict(rooms=count, clients=count*8, seconds=seconds, ticks_per_race=ticks,
                    verified_frames=count*8*ticks, results=len(data), extra_client_http=overflow,
                    slowest_hz=min(rates), fastest_hz=max(rates),
                    p50_ms=percent(latencies,.5), p95_ms=percent(latencies,.95),
                    p99_ms=percent(latencies,.99), max_ms=round(max(latencies),2),
                    frame_gap_p99_ms=percent(gaps,.99), max_gap_ms=round(max(gaps),2),
                    gaps_over_50ms=sum(t>50 for t in gaps),
                    cpu_one_core_pct=round((after-before)*100/elapsed,1) if before is not None else None,
                    peak_mib=peak)


async def main(soak, headroom, hold):
    source = Path("online/gateway.py")
    if source.exists():
        scratch = Path("build/relay-load")
        scratch.mkdir(exist_ok=True, parents=True)
    else:
        source, scratch = Path("/app/gateway.py"), Path("/data")
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        limit = 128
        stages = [(1, 12), (4, 15), (6, 15), (8, 15), (16, soak)]
        if headroom:
            # Hypothetical admission limit in a disposable copy only. The
            # gateway still binds exclusively to this process's loopback.
            limit = 320
            stages = [(hold, soak)] if hold else [(n, 25) for n in (16, 24, 28, 32, 36, 40)]
            relay = source.with_name("server.py").read_text()
            if relay.count("MAX_CLIENTS = 128\n") != 1:
                raise RuntimeError("Review the relay's client limit before benchmarking")
            Path(tmp, "server.py").write_text(relay.replace("MAX_CLIENTS = 128\n",
                                                          f"MAX_CLIENTS = {limit}\n"))
            copy = Path(tmp, "gateway.py")
            copy.write_bytes(source.read_bytes())
            Path(tmp, "review.py").write_bytes(source.with_name("review.py").read_bytes())
            source = copy
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        cmd = [sys.executable, "-B", "-u", str(source), "--host", "127.0.0.1",
               "--port", str(port), "--db", str(Path(tmp)/"throwaway.sqlite3")]
        env = dict(os.environ)
        env.pop("KART_REVIEW_SOCKET", None)
        if scratch == Path("/data"):
            env["KART_REVIEW_SOCKET"] = str(Path(tmp)/"test.sock")
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True, env=env)
        try:
            if not proc.stdout.readline().startswith("Race gateway listening"):
                raise RuntimeError("Gateway failed to start")
            url = f"ws://127.0.0.1:{port}/race"
            for rooms, seconds in stages:
                async with asyncio.timeout(2*seconds+30):
                    row = await stage(rooms, seconds, url, proc.pid, limit)
                row["trial_limit"] = limit
                print(json.dumps(row), flush=True)
                if row["slowest_hz"] < 57:
                    break
                await asyncio.sleep(.5)
        finally:
            proc.terminate()
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--soak", type=int, choices=(15, 30, 60, 90, 120), default=60)
    parser.add_argument("--headroom", action="store_true",
                        help="Test 16–40 rooms on a temporary loopback copy with a higher limit")
    parser.add_argument("--hold", type=int, choices=(16, 24, 28, 32, 36, 40),
                        help="Run a single headroom step for the --soak duration")
    args = parser.parse_args()
    if args.hold and not args.headroom:
        parser.error("--hold requires --headroom")
    asyncio.run(main(args.soak, args.headroom, args.hold))
