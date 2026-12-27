# SPDX-License-Identifier: GPL-3.0-or-later
"""Friend requests, private presence and recent opponents."""
import secrets
import time

FRIENDS, INBOX, SENT, RECENT, BLOCKED = range(5)
LIST, REQUEST, ACCEPT, DECLINE, REMOVE, BLOCK, UNBLOCK, CANCEL = range(8)


class Directory:
    def __init__(self,db):
        self.db=db
        self.seen={}
        db.executescript("""
            CREATE TABLE IF NOT EXISTS racers (
                key BLOB PRIMARY KEY,code INTEGER UNIQUE NOT NULL,name TEXT NOT NULL);
            CREATE TABLE IF NOT EXISTS contacts (
                who BLOB,other BLOB,kind INTEGER,PRIMARY KEY(who,other));
            CREATE INDEX IF NOT EXISTS contacts_other ON contacts(other,who);
            CREATE TABLE IF NOT EXISTS opponents (
                who BLOB,other BLOB,stamp INTEGER,PRIMARY KEY(who,other));
        """)

    def register(self,key,name):
        row=self.db.execute("SELECT code,name FROM racers WHERE key=?",(key,)).fetchone()
        if row:
            if row[1]!=name:
                self.db.execute("UPDATE racers SET name=? WHERE key=?",(name,key))
            return row[0]
        while True:
            code=10000000+secrets.randbelow(90000000)
            if self.db.execute("INSERT OR IGNORE INTO racers VALUES(?,?,?)",(key,code,name)).rowcount:
                return code

    def touch(self,key):
        now=time.monotonic()
        if len(self.seen)>512:
            self.seen={k:t for k,t in self.seen.items() if t>now}
        self.seen[key]=now+45

    def relation(self,key,other):
        # A single request is directional. Acceptance creates both edges.
        rows=dict(self.db.execute("""SELECT who,kind FROM contacts
            WHERE (who=? AND other=?) OR (who=? AND other=?)""",(key,other,other,key)))
        if rows.get(key)==2:
            return BLOCKED
        if rows.get(other)==2:
            return -1
        if key in rows:
            return FRIENDS if other in rows else SENT
        return INBOX if other in rows else RECENT

    def permits(self,key,room):
        return all(p.cpu or self.relation(key,p.key) not in (-1,BLOCKED)
                   for p in (*room.players,*room.waiting))

    def meet(self,player,room):
        if not player.hex_names:
            return
        with self.db:
            self.register(player.key,player.name)
            stamp=time.time_ns()
            for peer in room.players:
                if peer.cpu or not peer.hex_names:
                    continue
                for a,b in ((player.key,peer.key),(peer.key,player.key)):
                    self.db.execute("INSERT OR REPLACE INTO opponents VALUES(?,?,?)",(a,b,stamp))
                    self.db.execute("""DELETE FROM opponents WHERE who=? AND other NOT IN
                        (SELECT other FROM opponents WHERE who=? ORDER BY stamp DESC,other LIMIT 24)""",(a,a))

    def change(self,key,op,code):
        row=self.db.execute("SELECT key FROM racers WHERE code=?",(code,)).fetchone()
        if not row or row[0]==key:
            return False
        other=row[0]
        relation=self.relation(key,other)
        if op==REQUEST and relation==INBOX:
            op=ACCEPT  # Each has now asked the other.
        if op in (REQUEST,ACCEPT):
            if relation!=(RECENT if op==REQUEST else INBOX):
                return False
            if op==REQUEST:
                outgoing=self.db.execute("SELECT count(*) FROM contacts WHERE who=? AND kind=1",(key,)).fetchone()
                if outgoing[0]>=128:
                    return False
            self.db.execute("INSERT INTO contacts VALUES(?,?,1)",(key,other))
        elif op==BLOCK:
            self.db.execute("DELETE FROM contacts WHERE who=? AND other=? AND kind=1",(other,key))
            self.db.execute("INSERT OR REPLACE INTO contacts VALUES(?,?,2)",(key,other))
            self.db.execute("DELETE FROM opponents WHERE (who=? AND other=?) OR (who=? AND other=?)",
                            (key,other,other,key))
        elif op==UNBLOCK and relation==BLOCKED:
            self.db.execute("DELETE FROM contacts WHERE who=? AND other=?",(key,other))
        elif (op,relation) in ((CANCEL,SENT),(DECLINE,INBOX),(REMOVE,FRIENDS)):
            self.db.execute("""DELETE FROM contacts WHERE kind=1 AND
                ((who=? AND other=?) OR (who=? AND other=?))""",(key,other,other,key))
        else:
            return False
        return True

    def activity(self,key,rooms):
        for room in rooms:
            for i,p in enumerate(room.players):
                if p.cpu or p.key!=key or p.writer.is_closing():
                    continue
                join=(not i and room.code and room.managed and room.phase==2 and
                      len(room.players)+len(room.away)<room.capacity)
                return room.phase,room.mode,room.code if join else "-"
        return int(self.seen.get(key,0)>time.monotonic()),0,"-"

    def lookup(self,p,rooms,tab,page,op,target):
        key=p.key
        self.touch(key)
        with self.db:
            code=self.register(key,p.name)
            ok=not op or self.change(key,op,target)
        if tab==RECENT:
            rows=self.db.execute("""SELECT r.key,r.code,r.name FROM opponents o JOIN racers r ON o.other=r.key
                                   WHERE o.who=? ORDER BY o.stamp DESC,o.other""",(key,))
        else:
            rows=self.db.execute("""SELECT key,code,name FROM racers WHERE key IN (
                SELECT other FROM contacts WHERE who=? UNION SELECT who FROM contacts WHERE other=?)
                ORDER BY name COLLATE NOCASE,code""",(key,key))
        found=[]
        for other,num,name in rows:
            rel=self.relation(key,other)
            if rel!=tab and not (tab==RECENT and rel in (FRIENDS,INBOX,SENT)):
                continue
            phase,mode,room=self.activity(other,rooms) if rel==FRIENDS else (0,0,"-")
            found.append((num,name,rel,phase,mode,room))
        if tab==FRIENDS:
            found.sort(key=lambda row:(row[5]=="-",not row[3]))
        page=min(page,max(0,len(found)-1)//8)
        inbox=self.db.execute("""SELECT count(*) FROM contacts a WHERE other=? AND kind=1
            AND NOT EXISTS(SELECT 1 FROM contacts b WHERE b.who=a.other AND b.other=a.who)""",(key,)).fetchone()[0]
        p.send(f"PEOPLE {code} {tab} {page} {len(found)} {inbox} {int(ok)}")
        for num,name,rel,phase,mode,room in found[page*8:page*8+8]:
            p.send(f"PERSON {num} {name.encode('ascii').hex()} {rel} {phase} {mode} {room}")
        p.send("END")
