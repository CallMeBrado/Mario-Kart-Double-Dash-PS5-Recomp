# SPDX-License-Identifier: GPL-3.0-or-later
"""Matchmaking and ordered controller relay for VS racing and Battle Mode."""
import argparse
import asyncio
import hashlib
import math
import re
import secrets
import sqlite3
import time
from collections import deque
from pathlib import Path
if __package__:
    from .activity import Activity, MODES
    from .review import MANIFEST, Review, identity
    from . import trials, progress, people
else:
    from activity import Activity, MODES
    from review import MANIFEST, Review, identity
    import trials, progress, people

VOTE, LOAD, RACE, RESULTS = range(2, 6)
MAX_CLIENTS = 128
MAX_AHEAD = 8
MAX_XP = 9999
STALL_SECONDS = 1.15
# A ready client waits 10 seconds. Leave room for a one-second heartbeat
# and delivery of the roster and race start.
GRID_WAIT_SECONDS = 8
TICK_SECONDS = 1.0 / 59.94
GRID_GRACE = 0.15
HISTORY = 96
HOLD_TICKS = 6
MAX_RESERVE = 3
CODE_DIGITS = 8
PRIVATE_RESULTS_SECONDS = 6
PUBLIC_RESULTS_SECONDS = 8
MAX_ROUNDS = 16
ALL_CUP, CUSTOM_CUP = 5, 6
GP_POINTS = (10, 8, 6, 4, 3, 2, 1, 0)
METRICS = ("xp", "wins", "titles", "vs", "balloon", "shine", "blast")
PAGE_SIZE = 8
CPU_TEAMS = ((7,8,0),(1,2,3),(9,10,6),(5,6,2),(13,14,1),(11,12,4),(15,16,7))
VS, BALLOON, SHINE, BOMB = 3, 4, 7, 6
BATTLES = (BALLOON, SHINE, BOMB)
CAREER_MODES = (VS, *BATTLES)
EMPTY_RECORD = (0,)*12

# Native GM4E01 driver and kart IDs. The heavier driver sets the class
# (0 light, 1 medium, 2 heavy). Parade Kart can carry any pair.
DRIVER_CLASS = (None, 0, 0, 0, 0, 1, 1, 1, 1, 2, 1, 1, 1, 2, 0, 2, 0, 0, 0, 2, 2)
KART_CLASS = (1, 2, 1, 0, 1, 0, 2, 2, 1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 2, 2, 2)
PARADE_KART = 20


class Invalid(Exception):
    """One error code suitable for returning to the peer."""


def cup_tracks(cup, custom=()):
    if cup == CUSTOM_CUP:
        if not 2 <= len(custom) <= MAX_ROUNDS or len(set(custom)) != len(custom) or min(custom)<1:
            raise Invalid("CUP")
        return tuple(custom)
    if custom:
        raise Invalid("CUP")
    if cup == ALL_CUP:
        return (1, *secrets.SystemRandom().sample(range(2,16),14), 16)
    if 1 <= cup <= 4:
        return tuple(range(4*cup-3, 4*cup+1))
    return ()


def number(token, limit):
    if len(token) > 10 or not token.isdigit() or int(token) > limit:
        raise Invalid("RANGE")
    return int(token)


def week_number():
    # Unix day zero was Thursday. Monday 00:00 UTC begins a new week.
    return (int(time.time())//86400 + 3)//7


def update_ranks(db, player, mode, won, champion, week):
    wins = [int(won and mode==m) for m in CAREER_MODES]
    for period in (0, week):
        db.execute("""INSERT INTO rankings VALUES (?,?,?,?,?,?,?,?,?,?)
                    ON CONFLICT(period,key) DO UPDATE SET
                    name=excluded.name, xp=xp+excluded.xp, wins=wins+excluded.wins,
                    titles=titles+excluded.titles, vs=vs+excluded.vs,
                    balloon=balloon+excluded.balloon, shine=shine+excluded.shine,
                    blast=blast+excluded.blast""",
                   (period, player.key, player.name, 50 if won else 25,
                    int(won), int(champion), *wins))


def display_name(token, extended):
    if not extended:
        if not re.fullmatch(r"[A-Za-z0-9_]{1,12}", token):
            raise Invalid("HELLO")
        return token
    # One token even for names containing spaces. Reject noncanonical
    # hex and control bytes before constructing a roster.
    if not re.fullmatch(r"(?:[0-9a-f]{2}){1,16}", token):
        raise Invalid("HELLO")
    raw = bytes.fromhex(token)
    if (not re.fullmatch(rb"[ -~]+", raw) or raw != raw.strip()
            or not re.search(rb"[A-Za-z0-9_]", raw)):
        raise Invalid("HELLO")
    return raw.decode("ascii")


def selected_team(tokens):
    if len(tokens) != 3 or any(not re.fullmatch(r"0|[1-9][0-9]?", field) for field in tokens):
        raise Invalid("TEAM")
    front, rear, kart = map(int, tokens)
    if (not 1 <= front < len(DRIVER_CLASS) or not 1 <= rear < len(DRIVER_CLASS)
            or front == rear or kart >= len(KART_CLASS)):
        raise Invalid("TEAM")
    if kart != PARADE_KART and KART_CLASS[kart] != max(DRIVER_CLASS[front], DRIVER_CLASS[rear]):
        raise Invalid("TEAM")
    return front, rear, kart


class Player:
    def __init__(self, writer):
        self.writer = writer
        self.xp = 0
        self.team = None
        self.hex_names = False
        self.profile = self.install = None
        self.wants_stats = False
        self.extras = False
        self.stay = False
        self.style = (0,0,0,0,1)
        self.rules = False
        self.cups = False
        self.managed = self.quit = False
        self.member = self.ping = self.probe = 0
        self.points = 0
        self.series_wins = 0
        self.career = EMPTY_RECORD
        self.reset_round()

    def reset_round(self):
        self.unlocked = 0
        self.prepared = False
        self.cpu = False
        self.vote = 0
        self.ready = False
        self.pads = deque()
        self.finish = None
        self.sequence = 0
        self.last_input = 0
        self.last_value = 0
        self.missed = self.reserve = 0
        self.last_gap = self.last_growth = -120
        self.last_check = -30
        self.position = None
        self.distance = 0

    def measure(self, tick, x, z):
        # The game's ground plane uses centimetres. Integrate consecutive
        # half-second checkpoints only, excluding large respawn jumps.
        if self.position is not None:
            previous, px, pz = self.position
            length = math.hypot(x-px, z-pz)
            if tick == previous+30 and length <= 5000:
                self.distance += round(length)
        self.position = tick, x, z

    def record(self, mode, won, ticks):
        fields = list(self.career)
        index = 2*CAREER_MODES.index(mode)
        fields[index] += 1
        fields[index+1] += int(won)
        fields[8] += self.distance
        fields[9] += ticks
        fields[10] = fields[10]+1 if won else 0
        fields[11] = max(fields[10], fields[11])
        return tuple(fields)

    def stats_line(self, seat=None, extras=False):
        # Never send an account key or installation identifier. Distances
        # stay in cm in storage so short matches add up without rounding.
        values = list(EMPTY_RECORD if self.cpu else self.career)
        values[8] = round(values[8]/1609.344)  # hundredths of a mile
        values[9] = round(values[9]*TICK_SECONDS)
        if extras:
            values.extend((*self.style,self.unlocked) if not self.cpu else (0,0,0,0,1,0))
        prefix = f"MY_STATS {self.xp}" if seat is None else f"CAREER {seat}"
        return prefix + " " + " ".join(map(str, values))

    def sample(self, tick):
        # Only the relay fills gaps. Every console sees the exact same
        # controls, including the client whose packet was late.
        if self.cpu or self.finish is not None:
            return 0
        if not self.pads or (self.missed and len(self.pads) <= self.reserve):
            if not self.missed and tick >= 30 and tick-self.last_growth >= 15:
                self.reserve = min(MAX_RESERVE, self.reserve+1)
                self.last_growth = tick
            self.last_gap = tick
            self.missed += 1
            return self.last_value if self.missed <= HOLD_TICKS else 0
        self.missed = 0
        if self.reserve and tick-self.last_gap >= 120:
            self.reserve -= 1
            self.last_gap = tick
        # Drain bursts without replaying seconds of stale steering. Prefer
        # merging identical button states so taps survive ordinary jitter.
        if len(self.pads) > 3+self.reserve:
            for i in range(len(self.pads)-1):
                if (self.pads[i] ^ self.pads[i+1]) & 0x7ff == 0:
                    del self.pads[i]
                    break
        self.last_value = self.pads.popleft()
        return self.last_value

    def send(self, line):
        if not self.cpu and not self.writer.is_closing():
            if self.writer.transport.get_write_buffer_size() > 32768:
                self.writer.transport.abort()
                return
            self.writer.write((line + "\n").encode("ascii"))

    def status(self, hex_names):
        name = (self.name.encode("ascii").hex() if hex_names
                else re.sub(r"[^A-Za-z0-9_]", "_", self.name[:12]))
        fields = f"{name} {1 + self.xp // 100} {self.xp} {self.vote}"
        if self.team is not None:
            fields += " " + " ".join(map(str, self.team))
        return fields


class Room:
    def __init__(self, size, db, protocol, mode=VS, store=None, code=None, directory=None):
        self.capacity = size
        self.db = db
        self.protocol = protocol
        self.mode = mode
        self.store = store
        self.code = code
        self.players = []
        self.waiting = []
        self.directory = directory
        self.custom = False
        self.managed = False
        self.next_member = 0
        self.kicked = set()
        self.away = {}
        self.engine, self.items, self.cpus = 1, 0, 0
        self.rounds = self.round = 1
        self.revision = 0
        self.bot_wins = [0]*7
        self.cups = False
        self.cup = 0
        self.tracks = ()
        self.bot_points = [0]*7
        self.practice = False
        self.new_ballot()

    def new_ballot(self, previous=0):
        self.revision += 1
        self.size = self.capacity
        self.review = None
        self.phase = VOTE
        # Keep the previous course off the next ballot.
        pool = range(1, 17 if self.mode == VS else 7)
        if previous:
            pool = [track for track in pool if track != previous]
        self.choices = ([self.tracks[self.round-1]]*4 if self.cup else
                        secrets.SystemRandom().sample(pool, 4))
        self.places = ()
        self.vote_deadline = self.blocked_since = 0
        self.deadline = self.course = self.seed = self.tick = 0
        self.checks = {}
        self.timer = None
        self.next_frame = 0

    def configure(self, p, words):
        if self.phase != VOTE or p is not self.players[0] or len(words) < 7:
            return
        if number(words[1], 0xffffffff) != self.revision:
            return
        mode, engine, items, cpus, rounds = (number(w, limit) for w, limit in
                                            zip(words[2:], (7, 3, 3, 7, MAX_ROUNDS)))
        cup = 0
        tracks = ()
        if len(words)>7:
            if not self.cups or mode!=VS:
                raise Invalid("CUP")
            cup = number(words[7], CUSTOM_CUP)
            tracks = cup_tracks(cup, tuple(number(w,16) for w in words[8:]))
            if not cup or rounds!=len(tracks):
                raise Invalid("CUP")
        capacity = 8 if mode == VS else 4
        if (mode not in CAREER_MODES or cpus >= capacity or not rounds
                or (mode != VS and (engine != 1 or items)) or len(self.players)+len(self.away) > capacity):
            # Someone may have joined while the host was editing.
            p.send("RULES_BUSY")
            return
        schedule_changed = cup!=self.cup or (cup==CUSTOM_CUP and tracks!=self.tracks)
        if not schedule_changed and (mode, engine, items, cpus, rounds) == (
                self.mode, self.engine, self.items, self.cpus, self.rounds):
            return
        self.engine, self.items, self.cpus, self.rounds = engine, items, cpus, rounds
        self.round = 1
        self.bot_wins = [0]*7
        self.bot_points = [0]*7
        for peer in self.players:
            peer.series_wins = peer.points = 0
            peer.prepared = False
        self.away={k:(until,install,0,0) for k,(until,install,_,_) in self.away.items()}
        if mode != self.mode or schedule_changed or cup:
            self.cup, self.tracks = cup, tracks
            self.mode, self.capacity = mode, capacity
            for peer in self.players:
                peer.vote = 0
            self.new_ballot()
        else:
            self.revision += 1
        self.state()

    def stop_clock(self):
        if self.timer is not None:
            self.timer.cancel()
            self.timer = None

    def add(self, player):
        self.next_member += 1
        player.member = self.next_member
        self.players.append(player)
        if self.code:
            # Seat zero is the host. The next player inherits the controls
            # if the host leaves before launch.
            player.send(f"ROOM {self.code} {self.mode}")
            self.state(stats=True)
            return
        now = time.monotonic()
        if len(self.players) == 2:
            self.vote_deadline = self.deadline = now + 60
        if len(self.players) == self.size:
            self.deadline = min(self.vote_deadline, now + 5)
        self.state(stats=True)

    def humans(self):
        return [p for p in self.players if not p.cpu and not p.writer.is_closing()]

    def queue_status(self):
        if self.waiting:
            active = len(self.humans())
            for position,p in enumerate(self.waiting,1):
                p.send(f"QUEUE {self.course} {active} {position}")

    def public_ballot(self, keep):
        # A queued connection never owns a seat, receives controller frames
        # or earns XP for a round already in progress.
        survivors = [p for p in self.humans() if p.stay] if keep else []
        for p in self.players:
            if p not in survivors and p.writer is not None:
                p.writer.close()
        self.players = survivors
        for p in self.waiting:
            if not p.writer.is_closing():
                if self.directory:
                    self.directory.meet(p,self)
                self.players.append(p)
        self.waiting.clear()
        if not self.players:
            self.phase = 0
            return
        for p in self.players:
            p.reset_round()
        self.new_ballot(self.course)
        if len(self.players)>=2:
            now = time.monotonic()
            self.vote_deadline = now + 60
            self.deadline = now + 5 if len(self.players)==self.capacity else self.vote_deadline
        self.state(stats=True)

    def state(self, stats=False):
        self.queue_status()
        left = max(0, math.ceil(self.deadline - time.monotonic()))
        choices = " ".join(map(str, self.choices))
        suffix = "" if self.mode == VS else f" {self.mode}"
        # Protocol 5 changes the name encoding only. Send each client its
        # own rendition of the same seats, including any CPU replacements.
        rosters = {}
        # Send a complete snapshot before the corresponding roster, only
        # on membership changes, results and a fresh private ballot.
        records = {}
        if self.managed and self.phase==VOTE:
            ready = sum(1<<i for i,peer in enumerate(self.players) if not i or peer.prepared)
            lobby = f"LOBBY {ready} " + " ".join(f"{peer.member} {peer.ping}" for peer in self.players)
        if self.custom:
            bots = sum(1 << i for i, peer in enumerate(self.players) if peer.cpu)
            wins = " ".join(str(peer.series_wins) for peer in self.players)
            rules = (f"RULES {self.revision} {self.mode} {self.engine} {self.items} {self.cpus} "
                     f"{self.rounds} {self.round} {bots} {int(self.practice)} {wins}")
            if self.cup:
                route = "".join(f"{x-1:x}" for x in self.tracks)
                points = " ".join(str(peer.points) for peer in self.players)
                places = "".join(map(str,self.places)) if self.phase == RESULTS else "-"
                rules += f" CUP {self.cup} {route} {places} {points}"
        for i, p in enumerate(self.players):
            if p.cpu:
                continue
            if stats and p.wants_stats and not p.cpu:
                if p.extras not in records:
                    records[p.extras] = [peer.stats_line(j,p.extras) for j, peer in enumerate(self.players)]
                for record in records[p.extras]:
                    p.send(record)
            if p.hex_names not in rosters:
                rosters[p.hex_names] = " ".join(q.status(p.hex_names) for q in self.players)
            if self.managed and self.phase==VOTE:
                p.send(lobby)
            if self.custom:
                p.send(rules)
            p.send(f"STATE {self.phase} {left} {i} {self.size} {len(self.players)} "
                   f"{self.course} {self.seed} {choices} {rosters[p.hex_names]}{suffix}")

    def close(self, code=None):
        self.stop_clock()
        if self.review:
            self.review.finish(self.tick, code or "ended")
        self.phase = 0
        for p in self.players:
            if code:
                p.send("ERROR " + code)
            if p.writer is not None:
                p.writer.close()
        if self.waiting:
            self.public_ballot(False)

    def reserve(self, player):
        if not self.managed or player.quit or player.key in self.kicked:
            return
        # During a match the CPU finishes this round. Reserve only the
        # human's earlier points until the next lobby, never the CPU award.
        until = time.monotonic()+90 if self.phase==VOTE else float("inf")
        self.away[player.key] = (until, player.install, player.points, player.series_wins)

    def expire(self):
        now = time.monotonic()
        self.away = {key:value for key,value in self.away.items() if now<value[0]}

    def leave(self, player):
        if player in self.waiting:
            self.waiting.remove(player)
            self.queue_status()
            return
        if player not in self.players:  # Kicked or pruned at a round boundary.
            return
        if self.phase == VOTE:
            self.reserve(player)
            self.players.remove(player)
            if not self.players:
                self.close()
                return
            if len(self.players) == 1:
                self.vote_deadline = 0
            self.deadline = self.vote_deadline
            self.state(stats=True)
        elif self.phase in (LOAD, RACE) and not player.cpu:
            self.replace([player])
        # Keep the final standings in seat order until results end.
        elif self.phase == RESULTS:
            if not player.cpu:
                self.reserve(player)
            if all(p.cpu or p.writer.is_closing() for p in self.players):
                self.close()

    def replace(self, departed):
        # Preserve every seat after course selection. No queued input from
        # the old controller may reach or follow the bot's activation tick.
        for p in departed:
            self.reserve(p)
            if self.review:
                self.review.event(self.tick, "CPU takeover", self.players.index(p))
            p.writer.close()
            p.cpu = p.ready = True
            p.name = f"CPU_{self.players.index(p)+1}"
            p.xp = p.vote = p.series_wins = p.points = 0
            p.pads.clear()
            p.finish = None
        if all(p.cpu for p in self.players):
            self.close()
            return
        for p in departed:
            for peer in self.players:
                peer.send(f"BOT {self.tick} {self.players.index(p)}")
        if self.phase == LOAD:
            self.start_if_ready()
        elif self.award_if_finished():
            return
        self.state()
        if self.phase == RACE and self.protocol != 7:
            self.flush_pads()

    def start_loading(self):
        self.launched = time.monotonic()
        self.practice = len(self.players) == 1
        votes = [p.vote for p in self.players]
        totals = [votes.count(slot) for slot in range(1, 5)]
        highest = max(totals)
        self.course = (self.tracks[self.round-1] if self.cup else
                       secrets.choice([track for track, n in zip(self.choices, totals) if n == highest]))
        self.seed = secrets.randbelow(0xffffffff) + 1
        # Humans always have priority until launch. CPU seats own no
        # socket, account, vote or XP and never delay the ready check.
        for i in range(min(self.cpus, self.capacity-len(self.players))):
            bot = Player(None)
            bot.cpu = bot.ready = True
            bot.name = f"CPU {i+1}"
            bot.team = CPU_TEAMS[i]
            bot.series_wins = self.bot_wins[i]
            bot.points = self.bot_points[i]
            self.players.append(bot)
        self.size = len(self.players)
        if self.store:
            self.review = Review(self.store, self.mode, self.course, self.players)
            if self.cup:
                self.review.event(0, "Grand Prix", None, f"Cup {self.cup}, race {self.round}/{self.rounds}")
        self.phase = LOAD
        self.grid_deadline = 0
        self.deadline = time.monotonic() + 120

    def start_if_ready(self):
        if not all(p.ready for p in self.players):
            # Pre-filled CPU seats must not start a timer before a human
            # reaches the grid. A retry must not extend another peer's wait.
            if not any(p.ready and not p.cpu for p in self.players):
                self.grid_deadline = 0
            elif not self.grid_deadline:
                self.grid_deadline = time.monotonic() + GRID_WAIT_SECONDS
            return
        self.phase = RACE
        now = time.monotonic()
        self.deadline = now + 10
        if self.protocol == 7:
            for p in self.players:
                p.last_input = now
            # READY can precede delivery of the start message by a
            # full round trip. Prime each seat before starting the
            # clock, with a bounded fallback if a client disappears.
            self.next_frame = now + GRID_GRACE
            self.timer = asyncio.get_running_loop().call_later(GRID_GRACE, self.advance)

    def advance(self):
        # Deadlines are relative to the previous target, not the arrival
        # of the last controller packet. Never drop a simulation tick.
        self.timer = None
        if self.phase != RACE:
            return
        now = time.monotonic()
        missing = [p for p in self.players if not p.cpu and p.finish is None
                   and now-p.last_input >= STALL_SECONDS]
        if missing:
            if self.review:
                for p in missing:
                    self.review.event(self.tick, "Input timeout", self.players.index(p))
            self.replace(missing)
            if self.phase != RACE:
                return
        values = " ".join(str(p.sample(self.tick)) for p in self.players)
        line = f"FRAME {self.tick} {values}"
        for p in self.players:
            p.send(line)
        self.tick += 1
        # A suspended server must not run a burst of old timers to catch up.
        self.next_frame = max(self.next_frame+TICK_SECONDS, now-TICK_SECONDS)
        delay = max(0, self.next_frame-time.monotonic())
        self.timer = asyncio.get_running_loop().call_later(delay, self.advance)

    def heartbeat(self):
        now = time.monotonic()
        if self.phase == LOAD and self.grid_deadline and now >= self.grid_deadline:
            stalled = [p for p in self.players if not p.ready]
            if self.review:
                for p in stalled:
                    self.review.event(0, "Loading timeout", self.players.index(p))
            self.replace(stalled)
            return
        if self.managed and self.phase==VOTE:
            self.expire()
            for peer in self.players:
                if not peer.probe or now-peer.probe>5:
                    peer.probe = now
                    peer.send(f"PROBE {int(now*1000)&0xffffffff}")
        if self.phase == RACE and self.blocked_since and now - self.blocked_since >= STALL_SECONDS:
            stalled = [p for p in self.players if not p.cpu and not p.pads and p.finish is None]
            if stalled:
                self.replace(stalled)
                return
        if self.deadline and now >= self.deadline:
            if self.phase == VOTE:
                self.start_loading()
            elif self.phase == RESULTS and not self.code:
                self.public_ballot(True)
                return
            elif self.phase == RESULTS and self.code:
                # Reuse the authenticated connections. Compact seats in
                # order so the first remaining player inherits hosting.
                self.round = self.round % self.rounds + 1
                for key,(until,install,pts,wins) in list(self.away.items()):
                    until += now-self.launched  # Nobody can return during a round.
                    self.away[key]=(min(until,now+90),install,pts if self.round>1 else 0,
                                    wins if self.round>1 else 0)
                self.practice = False
                self.bot_wins = [0]*7
                self.bot_points = [0]*7
                if self.round > 1:
                    for i, bot in enumerate(p for p in self.players if p.writer is None):
                        self.bot_wins[i] = bot.series_wins
                        self.bot_points[i] = bot.points
                elif self.cup == ALL_CUP:
                    self.tracks = cup_tracks(self.cup)
                self.players = [p for p in self.players if not p.cpu and not p.writer.is_closing()]
                if not self.players:
                    self.close()
                    return
                for p in self.players:
                    p.reset_round()
                    if self.round == 1:
                        p.series_wins = p.points = 0
                self.new_ballot(self.course)
                self.state(stats=True)
                return
            else:
                self.close(None if self.phase == RESULTS else "TIMEOUT")
                return
        self.state()

    def pad(self, player, tick, value):
        if self.protocol == 7:
            # Sequence numbers describe this sender's samples. They are not
            # permission to modify an already broadcast simulation frame.
            if tick != player.sequence or not self.tick-HISTORY <= tick < self.tick+MAX_AHEAD:
                raise Invalid("ORDER")
            player.sequence += 1
            player.last_input = time.monotonic()
            self.deadline = player.last_input+10
            if len(player.pads) >= MAX_AHEAD:
                player.pads.popleft()
            player.pads.append(value & 0xff7f)
            if not self.tick and self.timer and all(p.cpu or p.pads for p in self.players):
                self.stop_clock()
                self.next_frame = player.last_input
                self.advance()
            return
        if len(player.pads) >= MAX_AHEAD or tick != self.tick + len(player.pads):
            raise Invalid("ORDER")
        player.pads.append(value)
        self.flush_pads()

    def flush_pads(self):
        # A handoff can release multiple ticks. At most MAX_AHEAD real
        # samples are buffered and each iteration always consumes one.
        active = [p for p in self.players if not p.cpu]
        while active and all(p.pads for p in active):
            inputs = " ".join("0" if p.cpu else str(p.pads.popleft()) for p in self.players)
            for p in self.players:
                p.send(f"FRAME {self.tick} {inputs}")
            self.tick += 1
            self.blocked_since = 0
            self.deadline = time.monotonic() + 10
        if not any(p.pads for p in active):
            self.blocked_since = 0
        elif not self.blocked_since:
            self.blocked_since = time.monotonic()

    def check(self, tick, value, p=None):
        history = HISTORY if self.protocol == 7 else 64
        if not self.tick - history <= tick <= self.tick + MAX_AHEAD:
            raise Invalid("ORDER")
        if self.checks.setdefault(tick, value) != value:
            if self.review:
                self.review.event(tick,"Simulation disagreement",None,
                                  "Conflicting checkpoints. No individual fault established.",True)
            self.close("DESYNC")
        if len(self.checks) > history+1+MAX_AHEAD:
            del self.checks[min(self.checks)]

    def finish(self, player, seat, places=()):
        if not self.tick:
            raise Invalid("ORDER")
        if self.review:
            if self.tick < (600 if self.mode == VS else 240):
                raise Invalid("EARLY_FINISH")
            # Checkpoints are 30 ticks apart, on top of the lag inputs may have.
            if self.tick-player.last_check > HISTORY+30:
                raise Invalid("MISSING_CHECK")
        if (self.places and self.places!=places) or any(
                p.finish is not None and p.finish != seat for p in self.players):
            if self.review:
                self.review.event(self.tick,"Disputed order" if self.cup else "Disputed winner",None,
                                  "No XP awarded.",True)
            self.close("DESYNC")
            return
        player.finish = seat
        self.places = places
        self.award_if_finished()

    def award_if_finished(self):
        active = [p for p in self.players if not p.cpu]
        if not active or any(p.finish is None or p.writer.is_closing() for p in active):
            return False
        seat = active[0].finish
        champion = None
        if self.cup and self.round == self.rounds:
            # Use the same countback as the podium, including this race.
            champion = max(range(self.size), key=lambda i: (
                self.players[i].points + GP_POINTS[self.places[i]-1],
                self.players[i].series_wins + (seat==i), -self.places[i]))
        # No profile rows for aborted races. Apply all awards together once.
        updates = []
        try:
            with self.db:
                week = week_number()
                if not self.practice:
                    self.db.execute("DELETE FROM rankings WHERE period>0 AND period<?", (week,))
                for i, p in enumerate(self.players):
                    if not p.cpu and not self.practice:
                        xp = min(MAX_XP, p.xp + (50 if i == seat else 25))
                        record = p.record(self.mode, i == seat, self.tick)
                        self.db.execute("INSERT OR REPLACE INTO profiles VALUES (?, ?)", (p.key, xp))
                        self.db.execute("INSERT OR REPLACE INTO careers VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)",
                                        (p.key, *record))
                        update_ranks(self.db, p, self.mode, i==seat, i==champion, week)
                        style,unlocked=progress.award(self.db,p,record,self.mode,self.course,
                                                     i==seat,i==champion,self.size,self.cup)
                        updates.append((p,xp,record,style,unlocked))
        except sqlite3.Error:
            self.close("STORAGE")
            return True
        for p,xp,record,style,unlocked in updates:
            p.xp,p.career,p.style,p.unlocked=xp,record,style,unlocked
        self.players[seat].series_wins += 1
        if self.cup:
            for racer, place in zip(self.players, self.places):
                racer.points += GP_POINTS[place-1]
            if self.review:
                self.review.event(self.tick, "Places by seat", None, " ".join(map(str,self.places)))
        self.stop_clock()
        if self.review:
            self.review.finish(self.tick, "finished", seat)
        self.phase = RESULTS
        duration = (14 if self.round==self.rounds else 9) if self.cup else PRIVATE_RESULTS_SECONDS
        self.deadline = time.monotonic() + (duration if self.code else PUBLIC_RESULTS_SECONDS)
        self.state(stats=True)
        return True

    def command(self, p, words):
        if self.waiting and p in self.waiting:
            if words!=["PING"]:
                raise Invalid("COMMAND")
            return
        if self.managed:
            if p not in self.players or p.quit:
                return
            if words==["LEAVE"]:
                p.quit=True
                p.writer.close()
                return
            if words[0]=="ECHO":
                if p.probe and len(words)==2 and words[1]==str(int(p.probe*1000)&0xffffffff):
                    p.ping = min(9999,max(1,round((time.monotonic()-p.probe)*1000)))
                    p.probe = 0
                return
            if words[0] in ("PREP","TRANSFER","KICK","TEAM"):
                if self.phase!=VOTE or len(words)<3 or number(words[1],0xffffffff)!=self.revision:
                    return
                if words[0]=="TEAM":
                    p.team=selected_team(words[2:])
                    p.prepared=False
                elif len(words)!=3:
                    return
                elif words[0]=="PREP":
                    p.prepared=bool(number(words[2],1))
                elif p is self.players[0]:
                    # Use a room-local membership number. A delayed kick
                    # must never hit a new arrival at the same seat.
                    target=next((q for q in self.players[1:] if str(q.member)==words[2]),None)
                    if not target:
                        return
                    self.players.remove(target)
                    if words[0]=="TRANSFER":
                        self.players.insert(0,target)
                        p.prepared=False
                    else:
                        self.kicked.add(target.key)
                        target.send("ERROR KICKED")
                        target.quit=True
                        target.writer.close()
                else:
                    return
                self.state(stats=words[0] in ("TRANSFER","KICK"))
                return
        if words == ["PING"]:
            return
        if self.custom and words[0] == "SET":
            self.configure(p, words)
            return
        if self.custom and words[0] in ("VOTE", "START"):
            if self.cup and words[0]=="VOTE":
                return
            # Discard input for a previous ballot, including a vote
            # crossing a change from courses to arenas.
            if len(words) != (3 if words[0]=="VOTE" else 2) or number(words[-1], 0xffffffff) != self.revision:
                return
            words = words[:-1]
        if words == ["START"] and self.code:
            if self.managed and any(not peer.prepared for peer in self.players[1:]):
                return
            # A departure can cross a start request. Never launch alone,
            # disconnect the host or allow a second start during loading.
            if self.phase == VOTE and self.players[0] is p and (len(self.players) >= 2 or self.cpus):
                self.start_loading()
                self.state(stats=self.custom)
            return
        # A retry or a final burst of queued inputs can cross the results
        # broadcast. Never reopen the race or grant a second award.
        if self.phase == RESULTS:
            if self.cup and words == ["ORDER", "".join(map(str,self.places))]:
                return
            if words == ["FINISH", str(p.finish)]:
                return
            if words[0] in ("PAD", "SYNC") and (len(words) == 3 or
                                                  (words[0] == "SYNC" and len(words) == 6)):
                number(words[1], 0xffffffff)
                number(words[2], 65535 if words[0] == "PAD" else 0xffffffff)
                return
            raise Invalid("COMMAND")
        if len(words) == 2 and words[0] == "VOTE" and self.phase in (VOTE, LOAD):
            vote = number(words[1], 4)
            if not vote:
                raise Invalid("RANGE")
            # A last-second change may have crossed the loading notification.
            if self.phase == LOAD or p.vote == vote:
                return
            p.vote = vote
            if not self.code and len(self.players) == self.size and all(peer.vote for peer in self.players):
                self.start_loading()
            self.state()
        elif self.phase == LOAD and words == ["READY"]:
            p.ready = True
            self.start_if_ready()
            if self.phase == RACE:
                self.state()
        elif self.phase == RACE and len(words) == 3 and words[0] == "PAD":
            self.pad(p, number(words[1], 0xffffffff), number(words[2], 65535))
        elif self.phase == RACE and words[0] == "SYNC" and len(words) in (3, 6):
            tick = number(words[1], 0xffffffff)
            if self.review or (p.wants_stats and len(words)==6):
                if len(words) != 6 or tick != p.last_check + 30:
                    raise Invalid("MISSING_CHECK")
                if not all(re.fullmatch("-?[0-9]{1,7}", v) and abs(int(v)) <= 1000000 for v in words[3:5]):
                    raise Invalid("POSITION")
                rank = number(words[5], self.size)
                p.last_check = tick
                x,z = int(words[3]), int(words[4])
                p.measure(tick,x,z)
                if self.review:
                    self.review.sample(self.players.index(p), tick, x, z, rank)
            self.check(tick, number(words[2], 0xffffffff), p)
        elif self.phase == RACE and len(words)==2 and words[0]=="ORDER" and self.cup:
            if sorted(words[1]) != list("12345678"[:self.size]):
                raise Invalid("ORDER")
            places = tuple(map(int, words[1]))
            self.finish(p, places.index(1), places)
        elif self.phase == RACE and len(words) == 2 and words[0] == "FINISH" and not self.cup:
            self.finish(p, number(words[1], self.size - 1))
        else:
            raise Invalid("COMMAND")


class Relay:
    def __init__(self, db, store=None):
        self.db = db
        self.store = store
        path = db.execute("PRAGMA database_list").fetchone()[2]
        self.activity = Activity(path+".connections" if path else ":memory:")
        db.execute("CREATE TABLE IF NOT EXISTS profiles (key BLOB PRIMARY KEY, xp INTEGER NOT NULL)")
        db.execute("""CREATE TABLE IF NOT EXISTS careers (
            key BLOB PRIMARY KEY, races INTEGER NOT NULL, race_wins INTEGER NOT NULL,
            balloon INTEGER NOT NULL, balloon_wins INTEGER NOT NULL,
            shine INTEGER NOT NULL, shine_wins INTEGER NOT NULL,
            blast INTEGER NOT NULL, blast_wins INTEGER NOT NULL,
            distance_cm INTEGER NOT NULL, ticks INTEGER NOT NULL,
            streak INTEGER NOT NULL, best_streak INTEGER NOT NULL)""")
        self.keys = set()
        self.rooms = set()
        self.clients = 0
        self.failed_codes = {}
        trials.init(db)
        progress.init(db)
        self.people=people.Directory(db)
        self.room_number = 0
        with db:
            db.execute("""CREATE TABLE IF NOT EXISTS rankings (
                period INTEGER NOT NULL, key BLOB NOT NULL, name TEXT NOT NULL,
                xp INTEGER NOT NULL, wins INTEGER NOT NULL, titles INTEGER NOT NULL,
                vs INTEGER NOT NULL, balloon INTEGER NOT NULL, shine INTEGER NOT NULL, blast INTEGER NOT NULL,
                PRIMARY KEY(period,key))""")
            # Old profiles didn't retain a public name. The next completed
            # match replaces the generic label with the chosen racer name.
            db.execute("""INSERT OR IGNORE INTO rankings
                SELECT 0, p.key, 'Racer', p.xp,
                       coalesce(c.race_wins+c.balloon_wins+c.shine_wins+c.blast_wins,0), 0,
                       coalesce(c.race_wins,0), coalesce(c.balloon_wins,0),
                       coalesce(c.shine_wins,0), coalesce(c.blast_wins,0)
                FROM profiles p LEFT JOIN careers c ON c.key=p.key""")
            for column in METRICS:
                db.execute(f"CREATE INDEX IF NOT EXISTS leaders_{column} ON rankings(period,{column} DESC,key)")

    def leaderboard(self, p, words):
        if len(words)!=5 or not re.fullmatch("[0-9a-f]{32}",words[1]):
            raise Invalid("FORMAT")
        key = hashlib.sha256(words[1].encode("ascii")).digest()
        metric = number(words[2], len(METRICS)-1)
        period = week_number() if number(words[3],1) else 0
        page = number(words[4], 1000000)
        # Only names, scores and ranks leave the relay. Tied scores share
        # a rank, with stable row order when moving between pages.
        column = METRICS[metric]
        bounds = f"FROM rankings WHERE period=? AND {column}>0"
        total = self.db.execute(f"SELECT count(*) {bounds}", (period,)).fetchone()[0]
        page = min(page, max(0,total-1)//PAGE_SIZE)
        own = self.db.execute(f"SELECT {column} {bounds} AND key=?", (period,key)).fetchone()
        def rank(score):
            return 1+self.db.execute(f"SELECT count(*) {bounds} AND {column}>?", (period,score)).fetchone()[0]
        p.send(f"BOARD {page} {total} {rank(own[0]) if own else 0} {own[0] if own else 0}")
        rows = self.db.execute(f"""SELECT name,{column},key {bounds}
                                ORDER BY {column} DESC,key LIMIT ? OFFSET ?""",
                               (period,PAGE_SIZE,page*PAGE_SIZE))
        for i,(name,score,who) in enumerate(rows):
            if not i or score!=last_score:
                place = rank(score) if not i else page*PAGE_SIZE+i+1
            last_score = score
            p.send(f"ROW {place} {score} {int(key==who)} {name.encode('ascii').hex()}")
        p.send("END")

    def population(self):
        # Count admitted humans once. Handshakes, probes and abandoned
        # seats aren't players, even while their sockets are closing.
        return sum(1 for room in self.rooms if room.phase
                   for p in (*room.players,*getattr(room,"waiting",()))
                   if not p.cpu and not p.writer.is_closing())

    def live_counts(self):
        counts = dict(players=self.population(), races=0, battles=0, trials=0, lobbies=0)
        for room in self.rooms:
            if not any(not p.cpu and not p.writer.is_closing() for p in room.players):
                continue
            if room.phase==RACE:
                counts["races" if room.mode==VS else "battles" if room.mode in BATTLES else "trials"] += 1
            elif room.phase==VOTE:
                counts["lobbies"] += 1
        return counts

    def room_details(self):
        # Room numbers are local to this server process, never invite codes.
        phases={VOTE:"Voting",LOAD:"Loading",RACE:"In progress",RESULTS:"Results"}
        rows=[]
        for room in self.rooms:
            if room.phase not in phases:
                continue
            humans=sum(not p.cpu and not p.writer.is_closing() for p in room.players)
            waiting=sum(not p.writer.is_closing() for p in getattr(room,"waiting",()))
            if not humans and not waiting:
                continue
            rows.append(dict(number=room.number, mode=room.mode, phase=phases[room.phase],
                             private=bool(room.code), cup=bool(getattr(room,"cup",0)),
                             track=room.course, players=humans, waiting=waiting,
                             cpus=sum(p.cpu for p in room.players), seconds=int(room.tick*TICK_SECONDS)))
        return sorted(rows,key=lambda row:row["number"])

    def private_room(self, player, request, size, protocol, mode):
        if protocol != 7:
            raise Invalid("HELLO")
        if request == ["HOST"] or (request==["HOSTGP"] and player.cups and mode==VS):
            used = {r.code for r in self.rooms}
            for _ in range(16):
                code = f"{secrets.randbelow(10**CODE_DIGITS):0{CODE_DIGITS}d}"
                if code not in used:
                    room = Room(size, self.db, protocol, mode, self.store, code)
                    room.custom = player.rules
                    room.cups = player.cups
                    room.managed = player.managed
                    if request==["HOSTGP"]:
                        room.cup, room.rounds, room.tracks = 1, 4, cup_tracks(1)
                        room.new_ballot()
                    return room
            raise Invalid("BUSY")
        resume = player.managed and request[:1]==["BACK"]
        if len(request) != 2 or (request[0]!="JOIN" and not resume) or not re.fullmatch(r"[0-9]{8}", request[1]):
            raise Invalid("CODE")
        who = player.install or player.key
        now = time.monotonic()
        until, attempts = self.failed_codes.get(who, (0, 0))
        if until <= now:
            until, attempts = now + 30, 0
        if attempts >= 6:
            raise Invalid("SLOW")
        room = next((r for r in self.rooms if r.code==request[1] and (r.phase==VOTE or resume)),None)
        if room is None:
            if len(self.failed_codes) >= 1024:
                self.failed_codes.pop(next(iter(self.failed_codes)))
            self.failed_codes[who] = (until, attempts+1)
            raise Invalid("CODE")
        if room.custom != player.rules or room.cups != player.cups or room.managed!=player.managed:
            raise Invalid("UPDATE")
        if not self.people.permits(player.key,room):
            raise Invalid("CODE")
        if player.key in room.kicked:
            raise Invalid("KICKED")
        if room.phase==VOTE:
            room.expire()
        saved=room.away.get(player.key)
        if saved and saved[1]!=player.install:
            raise Invalid("CODE")
        if resume and not saved:
            raise Invalid("EXPIRED")
        if room.phase!=VOTE:
            raise Invalid("WAIT")
        if not saved and len(room.players)+len(room.away)>=room.size:
            raise Invalid("FULL")
        if saved:
            _,_,player.points,player.series_wins=room.away.pop(player.key)
        self.failed_codes.pop(who, None)
        return room

    def load_record(self, player, key):
        player.key = key
        row = self.db.execute("SELECT xp FROM profiles WHERE key=?", (key,)).fetchone()
        player.xp = row[0] if row else 0
        row = self.db.execute("SELECT * FROM careers WHERE key=?", (key,)).fetchone()
        player.career = tuple(row[1:]) if row else EMPTY_RECORD
        progress.load(self.db,player)

    def join(self, player, words, manifest=None, invite=None):
        # Direct LAN clients have no separate DATA line.
        if words[:2] == ["HELLO", "7"] and len(words) > 9:
            words, invite = words[:9], words[9:]
        if invite==["STATS","A","NEXT"] and words[:2] in (["HELLO","7"],["HELLO","8"]):
            player.stay = True
            invite = invite[:-1]
        if invite and invite[-1]=="A":
            player.extras=True
            invite=invite[:-1]
            if not invite or "STATS" not in invite:
                raise Invalid("HELLO")
        if invite and invite[-1]=="L":
            player.managed=True
            invite=invite[:-1]
            if not invite or invite[-1]!="CUPS":
                raise Invalid("HELLO")
        if invite and invite[-1] == "CUPS":
            player.cups = True
            invite = invite[:-1]
            if not invite or invite[-1]!="RULES":
                raise Invalid("HELLO")
        if invite and invite[-1] == "RULES":
            player.rules = True
            invite = invite[:-1]
            if len(invite)<2 or invite[-1]!="STATS" or invite[0] not in ("HOST","HOSTGP","JOIN","BACK","JUMP"):
                raise Invalid("HELLO")
        if invite and invite[-1] == "STATS":
            player.wants_stats = True
            invite = invite[:-1]
        if (len(words) < 5 or words[0] != "HELLO" or len(words) != {"3": 5, "4": 8, "5": 8, "6": 9, "7": 9, "8": 10}.get(words[1])
                or not re.fullmatch("[0-9a-f]{32}", words[2])
                or not re.fullmatch("[2-8]", words[4])):
            raise Invalid("HELLO")
        if self.store and words[1] != "8":
            raise Invalid("UPDATE")
        mode = VS
        if words[1] in ("6", "7", "8"):
            is_vs = words[1] in ("7","8") and words[8] == str(VS)
            is_battle = words[4] == "4" and words[8] in tuple(map(str, BATTLES))
            if not (is_vs or is_battle):
                raise Invalid("MODE")
            mode = int(words[8])
        player.hex_names = words[1] in ("5", "6", "7", "8")
        player.name = display_name(words[3], player.hex_names)
        protocol = 3 if words[1] == "3" else 7 if words[1] in ("7", "8") else 4
        key = hashlib.sha256(words[2].encode("ascii")).digest()
        if words[1] == "8":
            if not re.fullmatch("[0-9a-f]{32}", words[9]):
                raise Invalid("HELLO")
            player.profile = identity("player", key)
            player.install = identity("installation", words[9].encode("ascii"))
            blocked = self.store and self.store.blocked(player)
            if blocked:
                raise Invalid(blocked)
            if manifest != MANIFEST:
                if self.store:
                    rejected = Review(self.store, mode, 0, [player])
                    rejected.event(0,"Game data mismatch",0,
                                   "Disc files differ from the supported release. Damage or a different revision is possible.",True)
                    rejected.finish(0, "rejected")
                raise Invalid("INTEGRITY")
        if protocol != 3:
            player.team = selected_team(words[5:8])
        if key in self.keys:
            raise Invalid("DUPLICATE")
        self.load_record(player, key)
        player.key = key
        size = int(words[4])
        if player.rules and size != (8 if mode == VS else 4):
            raise Invalid("HELLO")
        # An older client always uses fixed teams. Mixing the two layouts
        # would give peers different karts before the first input arrives.
        if invite and invite[0]=="TT":
            if protocol!=7 or mode!=VS or player.rules or player.wants_stats:
                raise Invalid("HELLO")
            room=trials.Trial(self.db,self.store,invite)
        elif invite:
            if invite[:1]==["JUMP"]:
                if len(invite)!=2 or not re.fullmatch("[0-9]{8}",invite[1]):
                    raise Invalid("CODE")
                row=self.db.execute("SELECT key FROM racers WHERE code=?",(invite[1],)).fetchone()
                if not row or self.people.relation(key,row[0])!=people.FRIENDS:
                    raise Invalid("CODE")
                _,_,code=self.people.activity(row[0],self.rooms)
                if code=="-":
                    raise Invalid("CODE")
                invite=["JOIN",code]
            room = self.private_room(player, invite, size, protocol, mode)
        else:
            now = time.monotonic()
            compatible = [r for r in self.rooms if not r.code and r.protocol==protocol
                          and r.mode==mode and r.capacity==size and self.people.permits(key,r)]
            room = max((r for r in compatible if r.phase==VOTE and len(r.players)<size
                        and (not r.deadline or now<r.deadline)), key=lambda r:len(r.players),default=None)
            if room is None and player.stay:
                # Prefer a ballot already open, then the round closest to
                # returning to a ballot. Never displace a connected racer.
                room = max((r for r in compatible if r.phase in (LOAD,RACE,RESULTS)
                            and len(r.humans())+len(r.waiting)<size),
                           key=lambda r:(r.phase,r.tick),default=None)
                if room:
                    room.waiting.append(player)
                    self.keys.add(key)
                    room.queue_status()
                    return room
            if room is None:
                room = Room(size,self.db,protocol,mode,self.store,directory=self.people)
        if room.mode!=1:
            self.people.meet(player,room)
        if room not in self.rooms:
            self.room_number+=1
            room.number=self.room_number
        self.keys.add(key)
        self.rooms.add(room)
        room.add(player)
        return room

    async def client(self, reader, writer):
        player = Player(writer)
        room = None
        attempt = self.activity.start()
        self.clients += 1
        try:
            if self.clients > MAX_CLIENTS:
                raise Invalid("BUSY")
            second = count = 0
            while not writer.is_closing():
                line = await asyncio.wait_for(reader.readline(), timeout=10)
                if not line or writer.is_closing():
                    return
                if not line.endswith(b"\n") or not line.isascii():
                    raise Invalid("FORMAT")
                now = int(time.monotonic())
                if now != second:
                    second, count = now, 0
                count += 1
                if count > 300:
                    raise Invalid("RATE")
                words = line[:-1].decode("ascii").split(" ")
                if room is None:
                    attempt.command(words[0])
                    if words[0] in ("PEOPLE","HERE"):
                        if len(words)<2 or not re.fullmatch("[0-9a-f]{32}",words[1]):
                            raise Invalid("FORMAT")
                        player.key=hashlib.sha256(words[1].encode("ascii")).digest()
                        if words[0]=="HERE":
                            self.people.touch(player.key)
                            player.send("HERE")
                        else:
                            if len(words)!=7 or player.key in self.keys:
                                raise Invalid("FORMAT")
                            player.name=display_name(words[2],True)
                            self.people.lookup(player,self.rooms,number(words[3],4),number(words[4],1000000),
                                               number(words[5],7),number(words[6],99999999))
                        await asyncio.wait_for(writer.drain(),2)
                        attempt.finish("Served")
                        return
                    if words[0]=="TIMES":
                        trials.standings(self.db,player,words)
                        await asyncio.wait_for(writer.drain(),timeout=2)
                        attempt.finish("Served")
                        return
                    if words[0] == "BOARD":
                        self.leaderboard(player, words)
                        await asyncio.wait_for(writer.drain(), timeout=2)
                        attempt.finish("Served")
                        return
                    if words == ["COUNT"]:
                        player.send(f"ONLINE {self.population()}")
                        await writer.drain()
                        attempt.finish("Served")
                        return
                    if words[0] == "PROFILE":
                        if len(words)<2 or not re.fullmatch("[0-9a-f]{32}",words[1]):
                            raise Invalid("FORMAT")
                        key=hashlib.sha256(words[1].encode("ascii")).digest()
                        if key in self.keys and len(words)>2:
                            raise Invalid("DUPLICATE")
                        self.load_record(player,key)
                        with self.db:
                            if not progress.profile(self.db,player,words[2:]):
                                raise Invalid("LOCKED")
                        player.send(player.stats_line())
                        await asyncio.wait_for(writer.drain(),timeout=2)
                        attempt.finish("Served")
                        return
                    if words[0] == "MY_STATS":
                        # Prove ownership with the same secret used to join.
                        # A lookup never creates a profile or enters a room.
                        if len(words) != 2 or not re.fullmatch("[0-9a-f]{32}", words[1]):
                            raise Invalid("FORMAT")
                        self.load_record(player, hashlib.sha256(words[1].encode("ascii")).digest())
                        player.send(player.stats_line())
                        await asyncio.wait_for(writer.drain(), timeout=2)
                        attempt.finish("Served")
                        return
                    manifest = None
                    invite = None
                    if words[:2] == ["HELLO","8"]:
                        proof = await asyncio.wait_for(reader.readline(), 3)
                        if not re.fullmatch(rb"DATA [0-9a-f]{64}(?: STATS A NEXT| TT [0-9]{1,2} [0-9]{1,10}|(?: HOST(?:GP)?| (?:JOIN|BACK|JUMP) [0-9]{8})?(?: STATS(?: RULES(?: CUPS(?: L)?)?)?(?: A)?)?)\n", proof):
                            raise Invalid("HELLO")
                        manifest, *invite = proof[5:-1].decode("ascii").split(" ")
                    room = self.join(player, words, manifest, invite)
                    attempt.finish("Queued" if player in getattr(room,"waiting",()) else "Joined", MODES[room.mode])
                else:
                    room.command(player, words)
                await asyncio.wait_for(writer.drain(), timeout=2)
        except trials.InvalidTrial as exc:
            attempt.reject(str(exc))
            player.send(f"ERROR {exc}")
        except Invalid as exc:
            attempt.reject(str(exc))
            if room and room.review and room.phase in (LOAD, RACE) and player in room.players:
                room.review.event(room.tick, "Rejected input", room.players.index(player),
                                  str(exc), True)
            player.send(f"ERROR {exc}")
            if room and room.protocol != 7 and room.phase in (LOAD, RACE):
                writer.close()
                room.close("LEFT")
        except ValueError:  # Line over the stream limit
            attempt.reject("FORMAT")
            if room and room.protocol != 7 and room.phase in (LOAD, RACE):
                room.close("FORMAT")
        except asyncio.TimeoutError:
            attempt.finish("Timed out")
        except OSError:
            attempt.finish("Disconnected")
        except sqlite3.Error:
            attempt.reject("STORAGE")
            player.send("ERROR STORAGE")
        finally:
            attempt.finish("Disconnected")
            writer.close()
            self.clients -= 1
            if room is not None:
                self.keys.remove(player.key)
                room.leave(player)
                if not room.phase:
                    self.rooms.discard(room)


async def serve(args):
    args.db.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(args.db, timeout=0.25)
    try:
        relay = Relay(db)
        async with relay.activity, await asyncio.start_server(relay.client, args.host, args.port, limit=128):
            print(f"Listening on {args.host}:{args.port}", flush=True)
            while True:
                await asyncio.sleep(1)
                for room in relay.rooms:
                    if room.phase:
                        room.heartbeat()
    finally:
        db.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=31942)
    parser.add_argument("--db", type=Path, default=Path("build/online-server/profiles.sqlite3"))
    try:
        asyncio.run(serve(parser.parse_args()))
    except KeyboardInterrupt:
        pass
