import hashlib
import unittest
from scenario import apply_profile
from train_atlas import routes
from train_movement import grade


class AtlasTests(unittest.TestCase):
    def test_profiles_are_directional_and_survey_bound(self):
        g=dict(map=380,graph="a",surface=b"b")
        cfg=dict(agents=[dict(route=[1,2]),dict(route=[2,1])])
        profile=dict(map=380,graph="a",surface=hashlib.sha256(b"b").hexdigest(),
                     route=[1,2],policy=dict(predict=True))
        result=apply_profile(cfg,g,[profile])
        self.assertTrue(result["agents"][0]["predict"])
        self.assertEqual(result["agents"][1],cfg["agents"][1])
        self.assertNotIn("predict",cfg["agents"][0])
        for overrides in [dict(map=310),dict(graph="x"),dict(surface="x"),
                          dict(route=[2,1]),dict(policy=dict(physics=[]))]:
            with self.assertRaises(ValueError):
                apply_profile(cfg,g,[dict(profile,**overrides)])

    def test_unreached_push_cannot_count_as_a_rescue(self):
        score=grade([dict(outcome="timeout")],[dict(outcome="arrived",ended_before_push=True)])
        self.assertEqual(score["fixes"],0)

    def test_active_gaps_only(self):
        g=dict(links={1:[2,3]},specials=[(1,2,4,0,0,0,1,0,0),
               (1,3,1,0,0,0,2,0,0),(1,4,4,0,0,0,3,0,0)])
        self.assertEqual(routes(g),g["specials"][:1])
