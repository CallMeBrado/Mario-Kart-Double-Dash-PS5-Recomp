# SPDX-License-Identifier: GPL-3.0-or-later
"""Server-owned cosmetics and per-racer records. No raw profile keys in replies."""


def init(db):
    db.executescript("""
        CREATE TABLE IF NOT EXISTS cosmetics (
            key BLOB PRIMARY KEY, color INTEGER DEFAULT 0, badge INTEGER DEFAULT 0,
            title INTEGER DEFAULT 0, prestige INTEGER DEFAULT 0, earned INTEGER DEFAULT 1);
        CREATE TABLE IF NOT EXISTS favorites (
            key BLOB, kind INTEGER, value INTEGER, uses INTEGER, PRIMARY KEY(key,kind,value));
        CREATE TABLE IF NOT EXISTS recent_results (
            id INTEGER PRIMARY KEY, key BLOB, mode INTEGER, track INTEGER,
            won INTEGER, xp INTEGER, size INTEGER, cup INTEGER);
        CREATE INDEX IF NOT EXISTS recent_profile ON recent_results(key,id DESC);
    """)


def achievements(record, titles, prestige):
    played=sum(record[:8:2])
    wins=sum(record[1:8:2])
    goals=(True, played>=1, wins>=1, record[11]>=3, sum(record[3:8:2])>=1,
           titles>=1, wins>=10, played>=100, prestige>=1,
           all(record[1:8:2]), record[8]>=8046720)
    return sum(1<<i for i,earned in enumerate(goals) if earned)


def load(db,p):
    row=db.execute("SELECT color,badge,title,prestige,earned FROM cosmetics WHERE key=?",
                   (p.key,)).fetchone()
    color,badge,title,prestige,earned=row or (0,0,0,0,1)
    row=db.execute("SELECT titles FROM rankings WHERE period=0 AND key=?", (p.key,)).fetchone()
    earned |= achievements(p.career,row[0] if row else 0,prestige)
    p.style=(color,badge,title,prestige,earned)


def award(db,p,record,mode,course,won,champion,size,cup):
    *style,earned=p.style
    unlocked=achievements(record,int(champion),style[3]) & ~earned
    updated=(*style,earned|unlocked)
    db.execute("INSERT OR REPLACE INTO cosmetics VALUES (?,?,?,?,?,?)", (p.key,*updated))
    if p.team:
        # Count both characters once per finish. Arena IDs overlap course IDs.
        values=[(0,p.team[0]),(0,p.team[1]),(1,p.team[2])]
        if mode==3:
            values.append((2,course))
        db.executemany("""INSERT INTO favorites VALUES (?,?,?,1)
            ON CONFLICT(key,kind,value) DO UPDATE SET uses=uses+1""",
                       [(p.key,k,v) for k,v in values])
    db.execute("""INSERT INTO recent_results(key,mode,track,won,xp,size,cup)
                  VALUES(?,?,?,?,?,?,?)""",(p.key,mode,course,int(won),50 if won else 25,size,cup))
    db.execute("""DELETE FROM recent_results WHERE key=? AND id NOT IN
        (SELECT id FROM recent_results WHERE key=? ORDER BY id DESC LIMIT 8)""",(p.key,p.key))
    return updated,unlocked


def profile(db,p,changes):
    color,badge,title,prestige,earned=p.style
    if changes:
        if changes[0]=="EQUIP" and len(changes)==4 and all(
                v.isdigit() and len(v)<=2 for v in changes[1:]):
            color,badge,title=map(int,changes[1:])
            if color>=8 or not (earned & (1<<badge) and earned & (1<<title)):
                return False
        elif changes==["PRESTIGE",str(prestige)] and p.xp>=9900 and prestige<99:
            prestige+=1
            earned |= 1<<8
            db.execute("UPDATE profiles SET xp=0 WHERE key=?",(p.key,))
            p.xp=0
        else:
            return False
        p.style=(color,badge,title,prestige,earned)
        db.execute("INSERT OR REPLACE INTO cosmetics VALUES(?,?,?,?,?,?)",(p.key,*p.style))
    fields=list(p.style)
    for kind in range(3):
        fields.extend(db.execute("""SELECT value,uses FROM favorites WHERE key=? AND kind=?
                     ORDER BY uses DESC,value LIMIT 1""",(p.key,kind)).fetchone() or (0,0))
    p.send("PROFILE "+" ".join(map(str,fields)))
    for row in db.execute("""SELECT mode,track,won,xp,size,cup FROM recent_results
                             WHERE key=? ORDER BY id DESC LIMIT 8""",(p.key,)):
        p.send("HISTORY "+" ".join(map(str,row)))
    return True
