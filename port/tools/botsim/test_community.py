import unittest
from aggregate import traversal_report


class CommunityTests(unittest.TestCase):
    def test_host_only_and_legacy(self):
        row = dict(authority=True, mapId=320, engine=2, layoutHash=1,
                   combat=dict(botMovement=dict(researchVersion=1, crossLanded=2, landingTicks=51)))
        result = traversal_report([row, row, dict(row, authority=False), dict(row, combat={}),
                                   dict(row, layoutHash=2), dict(row, combat=dict(botMovement=dict(version=1)))])
        self.assertEqual(len(result), 2)
        self.assertEqual(result[0]["matches"], 2)
        self.assertEqual(result[0]["crossLanded"], 4)
        self.assertEqual(result[0]["landingTicks"], 102)
        self.assertEqual(result[1]["matches"], 1)
