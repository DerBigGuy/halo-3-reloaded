import tempfile
import unittest
from pathlib import Path

from types import SimpleNamespace
from unittest import mock
from engine_journey import encode_goals, environment, report


class JourneyTests(unittest.TestCase):
    prefix = """JR t=2 p=1 u=87 ev=spawn trip=0 goal=0 ready=1
JR t=20 p=1 u=87 ev=position trip=0 goal=0 ready=1 gx=0 gy=0 gz=20
JR t=20 p=1 u=87 ev=start trip=1 goal=1 ready=1 gx=0 gy=600 gz=30
JC t=40 p=1 trip=1 jump=1 lane=16 a=4 b=8 x=0 y=100 z=20 ground=1
JC t=50 p=1 trip=1 jump=0 lane=16 a=4 b=8 x=0 y=220 z=90 ground=0
JC t=80 p=1 trip=1 jump=0 lane=16 a=4 b=8 x=0 y=320 z=30 ground=1
E t=80 p=1 ev=laneland a=16 b=8
E t=80 p=1 ev=crossadv a=4 b=8
"""
    arrival = "JR t=121 p=1 u=87 ev=arrive trip=1 goal=1 x=0 y=580 z=30 ready=1"

    def read(self, events):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d)/"run.log"
            log.write_text("".join(f"botsim {e}\n" for e in events.splitlines()))
            return report(log)

    def test_stops_at_landing(self):
        r = self.read(self.prefix)
        self.assertEqual((r["started"],r["arrived"],r["one_jump_arrivals"]),(1,0,0))

    def test_complete_trip(self):
        r = self.read(self.prefix+self.arrival)
        self.assertEqual((r["started"],r["arrived"],r["one_jump_arrivals"]),(1,1,1))
        self.assertEqual(r["trials"][0]["ticks"],101)

    def test_wrong_lane_and_no_airborne(self):
        for src in (self.prefix.replace("laneland a=16","laneland a=7"),
                    self.prefix.replace("ground=0","ground=1"),
                    self.prefix.replace("crossadv","other"),
                    self.prefix+"E t=91 p=1 ev=navstall a=4 b=8\n"):
            r=self.read(src+self.arrival)
            self.assertEqual((r["arrived"],r["one_jump_arrivals"]),(1,0))

    def test_physical_flight_needs_input_and_air_on_the_same_lane(self):
        events = """M ev=start map=520
LANE id=4 from=76 to=122
LX t=25 p=1 lane=4 ev=input x=0 y=200 z=25
LX t=26 p=1 lane=4 ev=air x=0 y=210 z=40
LX t=69 p=1 lane=4 ev=land x=0 y=480 z=50
"""
        r=self.read(events)
        self.assertEqual(r["physical"]["observed_flight"],1)
        self.assertEqual(r["flights"][0]["plan"]["to"],122)
        self.assertEqual(r["flights"][0]["ticks"],44)
        for bad in ("lane=3 ev=air","lane=4 ev=abort","lane=4 ev=unseen"):
            self.assertNotIn("observed_flight",self.read(events.replace("lane=4 ev=air",bad))["physical"])

    def test_actual_lane_offsets_and_interrupted_approach(self):
        events = """M ev=start map=520
LANE id=9 from=17 to=18 x=100 y=50 z=100 tx=100 ty=290 tz=130
LX t=21 p=1 u=8 lane=9 ev=cancel x=125 y=14 z=100 why=fight
LX t=48 p=1 u=8 lane=9 ev=input x=93 y=33 z=100
LX t=49 p=1 u=8 lane=9 ev=air x=95 y=42 z=117
LX t=90 p=1 u=8 lane=9 ev=land x=103 y=292 z=131
"""
        data=self.read(events)
        self.assertEqual(data["cancel_reasons"],{"fight":1})
        self.assertEqual(data["cancellations"][0]["offset"]["across"],-25)
        self.assertEqual(data["flights"][0]["launch_offset"],dict(along=-17,across=7,height=0))
        self.assertEqual(data["flights"][0]["landing_offset"],dict(along=2,across=-3,height=1))
        self.assertEqual(data["physical"]["observed_flight"],1)
        for wrong in (events.replace("90 p=1 u=8","90 p=1 u=9"),
                      events.replace("LX t=90","E p=1 t=70 ev=death\nLX t=90")):
            self.assertNotIn("observed_flight",self.read(wrong)["physical"])

    def test_unrelated_air_and_late_arrival(self):
        late = self.prefix.replace("t=50 p=1","t=31 p=1").replace("JC t=80 p=1","JC t=36 p=1")
        self.assertEqual(self.read(late+self.arrival)["one_jump_arrivals"],0)
        for bad in ("crossadv a=7","crossadv a=4","lanestall a=4"):
            self.assertEqual(self.read(self.prefix.replace("crossadv a=4 b=8",bad+" b=1")+self.arrival)["one_jump_arrivals"],0)
        for bad in ("y=20","y=710"):
            self.assertEqual(self.read(self.prefix+self.arrival.replace("y=580",bad))["arrived"],0)

    def test_death(self):
        r=self.read(self.prefix+"JR t=82 p=1 u=87 ev=reset\n"+self.arrival)
        self.assertEqual(r["arrived"],0)
        self.assertEqual(r["trials"][0]["end"],"lost unit")

    def test_dlc_separate_from_saves(self):
        args=SimpleNamespace(fresh=True, combat=False, profile=False, map=520,
                             engine=3, goal=["0,0,0","8,2,0"])
        with mock.patch.dict("os.environ",{},clear=True):
            e=environment(args,Path("empty"),Path("installed"))
            self.assertEqual(Path(e["HALO3_DLC"]),Path("installed")/"halo3"/"dlc")
            self.assertEqual(e["HALO3_DATA"],"empty")
            self.assertEqual(e["HALO3_BOT_SIM_MAPS"],"520")
            self.assertEqual(e["HALO3_BOT_SIM_SURVEY"],"1")
            self.assertEqual(e["HALO3_VULKAN"],"0")
        with mock.patch.dict("os.environ",{"HALO3_DLC":"custom"},clear=True):
            self.assertEqual(environment(args,Path("empty"),Path("installed"))["HALO3_DLC"],"custom")

    def hold(self,xs,teams=0):
        lines = [f"M t=0 ev=start map=380 teams={teams} engine=3"]
        for i,x in enumerate(xs):
            if x is not None:
                lines.append(f"IT t={30*i} id=0 st=2 c=2 x={x} y=0 z=0")
        return "\n".join(lines)+"\n"

    def test_hold_and_combat_are_separate(self):
        events = self.hold([0]*6) + """H t=30 p=2 alive=1 x=0 y=0 z=0
S t=41 p=4 tk=61 tg=1 m=engage f=1 x=25 y=0 z=900
S t=78 p=5 tk=62 tg=2 m=chase f=1 x=0 y=-350 z=0
S t=81 p=3 tk=0 tg=-1 m=roam f=0 x=800 y=0 z=0
S t=81 p=2 tk=0 tg=3 m=engage f=1 x=0 y=0 z=0
S t=152 p=6 tk=61 tg=2 m=engage f=1 x=0 y=0 z=0
"""
        h, = self.read(events)["holds"]
        self.assertEqual((h["holder"],h["seconds"],h["human_observed"],h["samples"]),(2,5,True,3))
        self.assertEqual((h["hunt"],h["target_holder"],h["target_other"],h["no_target"]),(2,1,1,1))
        self.assertEqual((h["trigger_holder"],h["engaging"],h["engaging_other"]),(1,1,1))
        self.assertEqual(h["within_four"],[5])
        self.assertEqual(h["closest"],dict(distance=3.5,t=78,p=5))
        self.assertFalse(h["lane_records"])

    def test_stationary_span_boundaries(self):
        hold = self.hold([0]*6)
        for invalid in (self.hold([0]*6,1), self.hold([0,50,None,0,50,0,50]),
                        self.hold(range(0,2000,100)), hold.replace("engine=3","engine=2"),
                        hold.replace("t=60 id=0","t=60 id=4"),
                        hold.replace("t=60 id=0 st=2 c=2","t=60 id=0 st=2 c=3"),
                        hold.replace("t=90 id=0 st=2","t=90 id=0 st=0"),
                        self.hold([0]*4)+self.hold([0]*4)):
            self.assertEqual(self.read(invalid)["holds"],[])
        # Reject early approach samples that would split the longer hold.
        h, = self.read(self.hold([-280,0,-50,0,10,150,0,50,0]))["holds"]
        self.assertEqual((h["start"],h["end"],h["samples"],h["closest"]),(30,240,0,None))

    def test_hold_uses_only_complete_flights_in_that_match(self):
        events = self.hold([0]*6)+"""LX t=31 p=1 u=44 lane=4 ev=input x=0 y=-500 z=0
LX t=34 p=1 u=44 lane=4 ev=air x=0 y=-450 z=30
LX t=73 p=1 u=44 lane=4 ev=land x=0 y=-200 z=0
M t=160 ev=end
"""
        a,b = self.read(events+self.hold([0]*6))["holds"]
        self.assertEqual(a["flights"],[dict(t=73,p=1,lane=4,distance=2)])
        self.assertTrue(a["lane_records"])
        self.assertEqual(b["flights"],[])
        self.assertFalse(b["lane_records"])
        for bad in (events.replace("ev=air","ev=cancel"),events.replace("t=73","t=151"),
                    events.replace("t=73 p=1 u=44","t=73 p=1 u=45")):
            self.assertEqual(self.read(bad)["holds"][0]["flights"],[])

    def test_destinations(self):
        self.assertEqual(encode_goals(["1.05,-2,0","10,0,0"]),"105,-200,0;1000,0,0")
        for bad in (["1,2,3"],["0,0,1","0,0,2"],["nan,0,1","3,4,2"]):
            with self.assertRaises(ValueError):
                encode_goals(bad)
