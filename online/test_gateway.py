# SPDX-License-Identifier: GPL-3.0-or-later
"""Loopback tests. Run python -B online/test_gateway.py after installing requirements."""
import asyncio
import hashlib
import json
import os
import sqlite3
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from websockets.asyncio.client import connect
from websockets.exceptions import ConnectionClosed, InvalidStatus

from gateway import gateway
from server import Relay
from activity import Activity, DAY, KEEP_DAYS
from review import MANIFEST, Store, control_socket


class HistoryTest(unittest.IsolatedAsyncioTestCase):
    async def test_retention_pagination_and_restart(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp,"history")
            async with Activity(path) as log:
                with patch("activity.time.time",return_value=time.time()-(KEEP_DAYS+1)*DAY):
                    log.start().finish("Disconnected")
                for _ in range(32):
                    log.start("Player count").finish("Served")
                page=await log.snapshot({"history":True})
                self.assertEqual(page["attempts"],32)
                self.assertTrue(page["more"])
                before=page["entries"][-1][0]
                log.start("Join").finish("Joined","VS race")
            async with Activity(path) as log:
                page=await log.snapshot({"history":True,"before":before})
                self.assertFalse(page["more"])
                self.assertEqual(len(page["entries"]),7)
                self.assertEqual(page["joins"],1)
                self.assertEqual(page["attempts"],33)
                for bad in ({"before":-1},{"before":2**64},{"scope":"bad"},{"scope":[]}):
                    with self.assertRaises(ValueError):
                        await log.snapshot(bad)


class GatewayTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.relay = Relay(self.db)
        if self._testMethodName.startswith("test_private_") or self._testMethodName in (
                "test_battle_roster","test_trial_review_and_download","test_wait_for_next"):
            # Check each individual broadcast in order. Drive heartbeat
            # explicitly so a periodic duplicate cannot mask a bad update.
            self.enterContext(patch("gateway.heartbeat", new=lambda relay: asyncio.sleep(3600)))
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

    async def count_online(self, expected):
        reader, writer = await asyncio.open_connection("127.0.0.1",self.port)
        try:
            writer.write(b"GET /online HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
            response = await asyncio.wait_for(reader.read(),2)
            headers, body = response.split(b"\r\n\r\n",1)
            self.assertIn(b"Cache-Control: no-store", headers)
            self.assertEqual(body,f"ONLINE {expected}\n".encode())
        finally:
            writer.close()
            await writer.wait_closed()

    async def test_population(self):
        await self.count_online(0)
        pending = await self.open()
        await self.count_online(0)
        one = await self.private(91," HOST",4)
        await self.read(one,b"ROOM ")
        await self.read(one,b"STATE 2 ")
        two = await self.private(92,"")
        await self.read(two,b"STATE 2 ")
        with patch("gateway.MAX_CLIENTS",0):
            await self.count_online(2)
        await one.close()
        await pending.close()
        await self.count_online(1)

    async def test_activity(self):
        self.relay.store=Store(self.db)
        await self.count_online(0)
        stats=await self.open()
        await stats.send(f"MY_STATS {12:032x}\n")
        await asyncio.wait_for(stats.recv(),2)
        rejected=await self.private(44," JOIN 87654321")
        await self.read(rejected,b"ERROR CODE")
        ws=await self.private(45," HOST")
        await self.read(ws,b"ROOM ")
        await self.read(ws,b"STATE 2 ")
        await ws.send("VOTE 1\n")
        self.assertEqual(self.relay.live_counts(),
                         dict(players=1,lobbies=1,races=0,trials=0,battles=0))
        log=self.relay.activity
        summary=await log.snapshot({})
        self.assertNotIn("entries",summary)
        self.assertEqual((summary["attempts"],summary["joins"],summary["rejected"]),(4,2,1))
        page=await log.snapshot({"history":True})
        self.assertEqual([row[2:] for row in page["entries"]],
                         [("Join","Joined","VS race"),("Join","Rejected","CODE"),
                          ("Stats","Served",""),("Player count","Served","HTTP")])
        for token in ("87654321",f"{45:032x}",MANIFEST,"Test Player"):
            self.assertNotIn(token,json.dumps(page))
        for scope,n in (("checks",1),("joins",2),("rejected",1)):
            page=await log.snapshot({"history":True,"scope":scope})
            self.assertEqual(len(page["entries"]),n)
        if hasattr(asyncio,"start_unix_server"):
            with tempfile.TemporaryDirectory() as tmp:
                path=os.path.join(tmp,"activity.sock")
                if sys.platform=="linux":
                    # Linux abstract namespace also works on WSL mounts
                    # without filesystem socket support. No inode to chmod.
                    path="\0kart-test-"+os.path.basename(tmp)
                    self.enterContext(patch("review.os.chmod"))
                async with control_socket(self.relay,path):
                    reader,writer=await asyncio.open_unix_connection(path)
                    writer.write(b'{"action":"activity","history":true}\n')
                    answer=json.loads(await asyncio.wait_for(reader.readline(),2))
                    writer.close()
                    await writer.wait_closed()
                    self.assertEqual((answer["players"],answer["lobbies"],len(answer["entries"])),(1,1,4))

    async def test_wait_for_next(self):
        self.relay.store=Store(self.db)
        a=await self.private(1," STATS A NEXT")
        b=await self.private(2," STATS A NEXT")
        for _ in range(100):
            if self.relay.population()==2:
                break
            await asyncio.sleep(.01)
        room,=self.relay.rooms
        room.deadline=-1
        room.heartbeat()
        self.assertEqual(len(room.players),2)
        third=await self.private(3," STATS A NEXT")
        await self.read(third,f"QUEUE {room.course} 2 1\n".encode())
        fourth=await self.private(4," STATS A NEXT")
        await self.read(fourth,f"QUEUE {room.course} 2 2\n".encode())
        await self.count_online(4)
        self.assertEqual(self.relay.room_details()[0]["waiting"],2)
        await third.close()
        while (await self.read(fourth,b"QUEUE "))[-1]!=b"1":
            pass
        await a.close()
        await b.close()
        for _ in range(5):
            line=await asyncio.wait_for(fourth.recv(),2)
            if line.startswith(b"STATE "):
                break
        self.assertTrue(line.startswith(b"STATE 2 0 0 8 1 "),line)
        self.assertFalse(room.waiting)
        self.assertEqual(self.relay.population(),1)

    async def test_my_stats(self):
        self.relay.store = Store(self.db)
        token = "d" * 32
        key = hashlib.sha256(token.encode()).digest()
        self.db.execute("INSERT INTO profiles VALUES (?, 175)", (key,))
        self.db.execute("INSERT INTO careers VALUES (?,3,2,1,0,4,1,2,2,160934,60,2,3)", (key,))
        writes = self.db.total_changes
        for request, expected in [
                (token, b"MY_STATS 175 3 2 1 0 4 1 2 2 100 1 2 3"),
                ("a"*32, b"MY_STATS 0" + b" 0"*12),
                ("Racer", b"ERROR FORMAT"),
                (token+" HOST", b"ERROR FORMAT")]:
            ws = await self.open()
            await ws.send(f"MY_STATS {request}\n")
            self.assertEqual(await self.read(ws, expected), expected.split())
            with self.assertRaises(ConnectionClosed):
                await asyncio.wait_for(ws.recv(), 2)
            self.assertFalse(self.relay.keys or self.relay.rooms)
            self.assertEqual(self.db.total_changes, writes)
            await self.count_online(0)

    async def test_rankings(self):
        for i in range(10):
            key=hashlib.sha256(f"{i:032x}".encode()).digest()
            for week in (0,500):
                self.db.execute("INSERT INTO rankings VALUES (?,?,?,?,?,?,?,?,?,?)",
                                (week,key,f"Racer {i}",100-i//2,9,2,3,2,1,3))
        with patch("server.week_number",return_value=500):
            for metric,value in enumerate([96,9,2,3,2,1,3]):
                ws=await self.open()
                await ws.send(f"BOARD {9:032x} {metric} 1 1\n")
                rank=9 if not metric else 1
                await self.read(ws,f"BOARD 1 10 {rank} {value}\n".encode())
                for _ in range(2):
                    row=await self.read(ws,b"ROW ")
                    self.assertEqual(len(row),5)
                await self.read(ws,b"END\n")
        with patch("server.week_number",return_value=501):
            ws=await self.open()
            await ws.send(f"BOARD {9:032x} 0 1 0\n")
            await self.read(ws,b"BOARD 0 0 0 0\n")
            await self.read(ws,b"END\n")
        await self.count_online(0)

    async def test_private_friends(self):
        async def people(i,tab=0,op=0,target=0):
            ws=await self.open()
            name=f"Friend {i}".encode().hex()
            await ws.send(f"PEOPLE {i:032x} {name} {tab} 0 {op} {target}\n")
            hdr=await self.read(ws,b"PEOPLE ")
            rows=[await self.read(ws,b"PERSON ") for _ in range(int(hdr[4]))]
            await self.read(ws,b"END\n")
            return int(hdr[1]),int(hdr[6]),rows
        a,_,_=await people(1)
        b,_,_=await people(2)
        self.assertNotEqual(a,b)
        self.assertEqual((await people(1,2,1,b))[1],1)
        requests=(await people(2,1))[2]
        self.assertEqual(int(requests[0][1]),a)
        self.assertEqual(requests[0][4:], [b"0",b"0",b"-"])
        self.assertEqual((await people(2,0,2,a))[1],1)
        flags=" STATS RULES CUPS L A"
        host=await self.private(1," HOST"+flags)
        code=(await self.read(host,b"ROOM "))[1]
        listing=(await people(2))[2]
        self.assertEqual(listing[0][4:],[b"2",b"3",code])
        denied=await self.private(3,f" JUMP {a}"+flags)
        await self.read(denied,b"ERROR CODE")
        guest=await self.private(2,f" JUMP {a}"+flags)
        self.assertEqual((await self.read(guest,b"ROOM "))[1],code)
        await guest.send("LEAVE\n")
        await guest.wait_closed()
        self.assertEqual(int((await people(2,3))[2][0][1]),a)
        self.assertEqual((await people(2,4,5,a))[1],1)
        self.assertFalse((await people(2))[2])
        denied=await self.private(2," JOIN "+code.decode()+flags)
        await self.read(denied,b"ERROR CODE")
        await host.send("LEAVE\n")
        await host.wait_closed()
        self.assertFalse((await people(1,0,1,b))[1])
        for i in (1,2):
            peer=await self.private(i,"")
            await self.read(peer,b"STATE 2 0 0 8 1 ")
        self.assertEqual(len(self.relay.rooms),2)

    async def test_trial_review_and_download(self):
        import zlib
        self.relay.store=Store(self.db)
        token=f"{101:032x}"
        key=hashlib.sha256(token.encode()).digest()
        replay=bytes.fromhex("0001")*6400
        self.db.execute("INSERT INTO trials VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                        (1,3,key,"First Racer",7,8,0,103650,13200,replay,zlib.compress(b"[[100,150]]")))
        board=await self.open()
        await board.send(f"TIMES {token} 3 0 0\n")
        await self.read(board,b"TIMES 0 1 1 1 103650 13200\n")
        await self.read(board,b"TIME 1 1 ")
        await self.read(board,b"END\n")
        trial=await self.private(2," TT 3 1")
        await self.read(trial,b"GHOST ")
        data=bytearray()
        while True:
            line=await asyncio.wait_for(trial.recv(),3)
            if line==b"TRIAL\n":
                break
            if line==b"KEEP\n":  # Once a second, whatever else is happening.
                continue
            if line==b"MORE\n":
                await trial.send("MORE\n")
                continue
            tag,offset,raw=line.split()
            self.assertEqual((tag,int(offset)),(b"PADS",len(data)))
            data.extend(bytes.fromhex(raw.decode()))
        self.assertEqual(data,replay)
        await trial.send("READY\n")
        await self.read(trial,b"GO\n")
        self.assertEqual(self.relay.live_counts()["trials"],1)
        self.assertEqual(self.relay.live_counts()["races"],0)
        await trial.send("ENDRUN 12 1 70000 0 0 7 1 "+"0001"*12+"\n")
        await self.read(trial,b"ERROR TRIAL_INVALID\n")
        report=self.relay.store.summaries()[0]
        self.assertTrue(report["flags"])
        self.assertEqual((report["mode"],report["track"],report["status"]),(1,3,"rejected"))
        self.assertEqual(self.db.execute("SELECT count(*) FROM trials").fetchone(),(1,))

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
        page=await self.relay.activity.snapshot({"history":True})
        self.assertEqual([r[2:] for r in page["entries"]],
                         [("Handshake","Rejected","HTTP 503"),("Handshake","Rejected","HTTP 403")])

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
        self.assertEqual(self.relay.live_counts()["races"],0)
        await one.send(b"READY\n")
        await self.read(one, b"STATE 4 ")
        self.assertEqual(self.relay.live_counts()["races"],1)
        await two.close()
        await self.read(one, b"BOT 0 1\n")
        self.assertEqual(self.relay.live_counts(),dict(players=1,lobbies=0,races=1,trials=0,battles=0))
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
        for ws in peers:
            await ws.send(b"READY\n")
        await self.read(peers[0],b"STATE 4 ")
        self.assertEqual(self.relay.live_counts(),dict(players=4,lobbies=0,races=0,battles=1,trials=0))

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

    async def private(self, i, action, mode=3, proof=MANIFEST):
        ws = await self.open()
        name = f"Test Player {i:04d}".encode().hex()
        size = 8 if mode == 3 else 4
        await ws.send(f"HELLO 8 {i:032x} {name} {size} 7 8 0 {mode} {i+200:032x}\n"
                      f"DATA {proof}{action}\n")
        return ws

    async def test_private_settings(self):
        self.relay.store = Store(self.db)
        host = await self.private(1, " HOST STATS RULES")
        code = (await self.read(host,b"ROOM "))[1].decode()

        async def snapshot(ws, count, phase=2, records=False):
            if records:
                for i in range(count):
                    await self.read(ws, f"CAREER {i} ".encode())
            rules = await self.read(ws, b"RULES ")
            state = await self.read(ws, f"STATE {phase} ".encode())
            self.assertEqual(int(state[5]),count)
            return list(map(int,rules[1:])),state

        await snapshot(host,1,records=True)
        old = await self.private(7, f" JOIN {code} STATS")
        await self.read(old,b"ERROR UPDATE")
        guest = await self.private(2, f" JOIN {code} STATS RULES")
        await self.read(guest,b"ROOM ")
        for p in (host,guest):
            await snapshot(p,2,records=True)
        await guest.send("SET 1 6 1 0 3 3\nSTART 1\nVOTE 2 1\n")
        for p in (host,guest):
            rules,state = await snapshot(p,2)
            self.assertEqual(rules[:7],[1,3,1,0,0,1,1])
            self.assertEqual(state[22],b"2")
        await host.send("SET 1 6 1 0 3 3\nVOTE 3 1\nSTART 1\n")
        for p in (host,guest):
            rules,state = await snapshot(p,2)
            self.assertEqual(rules[:7],[2,6,1,0,3,3,1])
            self.assertEqual(state[4],b'4')
            self.assertEqual(state[15:-1:7],[b"0",b"0"])
            self.assertTrue(all(int(x)<=6 for x in state[8:12]))
        await host.close()
        await snapshot(guest,1,records=True)
        await guest.send("SET 2 3 0 2 7 16\nSTART 3\n")
        await snapshot(guest,1)
        rules,state = await snapshot(guest,8,3,True)
        self.assertEqual(rules[:9],[3,3,0,2,7,16,1,254,1])
        self.assertEqual(state[3:5],[b"0",b"8"])
        await self.count_online(1)
        await guest.send("READY\n")
        await snapshot(guest,8,4)
        await guest.send("PAD 0 7\n")
        await self.read(guest,b"FRAME 0 7 0 0 0 0 0 0 0")

    async def test_private_managed_reconnect(self):
        flags=" STATS RULES CUPS L"
        host=await self.private(1," HOST"+flags)
        code=(await self.read(host,b"ROOM "))[1].decode()
        guest=await self.private(2," JOIN "+code+flags)
        await self.read(guest,b"ROOM ")
        room,=self.relay.rooms
        async def until(ws,tag):
            for _ in range(32):
                line=await asyncio.wait_for(ws.recv(),2)
                self.assertFalse(line.startswith(b'ERROR'))
                if line.startswith(tag):return line.split()
            self.fail("Missing lobby notification")
        await until(guest,b"LOBBY 1 1 0 2 0")
        await guest.send("TEAM 1 9 10 6\nPREP 1 1\n")
        await until(host,b"LOBBY 3 ")
        room.heartbeat()
        stamp=(await until(guest,b"PROBE "))[1]
        await guest.send(b"ECHO "+stamp+b"\n")
        await guest.close()
        await until(host,b"LOBBY 1 1 0\n")
        self.assertEqual(len(room.away),1)
        guest=await self.private(2," BACK "+code+flags)
        await self.read(guest,b"ROOM ")
        await until(host,b"LOBBY 1 1 0 3 0")
        await host.send(b"TRANSFER 1 3\n")
        await until(guest,b"STATE 2 0 0 8 2 ")
        await guest.send(b"KICK 1 1\n")
        await until(guest,b"LOBBY 1 3 0\n")
        kicked=await self.private(1," JOIN "+code+flags)
        await self.read(kicked,b"ERROR KICKED")

    async def test_private_solo_and_capacity(self):
        host = await self.private(1," HOST STATS RULES")
        code = (await self.read(host,b"ROOM "))[1].decode()
        room, = self.relay.rooms
        p, = room.players
        room.command(p,"SET 1 3 2 1 7 2".split())
        room.command(p,"START 2".split())
        self.assertEqual(len(room.players),8)
        self.assertEqual(self.relay.population(),1)
        for bot in room.players[1:]:
            self.assertTrue(bot.ready and bot.cpu and bot.profile is None)
        room.command(p,["READY"])
        room.command(p,["PAD","0","1"])
        room.command(p,["FINISH","1"])
        self.assertEqual(room.players[1].series_wins,1)
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())
        self.assertFalse(self.db.execute("SELECT * FROM careers").fetchall())
        room.deadline = -1
        room.heartbeat()
        self.assertEqual((room.round,len(room.players),room.code),(2,1,code))
        for i in range(2,6):
            friend = await self.private(i,f" JOIN {code} STATS RULES")
            await self.read(friend,b"ROOM ")
        room.command(p,"SET 3 4 1 0 0 4".split())
        self.assertEqual((room.mode,room.capacity,len(room.players)),(3,8,5))
        room.command(p,"START 3".split())
        self.assertEqual((room.size,room.players[5].series_wins),(8,1))
        self.assertFalse(room.practice)
        self.assertEqual(self.relay.population(),5)

    async def test_private_grand_prix(self):
        host = await self.private(1," HOSTGP STATS RULES CUPS")
        code = (await self.read(host,b"ROOM "))[1].decode()
        guest = await self.private(2,f" JOIN {code} STATS RULES CUPS")
        await self.read(guest,b"ROOM ")
        room, = self.relay.rooms
        p,q = room.players
        self.assertEqual((room.cup,room.tracks),(1,(1,2,3,4)))
        for cup in range(1,6):
            n = 16 if cup==5 else 4
            room.command(p, f"SET {room.revision} 3 1 0 0 {n} {cup}".split())
            if cup==5:
                self.assertEqual(sorted(room.tracks),list(range(1,17)))
                self.assertEqual((room.tracks[0],room.tracks[-1]),(1,16))
            else:
                self.assertEqual(room.tracks,tuple(range(4*cup-3,4*cup+1)))
        room.command(q, f"SET {room.revision} 3 1 0 0 2 6 16 2".split())
        self.assertEqual(room.cup,5)
        room.command(p, f"SET {room.revision} 3 1 0 7 2 6 16 2".split())
        for i,course in enumerate((16,2)):
            room.command(q, f"VOTE 3 {room.revision}".split())
            self.assertFalse(q.vote)
            room.command(p, f"START {room.revision}".split())
            self.assertEqual((room.course,room.size),(course,8))
            for peer in (p,q):
                room.command(peer,["READY"])
            for peer in (p,q):
                room.command(peer,["PAD","0","1"])
            order = ["ORDER","12345678" if not i else "87654321"]
            room.command(q,order)
            self.assertEqual(room.phase,4)
            room.command(p,order)
            room.command(p,order)
            self.assertEqual([x.points for x in room.players],
                             [10,8,6,4,3,2,1,0] if not i else [10,9,8,7,7,8,9,10])
            room.deadline = -1
            room.heartbeat()
        self.assertEqual((room.round,p.points,q.points,room.code),(1,0,0,code))
        self.assertEqual((p.xp,q.xp),(75,50))
        self.assertEqual(self.db.execute("SELECT xp,wins,titles,vs FROM rankings WHERE period=0 AND key=?",
                                        (p.key,)).fetchone(),(75,1,0,1))
        self.assertEqual(room.tracks,(16,2))
        room.command(p,f"SET {room.revision} 3 1 0 0 3".split())
        self.assertFalse(room.cup)
        self.assertEqual(len(set(room.choices)),4)

    async def test_private_disputed_order(self):
        host = await self.private(1," HOSTGP STATS RULES CUPS")
        code = (await self.read(host,b"ROOM "))[1].decode()
        guest = await self.private(2,f" JOIN {code} STATS RULES CUPS")
        await self.read(guest,b"ROOM ")
        room, = self.relay.rooms
        p,q = room.players
        room.command(p,f"SET {room.revision} 3 1 0 1 4 1".split())
        room.command(p,f"START {room.revision}".split())
        for peer in (p,q):
            room.command(peer,["READY"])
        for peer in (p,q):
            room.command(peer,["PAD","0","1"])
        room.command(p,["ORDER","123"])
        room.command(q,["ORDER","132"])
        self.assertFalse(room.phase)
        self.assertFalse(p.points or q.points or p.xp or q.xp)
        self.assertFalse(self.db.execute("SELECT * FROM careers").fetchall())

    async def test_private_public_isolation_and_host_transfer(self):
        self.relay.store = Store(self.db)
        with patch("server.secrets.randbelow", return_value=4567):
            host = await self.private(1, " HOST")
            await self.read(host,b"ROOM 00004567 3\n")
        first = await self.read(host,b"STATE 2 0 0 8 1 ")
        public = await self.private(2, "")
        await self.read(public,b"STATE 2 0 0 8 1 ")
        other = await self.private(3, " HOST")
        code = (await self.read(other,b"ROOM "))[1]
        self.assertNotEqual(code, b"00004567")
        await self.read(other,b"STATE 2 0 0 8 1 ")
        self.assertEqual(len(self.relay.rooms),3)
        # Invalid invites and failed verification cannot leak into public rooms.
        for i,action,proof,error in ((4," JOIN 123",MANIFEST,b"HELLO"),
                                     (5," JOIN 00004567","0"*64,b"INTEGRITY"),
                                     (6," JOIN 00004568",MANIFEST,b"CODE")):
            ws = await self.private(i,action,proof=proof)
            await self.read(ws,b"ERROR "+error)
        guest = await self.private(7," JOIN 00004567")
        await self.read(guest,b"ROOM 00004567 3\n")
        for peer, seat in ((host,0),(guest,1)):
            state = await self.read(peer,f"STATE 2 0 {seat} 8 2 ".encode())
            self.assertEqual(state[8:12],first[8:12])
        await guest.send("START\nVOTE 4\n")
        await self.read(guest,b"STATE 2 0 1 8 2 ")
        await self.read(host,b"STATE 2 0 0 8 2 ")
        await host.close()
        await self.read(guest,b"STATE 2 0 0 8 1 ")
        await guest.send("START\nVOTE 2\n")
        await self.read(guest,b"STATE 2 0 0 8 1 ")
        friend = await self.private(1," JOIN 00004567")
        await self.read(friend,b"ROOM 00004567 3\n")
        await self.read(friend,b"STATE 2 0 1 8 2 ")
        await self.read(guest,b"STATE 2 0 0 8 2 ")
        await guest.send("START\n")
        chosen = await self.read(guest,b"STATE 3 120 0 2 2 ")
        self.assertEqual(chosen[6],first[9])
        await self.read(friend,b"STATE 3 120 1 2 2 ")
        late = await self.private(8," JOIN 00004567")
        await self.read(late,b"ERROR CODE")
        for peer in (guest,friend):
            await peer.send("READY\n")
        for peer in (guest,friend):
            await self.read(peer,b"STATE 4 ")
            await peer.send("PAD 0 13\n")
        for peer in (guest,friend):
            await self.read(peer,b"FRAME 0 13 13\n")
        self.assertEqual([len(r.players) for r in self.relay.rooms if not r.code], [1])
        await self.count_online(4)
        await friend.close()
        await self.count_online(3)

    async def test_private_battle_inherits_mode_and_waits_for_start(self):
        for mode in (4,7,6):
            host = await self.private(mode*10," HOST",mode)
            code = (await self.read(host,b"ROOM "))[1].decode()
            await self.read(host,b"STATE 2 0 0 4 1 ")
            peers = [host]
            for i in range(1,4):
                guest = await self.private(mode*10+i," JOIN "+code)
                await self.read(guest,f"ROOM {code} {mode}".encode())
                peers.append(guest)
                for peer in peers:
                    state = await self.read(peer,b"STATE 2 0 ")
                    self.assertEqual(state[4:6],[b"4",str(i+1).encode()])
                    self.assertEqual(state[-1],str(mode).encode())
                    self.assertTrue(all(1<=int(n)<=6 for n in state[8:12]))
            for p in peers:
                await p.send("VOTE 3\n")
                for peer in peers:
                    await self.read(peer,b"STATE 2 0 ")
            full = await self.private(mode*10+5," JOIN "+code)
            await self.read(full,b"ERROR FULL")
            room, = [r for r in self.relay.rooms if r.code == code]
            self.assertFalse(room.deadline)
            room.heartbeat()
            for peer in peers:
                await self.read(peer,b"STATE 2 0 ")
            await host.send("START\n")
            for peer in peers:
                chosen = await self.read(peer,b"STATE 3 ")
                self.assertEqual(chosen[6],state[10])


if __name__ == "__main__":
    unittest.main()
