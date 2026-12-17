import json
from pathlib import Path
import tempfile
import unittest

from scenario import boxes_at, fork, integrate


class Floor:
    def support(self,x,y,top,bottom):
        return (0,0) if bottom<=0<=top else (None,0)


class ScenarioTests(unittest.TestCase):
    def step(self,p,v,ground,jump,boxes=()):
        return integrate(Floor(),p,v,ground,[1,0],jump,False,[4.17,3.08,2.25,.22],boxes,[14,3])

    def test_jump_and_landing(self):
        p,v,ground,*_=self.step([0,0,0],[0,0,0],True,True)
        self.assertFalse(ground)
        peak=p[2]
        for _ in range(50):
            p,v,ground,*_=self.step(p,v,ground,False)
            peak=max(peak,p[2])
        self.assertAlmostEqual(peak,3.08**2/(2*4.17),places=2)
        self.assertTrue(ground)
        self.assertEqual(p[2],0)

    def test_barrier_and_release(self):
        box=dict(bounds=[.2,-1,-1,.3,1,2],start=3,end=5)
        p,v,ground,hit,_=self.step([0,0,0],[2.25,0,0],True,False,boxes_at([box],3))
        self.assertTrue(hit)
        self.assertLess(p[0],.031)
        self.assertFalse(boxes_at([box],5))
        self.assertGreater(self.step(p,v,ground,False)[0][0],p[0])
        box["velocity"]=[3,0,0]
        self.assertAlmostEqual(boxes_at([box],4)[0][0],.3)

    def test_fork_stops_at_capture_gap(self):
        frame=dict(unit=4,tick=5,pos=[0,0,0],velocity=[1,0,-1],source=1,step=2,state=1)
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp)/"clip.json"
            path.write_text(json.dumps(dict(graph="test",tracks={"0":[frame,dict(frame,tick=7)]})))
            config=fork(path,0,5)
            self.assertEqual(len(config["origin"]["reference"]),1)
            self.assertEqual(config["agents"][0]["velocity"],[1,0,0])
            with self.assertRaises(ValueError):
                fork(path,0,6)
