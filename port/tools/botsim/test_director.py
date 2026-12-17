import unittest
from types import SimpleNamespace

from director import compare, variants
from scenario_world import observe, ray_box, schedule, visible


class DirectorTests(unittest.TestCase):
    def test_history(self):
        a=([0,0,0],"walk","x")
        b=([0,3,4],"walk","y")
        base={"0":[a,a]}
        other={"0":[a,b]}
        self.assertEqual(compare(base,other,1),(1,5))
        with self.assertRaises(ValueError):
            compare(base,other,2)
        self.assertEqual(compare(base,base,0),(None,0))

    def test_events(self):
        event=dict(slot=1,tick=2,duration=2,impulse=[0,1,0],jump=False)
        edits=schedule(dict(events=[event]),2,5)
        self.assertIn("impulse",edits[2][1])
        self.assertEqual(edits[3][1],dict(jump=False))
        with self.assertRaises(ValueError):
            schedule(dict(events=[event,event]),2,5)
        with self.assertRaises(ValueError):
            schedule(dict(events=[event]),1,5)

    def test_sweep(self):
        cases=variants(dict(sweep=dict(field="tick",event=dict(slot=1,jump=True),values=[1,3])))
        self.assertEqual([x["events"][0]["tick"] for x in cases],[1,3])

    def test_occlusion(self):
        world=SimpleNamespace(cells={(0,0):[(0,0,2,2,1,1)]})
        self.assertFalse(visible(world,[0,0,0],[1,1,2],.78,.9,[]))
        self.assertFalse(visible(world,[0,0,0],[-1,0,0],0,0,[]))
        self.assertFalse(ray_box([0,0,0],[2,0,0],[3,-1,-1,4,1,1]))

    def test_hidden_actor_does_not_update_memory(self):
        world=SimpleNamespace(cells={})
        agents=[dict(track=[],p=[x,0,0]) for x in (0,3)]
        for t in (0,1,91):
            agents[1]["p"]=[3+t/10,0,0]
            for s in agents:
                s["track"].append(dict(tick=t,eye=[*s["p"][:2],.52],view_yaw=0,view_pitch=0,crouch=False))
            observe(world,agents,t,[[1,-1,-1,2,1,1]] if t else [])
        track=agents[0]["track"]
        self.assertEqual(track[1]["contacts"][0]["pos"],[3,0,.42])
        self.assertEqual(track[1]["contacts"][0]["age"],1)
        self.assertFalse(track[-1]["contacts"])
