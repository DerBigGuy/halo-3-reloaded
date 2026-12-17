"""Small route lab fixtures. No game files or compiler required."""
import tempfile
from pathlib import Path
import unittest

from lab import approach_count, compare, reachable, replay, same_crossing, physics, observed_flights, recurring_failures


class LabTests(unittest.TestCase):
    def test_one_way_hill(self):
        incoming = {0:[1,2],1:[0],2:[1],3:[2]}
        self.assertEqual(approach_count(incoming,3),4)
        self.assertEqual(approach_count(incoming,3,(1,2)),2)
        self.assertEqual(approach_count(incoming,3,(2,0)),4)
        self.assertTrue(reachable({3:[]},3,3))

    def test_recurring_failures(self):
        graph=dict(links={403:[565]},specials=[(403,565,2)])
        row=dict(source=403,target=565,recorded="fail",kind=2,player=1)
        samples=[row,dict(row,player=3),dict(row,recorded="land"),dict(row,kind=3)]
        self.assertEqual(recurring_failures(samples,graph),{(403,565):dict(failures=2,players=2)})
        self.assertFalse(recurring_failures([row],graph))

    def test_observed_duration_excludes_restarts_and_respawns(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d)/"match.log"
            log.write_text("botsim MS map=380 engine=3 terrain=a\n"+
                "".join(f"botsim E t={t} p=1 ev={k} a=1 b={b}\n" for t,k,b in
                        [(10,"crossstart",2),(46,"crossland",36),(46,"crossstart",2),
                         (47,"crossland",1),(47,"crossstart",2),(49,"spawn",0),(60,"crossland",13)]))
            actual = observed_flights(log,dict(map=380,engine=3),1,{"1-2":{}})
            self.assertEqual(actual,{"1-2":dict(count=1,median=36)})

    def test_physics_scoped_to_recorded_match(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d)/"sample.log"
            log.write_text("".join(f"botsim MS map=380 engine=3 terrain=1\n"
                                   f"botsim PH read=1 gravity=417 gscale={scale} jumpv=308 run=225\n"
                                   for scale in (0,50)))
            g = dict(map=380,engine=3)
            self.assertEqual(physics(log,g,1)["gravity"],4.17)
            self.assertEqual(physics(log,g,2)["gravity"],2.085)
            with self.assertRaises(ValueError):
                physics(log,g,3)

    def test_directed_connection(self):
        links = {0:[1,2],1:[],2:[1]}
        self.assertTrue(reachable(links,0,1,(0,1)))
        self.assertFalse(reachable(links,1,0))
        self.assertFalse(reachable(links,0,2,(0,2)))

    def test_shared_launch(self):
        s = {(0,1):(0,1,1,0,0,0,1,0,0), (0,2):(0,2,1,0,0,0,1,0.8,0),
             (3,2):(3,2,1,0,2,0,1,2,0)}
        self.assertTrue(same_crossing(s,(0,1),[0,2,1]))
        self.assertFalse(same_crossing(s,(0,1),[0,3,2,1]))

    def test_record_selection(self):
        def match(mid, n):
            return f"botsim MS map={mid} engine=3\n" + "".join(
                f"botsim E t={t} p=1 ev=crossstart a=0 b=1\nbotsim S t={t} p=1 x=1 y=-2 z=3\n"
                for t in range(n))
        with tempfile.TemporaryDirectory() as d:
            log = Path(d)/"sample.log"
            log.write_text(match(380,3)+match(380,2)+match(300,8))
            result = replay(log,dict(map=380,engine=3,links={0:[1]}))
            self.assertEqual(result["ticks"],3)
            self.assertEqual(result["trace"][-1],[2,.01,-.02,.03])

    def test_baseline(self):
        old = dict(config={"graph":"a"}, rows=[dict(start=1,goal=2,path=[1,2])])
        new = dict(config=old["config"], rows=[dict(start=1,goal=2,path=[])])
        self.assertEqual(compare(old,new),[[1,2]])
        with self.assertRaises(ValueError):
            compare(old,dict(new,config={"graph":"b"}))
