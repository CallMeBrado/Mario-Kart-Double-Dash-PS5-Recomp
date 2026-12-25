# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the live timing protocol against an isolated review store."""
import math
import sqlite3
import unittest
from unittest.mock import patch

from review import MANIFEST, Store
from server import Player, Relay
from test_review import Sink
from trials import InvalidTrial, standings


class Trials(unittest.TestCase):
    def setUp(self):
        self.db=sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        self.store=Store(self.db)
        self.relay=Relay(self.db,self.store)

    def start(self,course,ghost=0,racer=1):
        p=Player(Sink())
        hello=f"HELLO 8 {racer:032x} 5261636572 8 7 8 0 3 {racer+10:032x}"
        trial=self.relay.join(p,hello.split(),MANIFEST,["TT",str(course),str(ghost)])
        while p.writer.rows[-1]==b"MORE\n":
            trial.command(p,["MORE"])
        self.assertEqual(p.writer.rows[-1],b"TRIAL\n")
        trial.command(p,["READY"])
        return trial,p

    def finish(self,course,lap_ticks,ghost=0,racer=1):
        trial,p=self.start(course,ghost,racer)
        times=[(sum(lap_ticks[:i+1])*1000)//60 for i in range(len(lap_ticks))]
        final=180+sum(lap_ticks)
        lap=0
        prev=180
        for tick in range(12,final+1,12):
            fraction=max(0,tick-prev)/lap_ticks[lap]
            progress=round(10000*(lap+fraction))
            angle=fraction*2*math.pi
            x,z=round(11000*math.cos(angle)),round(11000*math.sin(angle))
            split=0
            if fraction>=1:
                split=times[lap]
                lap+=1
                prev=tick
            token="ENDRUN" if tick==final else "SEG"
            msg=f"{token} {tick} {max(0,tick-180)*1000//60} {progress} {x} {z} {lap} {split} "
            with patch("trials.time.monotonic",return_value=trial.started+tick/60):
                trial.command(p,(msg+"0001"*12).split())
        self.assertTrue(p.writer.rows[-1].startswith(b"RESULT "))
        self.relay.rooms.remove(trial)
        self.relay.keys.remove(p.key)
        return p

    def test_all_courses_and_ghost(self):
        for course in range(1,17):
            self.finish(course,[1200]*({3:7,13:2}.get(course,3)))
        self.assertEqual(self.db.execute("SELECT count(*) FROM trials").fetchone(),(16,))
        p=self.finish(3,[1200]*7,3,2)
        replay=b"".join(bytes.fromhex(line.split()[2].decode()) for line in p.writer.rows if line.startswith(b"PADS "))
        self.assertEqual(replay,b"\x00\x01"*(180+1200*7))
        self.assertIn(b"DELTA 0\n",p.writer.rows)
        self.assertFalse(self.db.execute("SELECT * FROM rankings").fetchall())
        self.assertRaises(InvalidTrial,self.start,2,3,4)

    def test_best_lap_and_run_are_independent(self):
        self.finish(1,[1200]*3)
        self.finish(1,[960,1440,1440])
        p=self.finish(1,[1080,1200,1200])
        standings(self.db,p,["TIMES",f"{1:032x}","1","0","0"])
        self.assertEqual(p.writer.rows[-3],b"TIMES 0 1 1 1 58000 16000\n")
        self.assertEqual(p.writer.rows[-1],b"END\n")
        self.assertEqual(len(self.db.execute("SELECT pads FROM trials").fetchone()[0]),7320)

    def test_flag_invalid_runs(self):
        for i,line in enumerate(("SEG 13 0 0 0 0 0 0","ENDRUN 12 0 0 0 0 0 0",
                                 "SEG 12 0 9000 0 0 0 0","SEG 12 3600 0 0 0 0 0",
                                 "SEG 12 0 0 0 0 1 300"),1):
            trial,p=self.start(1,0,i)
            with self.assertRaises(InvalidTrial):
                trial.command(p,(line+" "+"0001"*12).split())
            detail=self.store.detail(trial.review.id)
            self.assertEqual(detail["status"],"rejected")
            self.assertTrue(detail["flags"])
        self.assertFalse(self.db.execute("SELECT * FROM trials").fetchall())


if __name__=="__main__":
    unittest.main()
