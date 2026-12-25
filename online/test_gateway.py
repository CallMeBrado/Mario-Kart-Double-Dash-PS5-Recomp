# SPDX-License-Identifier: GPL-3.0-or-later
"""Loopback tests. Run python -B online/test_gateway.py after installing requirements."""
import asyncio
import sqlite3
import unittest
from unittest.mock import patch

from websockets.asyncio.client import connect
from websockets.exceptions import ConnectionClosed, InvalidStatus

from gateway import gateway
from server import Relay


class GatewayTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.relay = Relay(self.db)
        server = await self.enterAsyncContext(gateway(self.relay, "127.0.0.1", 0))
        self.port = server.sockets[0].getsockname()[1]
        self.url = f"ws://127.0.0.1:{self.port}/race"
        self.peers = []

    async def asyncTearDown(self):
        await asyncio.gather(*(ws.close() for ws in self.peers))
        for _ in range(100):
            if not self.relay.clients:
                break
            await asyncio.sleep(.01)
        self.assertEqual(self.relay.clients, 0)
        self.assertFalse(self.relay.keys or self.relay.rooms)

    async def open(self):
        ws = await connect(self.url, proxy=None, open_timeout=2, close_timeout=1)
        self.peers.append(ws)
        return ws

    async def read(self, ws, prefix):
        line = await asyncio.wait_for(ws.recv(), 2)
        self.assertIsInstance(line, bytes)
        self.assertTrue(line.startswith(prefix), line)
        self.assertTrue(line.endswith(b"\n") and line.count(b"\n") == 1)
        return line.split()

    @staticmethod
    def hello(i):
        return f"HELLO 3 {i:032x} Kart{i} 2\n"

    async def test_http_and_upgrade(self):
        reader, writer = await asyncio.open_connection("127.0.0.1", self.port)
        try:
            writer.write(b"GET /healthz HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
            response = await asyncio.wait_for(reader.read(), 2)
            self.assertTrue(response.startswith(b"HTTP/1.1 200 ") and response.endswith(b"ok\n"))
            self.assertEqual(self.relay.clients, 0)
        finally:
            writer.close()
            await writer.wait_closed()
        for path, origin, code in [("/other", None, 404), ("/race", "https://example.org", 403)]:
            with self.assertRaises(InvalidStatus) as error:
                await connect(f"ws://127.0.0.1:{self.port}{path}", proxy=None, origin=origin)
            self.assertEqual(error.exception.response.status_code, code)
        with patch("gateway.MAX_CLIENTS", 0):
            with self.assertRaises(InvalidStatus) as error:
                await self.open()
            self.assertEqual(error.exception.response.status_code, 503)

    async def test_mixed_match(self):
        # Both transports use the same Relay object and race database.
        listener = await asyncio.start_server(self.relay.client, "127.0.0.1", 0, limit=128)
        async with listener:
            ws = await self.open()
            self.assertNotIn("Sec-WebSocket-Extensions", ws.response.headers)
            pong = await ws.ping()
            await asyncio.wait_for(pong, 2)
            await ws.send(self.hello(1)[:12])
            await ws.send(self.hello(1)[12:].encode() + b"VOTE 3\nPING\n")
            await self.read(ws, b"STATE 2 0 0 2 1 ")
            voted = await self.read(ws, b"STATE 2 0 0 2 1 ")
            self.assertEqual(voted[-1], b"3")
            reader, writer = await asyncio.open_connection("127.0.0.1", listener.sockets[0].getsockname()[1])
            try:
                writer.write((self.hello(2) + "VOTE 3\n").encode())
                await self.read(ws, b"STATE 2 ")
                result = await self.read(ws, b"STATE 3 ")
                self.assertEqual(result[6], voted[10])
                await ws.send(b"READY\n")
                writer.write(b"READY\n")
                await self.read(ws, b"STATE 4 ")
                await ws.send(b"PAD 0 275\n")
                writer.write(b"PAD 0 12\n")
                await self.read(ws, b"FRAME 0 275 12\n")
                await asyncio.wait_for(reader.readuntil(b"FRAME 0 275 12\n"), 2)
                await ws.send("FINISH 0\n")
                writer.write(b"FINISH 0\n")
                await self.read(ws, b"STATE 5 ")
                xp = self.db.execute("SELECT xp FROM profiles ORDER BY xp").fetchall()
                self.assertEqual(xp, [(25,), (50,)])
            finally:
                writer.close()
                await writer.wait_closed()

    async def test_departure_and_cpu(self):
        one, two = await self.open(), await self.open()
        await one.send(self.hello(1) + "VOTE 1\n")
        await self.read(one, b"STATE 2 ")
        await self.read(one, b"STATE 2 ")
        await two.send(self.hello(2) + "VOTE 1\nREADY\n")
        await self.read(one, b"STATE 2 ")
        await self.read(one, b"STATE 3 ")
        await one.send(b"READY\n")
        await self.read(one, b"STATE 4 ")
        await two.close()
        await self.read(one, b"BOT 0 1\n")
        await self.read(one, b"STATE 4 ")
        await one.send(b"PAD 0 1\n")
        await self.read(one, b"FRAME 0 1 0\n")

    async def test_team_roster(self):
        one, two = await self.open(), await self.open()
        await one.send(f"HELLO 4 {1:032x} Racer1 2 8 7 0\n")
        await self.read(one, b"STATE 2 0 0 2 1 ")
        await two.send(f"HELLO 4 {2:032x} Racer2 2 20 19 18\n")
        for ws in (one, two):
            state = await self.read(ws, b"STATE 2 ")
            self.assertEqual(state[12:], b"Racer1 1 0 0 8 7 0 Racer2 1 0 0 20 19 18".split())
        await one.send(b"VOTE 4\n")
        for ws in (one, two):
            await self.read(ws, b"STATE 2 ")
        await two.send(b"VOTE 4\n")
        for ws in (one, two):
            state = await self.read(ws, b"STATE 3 ")
            self.assertEqual(state[12:], b"Racer1 1 0 4 8 7 0 Racer2 1 0 4 20 19 18".split())

    async def test_battle_roster(self):
        # Exercise v6 with four maximum-length display names and a mode suffix.
        peers = [await self.open() for _ in range(4)]
        names = [f"Battle Player {i:02d}".encode().hex() for i in range(4)]
        for i, ws in enumerate(peers):
            await ws.send(f"HELLO 6 {i:032x} {names[i]} 4 8 7 0 7\n".encode())
            for peer in peers[:i+1]:
                state = await self.read(peer, b"STATE 2 ")
                self.assertEqual(state[12:-1:7], [name.encode() for name in names[:i+1]])
                self.assertEqual(state[-1], b"7")
        arenas = state[8:12]
        self.assertEqual(len(set(arenas)), 4)
        self.assertTrue(all(1 <= int(a) <= 6 for a in arenas))
        for i, ws in enumerate(peers):
            await ws.send(b"VOTE 1\n")
            for peer in peers:
                state = await self.read(peer, b"STATE 3 " if i == 3 else b"STATE 2 ")
                self.assertEqual(state[8:12], arenas)
                self.assertEqual(state[-1], b"7")
                if i == 3:
                    self.assertEqual(state[6], arenas[0])

    async def test_heartbeat_and_errors(self):
        ws = await self.open()
        await ws.send(self.hello(1))
        await self.read(ws, b"STATE 2 ")
        await self.read(ws, b"STATE 2 ")  # Keepalive while waiting for the second player.
        await ws.send(b"\xff\n")
        await self.read(ws, b"ERROR FORMAT\n")
        await asyncio.wait_for(ws.wait_closed(), 2)
        for data in (b"x"*129 + b"\n", b"x"*1025):
            ws = await self.open()
            await ws.send(data)
            with self.assertRaises(ConnectionClosed):
                await asyncio.wait_for(ws.recv(), 3)


if __name__ == "__main__":
    unittest.main()
