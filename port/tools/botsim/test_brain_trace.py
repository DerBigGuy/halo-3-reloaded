import unittest
from brain_trace import trace, describe


class BrainTrace(unittest.TestCase):
    def test_exchange(self):
        log = ["botsim E t=83 p=2 ev=brain a=1 b=5",
               "botsim E t=84 p=5 ev=brain a=3 b=2",
               "botsim E t=84 p=5 ev=reason a=2 b=0",
               "botsim E t=84 p=5 ev=priority a=4 b=5",
               "botsim E t=84 p=5 ev=kill a=1 b=2"]
        results = list(trace(log, [5]))
        self.assertEqual(len(results), 3)
        self.assertIn("decline", results[0])
        self.assertIn("protected duty", results[1])
        self.assertIn("escort", results[2])

    def test_shadow(self):
        self.assertIn("shadow bid support", describe("compare", 3, 12))
        self.assertIn("no known route", describe("exposure", -1, -180))
        self.assertIn("support closing", describe("reason", 129, 0))
        self.assertNotIn("bot -1", describe("brain", 0, -1))

    def test_negotiation(self):
        self.assertIn("wide route + priority", describe("advice", 5, 10))
        self.assertIn("accepted", describe("advice", 5, 1))
        self.assertIn("declined", describe("advice", 5, 0))
        self.assertEqual(describe("refer", 1, 7), "refer bot 1 to bot 7")
        self.assertIn("bot 3 covers duty", describe("handoff", 3, 1))
        self.assertEqual(describe("handoff", -1, -1), "handoff ended")
