import unittest
from unittest.mock import patch

import train_movement as tm
from scenario import Survey


class TrainingTests(unittest.TestCase):
    def test_protect_every_actor(self):
        win=dict(outcome="arrived",ticks=10)
        miss=dict(outcome="timeout",ticks=60)
        fall=dict(miss,reason="fell below")
        for before,after in ((win,miss),(miss,fall),(win,dict(win,ticks=14))):
            self.assertFalse(tm.eligible(tm.grade([miss,before],[win,after])))
        self.assertTrue(tm.eligible(tm.grade([miss,win],[win,dict(win,ticks=13)])))
        self.assertFalse(tm.eligible(tm.grade([win],[win])))

    def test_no_unsafe_winner(self):
        win=[dict(outcome="arrived",ticks=12)]
        miss=[dict(outcome="timeout",ticks=60)]
        with patch.object(tm,"trial",side_effect=[miss,win,win,miss]):
            winner,_,scores=tm.screen(None,None,[("push",{}),("clean",{})],[{}])
        self.assertIsNone(winner)
        self.assertEqual(scores[0]["losses"],1)

    def test_separate_crosswinds(self):
        track=[dict(kind=4,action="jump",tick=0,takeoff=[0,0],landing=[0,3]),
               dict(tick=40,state=1)]
        samples=[]
        for held in (False,True):
            events=[c["events"][0] for _,c in tm.cases({},track,held) if "events" in c]
            self.assertTrue(all(e["impulse"][1:]==[0,0] for e in events))
            self.assertEqual(sum(e["impulse"][0] for e in events),0)
            samples.append({e["tick"] for e in events})
        self.assertTrue(samples[0].isdisjoint(samples[1]))

    def test_floor_bounds(self):
        survey=Survey.__new__(Survey)
        survey.cells={(0,0):[(0,0,1,1,2,4)]}
        for fraction in (0,.5,1):
            survey.height=fraction
            self.assertEqual(survey.support(.5,.5,5,0),(2+2*fraction,2))
        with self.assertRaises(ValueError):
            Survey({},1.01)
