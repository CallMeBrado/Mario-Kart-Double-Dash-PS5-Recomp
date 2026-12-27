# SPDX-License-Identifier: GPL-3.0-or-later
"""Race review. Only the authenticated dashboard has the local control socket."""
import asyncio
import hashlib
import json
import os
import secrets
import sqlite3
import time
import zlib
from contextlib import asynccontextmanager

# GM4E01 DOL + the names, lengths and contents of its 79 archives.
MANIFEST = "85aa71a989d137363b0a6aff48249ac87699fc6174d189f2db4ed180048e5387"
KEEP_DAYS = 30
MAX_REVIEWS = 500
MAX_SAMPLES = 1800  # 15 minutes at two samples per second per seat


def completed_race(summary):
    return (summary["mode"]==3 and summary["status"]=="finished" and
            sum(bool(p.get("player")) for p in summary["seats"])>=2)


def identity(kind, key):
    # Separate namespaces and no raw console, account or report keys.
    return hashlib.sha256(kind.encode()+b"\0"+key).hexdigest()[:32]


def roster(players):
    return [dict(name=p.name, level=1+p.xp//100, team=p.team, player=p.profile,
                 installation=p.install, vote=p.vote) for p in players]


class Review:
    def __init__(self, store, mode, track, players):
        self.store = store
        self.id = secrets.token_hex(12)
        self.seats = roster(players)
        self.started = int(time.time())
        self.mode, self.track = mode, track
        self.flags, self.events = [], []
        self.traces = [[] for _ in players]
        self.closed = False

    def event(self, tick, kind, seat=None, detail="", flag=False):
        row = [tick, kind, seat, detail]
        dest = self.flags if flag else self.events
        if not self.closed and len(dest) < 64:
            dest.append(row)

    def sample(self, seat, tick, x, z, rank):
        trace = self.traces[seat]
        if not self.closed and len(trace) < MAX_SAMPLES and (not trace or tick > trace[-1][0]):
            trace.append([tick, x, z, rank])

    def finish(self, tick, status, winner=None):
        if self.closed:
            return
        self.closed = True
        summary = dict(id=self.id, started=self.started, mode=self.mode, track=self.track,
                       seats=self.seats, ticks=tick, status=status, winner=winner, flags=self.flags)
        payload = dict(events=self.events, traces=self.traces)
        self.store.save(summary, payload)


class Store:
    def __init__(self, db):
        self.db = db
        db.executescript("""
            CREATE TABLE IF NOT EXISTS reviews(
                id TEXT PRIMARY KEY, started INTEGER NOT NULL, summary TEXT NOT NULL, detail BLOB NOT NULL);
            CREATE INDEX IF NOT EXISTS review_time ON reviews(started DESC);
            CREATE TABLE IF NOT EXISTS race_totals(
                id INTEGER PRIMARY KEY CHECK(id=1), completed INTEGER NOT NULL);
            CREATE TABLE IF NOT EXISTS discipline(
                id TEXT PRIMARY KEY, kind TEXT NOT NULL, subject TEXT NOT NULL, name TEXT NOT NULL,
                source TEXT NOT NULL, reason TEXT NOT NULL, created INTEGER NOT NULL, lifted INTEGER);
            CREATE UNIQUE INDEX IF NOT EXISTS active_ban ON discipline(kind,subject) WHERE lifted IS NULL;
        """)
        self.active = set(db.execute("SELECT kind,subject FROM discipline WHERE lifted IS NULL"))
        if not db.execute("SELECT 1 FROM race_totals").fetchone():
            # Seed only once, excluding benchmark runs before v1.0.0 shipped.
            rows=db.execute("SELECT summary FROM reviews WHERE started>=unixepoch('2026-12-25 21:05:21')")
            with db:
                db.execute("INSERT INTO race_totals VALUES(1,?)",
                           (sum(completed_race(json.loads(row[0])) for row in rows),))
        self.prune()

    def completed(self):
        return self.db.execute("SELECT completed FROM race_totals WHERE id=1").fetchone()[0]

    def prune(self):
        with self.db:
            self.db.execute("DELETE FROM reviews WHERE started<?", (int(time.time())-KEEP_DAYS*86400,))
            self.db.execute("DELETE FROM reviews WHERE id IN (SELECT id FROM reviews "
                            "ORDER BY started DESC,rowid DESC LIMIT -1 OFFSET ?)", (MAX_REVIEWS,))

    def save(self, summary, detail):
        try:
            with self.db:
                self.db.execute("INSERT INTO reviews VALUES(?,?,?,?)", (
                    summary["id"], summary["started"], json.dumps(summary,separators=(",",":")),
                    zlib.compress(json.dumps(detail,separators=(",",":")).encode(),1)))
                if completed_race(summary):
                    self.db.execute("UPDATE race_totals SET completed=completed+1 WHERE id=1")
            self.prune()
        except sqlite3.Error:
            # A full review store must not terminate the relay's timer callback.
            print("Could not store race review", flush=True)

    def blocked(self, player):
        if ("installation", player.install) in self.active:
            return "INSTALL"
        if ("player", player.profile) in self.active:
            return "BANNED"
        return None

    def summaries(self):
        return [json.loads(s) for (s,) in self.db.execute(
            "SELECT summary FROM reviews WHERE started>=? ORDER BY started DESC,rowid DESC LIMIT ?",
            (int(time.time())-KEEP_DAYS*86400, MAX_REVIEWS))]

    def detail(self, rid):
        row = self.db.execute("SELECT summary,detail FROM reviews WHERE id=? AND started>=?",
                              (rid,int(time.time())-KEEP_DAYS*86400)).fetchone()
        if not row:
            raise ValueError("Race no longer available.")
        return {**json.loads(row[0]), **json.loads(zlib.decompress(row[1]))}

    def bans(self):
        fields = ("id","kind","subject","name","source","reason","created")
        return [dict(zip(fields, row)) for row in self.db.execute(
            "SELECT id,kind,subject,name,source,reason,created FROM discipline "
            "WHERE lifted IS NULL ORDER BY created DESC")]

    def admin(self, data, rooms):
        if not isinstance(data, dict):
            raise ValueError("Invalid request.")
        action, rid = data.get("action"), data.get("race")
        if action == "list":
            return {"races": self.summaries(), "bans": self.bans()}
        if action == "lift":
            bid = data.get("ban")
            if not isinstance(bid,str) or data.get("confirm") != bid:
                raise ValueError("Confirm the ban to lift.")
            with self.db:
                row = self.db.execute("SELECT kind,subject FROM discipline WHERE id=? AND lifted IS NULL",
                                      (bid,)).fetchone()
                if not row:
                    raise ValueError("Ban already lifted or missing.")
                self.db.execute("UPDATE discipline SET lifted=? WHERE id=?", (int(time.time()),bid))
            self.active.discard(row)
            return {"ok": True}
        if action not in ("review", "preview", "ban") or not isinstance(rid, str):
            raise ValueError("Unknown action.")
        race = self.detail(rid)
        if action == "review":
            return race
        kind, seat = data.get("kind"), data.get("seat")
        if kind not in ("player","installation") or type(seat) is not int or not 0 <= seat < len(race["seats"]):
            raise ValueError("Select a player or installation.")
        selected = race["seats"][seat]
        subject = selected[kind]
        if not subject:
            raise ValueError("That identity is unavailable.")
        names = {}
        for r in self.summaries():
            for p in r["seats"]:
                if p[kind] == subject:
                    names.setdefault(p["player"], p["name"])
        if action == "preview":
            return {"subject":subject, "profiles":[[k,v] for k,v in names.items()]}
        reason = data.get("reason")
        if data.get("confirm") != subject or not isinstance(reason,str) or not 3 <= len(reason.strip()) <= 240:
            raise ValueError("Confirm the target and supply a reason of 3–240 characters.")
        if (kind,subject) in self.active:
            raise ValueError("Already banned.")
        with self.db:
            self.db.execute("INSERT INTO discipline VALUES(?,?,?,?,?,?,?,NULL)",
                            (secrets.token_hex(12),kind,subject,selected["name"],rid,reason.strip(),int(time.time())))
        self.active.add((kind,subject))
        removed = 0
        for room in tuple(rooms):
            for p in (*room.players,*getattr(room,"waiting",())):
                if not p.cpu and self.blocked(p):
                    p.send("ERROR "+self.blocked(p))
                    p.writer.close()
                    removed += 1
        return {"ok":True, "removed":removed}


@asynccontextmanager
async def control_socket(relay, path):
    """No public listener. Mount this socket directory only into Player Logs."""
    if not path:
        yield
        return

    async def handle(reader, writer):
        try:
            request = json.loads(await asyncio.wait_for(reader.readline(),2))
            if isinstance(request,dict) and request.get("action")=="activity":
                answer = await relay.activity.snapshot(request)
                answer.update(relay.live_counts())
                answer["rooms"] = relay.room_details()
                answer["completed"] = relay.store.completed()
            else:
                answer = relay.store.admin(request, relay.rooms)
        except ValueError as exc:
            answer = {"error":str(exc)[:160]}
        except (sqlite3.Error, OSError, asyncio.TimeoutError, TypeError, RecursionError):
            answer = {"error":"Review service unavailable."}
        try:
            writer.write(json.dumps(answer,separators=(",",":")).encode()+b"\n")
            await asyncio.wait_for(writer.drain(),3)
        finally:
            writer.close()

    async with await asyncio.start_unix_server(handle, path=path, limit=4096):
        # Dedicated named volume shared by two unprivileged container users.
        os.chmod(path,0o666)
        yield
