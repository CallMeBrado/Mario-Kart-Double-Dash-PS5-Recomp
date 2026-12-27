# SPDX-License-Identifier: GPL-3.0-or-later
"""Matchmaking connection history. Never persist the request or peer identity."""
import asyncio
import sqlite3
import time
from concurrent.futures import ThreadPoolExecutor


DAY = 86400
KEEP_DAYS = 30
MAX_ROWS = 1_000_000
PAGE = 25
COMMANDS = {"HELLO":"Join", "HERE":"Presence", "PEOPLE":"Friends", "COUNT":"Player count",
            "MY_STATS":"Stats", "PROFILE":"Profile", "BOARD":"Rankings", "TIMES":"Trial times"}
MODES = {1:"Time Trial", 3:"VS race", 4:"Balloon Battle", 6:"Bob-omb Blast", 7:"Shine Thief"}
REASONS = frozenset("FORMAT RATE HELLO UPDATE MODE TEAM STORAGE DUPLICATE BUSY CODE FULL "
                    "BANNED INSTALL INTEGRITY LOCKED GHOST RANGE WAIT EXPIRED KICKED".split())
FILTERS = {"all":"1", "joins":"kind='Join'", "rejected":"result='Rejected'",
           "checks":"kind IN ('Player count','Presence')"}


class Attempt:
    """A connection has one row, even for fragmented commands and long races."""
    def __init__(self, history, kind):
        self.history = history
        history.sequence += 1
        self.id = history.sequence
        self.started = int(time.time())
        self.kind = kind
        self.done = False
        self.write("Opened", "")

    def write(self, result, detail):
        self.history.pending[self.id] = (self.id, self.started, self.kind, result, detail)

    def command(self, word):
        self.kind = COMMANDS.get(word, "Unknown")

    def finish(self, result, detail=""):
        if not self.done:
            self.write(result, detail)
            self.done = True

    def reject(self, reason):
        self.finish("Rejected", reason if reason in REASONS else "Invalid request")


class Activity:
    """One background SQLite worker. Race ticks never wait for a disk commit."""
    def __init__(self, path=":memory:"):
        self.path = path
        self.sequence = 0
        self.pending = {}
        self.lock = asyncio.Lock()
        self.failed = False
        self.next_prune = 0

    def start(self, kind="Connection"):
        return Attempt(self, kind)

    def _open(self):
        self.db = sqlite3.connect(self.path, timeout=1)
        self.db.executescript("""
            CREATE TABLE IF NOT EXISTS attempts(
              id INTEGER PRIMARY KEY, started INTEGER NOT NULL, kind TEXT NOT NULL,
              result TEXT NOT NULL, detail TEXT NOT NULL);
            CREATE INDEX IF NOT EXISTS attempted ON attempts(started);
            CREATE INDEX IF NOT EXISTS requested ON attempts(kind,id);
            CREATE INDEX IF NOT EXISTS outcome ON attempts(result,id);
        """)
        self.sequence = self.db.execute("SELECT coalesce(max(id),0) FROM attempts").fetchone()[0]
        self._save([])

    def _save(self, batch):
        now = int(time.time())
        with self.db:
            self.db.executemany("INSERT OR REPLACE INTO attempts VALUES(?,?,?,?,?)",batch)
            if now >= self.next_prune:
                self.db.execute("DELETE FROM attempts WHERE started<?",(now-KEEP_DAYS*DAY,))
                self.db.execute("DELETE FROM attempts WHERE id <= (SELECT max(id) FROM attempts)-?",
                                (MAX_ROWS,))
                self.next_prune = now+60

    def _page(self, before, scope, expanded):
        now = int(time.time())
        total, joined, rejected = self.db.execute(
            """SELECT count(*), count(*) FILTER (WHERE kind='Join'),
                      count(*) FILTER (WHERE result='Rejected')
               FROM attempts WHERE started>=?""",(now-DAY,)).fetchone()
        info = dict(attempts=total, joins=joined, rejected=rejected, days=KEEP_DAYS, limit=MAX_ROWS)
        if expanded:
            rows = self.db.execute(
                f"""SELECT id,started,kind,result,detail FROM attempts
                    WHERE id<? AND started>=? AND {FILTERS[scope]} ORDER BY id DESC LIMIT ?""",
                (before or 2**63-1,now-KEEP_DAYS*DAY,PAGE+1)).fetchall()
            info["entries"] = rows[:PAGE]
            info["more"] = len(rows)>PAGE
        return info

    async def _run(self, fn, *args):
        return await asyncio.get_running_loop().run_in_executor(self.worker,fn,*args)

    async def flush(self):
        async with self.lock:
            if not self.pending and time.time()<self.next_prune:
                return
            batch, self.pending = self.pending, {}
            try:
                await self._run(self._save, list(batch.values()))
                self.failed = False
            except sqlite3.Error:
                if not self.failed:
                    print("Connection history unavailable. Retrying writes.", flush=True)
                self.failed = True
                batch.update(self.pending)
                self.pending = dict(list(batch.items())[-8192:])

    async def snapshot(self, request):
        before, scope = request.get("before",0), request.get("scope","all")
        if (type(before) is not int or not 0<=before<2**63 or
                not isinstance(scope,str) or scope not in FILTERS):
            raise ValueError("Invalid history page.")
        await self.flush()
        if self.failed:
            return {"unavailable":True}
        return await self._run(self._page,before,scope,request.get("history") is True)

    async def _loop(self):
        while not self.stopping.is_set():
            try:
                await asyncio.wait_for(self.stopping.wait(),1)
            except asyncio.TimeoutError:
                pass
            await self.flush()

    async def __aenter__(self):
        self.worker = ThreadPoolExecutor(max_workers=1)
        await self._run(self._open)
        self.stopping = asyncio.Event()
        self.task = asyncio.create_task(self._loop())
        return self

    async def __aexit__(self,*exc):
        self.stopping.set()
        await self.task
        await self.flush()
        await self._run(self.db.close)
        self.worker.shutdown()
