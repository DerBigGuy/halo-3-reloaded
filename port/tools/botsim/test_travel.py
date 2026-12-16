"""Small log fixtures for travel.py. Run with python -B test_travel.py."""
import unittest

from travel import analyse


def event(tick, player, kind, a=0, b=0):
    return f"botsim E t={tick} p={player} ev={kind} a={a} b={b}"


class TravelTests(unittest.TestCase):
    def test_recorder_failure_survives_summary(self):
        counts,_,_=analyse(["botsim FRAMES stopped=open_failed\n"])
        self.assertEqual(counts["recorder stopped=open_failed"],1)

    def test_narrows_restart(self):
        lines = []
        for tick in range(3208, 3597):
            lines.extend([event(tick, 4, "crossland", 1, 1), event(tick, 4, "crossstart", 709, 31)])
        lines.extend([event(3597, 4, "spawn"), event(3597, 4, "crossstart", 709, 31)])
        counts, _, _ = analyse(lines)
        self.assertEqual(counts["restart runs"], 1)
        self.assertEqual(counts["longest restart run"], 389)
        self.assertEqual(counts["restart tick"], 3208)

    def test_interleaved_players(self):
        counts, layers, legs = analyse([
            event(1, 1, "layers", 3), event(1, 1, "travelstart", 5, 2),
            event(1, 1, "travelwhy", 1, 1), event(2, 2, "travelstart", 2, 5),
            event(20, 2, "traveldeath", 18), event(40, 1, "travelgain", 39, 2),
            event(43, 3, "travelstart"), event(193, 3, "traveltime", 150),
            event(202, 1, "travelstart"), event(203, 1, "travelcut", 1),
        ])
        self.assertEqual(layers, {3: 1})
        self.assertEqual(legs, {(5, 2): 2})
        self.assertEqual(counts["episodes"], 4)
        self.assertEqual(counts["observed ticks"], 208)
        for key in ("timeout", "progress", "interrupted", "death", "pacing"):
            self.assertEqual(counts[key], 1)

    def test_truncation_and_clock_reset(self):
        counts, _, _ = analyse([
            event(10, 1, "travelstart"), event(12, 1, "spawn"),
            event(15, 2, "travelstart"), event(1, 3, "layers", 1),
            event(16, 2, "travelgain", 1), event(20, 1, "travelstart"),
        ])
        self.assertEqual(counts["incomplete"], 3)
        self.assertEqual(counts["progress"], 0)
        self.assertFalse(any(analyse(["old capture"])[0].values()))

    def test_decisions_and_crossings(self):
        counts, _, _ = analyse([event(1, 1, "intpause"), event(2, 1, "intdrop", 1, 3),
                                event(3, 1, "crossstart"), event(4, 1, "crossland")])
        self.assertEqual(counts["dropped: objective changed"], 1)
        self.assertEqual(counts["crossland"], 1)


if __name__ == "__main__":
    unittest.main()
