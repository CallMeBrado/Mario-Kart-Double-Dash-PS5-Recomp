# SPDX-License-Identifier: GPL-3.0-or-later
"""WebSocket front end for the race relay. The reverse proxy terminates TLS."""
import argparse
import asyncio
import os
import signal
import sqlite3
from contextlib import asynccontextmanager, closing
from pathlib import Path

from websockets.asyncio.server import serve
from websockets.exceptions import ConnectionClosed

from server import MAX_CLIENTS, Relay
from review import Store, control_socket


async def bridge(ws, port, activity):
    # Use the relay's actual bounded stream parser, timeouts, and disconnect
    # handling. A single WS message may contain part of a line or many lines.
    try:
        reader, writer = await asyncio.open_connection("127.0.0.1", port, limit=512)
    except OSError:
        activity.start("Connection").finish("Rejected","Relay unavailable")
        raise

    async def receive():
        try:
            while True:
                data = await ws.recv(decode=False)
                writer.write(data)
                await asyncio.wait_for(writer.drain(), 2)
        except (ConnectionClosed, OSError):
            pass
        finally:
            writer.close()

    incoming = asyncio.create_task(receive())
    try:
        while line := await reader.readline():
            await asyncio.wait_for(ws.send(line), 2)
    except (ConnectionClosed, OSError):
        pass
    finally:
        incoming.cancel()
        writer.close()
        await asyncio.gather(incoming, writer.wait_closed(), return_exceptions=True)


async def heartbeat(relay):
    while True:
        await asyncio.sleep(1)
        for room in relay.rooms:
            if room.phase:
                room.heartbeat()


@asynccontextmanager
async def gateway(relay, host, port):
    # Keep the plaintext game listener private to this container.
    async with relay.activity, await asyncio.start_server(relay.client, "127.0.0.1", 0, limit=128) as local:
        internal_port = local.sockets[0].getsockname()[1]

        def request(ws, req):
            if req.path == "/healthz":
                return ws.respond(200, "ok\n")
            if req.path == "/online":
                relay.activity.start("Player count").finish("Served", "HTTP")
                response = ws.respond(200, f"ONLINE {relay.population()}\n")
                response.headers["Cache-Control"] = "no-store"
                return response
            if req.path != "/race":
                return ws.respond(404, "Not found\n")
            if relay.clients >= MAX_CLIENTS:
                return ws.respond(503, "Server full\n")

        def response(ws, req, reply):
            # Successful upgrades have one record in Relay.client. Include
            # refused handshakes that never reached the command parser.
            if req.path.partition("?")[0]=="/race" and reply.status_code != 101:
                relay.activity.start("Handshake").finish("Rejected", f"HTTP {reply.status_code}")

        async with serve(
            lambda ws: bridge(ws, internal_port, relay.activity), host, port,
            process_request=request, process_response=response,
            origins=[None], compression=None, server_header=None, max_size=1024,
            max_queue=8, write_limit=32768, open_timeout=5, close_timeout=2,
            ping_interval=20, ping_timeout=10,
        ) as server, asyncio.TaskGroup() as group:
            ticker = group.create_task(heartbeat(relay))
            try:
                yield server
            finally:
                ticker.cancel()


async def main(args):
    stop = asyncio.Event()
    if hasattr(signal, "SIGTERM"):
        try:
            asyncio.get_running_loop().add_signal_handler(signal.SIGTERM, stop.set)
        except NotImplementedError:  # Windows
            pass
    args.db.parent.mkdir(parents=True, exist_ok=True)
    with closing(sqlite3.connect(args.db, timeout=0.25)) as db:
        path = os.environ.get("KART_REVIEW_SOCKET")
        relay = Relay(db, Store(db) if path else None)
        async with gateway(relay, args.host, args.port), control_socket(relay, path):
            print(f"Race gateway listening on {args.host}:{args.port}", flush=True)
            await stop.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--db", type=Path, default=Path("build/online-server/profiles.sqlite3"))
    try:
        asyncio.run(main(parser.parse_args()))
    except KeyboardInterrupt:
        pass
