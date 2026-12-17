import struct
import unittest
from unittest.mock import patch

from learn_gaps import F_JUMP, S_GROUND, S_VEHICLE, candidates, jumps, with_gap
from scenario import Survey, simulate


def jump():
    # Six level approach samples, 44 airborne ticks and a settled landing.
    for t in range(52):
        f=max(0,(t-6)/45)
        ground=t<=6 or t==51
        yield ((520,1,0,2),t,S_GROUND if ground else 0,F_JUMP if t==6 else 0,
               (0,2.5*f,4.4*f*(1-f)),(0,1.67,0 if ground else 3.15-6.3*f))


def banks():
    # One narrow deck at each end of a gap.
    raw=struct.pack("<i4si3f4i",0,b"SURF",1,-.5,-.5,1,1,4,2,0)
    for i in range(2):
        raw+=struct.pack("<4h2fihh",0,3*i,0,3*i,0,.1,0,0,i)
    return dict(map=520,surface=raw,links={0:[],1:[]},nodes=[(0,0,0),(0,2.5,0)],
                specials=[],stdin="2 0\n0 0 0 0 0\n0 2.5 0 0 0\n")


class GapTests(unittest.TestCase):
    def test_continuous_foot_jump(self):
        rows=list(jump())
        with patch("learn_gaps.samples",return_value=rows):
            self.assertEqual(len(list(jumps([0],520))),1)
            self.assertFalse(list(jumps([0],320)))
        for col,value in [(0,(520,2,0,2)),(1,35),(2,S_VEHICLE),(4,(0,1,4))]:
            bad=list(rows)
            r=list(bad[24])
            r[col]=value
            bad[24]=tuple(r)
            with patch("learn_gaps.samples",return_value=bad):
                self.assertFalse(list(jumps([0])))

    def test_requires_separate_matches_and_missing_link(self):
        g=banks()
        def records(match):
            for row in jump():
                yield ((520,match,0,2),*row[1:])
        with patch("learn_gaps.samples",side_effect=records):
            self.assertFalse(list(candidates(g,[1,1])))
            self.assertEqual([e for e,_ in candidates(g,[1,2])],[(0,1)])
            g["links"][0]=[1]
            self.assertFalse(list(candidates(g,[1,2])))

    def test_direction_and_copy(self):
        g=banks()
        edge=(0,1,4,0,0,0,0,2.5,0)
        added=with_gap(g,edge)
        self.assertEqual(g["links"],{0:[],1:[]})
        self.assertEqual(added["links"],{0:[1],1:[]})
        self.assertEqual(g["specials"],[])
        self.assertEqual(added["stdin"].splitlines()[0],"2 1")
        for invalid in (edge,(1,1),(2,0)):
            with self.assertRaises(ValueError):
                with_gap(added,invalid)

    def test_measured_height_cannot_override_other_maps(self):
        g=banks()
        self.assertEqual(Survey(g,measured=[[0,.03]]).support(0,0,1,-1)[0],.03)
        for m in ([[2,0]],[[0,1]],[[0,0],[0,.1]],[[0,float("nan")]]):
            with self.assertRaises(ValueError):
                Survey(g,measured=m)
        for config in ({},{"surface":"wrong"}):
            with self.assertRaises(ValueError):
                simulate(None,g,dict(config,measured_floors=[[0,0]]))
