import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from team_replay import Frame, matches
from team_pressure import episodes, forward, planned, spawn_events
from spawn_audit import observed_starts


class MatchPressure(unittest.TestCase):
    def two_teams(self):
        frames = {}
        for t in (30,60,90,120):
            f = frames[t] = Frame(round_id=0)
            f.players = {0:(0,0,(0,1000,0),0,0), 2:(0,1,(0,-950,0),19,4),
                         4:(0,1,(0,-1100,0),2,2), 1:(1,1,(0,1100,0),2,2)}
            f.targets = {0:(0,1000,0), 2:(0,1000,0), 4:(0,-1100,0), 1:(0,1100,0)}
            f.flags = {side:dict(st=0,x=0,y=(1 if side else -1)*1100,z=0,c=-1,cs=-1)
                       for side in (0,1)}
            if t in (60,90):
                f.flags[0].update(st=2,c=1,cs=1,y=1100)
                f.flags[1].update(st=2,c=4,cs=0,y=-1100)
                f.plans[0] = [4]
        return frames

    def test_orders_do_not_count_as_arrivals_or_friendly_firepower(self):
        f = self.two_teams()
        f[90].players[2] = (0,1,(0,890,0),19,4)
        stats = list(episodes(f))[0]["sides"][0]
        self.assertEqual(stats["recorded_sent"],2)
        self.assertEqual(stats["human_without_bot"],1)
        self.assertEqual(stats["bot_across"],1)
        self.assertEqual(stats["near_flag"],1)
        self.assertEqual(stats["search_at_post"],1)
        self.assertEqual(stats["no_report"],2)
        self.assertFalse(forward((0,0,0),(0,-200,0),(0,200,0)))

    def test_recovery_handoff_and_score_need_unbroken_evidence(self):
        f = self.two_teams()
        for tick, player in ((60,2),(90,6)):
            f[tick].flags[0].update(st=1,c=-1,cs=-1)
            f[tick].players[2] = (0,1,(0,900 if tick==90 else -200,0),12 if tick==60 else 19,3)
            f[tick].players[6] = (0,1,(0,1080,0),12 if player==6 else 16,3)
        f[120].flags[1] = f[90].flags[1].copy()
        f[150] = Frame(round_id=0, flags={s:dict(st=0,c=-1,x=0,y=0,z=0) for s in (0,1)})
        f[90].scores, f[120].scores, f[150].scores = {0:0},{0:0},{0:1}
        a = list(episodes(f))[0]["sides"][0]
        for name in ("return_handoffs","forward_crossings","home_next",
                     "returner_in_range_before_home","scored_after_home","seconds_to_score"):
            self.assertEqual(a[name],1,name)
        f[120].flags[1].update(st=0,c=-1)
        self.assertNotIn("scored_after_home",list(episodes(f))[0]["sides"][0])
        del f[120]
        self.assertNotIn("home_next",list(episodes(f))[0]["sides"][0])

    def test_separate_levels_and_gaps(self):
        f = self.two_teams()
        f[60].players[2] = (0,1,(0,990,460),19,4)
        f[150] = f.pop(90)
        del f[120]
        rows = list(episodes(f))
        self.assertEqual(len(rows),2)
        stats = rows[0]["sides"][0]
        self.assertEqual(stats["bot_across"],1)
        for key in ("human_near_bot","near_flag","search_at_post"):
            self.assertEqual(stats[key],0)
        f[150].round_id = 2
        self.assertEqual(len(list(episodes(f))),1)

    def test_replay_excludes_hidden_enemy_and_reports_only_intentions(self):
        frames = self.two_teams()
        frames[60].flags[0]["y"] = 920142
        output = "0 0 0 0 19 4 "+"0 0 "*13+"0 0 0 "*2+"0 1000 0 "+"0 0 0 "*13+"\n"
        with patch("team_pressure.subprocess.run",return_value=SimpleNamespace(stdout=output*8)) as run:
            orders = planned("fixture",frames)
        packets = run.call_args.kwargs["input"].splitlines()
        self.assertNotIn("920142",packets[2])
        self.assertEqual(orders[60,0][2],(19,(0,1000,0)))
        stats = list(episodes(frames,orders))[0]["sides"][0]
        self.assertEqual(stats["replay_sent"],2)
        self.assertEqual(stats["bot_across"],0)
        with patch("team_pressure.subprocess.run",return_value=SimpleNamespace(stdout="")):
            with self.assertRaises(ValueError):
                planned("fixture",frames)

    def test_no_postgame_snapshot_and_no_duplicate_spawn(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"test.log"
            path.write_text("""botsim MS map=390 engine=1
botsim E t=27 p=2 ev=spawn a=0 b=0
botsim SE t=29 p=2 ev=missing
botsim DF 30 0 1
botsim GS t=30 engine=1 tl=48 sc=0:2:3:4,1:1:3:4,
botsim DP 2 0 1 1901 -201 370 19 0 0 0 1 4
botsim DQ 0 330 1 1 54 100 -200 0
botsim SE t=59 p=2 ev=arrived
botsim DF 60 0 1
botsim DP 2 0 1 311 65 0 19 0 0 0 1 4
botsim M t=60 ev=end
botsim DF 90 0 1
""",encoding="ascii")
            _,_,frames = next(matches(path))
            self.assertEqual(list(frames),[30])
            self.assertEqual(frames[30].scores,{0:2,1:1})
            self.assertEqual(frames[30].search[0][:3],[330,1,1])
            self.assertEqual(spawn_events(path),{"missing":1,"arrived":1})
            self.assertEqual(observed_starts(path,390),[(19.01,-2.01,3.7)])


if __name__ == "__main__":
    unittest.main()
