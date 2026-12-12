"""Build, navigation, corpus selection and pack checks for the authored layouts."""
import json
import tempfile
import unittest
from pathlib import Path

from tools.maps.authored import gen, waystation
from tools.maps.authored.builder import Builder
from tools.maps.authored.checks import MapView
from tools.maps.catalog import DEFAULT_PACK, REPO_ROOT, CatalogError, corpus_scenarios, map_paths

DATA = REPO_ROOT / "data"


class LayoutTest(unittest.TestCase):
    def test_corner_fort_posts_and_each_arrival_edge_connect_without_opening_doors(self):
        for name, (folder, _, _) in gen.LAYOUTS.items():
            if not folder.startswith(("large/", "gear/")):
                continue
            with self.subTest(name):
                view = MapView.load(DATA / "maps" / folder / f"{name}.json")
                reachable = view.flood([view.center], through_doors=False)
                self.assertTrue(reachable.issuperset(view.defender_cells))
                for edge in view.edges:
                    self.assertTrue(reachable.intersection(view.edge_cells(edge)), edge)

    def test_the_garden_has_walk_in_routes_from_all_four_sides(self):
        view = MapView.load(DATA / "maps/train/sunwheel_gardens.json")
        self.assertEqual(set(view.edges), {"west", "east", "north", "south"})
        for edge in view.edges:
            with self.subTest(edge):
                reachable = view.flood(view.edge_cells(edge), through_doors=False)
                self.assertIn(view.center, reachable)
                self.assertTrue(reachable.intersection(view.defender_cells))

    def test_lantern_quay_keeps_a_ford_when_the_bridges_go(self):
        doc = json.loads((DATA / "maps/eval/lantern_quay.json").read_text())
        view = MapView(doc)
        self.assertIn("Bridge", view.terrain.values())
        self.assertIn(view.center, view.flood(view.edge_cells(), through_doors=False))
        del doc["foundations"]
        unbridged = MapView(doc)
        self.assertIn(view.center, unbridged.flood(view.edge_cells(), through_doors=False))
        # Without the spans, any route onto the quay must wade.
        for cell, terrain in unbridged.terrain.items():
            if terrain == "WaterShallow":
                unbridged.terrain[cell] = "WaterDeep"
        self.assertNotIn(view.center, unbridged.flood(view.edge_cells()))

    def test_every_layout_builds_without_a_problem(self):
        for name in gen.LAYOUTS:
            with self.subTest(name):
                self.assertEqual(gen.findings(gen.build(name))[0], [])

    def test_the_committed_maps_are_what_the_layouts_build(self):
        for name, (directory, _, _) in gen.LAYOUTS.items():
            with self.subTest(name):
                written = (DATA / "maps" / directory / f"{name}.json").read_text(encoding="utf-8")
                self.assertEqual(written, gen.build(name).text())

    def test_every_committed_corpus_map_has_a_layout(self):
        for directory in ("train", "eval", "orbital/train", "orbital/eval", "large/train", "large/eval",
                          "gear/train", "gear/eval"):
            on_disk = {path.stem for path in (DATA / "maps" / directory).glob("*.json")}
            built = {name for name, entry in gen.LAYOUTS.items() if entry[0] == directory}
            self.assertEqual(on_disk, built, directory)

    def test_an_orbital_layout_is_deck_on_substructure_with_air_for_every_post(self):
        for name, (directory, _, _) in gen.LAYOUTS.items():
            if not directory.startswith("orbital/"):
                continue
            with self.subTest(name):
                doc = gen.build(name).doc()
                self.assertIs(doc["in_vacuum"], True)
                self.assertEqual(doc["default_terrain"], "Space")
                deck = {(cell["x"], cell["z"]) for cell in doc["terrain"]}
                self.assertEqual({(cell["x"], cell["z"]) for cell in doc["foundations"]}, deck)
                roofed = {(cell["x"], cell["z"]) for cell in doc["roofs"]}
                for post in doc["zones"]["defender_cells"]:
                    self.assertIn((post["x"], post["z"]), roofed)


class BuilderTest(unittest.TestCase):
    def test_a_stamped_bridge_keeps_the_channel_and_can_be_crossed(self):
        span = Builder("span", 3, 3)
        span.fill((1, 0, 1, 2), "WaterDeep")
        span.bridge([(0, 1), (1, 1), (2, 1)])
        yard = Builder("yard", 5, 3)
        yard.zones([(4, 1)], ["west"], (4, 1))
        yard.stamp(span, 1, 0)
        doc = yard.doc()
        self.assertEqual(doc["foundations"], [{"x": 2, "z": 1, "def": "Bridge"}])
        self.assertIn({"x": 2, "z": 1, "def": "WaterDeep"}, doc["terrain"])
        self.assertIn((4, 1), MapView(doc).flood([(0, 1)]))
        del doc["foundations"]
        self.assertNotIn((4, 1), MapView(doc).flood([(0, 1)]))

    def test_a_lamp_is_written_switched_on_unless_the_layout_says_otherwise(self):
        yard = Builder("yard", 12, 12)
        self.assertIs(yard.put("StandingLamp", 3, 3)["power_on"], True)
        self.assertIs(yard.put("SunLamp", 5, 3)["power_on"], True)
        self.assertIs(yard.put("StandingLamp", 7, 3, power_on=False)["power_on"], False)


class ChecksTest(unittest.TestCase):
    def yard(self):
        yard = Builder("yard", 30, 12)
        yard.zones(defender_cells=[(1, 1)], attacker_edges=["east"], colony_center=(6, 6))
        return yard

    def mortar_problems(self, yard):
        return [problem for problem in MapView(yard.doc()).problems() if problem.startswith("mortar")]

    def power_problems(self, yard):
        return gen.power_checks(MapView(yard.doc()))[0]

    def test_a_blocked_edge_is_not_masked_by_the_opposite_one(self):
        yard = self.yard()
        yard.zones([(x, 4) for x in range(10, 20)], ["south", "north"], (15, 6))
        yard.fill((0, 0, 12, 0), "WaterDeep")
        errors = gen.ground_checks(MapView(yard.doc()))
        self.assertEqual([e.split()[0] for e in errors if "edge cells" in e], ["south"])

    def test_a_mortar_in_the_open_with_a_free_crew_cell_is_no_problem(self):
        yard = self.yard()
        yard.mortar(5, 5)
        self.assertEqual(self.mortar_problems(yard), [])

    def test_a_mortar_under_a_roof_cannot_fire(self):
        yard = self.yard()
        yard.mortar(5, 5)
        yard.roof([(6, 6)])
        self.assertEqual(self.mortar_problems(yard), ["mortar at (5, 5) is under a roof and cannot fire"])

    def test_a_mortar_needs_the_cell_south_of_it_for_its_crew(self):
        yard = self.yard()
        yard.mortar(5, 5)
        yard.sandbags([(5, 4)])
        self.assertEqual(self.mortar_problems(yard), ["mortar at (5, 5): its crew cell (5, 4) is blocked or cut off"])

    def test_a_net_cannot_draw_more_than_its_own_generators_make(self):
        yard = self.yard()
        yard.generator(2, 2)
        yard.put("SunLamp", 5, 5)
        for x in (20, 22, 24):                       # a second net with power to spare does not help the first
            yard.generator(x, 2)
        self.assertEqual(self.power_problems(yard), ["power: the net with the generator at (2, 2) draws 2900 W on 1000 W"])
        yard.generator(2, 4)
        yard.generator(2, 6)
        self.assertEqual(self.power_problems(yard), [])


class WaystationTest(unittest.TestCase):
    def test_a_seed_always_gives_the_same_station(self):
        self.assertEqual(waystation.build(7).text(), waystation.build(7).text())

    def test_two_seeds_give_two_stations(self):
        self.assertNotEqual(waystation.build(7).doc()["things"], waystation.build(8).doc()["things"])

    def test_any_seed_gives_a_station_without_a_problem(self):
        for seed in range(60):
            with self.subTest(seed):
                self.assertEqual(gen.findings(waystation.build(seed))[0], [])


class CollectionTest(unittest.TestCase):
    def test_trainer_library_raids_do_not_sample_the_holdout_split(self):
        # The gear_hybrid pretrainer also draws raid_armory_counterkit by name.
        for name in ("raid_enemy_siege_mortars", "raid_armory_suitup", "ce_raid_armory_suitup",
                     "raid_armory_counterkit", "raid_firebase_mortars", "raid_sunwheel_gardens",
                     "ce_raid_sunwheel_gardens"):
            with self.subTest(name):
                spec = json.loads((DATA / "scenarios" / f"{name}.json").read_text())
                layout = Path(spec["map"]["map_file"])
                self.assertEqual(layout.parent.name, "train")
                self.assertTrue((DATA / layout).is_file())

    def test_holdout_scenarios_use_only_the_eval_split(self):
        for name in ("raid_lantern_quay", "ce_raid_lantern_quay",
                     "raid_large_corner_fortress", "ce_raid_large_corner_fortress", "raid_large_corner_keep"):
            with self.subTest(name):
                spec = json.loads((DATA / "scenarios" / f"{name}.json").read_text())
                layout = Path(spec["map"]["map_file"])
                self.assertEqual(layout.parent.name, "eval")
                self.assertTrue((DATA / layout).is_file())

    def test_counterkit_has_a_defender_mortar_and_loose_gear_against_mechanoids(self):
        spec = json.loads((DATA / "scenarios/raid_armory_counterkit.json").read_text())
        doc = json.loads((DATA / spec["map"]["map_file"]).read_text())
        self.assertTrue(any(t["def"] == "Turret_Mortar" and t["faction"] == "defender" for t in doc["things"]))
        supplies = {thing["def"] for thing in doc["things"] if thing["faction"] == "neutral"}
        self.assertLessEqual({"Shell_HighExplosive", "Weapon_GrenadeEMP", "Gun_ChargeRifle"}, supplies)

    def test_gear_scenarios_select_the_armory_for_their_ruleset(self):
        for prefix in ("", "ce_"):
            template = json.loads((DATA / "scenarios" / f"{prefix}raid_armory_suitup.json").read_text())
            for split in ("train", "eval"):
                with self.subTest(prefix=prefix, split=split):
                    scenario, = corpus_scenarios(split, template, [0], DATA, collection="gear")
                    path = scenario["map"]["map_file"]
                    if split == "train":
                        self.assertEqual(path, template["map"]["map_file"])
                    doc = json.loads((DATA / path).read_text())
                    vest, = [thing for thing in doc["things"] if thing["def"] == "Apparel_FlakVest"]
                    self.assertEqual(vest.get("stuff"), "Steel" if prefix else None)

    def test_the_orbital_collection_is_listed_apart_from_the_ground_corpus(self):
        for split in ("train", "eval"):
            ground = map_paths(split, DATA)
            orbital = map_paths(split, DATA, collection="orbital")
            self.assertTrue(orbital)
            self.assertTrue(all(path.parts[:3] == ("maps", "orbital", split) for path in orbital))
            self.assertFalse(set(ground) & set(orbital))
            self.assertTrue(all(len(path.parts) == 3 for path in ground))

    def test_orbital_scenarios_keep_the_boarding_template_and_point_at_the_collection(self):
        template = json.loads((DATA / "scenarios" / "raid_orbital_ebon_hawk.json").read_text(encoding="utf-8"))
        scenarios = list(corpus_scenarios("train", template, range(8), DATA, collection="orbital"))
        paths = map_paths("train", DATA, collection="orbital")
        self.assertEqual(len(scenarios), 8 * len(paths))
        self.assertEqual(len({scenario["name"] for scenario in scenarios}), len(scenarios))
        for scenario in scenarios:
            self.assertTrue(scenario["map"]["map_file"].startswith("maps/orbital/train/"))
            self.assertEqual(scenario["teams"], template["teams"])
            self.assertNotIn("edges", scenario["raid"])

    def test_a_collection_name_cannot_be_a_split_or_a_path(self):
        for name in ("train", "eval", "../train", "Orbital", ""):
            with self.subTest(name), self.assertRaises(CatalogError):
                map_paths("train", DATA, collection=name)
        with self.assertRaises(CatalogError):
            map_paths("train", DATA, collection="orbital", include_beeteedubs=True)

    def test_an_empty_collection_lists_nothing(self):
        with tempfile.TemporaryDirectory() as scratch:
            self.assertEqual(map_paths("train", Path(scratch), collection="orbital"), ())


@unittest.skipUnless(DEFAULT_PACK.exists(), "needs the def pack (scripts/check.sh builds it)")
class AuthoredPackTest(unittest.TestCase):
    def test_each_layout_validates_against_its_rulesets(self):
        from tools.defs.pack_set import load_pack_set
        from tools.maps.catalog import DefCatalog
        from tools.maps.validate import validate_map

        for ruleset, overlays in (("vanilla", []), ("combat_extended", ["mods/combat_extended.json"])):
            catalog = DefCatalog(load_pack_set(DEFAULT_PACK, overlays))
            for split in ("train", "eval"):
                for collection in (None, "orbital", "large", "gear"):
                    template = {"format": "rwsim-scenario-1", "name": "raid", "ruleset": ruleset, "raid": {}}
                    for spec in corpus_scenarios(split, template, [0], DATA, collection=collection):
                        path = spec["map"]["map_file"]
                        with self.subTest(ruleset=ruleset, path=path):
                            validate_map(json.loads((DATA / path).read_text(encoding="utf-8")), catalog)


if __name__ == "__main__":
    unittest.main()
