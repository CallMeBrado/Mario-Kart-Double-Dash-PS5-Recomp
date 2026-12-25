# SPDX-License-Identifier: GPL-3.0-or-later
"""Single-console time trials. Only finished, validated runs publish a replay."""
import bisect
import hashlib
import json
import math
import re
import time
import zlib

if __package__:
    from .review import Review
else:
    from review import Review

MAX_FRAMES = 17864  # GM4E01 KartPadRecord
LOAD, RACE, RESULTS = 3, 4, 5


class InvalidTrial(Exception):
    pass


def init(db):
    db.executescript("""
        CREATE TABLE IF NOT EXISTS trials (
          id INTEGER PRIMARY KEY, course INTEGER NOT NULL, key BLOB NOT NULL,
          name TEXT NOT NULL, front INTEGER, rear INTEGER, kart INTEGER,
          total INTEGER NOT NULL, best_lap INTEGER NOT NULL,
          pads BLOB NOT NULL, splits BLOB NOT NULL, UNIQUE(course,key));
        CREATE INDEX IF NOT EXISTS trial_times ON trials(course,total,id);
        CREATE INDEX IF NOT EXISTS trial_laps ON trials(course,best_lap,id);
    """)


def standings(db, player, words):
    if (len(words)!=5 or not re.fullmatch("[0-9a-f]{32}",words[1])
            or not re.fullmatch(r"[1-9]|1[0-6]", words[2]) or words[3] not in ("0","1")
            or not re.fullmatch(r"[0-9]{1,7}",words[4])):
        raise InvalidTrial("FORMAT")
    key = hashlib.sha256(words[1].encode("ascii")).digest()
    course = int(words[2])
    sort = "total" if words[3]=="0" else "best_lap"
    count = db.execute("SELECT COUNT(*) FROM trials WHERE course=?", (course,)).fetchone()[0]
    page = min(int(words[4]),max(0,count-1)//8)
    own = db.execute("SELECT id,total,best_lap FROM trials WHERE course=? AND key=?",
                     (course,key)).fetchone() or (0,0,0)
    def rank(value):
        return 1+db.execute(f"SELECT COUNT(*) FROM trials WHERE course=? AND {sort}<?",
                            (course,value)).fetchone()[0]
    place = rank(own[1+int(words[3])]) if own[0] else 0
    player.send(f"TIMES {page} {count} {place} {own[0]} {own[1]} {own[2]}")
    for rid,name,total,lap in db.execute(
            f"SELECT id,name,total,best_lap FROM trials WHERE course=? ORDER BY {sort},id LIMIT 8 OFFSET ?",
            (course,page*8)):
        place = rank(total if sort=="total" else lap)
        player.send(f"TIME {place} {rid} {name.encode('ascii').hex()} {total} {lap}")
    player.send("END")


class Trial:
    protocol = 7
    mode = 1
    code = None
    size = 1
    review = None

    def __init__(self, db, store, request):
        if (len(request)!=3 or not re.fullmatch(r"[1-9]|1[0-6]",request[1]) or
                not re.fullmatch(r"[0-9]{1,10}",request[2])):
            raise InvalidTrial("FORMAT")
        self.course = int(request[1])
        self.laps = {3:7,13:2}.get(self.course,3)
        self.db, self.store = db,store
        self.phase = LOAD
        self.players = []
        self.tick = self.elapsed = self.offset = 0
        self.samples = []
        self.ghost = b""
        self.reference = []
        self.path = bytearray()
        self.times = []
        self.distance = self.progress = 0
        self.position = None
        self.started = time.monotonic()
        self.rid = int(request[2])
        if self.rid:
            row = db.execute("SELECT name,front,rear,kart,total,pads,splits FROM trials WHERE id=? AND course=?",
                             (self.rid,self.course)).fetchone()
            if not row:
                raise InvalidTrial("GHOST")
            name,front,rear,kart,total,self.ghost,splits = row
            self.reference = json.loads(zlib.decompress(splits))
            self.header = f"GHOST {name.encode('ascii').hex()} {front} {rear} {kart} {total} {len(self.ghost)//2}"

    def add(self, player):
        self.players.append(player)
        if self.ghost:
            player.send(self.header)
            self.download(player)
        else:
            player.send("TRIAL")

    def download(self, player):
        # Stop for an acknowledgement before filling the socket with more
        # data. The console parses bounded chunks into a fixed replay buffer.
        for _ in range(16):
            chunk=self.ghost[self.offset:self.offset+192]
            if not chunk:
                break
            player.send(f"PADS {self.offset} {chunk.hex()}")
            self.offset+=len(chunk)
        player.send("TRIAL" if self.offset==len(self.ghost) else "MORE")

    def close(self, reason=None):
        if self.review:
            self.review.finish(self.tick,reason or "left")
        self.phase = 0
        for player in self.players:
            if reason:
                player.send("ERROR "+reason)
            player.writer.close()

    def leave(self, player):
        self.close()

    def heartbeat(self):
        if time.monotonic()-self.started > (130 if self.phase==LOAD else 420):
            self.close("TIMEOUT")
        elif self.phase:
            self.players[0].send("KEEP")

    def command(self, p, words):
        if words == ["PING"]:
            return
        if self.phase==LOAD and words==["MORE"] and self.offset<len(self.ghost):
            self.download(p)
            return
        if self.phase==LOAD and words==["READY"] and self.offset==len(self.ghost):
            self.phase=RACE
            self.started=time.monotonic()
            if self.store:
                self.review=Review(self.store,1,self.course,[p])
                self.review.event(0,"Time Trial",0,"Ghost challenge" if self.rid else "Solo run")
            p.send("GO")
            return
        if self.phase!=RACE:
            raise InvalidTrial("ORDER")
        try:
            self.sample(p,words)
        except InvalidTrial as e:
            if self.review:
                self.review.event(self.tick,"Time Trial rejected",0,str(e),True)
                self.review.finish(self.tick,"rejected")
            raise InvalidTrial("TRIAL_INVALID") from e

    def sample(self, p, words):
        if (len(words)!=9 or words[0] not in ("SEG","ENDRUN")
                or any(not re.fullmatch("-?[0-9]{1,8}",s) for s in words[1:8])
                or not re.fullmatch("[0-9a-f]{4,48}",words[8])):
            raise InvalidTrial("Malformed timing or controller sample")
        tick,ms,progress,x,z,lap,split=map(int,words[1:8])
        dt=tick-self.tick
        final=words[0]=="ENDRUN"
        if (not 1<=dt<=12 or tick>MAX_FRAMES or len(words[8])!=4*dt or (not final and dt!=12)):
            raise InvalidTrial("Missing or duplicated controller frames")
        if ms<self.elapsed or abs(ms-max(0,tick-181)*1000/60)>120:
            raise InvalidTrial("Race timer disagrees with replay length")
        if tick>(time.monotonic()-self.started)*62+60:
            raise InvalidTrial("Replay advanced ahead of the server clock")
        if (max(abs(x),abs(z))>1000000 or not -11000<=progress<=(self.laps+1)*10000 or
                progress>self.progress+1100 or not -1<=lap<=self.laps):
            raise InvalidTrial("Course progress outside expected range")
        if self.position:
            step=math.hypot(x-self.position[0],z-self.position[1])
            if step>dt*320+2500 and progress>self.progress+30:
                raise InvalidTrial("Implausible forward movement")
            self.distance+=min(step,dt*320)
        self.position=x,z
        self.tick,self.elapsed=tick,ms
        self.path.extend(bytes.fromhex(words[8]))
        if self.review and (tick%36==0 or final):
            self.review.sample(0,tick,x,z,1)
        if split:
            last=self.times[-1] if self.times else 0
            if (lap!=len(self.times)+1 or abs(progress-lap*10000)>1200 or
                    not 0<=ms-split<=275 or split-last<(5500 if self.course==3 else 12000)
                    or self.distance<(16000 if self.course==3 else 35000)):
                raise InvalidTrial("Invalid lap order, distance or split time")
            self.times.append(split)
            self.distance=0
        if lap>len(self.times) or final!=(len(self.times)==self.laps):
            raise InvalidTrial("Missing lap or incomplete finish")
        if progress>self.progress and ms:
            self.progress=progress
            self.samples.append([progress,ms])
            if self.reference:
                j=bisect.bisect_left(self.reference,[progress])
                if j<len(self.reference):
                    x0,t0=self.reference[j-1] if j else (0,0)
                    x1,t1=self.reference[j]
                    target=t0+round((progress-x0)*(t1-t0)/(x1-x0))
                    p.send(f"DELTA {ms-target}")
        if final:
            if not any(b&1 for b in self.path[1::2]):
                raise InvalidTrial("No acceleration recorded")
            self.publish(p)

    def publish(self,p):
        total=self.times[-1]
        lap=min(t-s for s,t in zip([0]+self.times,self.times))
        with self.db:
            old=self.db.execute("SELECT total,best_lap FROM trials WHERE course=? AND key=?",
                                (self.course,p.key)).fetchone()
            new=not old or total<old[0]
            fast=not old or lap<old[1]
            if new:
                self.db.execute("""INSERT INTO trials(course,key,name,front,rear,kart,total,best_lap,pads,splits)
                    VALUES (?,?,?,?,?,?,?,?,?,?) ON CONFLICT(course,key) DO UPDATE SET
                    name=excluded.name,front=excluded.front,rear=excluded.rear,kart=excluded.kart,
                    total=excluded.total,best_lap=min(best_lap,excluded.best_lap),
                    pads=excluded.pads,splits=excluded.splits""",
                    (self.course,p.key,p.name,*p.team,total,lap,self.path,zlib.compress(json.dumps(self.samples).encode())))
            elif fast:
                self.db.execute("UPDATE trials SET name=?, best_lap=? WHERE course=? AND key=?",
                                (p.name,lap,self.course,p.key))
        if self.review:
            self.review.event(self.tick,"Time Trial finish",0,f"Total {total} ms. Best lap {lap} ms.")
            self.review.finish(self.tick,"finished",0)
        self.phase=RESULTS
        p.send(f"RESULT {int(new)} {int(fast)} "+" ".join(map(str,self.times)))
