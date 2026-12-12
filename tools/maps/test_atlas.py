"""The atlas keeps map layers aligned when switching from game to screen coordinates."""
import unittest

from tools.maps.atlas import atlas_map
from tools.maps.authored.builder import Builder


class AtlasTest(unittest.TestCase):
    def test_bridge_and_zones_share_the_north_up_grid(self):
        b = Builder("quay", 7, 5)
        b.zones([(1, 4)], ["south"], (3, 2))
        b.ground([(2, 0)], "WaterDeep")
        b.bridge([(2, 0)])
        b.conduit((3, 3), (4, 3), hidden=True)
        m = atlas_map(b.doc(), "eval")
        self.assertEqual(m["posts"], [1])
        self.assertEqual(m["center"], 17)
        self.assertEqual(m["terrain"]["WaterDeep"], [30])
        self.assertEqual(m["foundations"]["Bridge"], [30])
        self.assertEqual(m["wires"]["HiddenConduit"], [10, 11])

    def test_furniture_uses_its_northwest_corner_after_rotation(self):
        b = Builder("ward", 7, 5)
        b.zones([(0, 0)], ["west"], (3, 2))
        # A west-facing 1 by 2 bed anchored at (3, 3) occupies (2, 3) and (3, 3).
        b.put("Bed", 3, 3, stuff="Steel", rot="west")
        b.roof([(2, 3), (3, 3)])
        m = atlas_map(b.doc(), "train")
        self.assertEqual(m["things"]["Bed/Steel"], [[9, 2, 1]])
        self.assertEqual(m["roofs"]["RoofConstructed"], [9, 10])
