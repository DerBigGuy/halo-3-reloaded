"""Recorded counterfactuals must stay on the team's side of the visibility boundary."""
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import team_replay as replay


class TeamReplay(unittest.TestCase):
    def logs(self, text, defence=None):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "play.log"
            path.write_text(text, encoding="ascii")
            return list(replay.matches(path, defence))

    def flags(self, ticks=(0, 30, 60, 90), mode=1):
        lines = ["botsim MS map=390 engine=1 terrain=abcdef src=test"]
        for tick in ticks:
            phase = mode if tick else 0
            lines.append(f"botsim DF {tick} 0 1")
            for slot in range(4):
                lines.append(f"botsim DP {slot} 0 1 {100*slot} 0 0 4 0 0 0 0 3")
            lines.append("botsim DP 9 1 0 123456 0 0 0 0 0 0 0 0")
            lines.append("botsim DC 0 9 4 0 234567 0 0")
            lines.append("botsim DC 17 3 2 1 345678 0 0")
            lines.append("botsim DC 16 8 2 1 456789 0 0")
            lines.append(f"botsim IT t={tick} id=0 st={phase} x=123456 y=0 z=0 c=9 cs=1" if phase == 2
                         else f"botsim IT t={tick} id=0 st={phase} x=100 y=0 z=0 c=-1 cs=-1")
            lines.append(f"botsim IT t={tick} id=1 st=2 x=300 y=0 z=0 c=3 cs=0")
        return "\n".join(lines) + "\n"

    def test_private_reports_and_hidden_holder_are_never_input(self):
        _, engine, frames = self.logs(self.flags(mode=2))[0]
        tick, side, group, bots, packet = list(replay.cases(frames, engine))[-1]
        self.assertEqual((tick, side, group, len(bots)), (90, 0, "+away", 3))
        self.assertEqual(int(packet.split()[4]), replay.MISSING)
        for value in ("123456", "234567", "345678"):
            self.assertNotIn(value, packet)
        self.assertIn("456789", packet)

    def test_continuity_and_aligned_counts(self):
        _, engine, frames = self.logs(self.flags())[0]
        rows = list(replay.cases(frames, engine))
        self.assertEqual([r[2] for r in rows], [None, None, None, "drop+away"])
        self.assertEqual(list(rows[-1][3]), [0, 1, 2])
        result = "12 3 4 5 16 4 2 2 " + "0 0 " * 12 + "\n"
        with patch.object(replay.subprocess, "run", return_value=SimpleNamespace(stdout=result*4)):
            counts = replay.compare("fixture", rows)
        self.assertEqual(counts["recorded_all"], 1)
        self.assertEqual(counts["replay_one"], 1)
        self.assertEqual(counts["away_recorded_no_escort"], 1)
        self.assertEqual(counts["away_replay_no_escort"], 0)
        self.assertEqual(counts["away_recorded_support"], 0)
        self.assertEqual(counts["away_replay_support"], 1)
        flank = result.replace("4 5 ", "5 5 ")
        with patch.object(replay.subprocess, "run", return_value=SimpleNamespace(stdout=flank*4)):
            counts = replay.compare("fixture", rows)
        self.assertEqual(counts["away_replay_no_escort"], 0)
        self.assertEqual(counts["away_replay_support"], 0)
        with patch.object(replay.subprocess, "run", return_value=SimpleNamespace(stdout=result)):
            with self.assertRaises(ValueError):
                replay.compare("fixture", rows)
        del frames[60]
        self.assertFalse(replay.stable(frames, 90, 0))
        self.assertEqual(list(replay.cases(frames, engine))[-1][-1].split()[1], "1")

    def test_round_boundary_resets_positions(self):
        _, engine, frames = self.logs(self.flags())[0]
        frames[90].round_id = 70
        self.assertFalse(replay.stable(frames, 90, 0))
        self.assertEqual(list(replay.cases(frames, engine))[-1][-1].split()[1], "1")

    def test_missing_carrier_does_not_bridge_a_gap(self):
        _, engine, frames = self.logs(self.flags())[0]
        del frames[60].players[3]
        rows = list(replay.cases(frames, engine))
        self.assertEqual([tick for tick, side, *_ in rows if side == 0], [0, 30, 90])
        self.assertEqual(rows[-1][-1].split()[1], "1")

    def test_changes_count_only_contiguous_rosters_with_both_flags_home(self):
        data = self.flags(ticks=(0, 30, 60, 90, 120, 150), mode=0).replace(
            "id=1 st=2 x=300 y=0 z=0 c=3 cs=0", "id=1 st=0 x=300 y=0 z=0 c=-1 cs=-1")
        _, engine, frames = self.logs(data)[0]
        frames[30].players[0] = (0, 1, (0, 0, 0), 1, 1)
        del frames[60].players[2]
        frames[120].round_id = frames[150].round_id = 1
        rows = list(replay.cases(frames, engine))
        out = ("1 1 3 5 " + "0 0 "*14 + "\n") * len(rows)
        with patch.object(replay.subprocess, "run", return_value=SimpleNamespace(stdout=out)):
            stats = replay.compare("fixture", rows)
        self.assertEqual(stats["home_pairs"], 8)
        self.assertEqual(stats["recorded_home_changes"], 1)
        self.assertEqual(stats["replay_home_changes"], 0)

    def test_actually_applied_jobs_require_the_next_action_tick(self):
        rows = ["botsim MS map=390 engine=1 src=test"]
        for tick in (30, 60):
            rows.extend([f"botsim DF {tick} 0 1",
                         "botsim DP 0 0 1 0 0 0 2 0 0 0 1 2",
                         "botsim DT 0 1 3 0 2 2 0 150 50 0 0 0 0",
                         "botsim DJ 0 0 0 30 0 0 0 0 4",
                         "botsim DP 1 0 1 400 0 0 4 490 0 0 1 5",
                         "botsim DJ 1 0 0 30 14 50 0 0 4",
                         "botsim DP 2 0 1 1300 0 0 12 800 0 0 0 4",
                         f"botsim DJ 2 0 -1 {tick-30} 40 60 0 0 3"])
        _, _, frames = self.logs("\n".join(rows))[0]
        s, roles = replay.observed(frames)
        self.assertEqual(s["settled"], 3)
        self.assertEqual(s["accepted"], 2)
        self.assertEqual(s["goal_intent"], 2)
        self.assertEqual(s["nearby_ally"], 2)
        self.assertEqual(s["nearby_support"], 2)
        for frame in frames.values():
            frame.players[1] = (0, 1, (400, 0, 300), 4, 5)
            frame.players[3] = (0, 0, (400, 0, 0), 0, 0)
            frame.jobs[1][-1] = 1
        changed, _ = replay.observed(frames)
        self.assertEqual(changed["support_in_cover"], 2)
        self.assertEqual(changed["nearby_support"], 0)
        self.assertEqual(changed["nearby_ally"], 2)
        self.assertEqual(s["fighting"], 1)
        self.assertEqual(roles[12], 2)

    def test_legacy_bomb_requires_explicit_goal_owner_and_nearest_sample(self):
        lines = ["botsim MS map=400 engine=9 src=test",
                 "botsim IT t=60 id=0 st=0 x=0 y=0 z=0 c=-1 cs=-1 armed=1"]
        for p in range(3):
            lines += [f"botsim K t=0 p={p} team=1 human=0",
                      f"botsim S t=50 p={p} x=9 y=0 z=0 tk=12",
                      f"botsim S t=62 p={p} x=2 y=0 z=0 tk=32"]
        text = "\n".join(lines)
        self.assertFalse(list(replay.cases(self.logs(text)[0][2], 9)))
        _, engine, frames = self.logs(text, defence=1)[0]
        rows = list(replay.cases(frames, engine, 1))
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0][2], "plant")
        self.assertEqual(rows[0][3][1][1], 3)
        self.assertFalse(list(replay.cases(frames, engine, 0)))


if __name__ == "__main__":
    unittest.main()
