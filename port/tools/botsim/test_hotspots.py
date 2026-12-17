import unittest
from aggregate import MAP_NAMES, cluster_spots


class HotspotTests(unittest.TestCase):
    def test_map_names(self):
        self.assertEqual([MAP_NAMES[i] for i in (380, 470, 580)],
                         ["Narrows", "Avalanche", "Rat's Nest"])

    def test_cold_storage_nearby_decks(self):
        spots = cluster_spots([(-4.70, -4.41, 2.72, 27, "a"),
                               (-4.69, -4.38, 2.72, 7, "b"),
                               (-4.70, -4.40, 3.80, 6, "c")])
        self.assertEqual([s["w"] for s in spots], [34, 6])
        self.assertEqual(len(spots[0]["players"]), 2)
