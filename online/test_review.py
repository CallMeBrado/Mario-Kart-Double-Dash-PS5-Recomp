# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests against isolated databases. No public matches or real bans."""
import json
import sqlite3
import time
import unittest

from people import FRIENDS, REQUEST
from review import MANIFEST, Store, Review
import progress
from server import Relay, Player, Invalid, RACE, RESULTS, VOTE, LOAD, VS


class Sink:
    def __init__(self):
        self.closed = False
        self.transport = self
        self.rows = []

    def write(self, line):
        self.rows.append(line)

    def close(self):
        self.closed = True

    def get_write_buffer_size(self):
        return 0

    def is_closing(self):
        return self.closed


class ReviewCases(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.store = Store(self.db)
        self.relay = Relay(self.db,self.store)

    def test_progression(self):
        room,p=self.join(1)
        p.team=(7,8,0)
        self.assertFalse(progress.profile(self.db,p,["EQUIP","1","5","8"]))
        self.assertFalse(progress.profile(self.db,p,["PRESTIGE","0"]))
        for i in range(10):
            record=p.record(3,True,600)
            p.style,p.unlocked=progress.award(self.db,p,record,3,1,True,False,2,0)
            p.career=record
            self.assertEqual(bool(p.unlocked&2),i==0)
        self.assertTrue(progress.profile(self.db,p,["EQUIP","2","3","1"]))
        self.assertEqual(p.style[:3],(2,3,1))
        self.assertEqual(self.db.execute("SELECT count(*) FROM recent_results").fetchone(),(8,))
        self.assertEqual(self.db.execute("SELECT uses FROM favorites WHERE kind=2").fetchone(),(10,))
        self.db.execute("INSERT INTO profiles VALUES(?,9900)",(p.key,))
        p.xp=9900
        self.assertTrue(progress.profile(self.db,p,["PRESTIGE","0"]))
        self.assertEqual((p.style[3],p.xp),(1,0))
        self.assertTrue(p.style[4] & 256)
        self.assertFalse(progress.profile(self.db,p,["PRESTIGE","0"]))
        self.assertEqual(self.db.execute("SELECT xp FROM profiles").fetchone(),(0,))

    def join(self, key=1, install=7, proof=MANIFEST, name="Test", mode=3, invite=None, size=4):
        p = Player(Sink())
        fields = f"HELLO 8 {key:032x} {name.encode().hex()} {size} 7 8 0 {mode} {install:032x}"
        room = self.relay.join(p,fields.split(),proof,invite)
        return room,p

    def quick(self, i, mode=3, size=4):
        return self.join(i,i,mode=mode,size=size,invite=["STATS","A","NEXT"])

    def test_waiters_are_not_drivers(self):
        room,a=self.quick(1)
        _,b=self.quick(2)
        room.start_loading()
        room.phase=RACE
        course=room.course
        same,late=self.quick(3)
        self.assertIs(room,same)
        self.assertEqual(room.players,[a,b])
        self.assertEqual(room.waiting,[late])
        self.assertEqual(self.relay.population(),3)
        self.assertEqual(len(room.review.seats),2)
        room.command(late,["PING"])
        with self.assertRaises(Invalid):
            room.command(late,["READY"])
        room.tick=a.last_check=b.last_check=1200
        row,=self.relay.room_details()
        self.assertEqual((row["players"],row["waiting"],row["track"],row["seconds"]),(2,1,course,20))
        self.assertNotIn("code",row)
        for p in (a,b):
            room.command(p,["FINISH","0"])
        self.assertEqual((room.phase,self.store.completed()),(RESULTS,1))
        self.assertEqual((a.xp,b.xp,late.xp),(50,25,0))
        self.assertFalse(self.db.execute("SELECT 1 FROM profiles WHERE key=?",(late.key,)).fetchone())
        room.deadline=-1
        room.heartbeat()
        self.assertEqual(room.players,[a,b,late])
        self.assertEqual((room.phase,room.size,room.tick,room.seed),(VOTE,4,0,0))
        self.assertNotIn(course,room.choices)
        self.assertTrue(all(not p.vote and not p.ready and p.finish is None for p in room.players))
        self.assertTrue(58<room.deadline-time.monotonic()<=60)
        self.assertEqual(self.relay.room_details()[0]["number"],row["number"])
        self.assertEqual(self.relay.room_details()[0]["waiting"],0)

    def test_full_grid_and_early_exit(self):
        room,a=self.quick(1)
        _,b=self.quick(2)
        room.start_loading()
        _,first=self.quick(3)
        _,second=self.quick(4)
        self.assertEqual(room.waiting,[first,second])
        other,_=self.quick(5)
        self.assertIsNot(other,room)
        first.writer.close()
        room.leave(first)
        self.assertEqual(room.waiting,[second])
        self.assertTrue(second.writer.rows[-1].endswith(b" 1\n"))
        for p in (a,b):
            p.writer.close()
            room.leave(p)
        self.assertEqual((room.phase,room.players,room.deadline),(VOTE,[second],0))
        self.assertEqual(self.store.completed(),0)

    def test_private_modes_and_legacy_isolation(self):
        private,_=self.join(1,invite=["HOST"])
        self.join(2,invite=["JOIN",private.code])
        private.start_loading()
        public,a=self.quick(3)
        self.assertIsNot(public,private)
        _,old=self.join(4)
        public.start_loading()
        battle,_=self.quick(5,4)
        self.assertIsNot(battle,public)
        self.assertEqual(public.waiting,[])
        old.writer.close()
        public.phase=RESULTS
        public.deadline=-1
        public.heartbeat()
        self.assertEqual((public.players,public.phase,public.deadline),([a],VOTE,0))
        self.assertFalse(private.waiting)

    def test_race_total_survives_review_expiry(self):
        _,a=self.quick(1)
        _,b=self.quick(2)
        bot=Player(None)
        bot.name="CPU"
        bot.team=(7,8,0)
        for mode,players,outcome in [(3,[a,b],"finished"),(3,[a,b],"ended"),
                                     (3,[a,bot],"finished"),(7,[a,b],"finished")]:
            review=Review(self.store,mode,1,players)
            review.finish(4000,outcome)
            review.finish(4001,outcome)
        self.assertEqual(self.store.completed(),1)
        self.db.execute("DROP TABLE race_totals")
        self.assertEqual(Store(self.db).completed(),1)
        self.db.execute("UPDATE reviews SET started=0")
        self.store.prune()
        self.assertEqual(self.store.summaries(),[])
        self.assertEqual(Store(self.db).completed(),1)

    def test_titles_use_podium_tiebreak_and_publish_once(self):
        flags = ["STATS","RULES","CUPS"]
        room,a = self.join(1,size=8,invite=["HOSTGP",*flags])
        _,b = self.join(2,size=8,invite=["JOIN",room.code,*flags])
        room.command(a,f"SET {room.revision} 3 1 0 0 2 6 8 16".split())
        for order in ("12","21"):
            room.command(a,f"START {room.revision}".split())
            room.phase=RACE
            room.tick=720
            a.last_check=b.last_check=720
            for p in (a,b,b):
                room.command(p,["ORDER",order])
            room.deadline=-1
            room.heartbeat()
        self.assertEqual(self.store.completed(),2)
        for p in (a,b):
            rows=self.db.execute("SELECT xp,wins,titles,vs FROM rankings WHERE key=?",(p.key,)).fetchall()
            self.assertEqual(rows,[(75,1,int(p is b),1)]*2)

    def test_managed_room(self):
        flags=["STATS","RULES","CUPS","L"]
        room,host=self.join(1,size=8,invite=["HOST",*flags])
        join=["JOIN",room.code,*flags]
        _,a=self.join(2,size=8,invite=join)
        _,b=self.join(3,size=8,invite=join)
        def send(p,msg):
            room.command(p,msg.split())
        send(a,f"KICK 1 {host.member}")
        send(b,f"TRANSFER 1 {b.member}")
        self.assertEqual(room.players,[host,a,b])
        send(host,"START 1")
        self.assertEqual(room.phase,VOTE)
        send(a,"PREP 1 1")
        send(a,"TEAM 1 9 10 6")
        self.assertEqual(a.team,(9,10,6))
        self.assertFalse(a.prepared)
        send(host,f"TRANSFER 1 {a.member}")
        self.assertIs(room.players[0],a)
        send(host,f"KICK 1 {b.member}")
        self.assertIn(b,room.players)
        send(a,f"KICK 1 {b.member}")
        room.leave(b)
        self.relay.keys.remove(b.key)
        self.assertTrue(b.writer.closed)
        with self.assertRaisesRegex(Invalid,"KICKED"):
            self.join(3,size=8,invite=join)
        _,c=self.join(4,size=8,invite=join)
        send(a,f"KICK 1 {b.member}")
        self.assertIn(c,room.players)
        room.heartbeat()
        send(a,f"ECHO {int(a.probe*1000)&0xffffffff}")
        self.assertGreaterEqual(a.ping,1)
        c.points,c.series_wins=18,1
        room.leave(c)
        self.relay.keys.remove(c.key)
        back=["BACK",room.code,*flags]
        with self.assertRaisesRegex(Invalid,"CODE"):
            self.join(4,install=8,size=8,invite=back)
        _,restored=self.join(4,size=8,invite=back)
        self.assertEqual((restored.points,restored.series_wins),(18,1))
        self.assertNotEqual(c.member,restored.member)
        self.assertFalse(restored.prepared)
        send(restored,"LEAVE")
        room.leave(restored)
        self.assertNotIn(restored.key,room.away)

    def test_return_at_next_ballot(self):
        flags=["STATS","RULES","CUPS","L"]
        room,host=self.join(1,size=8,invite=["HOSTGP",*flags])
        _,guest=self.join(2,size=8,invite=["JOIN",room.code,*flags])
        back=["BACK",room.code,*flags]
        guest.points=8
        guest.prepared=True
        room.command(host,["START",str(room.revision)])
        room.phase=RACE
        room.tick=720
        host.last_check=720
        room.leave(guest)
        self.relay.keys.remove(guest.key)
        with self.assertRaisesRegex(Invalid,"WAIT"):
            self.join(2,size=8,invite=back)
        room.command(host,["ORDER","21"])
        room.deadline=-1
        room.heartbeat()
        _,returned=self.join(2,size=8,invite=back)
        self.assertEqual((returned.points,returned.xp,room.round),(8,0,2))
        room.leave(returned)
        self.relay.keys.remove(returned.key)
        room.away[returned.key]=(0,returned.install,8,0)
        with self.assertRaisesRegex(Invalid,"EXPIRED"):
            self.join(2,size=8,invite=back)

    def test_hold_pauses_during_a_round(self):
        flags=["STATS","RULES","CUPS","L"]
        room,host=self.join(1,size=8,invite=["HOSTGP",*flags])
        _,guest=self.join(2,size=8,invite=["JOIN",room.code,*flags])
        back=["BACK",room.code,*flags]
        guest.points=8
        room.leave(guest)
        self.relay.keys.remove(guest.key)
        room.command(host,["START",str(room.revision)])
        room.phase=RACE
        room.tick=720
        host.last_check=720
        # The round started with 30 seconds left and has run for 100.
        now=time.monotonic()
        room.launched=now-100
        room.away[guest.key]=(now-70,guest.install,8,0)
        with self.assertRaisesRegex(Invalid,"WAIT"):
            self.join(2,size=8,invite=back)
        room.command(host,["ORDER","12345678"[:room.size]])
        room.deadline=-1
        room.heartbeat()
        self.assertEqual(room.phase,VOTE)
        self.assertAlmostEqual(room.away[guest.key][0]-time.monotonic(),30,delta=2)
        _,returned=self.join(2,size=8,invite=back)
        self.assertEqual(returned.points,8)

    def test_two_requests_make_friends(self):
        people=self.relay.people
        a,b=b"a"*32,b"b"*32
        codes=[people.register(key,name) for key,name in ((a,"Ann"),(b,"Bob"))]
        self.assertTrue(people.change(a,REQUEST,codes[1]))
        self.assertFalse(people.change(a,REQUEST,codes[1]))
        self.assertTrue(people.change(b,REQUEST,codes[0]))
        self.assertEqual((people.relation(a,b),people.relation(b,a)),(FRIENDS,FRIENDS))

    def test_private_rounds_preserve_room_and_award_once(self):
        for mode in (3, 4, 6, 7):
            base = mode*10
            capacity = 8 if mode==VS else 4
            room, host = self.join(base,mode=mode,size=capacity,invite=["HOST"])
            invite = ["JOIN",room.code]
            _,b = self.join(base+1,invite=invite)
            _,c = self.join(base+2,invite=invite)
            for round_no in (1,2):
                for p in room.players:
                    room.command(p,["VOTE","1"])
                room.command(room.players[0],["START"])
                last = room.course
                self.assertEqual(room.phase,LOAD)
                self.assertEqual(room.size,3)
                room.phase=RACE
                if round_no==1:
                    room.replace([host])
                for p in (b,c):
                    p.last_check=600
                    p.ready=True
                    p.sequence=600
                    p.pads.append(42)
                    p.reserve=2
                room.tick=600
                room.checks[0]=4
                winner = room.players.index(c)
                for p in room.players:
                    if not p.cpu:
                        p.last_check=600
                        room.finish(p,winner)
                self.assertEqual(room.phase, RESULTS)
                room.command(b,["FINISH",str(winner)])
                self.assertEqual((b.xp,c.xp),(round_no*25,round_no*50))
                self.assertEqual(sum(c.career[1:8:2]),round_no)
                self.assertEqual(sum(b.career[:8:2]),round_no)
                self.assertEqual(c.career[10:],(round_no,round_no))
                self.assertEqual(sum(host.career),0)
                room.deadline=-1
                room.heartbeat()
                self.assertEqual(room.phase, VOTE)
                self.assertEqual(room.size,capacity)
                self.assertEqual(room.code,invite[1])
                self.assertEqual(room.mode,mode)
                self.assertNotIn(last,room.choices)
                self.assertEqual(len(set(room.choices)),4)
                self.assertEqual(room.players[:2],[b,c])
                self.assertFalse(room.tick or room.course or room.seed or room.deadline or
                                 room.review or room.checks or room.timer)
                for p in (b,c):
                    self.assertEqual(p.last_check,-30)
                    self.assertIsNone(p.finish)
                    self.assertFalse(p.sequence or p.pads or p.vote or p.ready or p.reserve)
                if round_no==1:
                    self.assertIs(self.join(base+3,invite=invite)[0],room)
            self.assertEqual(len([r for r in self.store.summaries() if r["mode"]==mode]),2)

    def test_host_leaves_on_results_and_one_player_waits(self):
        room, a = self.join(1,size=8,invite=["HOST"])
        invite = ["JOIN",room.code]
        _,b = self.join(2,invite=invite)
        room.start_loading()
        room.phase=RACE
        room.tick=a.last_check=b.last_check=900
        for p in (a,b):
            room.finish(p,0)
        a.writer.close()
        room.leave(a)
        room.deadline=-1
        room.heartbeat()
        self.assertEqual(room.players,[b])
        room.command(b,["START"])
        self.assertEqual(room.phase,VOTE)
        self.assertIs(self.join(3,invite=invite)[0],room)
        room.command(b,["START"])
        self.assertEqual(room.phase,LOAD)

    def test_identity_scopes(self):
        room,a = self.join()
        _,b = self.join(2)
        _,c = self.join(3,8)
        self.assertNotEqual(a.profile,b.profile)
        self.assertEqual(a.install,b.install)
        self.assertNotEqual(b.install,c.install)
        trace = Review(self.store,3,1,room.players)
        trace.sample(0,30,12,20,3)
        trace.event(30,"Test",0,"Test evidence",True)
        trace.finish(100,"ended")
        self.assertEqual(self.store.detail(trace.id)["traces"][0], [[30,12,20,3]])
        def admin(**data):
            return self.store.admin(data,self.relay.rooms)
        for kind in ("player","installation"):
            target = {"race":trace.id, "seat":0, "kind":kind}
            preview = admin(action="preview", **target)
            self.assertEqual(len(preview["profiles"]),1 if kind=="player" else 2)
            with self.assertRaises(ValueError):
                admin(action="ban",confirm="wrong",reason="test",**target)
            decision = admin(action="ban",confirm=preview["subject"],reason="test",**target)
            self.assertEqual(decision["removed"],len(preview["profiles"]))
            fresh = Store(self.db)
            self.assertTrue(fresh.blocked(a))
            self.assertEqual(bool(fresh.blocked(b)),kind=="installation")
            self.assertFalse(fresh.blocked(c))
            self.relay = Relay(self.db,fresh)
            with self.assertRaisesRegex(Invalid,"BANNED|INSTALL"):
                self.join(name="Renamed")
            if kind=="installation":
                with self.assertRaisesRegex(Invalid,"INSTALL"):
                    self.join(4)
            self.join(5,9)
            ban, = fresh.bans()
            self.store = fresh
            admin(action="lift",ban=ban["id"],confirm=ban["id"])
            self.assertFalse(self.store.blocked(a))
            self.assertEqual(self.store.bans(),[])
            self.join(1)
            self.join(2)
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM discipline WHERE lifted IS NOT NULL").fetchone()[0],2)

    def test_mismatch_and_old_client(self):
        with self.assertRaisesRegex(Invalid,"INTEGRITY"):
            self.join(proof="0"*64)
        self.assertFalse(self.relay.rooms or self.relay.keys or self.store.bans())
        row, = self.store.summaries()
        self.assertEqual(row["status"],"rejected")
        self.assertTrue(row["flags"])
        self.assertNotIn(f"{7:032x}",json.dumps(row))
        with self.assertRaisesRegex(Invalid,"UPDATE"):
            self.relay.join(Player(Sink()),f"HELLO 7 {1:032x} 54657374 8 7 8 0 3".split())
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    def test_career_distance_award_and_rejoin(self):
        room,a = self.join()
        _,b = self.join(2)
        room.start_loading()
        room.phase = RACE
        for tick in range(0,601,30):
            room.tick = tick
            # 20 half-second intervals at 20 m/s. A second player is
            # stationary except for a 150 m recovery jump.
            room.command(a,f"SYNC {tick} 109 {tick//30*600} {tick//30*800} 1".split())
            room.command(b,f"SYNC {tick} 109 {15000 if tick else 0} 0 2".split())
        self.assertFalse(self.db.execute("SELECT * FROM careers").fetchall())
        room.finish(a,0)
        room.finish(b,0)
        room.command(a,["FINISH","0"])
        self.assertEqual(a.career,(1,1,0,0,0,0,0,0,20000,600,1,1))
        self.assertEqual(b.career,(1,0,0,0,0,0,0,0,0,600,0,0))
        self.assertEqual(a.stats_line(0),"CAREER 0 1 1 0 0 0 0 0 0 12 10 1 1")
        self.relay=Relay(self.db,self.store)
        _, again=self.join(name="NewAlias")
        self.assertEqual(again.career,a.career)
        self.assertEqual(again.xp,50)
        self.assertNotEqual(a.career,b.career)

    def test_checkpoint_conflict(self):
        room,a = self.join()
        _,b = self.join(2)
        room.start_loading()
        room.phase = RACE
        room.command(a,"SYNC 0 123 1 2 1".split())
        room.command(b,"SYNC 0 124 3 4 2".split())
        self.assertFalse(room.phase)
        record, = self.store.summaries()
        self.assertIsNone(record["flags"][0][2])
        self.assertEqual(record["status"],"DESYNC")
        self.assertFalse(self.db.execute("SELECT * FROM careers").fetchall())
        self.assertFalse(self.store.bans())
        self.assertFalse(self.db.execute("SELECT * FROM profiles").fetchall())

    def test_finish_requires_checks_and_agreement(self):
        room,a = self.join()
        _,b = self.join(2)
        room.start_loading()
        room.phase = RACE
        room.tick = 1
        with self.assertRaisesRegex(Invalid,"EARLY_FINISH"):
            room.finish(a,0)
        room.tick = 600
        with self.assertRaisesRegex(Invalid,"MISSING_CHECK"):
            room.finish(a,0)
        for t in range(0,601,30):
            room.tick = t
            for p in [a,b]:
                room.command(p,f"SYNC {t} 456 10 10 2".split())
        # The last checkpoint of a console 96 ticks behind can be 126 old.
        room.tick = 727
        with self.assertRaisesRegex(Invalid,"MISSING_CHECK"):
            room.finish(a,1)
        room.tick = 726
        room.finish(a,1)
        room.finish(b,1)
        self.assertEqual(room.phase, RESULTS)
        room.close()
        record, = self.store.summaries()
        self.assertEqual(record["winner"],1)
        self.assertEqual(record["flags"],[])
        self.assertEqual([a.xp,b.xp],[25,50])


if __name__ == "__main__":
    unittest.main()
