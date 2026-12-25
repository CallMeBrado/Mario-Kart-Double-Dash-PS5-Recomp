# SPDX-License-Identifier: GPL-3.0-or-later
"""Loopback socket checks. Run from the project root with python -B online/test_server.py."""
import asyncio
import secrets
import sqlite3
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

from server import (GRID_WAIT_SECONDS, HOLD_TICKS, MAX_AHEAD, MAX_RESERVE,
                    STALL_SECONDS, Invalid, Player, Relay, selected_team)


class BufferTest(unittest.TestCase):
    def test_underflow_and_recovery(self):
        p = Player(None)
        p.pads.append(51)
        self.assertEqual(p.sample(29), 51)
        for tick in range(30, 30+HOLD_TICKS):
            self.assertEqual(p.sample(tick), 51)
        self.assertEqual(p.sample(30+HOLD_TICKS), 0)
        self.assertEqual(p.reserve, 1)
        p.pads.append(22)
        self.assertEqual(p.sample(37), 0)
        p.pads.append(23)
        self.assertEqual(p.sample(38), 22)
        for tick in range(39, 160):
            p.pads.append(3)
            p.sample(tick)
        self.assertEqual(p.reserve, 0)

    def test_bounded_reserve_and_button_edges(self):
        p = Player(None)
        for tick in range(60, 450, 30):
            p.pads.clear()
            p.sample(tick)
            p.pads.extend([42] * (MAX_RESERVE+1))
            self.assertEqual(p.sample(tick+1), 42)
        self.assertEqual(p.reserve, MAX_RESERVE)
        p.pads.clear()
        p.pads.extend([1, 5, 1, 1, 1, 1, 1, 1])
        self.assertEqual([p.sample(t) for t in (451, 452, 453)], [1, 5, 1])


class MatchTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        out = Path("build/online-server")
        out.mkdir(parents=True, exist_ok=True)
        tmp = tempfile.TemporaryDirectory(dir=out)
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "test.sqlite3"
        await self.start()

    async def start(self):
        self.db = sqlite3.connect(self.path)
        self.relay = Relay(self.db)
        self.listener = await asyncio.start_server(self.relay.client, "127.0.0.1", 0, limit=128)
        self.peers = []
        self.ballots = {}

    async def stop(self):
        self.listener.close()
        for _, writer in self.peers:
            writer.close()
        await self.listener.wait_closed()
        for _ in range(50):
            if not self.relay.clients:
                break
            await asyncio.sleep(.01)
        self.db.close()
        self.assertEqual(self.relay.clients, 0)
        self.assertFalse(self.relay.rooms or self.relay.keys)

    async def asyncTearDown(self):
        await self.stop()

    async def until(self, condition):
        for _ in range(100):
            if condition():
                return
            await asyncio.sleep(.01)
        self.fail("Relay did not process pending input")

    async def join(self, index, size=2, version=3, team=None, name=None):
        port = self.listener.sockets[0].getsockname()[1]
        peer = await asyncio.open_connection("127.0.0.1", port)
        self.peers.append(peer)
        tail = "" if team is None else " " + " ".join(map(str, team))
        if name is None:
            name = f"Kart{index:08d}"
        self.send(peer, f"HELLO {version} {index:032x} {name} {size}{tail}")
        return peer

    def send(self, peer, line):
        peer[1].write((line + "\n").encode())

    async def read(self, peer):
        return (await asyncio.wait_for(peer[0].readline(), timeout=2)).decode().rstrip()

    async def state(self, peer, phase, teams=None):
        line = await self.read(peer)
        self.assertLess(len(line), 512)
        fields = line.split()
        self.assertEqual(fields[:2], ["STATE", str(phase)])
        stride = 4 if teams is None else 7
        self.assertEqual(len(fields), 12 + int(fields[5]) * stride)
        self.assertLessEqual(len(fields), 12 + 8 * stride)
        if teams is not None:
            self.assertEqual([tuple(map(int, fields[i:i+3])) for i in range(16, len(fields), 7)], teams)
        ballot = fields[8:12]
        self.assertEqual(len(set(ballot)), 4)
        self.assertTrue(all(1 <= int(track) <= 16 for track in ballot))
        self.assertEqual(ballot, self.ballots.setdefault(peer, ballot))
        if phase == 2:
            self.assertEqual(fields[6], "0")
        else:
            self.assertIn(fields[6], ballot)
        return fields

    def check_vote_timer(self, fields, remaining):
        seconds, size, count = map(int, (fields[2], fields[4], fields[5]))
        if count == size:
            self.assertEqual(seconds, min(5, remaining) if remaining else 5)
        elif count <= 2:
            self.assertEqual(seconds, 60 if count == 2 else 0)
        else:
            # Further arrivals must not reset the original one-minute timer.
            self.assertLessEqual(seconds, remaining)
            self.assertGreater(seconds, 0)
        return seconds

    async def lobby(self, size=2):
        group = []
        remaining = 0
        for i in range(size):
            group.append(await self.join(i, size))
            for j, peer in enumerate(group):
                fields = await self.state(peer, 2)
                remaining = self.check_vote_timer(fields, remaining)
                self.assertEqual(fields[3:8], [str(j), str(size), str(i+1), "0", "0"])
                self.assertEqual(fields[8:12], self.ballots[group[0]])
                self.assertEqual(fields[12::4], [f"Kart{k:08d}" for k in range(i+1)])
        return group

    async def loading(self, size=2):
        group = await self.lobby(size)
        for i, voter in enumerate(group):
            choice = 1 if i == 0 else 3
            self.send(voter, f"VOTE {choice}")
            for peer in group:
                fields = await self.state(peer, 3 if i+1 == size else 2)
                self.assertEqual(fields[15 + 4*i], str(choice))
                if i+1 == size:
                    self.assertIn(fields[6], [fields[8], fields[10]] if size == 2 else [fields[10]])
                    self.assertGreater(int(fields[7]), 0)
                    if peer is group[0]:
                        course_seed = fields[6:8]
                    self.assertEqual(fields[6:8], course_seed)
        return group, course_seed

    async def race(self, size=2):
        group, course_seed = await self.loading(size)
        for peer in group:
            self.send(peer, "READY")
        for peer in group:
            self.assertEqual((await self.state(peer, 4))[6:8], course_seed)
        return group

    async def test_lockstep_and_persistent_levels(self):
        for i in (1, 2):
            peers = await self.race(3)
            for j, peer in enumerate(peers):
                self.send(peer, "SYNC 0 4294967295")
                for tick in range(8):
                    self.send(peer, f"PAD {tick} {65535-j}")
            for peer in peers:
                for tick in range(8):
                    self.assertEqual(await self.read(peer), f"FRAME {tick} 65535 65534 65533")
                self.send(peer, "FINISH 1")
            for peer in peers:
                fields = await self.state(peer, 5)
                self.assertEqual(fields[14::4], [str(25*i), str(50*i), str(25*i)])
                self.assertEqual(fields[13::4], ["1", str(i), "1"])
            await self.stop()
            await self.start()
        peer = await self.join(1)
        self.assertEqual((await self.state(peer, 2))[12:], ["Kart00000001", "2", "100", "0"])

    async def test_eight_racers(self):
        peers = await self.race(8)
        # Vary the order of the first input. Everyone must get the same
        # ordered set of eight distinct pad values on every tick.
        for tick in range(8):
            for i in range(8):
                seat = (i + tick) % 8
                self.send(peers[seat], f"PAD {tick} {100 * tick + seat}")
        for peer in peers:
            for tick in range(8):
                values = " ".join(str(100 * tick + i) for i in range(8))
                self.assertEqual(await self.read(peer), f"FRAME {tick} {values}")
            self.send(peer, "SYNC 7 1234")
        for peer in reversed(peers):
            self.send(peer, "FINISH 7")
        for i, peer in enumerate(peers):
            fields = await self.state(peer, 5)
            self.assertEqual(fields[3:7], [str(i), "8", "8", fields[10]])
            self.assertEqual(fields[12::4], [f"Kart{j:08d}" for j in range(8)])
            self.assertEqual(fields[13::4], ["1"] * 8)
            self.assertEqual(fields[14::4], ["25"] * 7 + ["50"])
            self.assertEqual(fields[15::4], ["1"] + ["3"] * 7)
        self.assertEqual(self.db.execute("SELECT COUNT(*), SUM(xp) FROM profiles").fetchone(),
                         (8, 225))

    async def test_selected_teams(self):
        # The first and last players pick the same pair and kart.
        teams = [(7, 8, 0), (1, 2, 5), (7, 3, 8), (10, 9, 6),
                 (17, 18, 16), (19, 20, 18), (1, 4, 20), (7, 8, 0)]
        peers = []
        for i, team in enumerate(teams):
            peers.append(await self.join(i, 8, 4, team))
            for seat, peer in enumerate(peers):
                fields = await self.state(peer, 2, teams[:i+1])
                self.assertEqual(fields[3], str(seat))
                self.assertFalse(any(len(token) == 32 for token in fields))
        for i, voter in enumerate(peers):
            self.send(voter, "VOTE 2")
            for peer in peers:
                fields = await self.state(peer, 3 if i == 7 else 2, teams)
                self.assertEqual(fields[15+7*i], "2")
        for peer in peers:
            self.send(peer, "READY")
        for peer in peers:
            await self.state(peer, 4, teams)
            self.send(peer, "PAD 0 1")
        for peer in peers:
            self.assertEqual(await self.read(peer), "FRAME 0 1 1 1 1 1 1 1 1")
            self.send(peer, "FINISH 7")
        for peer in peers:
            self.assertEqual((await self.state(peer, 5, teams))[14::7], ["25"] * 7 + ["50"])
        # Profile ownership and progression survive a protocol change.
        await self.stop()
        await self.start()
        old = await self.join(7)
        self.assertEqual((await self.state(old, 2))[14], "50")

    async def test_selected_teams_compaction_and_cpu(self):
        teams = [(8, 7, 0), (9, 10, 6), (1, 7, 4), (15, 16, 7)]
        peers = []
        for i, team in enumerate(teams):
            peers.append(await self.join(i, 8, 4, team))
            for peer in peers:
                await self.state(peer, 2, teams[:i+1])
        # Voting reindexes every later seat. Loading and racing keep the
        # roster frozen, including the departing team's kart and drivers.
        peers.pop(1)[1].close()
        teams.pop(1)
        for seat, peer in enumerate(peers):
            self.assertEqual((await self.state(peer, 2, teams))[3], str(seat))
        room, = self.relay.rooms
        room.deadline = -1
        room.heartbeat()
        for peer in peers:
            self.assertEqual((await self.state(peer, 3, teams))[4:6], ["3", "3"])
        a, b, c = peers
        self.send(a, "READY")
        self.send(c, "READY")
        await self.until(lambda: room.players[0].ready and room.players[2].ready)
        b[1].close()
        for peer in (a, c):
            self.assertEqual(await self.read(peer), "BOT 0 1")
            self.assertEqual((await self.state(peer, 4, teams))[19], "CPU_2")
        a[1].close()
        self.assertEqual(await self.read(c), "BOT 0 0")
        self.assertEqual((await self.state(c, 4, teams))[12::7], ["CPU_1", "CPU_2", "Kart00000003"])

    async def test_protocol_isolation(self):
        old = await self.join(1)
        await self.state(old, 2)
        teams = [(1, 2, 5), (9, 10, 6)]
        a = await self.join(2, 2, 4, teams[0])
        self.assertEqual((await self.state(a, 2, teams[:1]))[5], "1")
        duplicate = await self.join(1, 2, 4, teams[0])
        self.assertEqual(await self.read(duplicate), "ERROR DUPLICATE")
        b = await self.join(3, 2, 4, teams[1])
        for peer in (a, b):
            self.assertEqual((await self.state(peer, 2, teams))[12::7], ["Kart00000002", "Kart00000003"])
        other = await self.join(4)
        for peer in (old, other):
            self.assertEqual((await self.state(peer, 2))[12::4], ["Kart00000001", "Kart00000004"])
        self.assertEqual(len(self.relay.rooms), 2)

    async def test_mixed_names_and_cpu(self):
        teams = [(7, 8, 0), (1, 2, 5), (9, 10, 6)]
        names = ["A-B +Race_123456", "Legacy_4", "Kart ~!"]
        tokens = [s.encode("ascii").hex() for s in names]
        aliases = ["A_B__Race_12", "Legacy_4", "Kart___"]
        peers = []
        for i, version in enumerate((5, 4, 5)):
            token = tokens[i] if version == 5 else names[i]
            peers.append(await self.join(i, 3, version, teams[i], token))
            for j, peer in enumerate(peers):
                fields = await self.state(peer, 2, teams[:i+1])
                self.assertEqual(fields[12::7], (aliases if j == 1 else tokens)[:i+1])
        self.assertEqual(len(self.relay.rooms), 1)
        legacy = await self.join(8, 3, 3)
        self.assertEqual((await self.state(legacy, 2))[5], "1")
        for i, voter in enumerate(peers):
            self.send(voter, "VOTE 1")
            for peer in peers:
                await self.state(peer, 3 if i == 2 else 2, teams)
        a, b, c = peers
        c[1].close()
        for peer in (a, b):
            self.assertEqual(await self.read(peer), "BOT 0 2")
            fields = await self.state(peer, 3, teams)
            self.assertEqual(fields[12::7], tokens[:2] + [b"CPU_3".hex()] if peer is a
                             else aliases[:2] + ["CPU_3"])
            self.send(peer, "READY")
        for peer in (a, b):
            await self.state(peer, 4, teams)
            self.send(peer, "PAD 0 2")
        for peer in (a, b):
            self.assertEqual(await self.read(peer), "FRAME 0 2 2 0")

    async def test_maximum_names_and_roster(self):
        peers = []
        team = (20, 19, 20)
        token = (b"W" * 16).hex()
        for i in range(8):
            peers.append(await self.join(i, 8, 5, team, token))
            for peer in peers:
                state = await self.state(peer, 2, [team] * len(peers))
                self.assertEqual(state[12::7], [token] * len(peers))
        room, = self.relay.rooms
        for player in room.players:
            player.xp = 9999
        room.start_loading()
        room.seed = 0xffffffff
        room.state()
        for peer in peers:
            fields = await self.state(peer, 3, [team] * 8)
            self.assertEqual(len(fields), 68)
            self.assertEqual(fields[12::7], [token] * 8)
            self.assertEqual(fields[13::7], ["100"] * 8)

    async def test_same_name_independent_xp_and_renames(self):
        team = (7, 8, 0)
        token = b"Twin Name".hex()
        a = await self.join(1, 2, 5, team, token)
        await self.state(a, 2, [team])
        b = await self.join(2, 2, 5, team, token)
        for peer in (a, b):
            self.assertEqual((await self.state(peer, 2, [team] * 2))[12::7], [token, token])
            self.send(peer, "VOTE 2")
        for peer in (a, b):
            await self.state(peer, 2, [team] * 2)
            await self.state(peer, 3, [team] * 2)
            self.send(peer, "READY")
        for peer in (a, b):
            await self.state(peer, 4, [team] * 2)
            self.send(peer, "PAD 0 42")
        for peer in (a, b):
            self.assertEqual(await self.read(peer), "FRAME 0 42 42")
            self.send(peer, "FINISH 1")
        for peer in (a, b):
            self.assertEqual((await self.state(peer, 5, [team] * 2))[14::7], ["25", "50"])
        await self.stop()
        await self.start()
        renamed = b"New-Name".hex()
        b = await self.join(2, 2, 5, team, renamed)
        self.assertEqual((await self.state(b, 2, [team]))[12:15], [renamed, "1", "50"])
        a = await self.join(1, 2, 4, team, "OldClient")
        self.assertEqual((await self.state(a, 2, [team] * 2))[14::7], ["50", "25"])

    async def test_invalid_names(self):
        for token in ("", "7", "7A", "67zz", "GG", "z", "00", "410d0a", "4100", "411f",
                      "417f", "4180", "c3a9", "41" * 17, "2041", "4120", "2020", "2d7e21"):
            bad = await self.join(1, 2, 5, (7, 8, 0), token)
            self.assertEqual(await self.read(bad), "ERROR HELLO", token)
        for version, team in ((3, None), (4, (7, 8, 0))):
            for name in ("A-B", "a" * 13):
                bad = await self.join(1, 2, version, team, name)
                self.assertEqual(await self.read(bad), "ERROR HELLO")
        self.assertFalse(self.relay.rooms or self.relay.keys)

    async def test_bad_teams(self):
        for version, data in ((3, (7, 8, 0)), (4, ()), (4, (7, 8)), (4, (7, 8, 0, 1)),
                              (5, (7, 8)), (6, (7, 8, 0))):
            peer = await self.join(1, 2, version, data)
            self.assertEqual(await self.read(peer), "ERROR HELLO")
        for data in ((0, 8, 0), (7, 0, 0), (21, 7, 0), (7, 21, 0), (8, 8, 0),
                     (7, 8, 21), (1, 2, 0), (7, 8, 5), (9, 10, 0), (7, 8, -1),
                     ("07", 8, 0), ("x", 7, 8), (7, 8, "1e2"), (7, 8, "0"*30)):
            peer = await self.join(1, 2, 4, data)
            self.assertEqual(await self.read(peer), "ERROR TEAM", str(data))
        self.assertFalse(self.relay.rooms or self.relay.keys)
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def battle(self, index, mode, size=4):
        return await self.join(index, size, 6, (7, 8, 0, mode), f"Battle{index}".encode().hex())

    async def battle_state(self, peer, mode, phase, count):
        fields = (await self.read(peer)).split()
        self.assertEqual(fields[:2], ["STATE", str(phase)])
        self.assertEqual(fields[4:6], [str(4 if phase == 2 else count), str(count)])
        self.assertEqual(len(fields), 13+7*count)
        self.assertEqual(fields[-1], str(mode))
        choices = fields[8:12]
        self.assertEqual(len(set(choices)), 4)
        self.assertTrue(all(1 <= int(arena) <= 6 for arena in choices))
        self.assertEqual(choices, self.ballots.setdefault(peer, choices))
        if phase != 2:
            self.assertIn(fields[6], choices)
        return fields

    async def test_battle_types_and_vs_never_share_rooms(self):
        vs = await self.join(10, 4, 5, (7,8,0), b"Versus".hex())
        await self.state(vs, 2, [(7,8,0)])
        for mode in (4, 7, 6):
            p1 = await self.battle(mode, mode)
            self.assertEqual((await self.battle_state(p1, mode, 2, 1))[2], "0")
            p2 = await self.battle(mode+10, mode)
            for p in (p1, p2):
                self.assertEqual((await self.battle_state(p, mode, 2, 2))[2], "60")
            room, = [r for r in self.relay.rooms if r.mode == mode]
            room.deadline = -1
            room.heartbeat()
            for p in (p1, p2):
                await self.battle_state(p, mode, 3, 2)
        self.assertEqual(len(self.relay.rooms), 4)

    async def test_four_player_battle_and_cpu_slot(self):
        for mode in (4, 7, 6):
            group = []
            remaining = 0
            for i in range(4):
                group.append(await self.battle(mode*10+i, mode))
                for p in group:
                    state = await self.battle_state(p, mode, 2, i+1)
                    remaining = self.check_vote_timer(state, remaining)
            for i, p in enumerate(group):
                self.send(p, f"VOTE {2 if i else 3}")
                for r in group:
                    state = await self.battle_state(r, mode, 3 if i==3 else 2, 4)
            self.assertEqual(state[6], state[9])
            for p in group:
                self.send(p, "READY")
            for p in group:
                await self.battle_state(p, mode, 4, 4)
            group.pop(1)[1].close()
            for p in group:
                self.assertEqual(await self.read(p), "BOT 0 1")
                await self.battle_state(p, mode, 4, 4)
                self.send(p, "PAD 0 1")
            for p in group:
                self.assertEqual(await self.read(p), "FRAME 0 1 0 1 1")
                self.send(p, "FINISH 2")
            for p in group:
                state = await self.battle_state(p, mode, 5, 4)
                self.assertEqual(state[14:-1:7], ["25", "0", "50", "25"])

    async def test_invalid_battle_rules_and_capacity(self):
        for mode, size in ((3, 4), (5, 4), (8, 4), (4, 8), (7, 2), ("04", 4)):
            peer = await self.battle(1, mode, size)
            self.assertEqual(await self.read(peer), "ERROR MODE")
        self.assertFalse(self.relay.rooms or self.relay.keys)

    def test_weight_classes(self):
        for pair, allowed in (
            ((1, 16), {3, 5, 9, 11, 13, 15, 16, 17, 20}),
            ((14, 10), {0, 2, 4, 8, 10, 12, 14, 20}),
            ((11, 20), {1, 6, 7, 18, 19, 20}),
        ):
            for pair_order in (pair, pair[::-1]):
                for kart in range(21):
                    raw = [str(i) for i in (*pair_order, kart)]
                    if kart in allowed:
                        self.assertEqual(selected_team(raw), (*pair_order, kart))
                    else:
                        with self.assertRaises(Invalid):
                            selected_team(raw)

    async def test_random_tie_break_only_draws_from_leaders(self):
        # Use high course IDs in both leading slots to catch slot/ID mixups.
        with patch("server.secrets.SystemRandom.sample", return_value=[12, 3, 11, 16]) as draw:
            peers = await self.lobby(5)
            draw.assert_called_once_with(range(1, 17), 4)
        with patch("server.secrets.choice", wraps=secrets.choice) as pick:
            for i, slot in enumerate([1, 4, 3, 1, 4]):
                self.send(peers[i], f"VOTE {slot}")
                for peer in peers:
                    state = await self.state(peer, 2 if i < 4 else 3)
                    if i == 4:
                        self.assertIn(state[6], ("12", "16"))
                        if peer is peers[0]:
                            winner = state[6]
                        self.assertEqual(state[6], winner)
            pick.assert_called_once_with([12, 16])

    async def test_large_queues_and_invalid_eighth_pad(self):
        for size in (5, 6, 7):
            waiting = await self.join(size + 20, size)
            self.assertEqual((await self.state(waiting, 2))[4], str(size))
            waiting[1].close()
        peers = await self.race(8)
        self.send(peers[7], "PAD 0 65536")
        self.assertEqual(await self.read(peers[7]), "ERROR RANGE")
        for peer in peers[:7]:
            self.assertEqual(await self.read(peer), "ERROR LEFT")
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def test_open_vote_then_partial_grid(self):
        a = await self.join(0, 8)
        self.assertEqual((await self.state(a, 2))[2:6], ["0", "0", "8", "1"])
        for choice in (1, 4):
            self.send(a, f"VOTE {choice}")
            state = await self.state(a, 2)
            self.assertEqual((state[2], state[15]), ("0", str(choice)))
        b = await self.join(1, 8)
        for p in (a, b):
            self.assertEqual((await self.state(p, 2))[2], "60")
        room, = self.relay.rooms
        first_deadline = room.deadline
        self.send(b, "VOTE 4")
        for p in (a, b):
            self.assertEqual((await self.state(p, 2))[15::4], ["4", "4"])
        c = await self.join(2, 8)
        for p in (a, b, c):
            await self.state(p, 2)
        self.assertEqual(room.deadline, first_deadline)
        b[1].close()
        for i, p in enumerate((a, c)):
            state = await self.state(p, 2)
            self.assertEqual(state[3:6], [str(i), "8", "2"])
            self.assertEqual(state[15::4], ["4", "0"])
        self.assertEqual(room.deadline, first_deadline)
        room.deadline = -1
        room.heartbeat()
        for i, p in enumerate((a, c)):
            self.assertEqual((await self.state(p, 3))[3:7], [str(i), "2", "2", self.ballots[a][3]])
            self.send(p, "READY")
        for p in (a, c):
            self.assertEqual((await self.state(p, 4))[4:7], ["2", "2", self.ballots[a][3]])

    async def test_reopen_full_room(self):
        a, b, c = await self.lobby(3)
        self.send(a, "VOTE 3")
        for p in (a, b, c):
            await self.state(p, 2)
        c[1].close()
        for p in (a, b):
            self.assertEqual((await self.state(p, 2))[2], "60")
        b[1].close()
        state = await self.state(a, 2)
        self.assertEqual((state[2], state[15]), ("0", "3"))
        new = await self.join(3, 3)
        for p in (a, new):
            self.assertEqual((await self.state(p, 2))[2], "60")
        room, = self.relay.rooms
        room.vote_deadline = room.deadline = room.deadline - 58
        last = await self.join(4, 3)
        for p in (a, new, last):
            self.assertLessEqual(int((await self.state(p, 2))[2]), 2)
        self.assertEqual(room.deadline, room.vote_deadline)

    async def test_loading_disconnect(self):
        (a, b, c), _ = await self.loading(3)
        self.send(a, "READY")
        self.send(c, "READY")
        room, = self.relay.rooms
        await self.until(lambda: room.players[0].ready and room.players[2].ready)
        b[1].close()
        for i, p in ((0, a), (2, c)):
            self.assertEqual(await self.read(p), "BOT 0 1")
            state = await self.state(p, 4)
            self.assertEqual(state[3:6], [str(i), "3", "3"])
            self.assertEqual(state[16:20], ["CPU_2", "1", "0", "0"])
            self.send(p, f"PAD 0 {10+i}")
        for p in (a, c):
            self.assertEqual(await self.read(p), "FRAME 0 10 0 12")

    async def test_silent_loaders_replaced_before_grid_timeout(self):
        (a, b, c, d), seed = await self.loading(4)
        room, = self.relay.rooms
        self.assertFalse(room.grid_deadline)
        self.send(a, "READY")
        await self.until(lambda: room.players[0].ready)
        limit = room.grid_deadline
        self.assertGreater(limit, time.monotonic())
        self.assertLessEqual(limit, time.monotonic() + GRID_WAIT_SECONDS)
        self.assertLess(GRID_WAIT_SECONDS + 1, 10)
        self.send(a, "READY")
        self.send(c, "READY")
        await self.until(lambda: room.players[2].ready)
        self.assertEqual(limit, room.grid_deadline)
        room.heartbeat()
        self.assertEqual(room.phase, 3)
        for p in (a, b, c, d):
            await self.state(p, 3)
        room.grid_deadline = time.monotonic() - .01
        room.heartbeat()
        for p in (a, c):
            self.assertEqual(await self.read(p), "BOT 0 1")
            self.assertEqual(await self.read(p), "BOT 0 3")
            self.assertEqual((await self.state(p, 4))[6:8], seed)
            self.send(p, "PAD 0 42")
        for p in (a, c):
            self.assertEqual(await self.read(p), "FRAME 0 42 0 42 0")

    async def test_ready_player_leaves_before_other_players_load(self):
        (a, b, c), _ = await self.loading(3)
        room, = self.relay.rooms
        self.send(a, "READY")
        await self.until(lambda: room.grid_deadline)
        a[1].close()
        await self.until(lambda: room.players[0].cpu)
        self.assertFalse(room.grid_deadline)
        for p in (b, c):
            self.assertEqual(await self.read(p), "BOT 0 0")
            await self.state(p, 3)
            self.send(p, "READY")
        for p in (b, c):
            await self.state(p, 4)

    async def test_pending_inputs_replaced(self):
        a, b, c = await self.race(3)
        for p in (a, b, c):
            self.send(p, "PAD 0 50")
        for p in (a, b, c):
            self.assertEqual(await self.read(p), "FRAME 0 50 50 50")
        self.send(b, "PAD 1 44\nPAD 2 45")
        room, = self.relay.rooms
        await self.until(lambda: len(room.players[1].pads) == 2)
        b[1].close()
        for p in (a, c):
            self.assertEqual(await self.read(p), "BOT 1 1")
            await self.state(p, 4)
            self.send(p, "PAD 1 99\nPAD 2 88")
        for p in (a, c):
            self.assertEqual(await self.read(p), "FRAME 1 99 0 99")
            self.assertEqual(await self.read(p), "FRAME 2 88 0 88")
        a[1].close()
        self.assertEqual(await self.read(c), "BOT 3 0")
        self.assertEqual((await self.state(c, 4))[3], "2")
        self.send(c, "PAD 3 11")
        self.assertEqual(await self.read(c), "FRAME 3 0 0 11")
        self.send(c, "FINISH 2")
        self.assertEqual((await self.state(c, 5))[14::4], ["0", "0", "50"])
        self.assertEqual(self.db.execute("SELECT xp FROM profiles").fetchall(), [(50,)])

    async def test_stalled_sockets(self):
        a, b, c = await self.race(3)
        self.send(a, "PAD 0 21\nPAD 1 22")
        room, = self.relay.rooms
        await self.until(lambda: len(room.players[0].pads) == 2)
        room.blocked_since -= 1.4
        room.heartbeat()
        self.assertEqual(await self.read(a), "BOT 0 1")
        self.assertEqual(await self.read(a), "BOT 0 2")
        self.assertEqual((await self.state(a, 4))[12::4], ["Kart00000000", "CPU_2", "CPU_3"])
        self.assertEqual(await self.read(a), "FRAME 0 21 0 0")
        self.assertEqual(await self.read(a), "FRAME 1 22 0 0")
        for p in (b, c):
            self.assertEqual(await self.read(p), "")
        self.assertFalse(room.blocked_since)
        self.assertEqual(room.tick, 2)
        a[1].close()
        await self.until(lambda: not self.relay.rooms)
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def paced_pair(self):
        peers = []
        for i in range(2):
            peers.append(await self.join(i, 2, 7, (7, 8, 0, 3), f"P{i}".encode().hex()))
            for p in peers:
                await self.state(p, 2, [(7, 8, 0)]*len(peers))
        for i in range(2):
            self.send(peers[i], "VOTE 2")
            for p in peers:
                await self.state(p, 2+i, [(7, 8, 0)]*2)
        for p in peers:
            self.send(p, "READY")
        for p in peers:
            await self.state(p, 4, [(7, 8, 0)]*2)
        room, = self.relay.rooms
        self.assertEqual(room.protocol, 7)
        return *peers, room

    async def test_paced_gap_is_authoritative(self):
        a, b, room = await self.paced_pair()
        # Freeze just this clock and drive it manually for precise boundary checks.
        room.stop_clock()
        room.pad(room.players[0], 0, 11)
        room.pad(room.players[1], 0, 12)
        for tick in range(4):
            if tick:
                room.pad(room.players[0], tick, tick+11)
            if tick == 3:
                room.pad(room.players[1], 1, 22)
            room.advance()
            room.stop_clock()
            for p in (a, b):
                self.assertEqual(await self.read(p), f"FRAME {tick} {tick+11} {22 if tick == 3 else 12}")
        with self.assertRaises(Invalid):
            room.pad(room.players[1], 1, 99)
        with self.assertRaises(Invalid):
            room.pad(room.players[1], room.tick+MAX_AHEAD, 99)
        room.players[1].last_input -= STALL_SECONDS+0.1
        room.pad(room.players[0], 4, 18)
        room.advance()
        room.stop_clock()
        self.assertEqual(await self.read(a), "BOT 4 1")
        await self.state(a, 4, [(7, 8, 0)]*2)
        self.assertEqual(await self.read(a), "FRAME 4 18 0")
        self.assertEqual(await self.read(b), "")
        self.send(a, "FINISH 0")
        await self.state(a, 5, [(7, 8, 0)]*2)
        self.assertIsNone(room.timer)

    async def test_one_silent_peer_does_not_block_clock(self):
        a, b, room = await self.paced_pair()
        for i in range(8):
            self.send(a, f"PAD {i} 10")
            first, second = await asyncio.gather(self.read(a), self.read(b))
            self.assertEqual(first, second)
            self.assertTrue(first.startswith(f"FRAME {i} "))
        self.assertFalse(room.players[1].cpu)
        self.send(a, "SYNC 6 101")
        self.send(b, "SYNC 6 102")
        await self.until(lambda: not room.phase)
        self.assertIsNone(room.timer)
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def test_timeout_vote_then_loading_timeout(self):
        peers = await self.lobby(4)
        self.send(peers[1], "VOTE 2")
        for p in peers:
            await self.state(p, 2)
        room, = self.relay.rooms
        room.deadline = -1
        room.heartbeat()
        for p in peers:
            self.assertEqual((await self.state(p, 3))[6], self.ballots[p][1])
        room.deadline = -1
        room.heartbeat()
        for p in peers:
            self.assertEqual(await self.read(p), "ERROR TIMEOUT")

    async def test_desync(self):
        a, b = await self.race()
        self.send(a, "SYNC 0 5")
        self.send(b, "SYNC 0 6")
        for p in (a, b):
            self.assertEqual(await self.read(p), "ERROR DESYNC")
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def test_conflicting_results(self):
        a, b = await self.race()
        for p in (a, b):
            self.send(p, "PAD 0 0")
        for i, p in enumerate((a, b)):
            self.assertEqual(await self.read(p), "FRAME 0 0 0")
            self.send(p, f"FINISH {i}")
        for p in (a, b):
            self.assertEqual(await self.read(p), "ERROR DESYNC")
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    async def test_finish_with_inflight_pads_and_retries(self):
        a, b = await self.race()
        for p in (a, b):
            self.send(p, "PAD 0 0")
        for p in (a, b):
            self.assertEqual(await self.read(p), "FRAME 0 0 0")
        # First peer finishes early with extra inputs already in flight.
        self.send(a, "PAD 1 11\nPAD 2 12\nFINISH 0\nFINISH 0")
        self.send(b, "PAD 1 21\nPAD 2 22")
        for p in (a, b):
            self.assertEqual(await self.read(p), "FRAME 1 11 21")
            self.assertEqual(await self.read(p), "FRAME 2 12 22")
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())
        self.send(b, "FINISH 0\nFINISH 0\nPAD 3 23\nSYNC 3 9")
        for p in (a, b):
            self.assertEqual((await self.state(p, 5))[14::4], ["50", "25"])
        self.send(b, "FINISH 1")
        self.assertEqual(await self.read(b), "ERROR COMMAND")
        self.assertEqual(self.db.execute("SELECT xp FROM profiles ORDER BY xp").fetchall(),
                         [(25,), (50,)])

    async def test_pending_finish_disconnect(self):
        a, b, c = await self.race(3)
        for p in (a, b, c):
            self.send(p, "PAD 0 0")
        for p in (a, b, c):
            self.assertEqual(await self.read(p), "FRAME 0 0 0 0")
        self.send(a, "FINISH 0")
        room, = self.relay.rooms
        await self.until(lambda: room.players[0].finish == 0)
        b[1].close()
        for p in (a, c):
            self.assertEqual(await self.read(p), "BOT 1 1")
            await self.state(p, 4)
        # Seat 2 is still connected and must independently confirm the winner.
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())
        self.send(c, "FINISH 0")
        for p in (a, c):
            self.assertEqual((await self.state(p, 5))[14::4], ["50", "0", "25"])
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM profiles").fetchone(), (2,))

    async def test_lookahead_limit(self):
        a, b = await self.race()
        for i in range(9):
            self.send(a, f"PAD {i} 0")
        self.assertEqual(await self.read(a), "ERROR ORDER")
        self.assertEqual(await self.read(b), "ERROR LEFT")

    async def test_queue_sizes_disconnect_and_duplicates(self):
        waiting = await self.join(7, 3)
        await self.state(waiting, 2)
        duplicate = await self.join(7)
        self.assertEqual(await self.read(duplicate), "ERROR DUPLICATE")
        a, b = await self.race()
        a[1].close()
        self.assertEqual(await self.read(b), "BOT 0 0")
        self.assertEqual((await self.state(b, 4))[12:16], ["CPU_1", "1", "0", "0"])
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())
        other = await self.join(9, 3)
        self.assertEqual((await self.state(waiting, 2))[5], "2")
        await self.state(other, 2)
        waiting[1].close()
        self.assertEqual((await self.state(other, 2))[2:6], ["0", "0", "3", "1"])

    async def test_bad_packets(self):
        for version in (1, 2):
            legacy = await self.join(0, version=version)
            self.assertEqual(await self.read(legacy), "ERROR HELLO")
        for size in (1, 9, "08", "8x"):
            bad = await self.join(0, size)
            self.assertEqual(await self.read(bad), "ERROR HELLO")
        a, b = await self.lobby()
        self.send(a, "VOTE 5")
        self.assertEqual(await self.read(a), "ERROR RANGE")
        self.assertEqual((await self.state(b, 2))[2:6], ["0", "0", "2", "1"])
        b[1].close()
        await self.until(lambda: not self.relay.clients)
        a, b = await self.race()
        self.send(a, "PAD 1 2")
        self.assertEqual(await self.read(a), "ERROR ORDER")
        self.assertEqual(await self.read(b), "ERROR LEFT")


if __name__ == "__main__":
    unittest.main()
