"""Tests for tools.maps.import_blueprint (docs/scenario.md, Blueprint converter): each input
format on a hand-written fixture in tools/maps/testdata, sub-prefab and rotation
placement, the mapping tables, clutter stripping, the margin, the report and the
validation failures; and the reference game's own PrefabDefs when the reference is
on disk. Expected cells are derived by hand from the C# members the readers port."""

import gzip
import io
import json
import tempfile
import unittest
from pathlib import Path

from tools.maps import import_blueprint, mapping
from tools.maps.catalog import DEFAULT_PACK, REPO_ROOT, DefCatalog, corpus_scenarios, map_paths
from tools.maps.convert import spawning_wipes
from tools.maps.layout import BlueprintError, adjust_for_rotation, occupied_rect
from tools.maps.mapping import Mapper, MappingTable
from tools.maps.validate import validate_map, write_map
from tools.reference import paths

TESTDATA = Path(__file__).resolve().parent / "testdata"
OUTPOST = TESTDATA / "prefab_outpost.xml"
BUNKER = TESTDATA / "kcsg_bunker.xml"
HUT = TESTDATA / "realruins_hut.bp.xml"
ROOM = TESTDATA / "blueprints_room.xml"
SAMPLE = REPO_ROOT / "data" / "maps" / "samples" / "imported_prefab_base.json"
REFERENCE_PREFABS = sorted((paths.DATA_ROOT).glob("*/Defs/PrefabDefs/*.xml"))


def things_at(doc, x, z):
    return [t for t in doc.get("things", []) if t["x"] == x and t["z"] == z]


def thing_at(doc, x, z):
    found = things_at(doc, x, z)
    if len(found) != 1:
        raise AssertionError(f"expected one thing at ({x}, {z}), found {found}")
    return found[0]


def defs_of(doc, name):
    return [t for t in doc.get("things", []) if t["def"] == name]


def cell_map(doc, key):
    return {(e["x"], e["z"]): e["def"] for e in doc.get(key, [])}


@unittest.skipUnless(DEFAULT_PACK.is_file(), "the vanilla pack is missing; scripts/check.sh generates it")
class ConverterCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.catalog = DefCatalog.load()
        cls.mapper = import_blueprint.load_mapper(cls.catalog)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text, binary=False):
        path = self.dir / name
        if binary:
            path.write_bytes(text)
        else:
            path.write_text(text, encoding="utf-8")
        return path

    def convert(self, path, margin=0, mapper=None, **kwargs):
        return import_blueprint.convert_file(path, self.catalog, mapper or self.mapper, margin=margin, **kwargs)

    def mapper_with(self, table):
        return Mapper(self.catalog, [MappingTable(table, "test table", self.catalog),
                                     MappingTable.load(mapping.COMMITTED_TABLE, self.catalog)])

    def prefab(self, body, name="TestPrefab", size="(6,6)", extra=""):
        return self.write("prefab.xml", f"<Defs><PrefabDef><defName>{name}</defName><size>{size}</size>"
                                        f"{body}</PrefabDef>{extra}</Defs>")

    def assertCountsPartitionTheInput(self, report):
        counts = report["counts"]
        self.assertEqual(counts["read"], counts["mapped"] + counts["fallback_mapped"] + counts["skipped"]
                         + counts["stripped"] + counts["wiped"] + counts["blocked"])
        self.assertEqual(counts["kept"], counts["mapped"] + counts["fallback_mapped"])
        self.assertEqual(counts["mapped"], sum(report["mapped"].values()))
        self.assertEqual(counts["stripped"], sum(e["count"] for e in report["stripped"].values()))


class PrefabDefTest(ConverterCase):
    def test_things_terrain_hit_points_and_owners(self):
        doc, report = self.convert(OUTPOST)
        self.assertEqual((doc["width"], doc["height"]), (18, 14))
        self.assertEqual(thing_at(doc, 0, 6), {"def": "Door", "stuff": "Steel", "x": 0, "z": 6,
                                               "faction": "defender"})
        self.assertEqual(len(defs_of(doc, "Wall")), 59)
        # hp 150 of a granite barricade: MaxHitPoints 300 times granite's factor 1.7 is 510.
        self.assertEqual(thing_at(doc, 5, 3), {"def": "Barricade", "stuff": "BlocksGranite", "x": 5, "z": 3,
                                               "faction": "defender", "hp_ratio": round(150 / 510, 6)})
        # hp 50 of a steel mini-turret's 100.
        self.assertEqual(thing_at(doc, 3, 9)["hp_ratio"], 0.5)
        # Power and work tables carry the high_value tag; items and plants belong to nobody.
        self.assertEqual(thing_at(doc, 14, 10)["value_tag"], "high_value")
        self.assertEqual(thing_at(doc, 2, 11), {"def": "Chemfuel", "x": 2, "z": 11, "faction": "neutral"})
        self.assertEqual(thing_at(doc, 9, 2)["faction"], "neutral")
        terrain = cell_map(doc, "terrain")
        self.assertEqual(len(terrain), 16 * 12)
        self.assertEqual({terrain[(1, z)] for z in (5, 6, 7)}, {"Gravel"})
        self.assertEqual(terrain[(2, 6)], "Concrete")
        self.assertNotIn("roofs", doc)
        self.assertEqual(report["chance_kept"], 1)
        self.assertCountsPartitionTheInput(report)

    def test_relative_rotation_turns_rotatable_things_only(self):
        doc, _ = self.convert(OUTPOST)
        # Battery (1 x 2) turned Clockwise faces east and lies along x: (11..12, 11).
        self.assertEqual(thing_at(doc, 11, 11)["rot"], "east")
        # Bed turned Opposite faces south: its 1 x 2 footprint runs from z 10 down to 9.
        bed = thing_at(doc, 7, 10)
        self.assertEqual(bed["rot"], "south")
        self.assertEqual(occupied_rect((7, 10), 2, (1, 2)), (7, 9, 7, 10))
        # The generator cannot rotate and keeps facing north (no "rot").
        self.assertNotIn("rot", thing_at(doc, 14, 10))

    def test_sub_prefabs_take_offsets_and_rotations_as_the_game_does(self):
        doc, _ = self.convert(OUTPOST)
        # RwsimTestSandbagNest (3 x 2) at (8, 4) turned Clockwise: its OccupiedRect at East is
        # (8..9, 3..5), whose root for East is the top-left corner (8, 5); a local (x, z) lands at
        # (8, 5) + (z, -x), so the row (0..2, 0) runs (8, 5), (8, 4), (8, 3) and (0, 1) is (9, 5).
        nest = {(t["x"], t["z"]) for t in defs_of(doc, "Sandbags")} - {(3, 3), (3, 4), (3, 5)}
        self.assertEqual(nest, {(8, 5), (8, 4), (8, 3), (9, 5)})
        # RwsimTestPowerBlock (3 x 2) at (12, 6) turned Opposite: OccupiedRect at South moves the
        # even side down, (11..13, 5..6), and the root is the top-right corner (13, 6). Its battery
        # at local (2, 0) lands at (13 - 2, 6) facing south. Its generator at local (0, 0) cannot
        # rotate, so AdjustForRotation from North to South moves it by (-1, -1) to (12, 5), and it
        # covers the cells (12..13, 5..6) the unrotated (0..1, 0..1) mirror onto.
        self.assertEqual(adjust_for_rotation((0, 0), (2, 2), 0, 2), ((-1, -1), (2, 2)))
        generator = thing_at(doc, 12, 5)
        self.assertEqual(generator["def"], "ChemfuelPoweredGenerator")
        self.assertNotIn("rot", generator)
        self.assertEqual(occupied_rect((12, 5), 0, (2, 2)), (12, 5, 13, 6))
        battery = thing_at(doc, 11, 6)
        self.assertEqual((battery["def"], battery["rot"]), ("Battery", "south"))
        self.assertEqual(occupied_rect((11, 6), 2, (1, 2)), (11, 5, 11, 6))

    def test_spawn_wipes_and_blocks_as_the_prefab_spawner(self):
        _, report = self.convert(OUTPOST)
        # The barricade at (5, 3) wipes the sandbag before it (an edifice over an edifice); the
        # east door and the conduits on the south wall find an impassable wall at their cell.
        self.assertEqual(report["wiped"], {"Sandbags": 1})
        self.assertEqual(report["blocked"], {"Door": 1, "PowerConduit": 2})
        self.assertEqual(report["mapped"]["PowerConduit"], 9)
        self.assertEqual(report["stripped"]["Filth_Dirt"]["count"], 2)
        self.assertEqual(report["stripped"]["Steel"]["count"], 1)
        self.assertEqual(report["stripped"]["Plant_Grass"]["count"], 1)

    def test_a_wall_can_cover_a_conduit_and_a_transmitter_replaces_it(self):
        path = self.prefab(
            "<things><PowerConduit><position>(0,0,0)</position></PowerConduit>"
            "<Wall><position>(0,0,0)</position></Wall>"
            "<HiddenConduit><position>(3,0,0)</position></HiddenConduit>"
            "<WoodFiredGenerator><position>(3,0,0)</position></WoodFiredGenerator></things>")
        doc, report = self.convert(path)
        self.assertEqual({t["def"] for t in things_at(doc, 0, 0)}, {"PowerConduit", "Wall"})
        self.assertEqual({t["def"] for t in things_at(doc, 3, 0)}, {"WoodFiredGenerator"})
        self.assertEqual(report["wiped"], {"HiddenConduit": 1})
        with self.assertRaisesRegex(BlueprintError, "overlaps"):
            validate_map(dict(doc, things=doc["things"] + [things_at(doc, 0, 0)[0]]), self.catalog)

    def test_li_form_default_position_and_default_stuff(self):
        path = self.prefab("<things><li>Sandbags</li><Wall><position>(2,0,1)</position></Wall></things>")
        doc, report = self.convert(path)
        # <li>Sandbags</li> has no position, so it stands at (0, 0); neither gives a stuff, so
        # GenStuff.DefaultStuffFor picks the first of WoodLog, Steel, Plasteel, BlocksGranite, Cloth
        # that can make each: Cloth for sandbags (Fabric), WoodLog for a wall.
        self.assertEqual(thing_at(doc, 0, 0)["stuff"], "Cloth")
        self.assertEqual(thing_at(doc, 2, 1)["stuff"], "WoodLog")
        self.assertEqual(report["stuff_defaulted"]["Sandbags <- none"]["stuff"], "Cloth")

    def test_the_layout_is_the_prefab_no_other_uses(self):
        path = self.prefab("<things><Wall><stuff>Steel</stuff></Wall></things><prefabs><Inner>(3,0,3)</Inner>"
                           "</prefabs>", extra="<PrefabDef><defName>Inner</defName><size>(1,1)</size><things>"
                           "<Sandbags><stuff>Cloth</stuff></Sandbags></things></PrefabDef>")
        doc, _ = self.convert(path)
        self.assertEqual(thing_at(doc, 3, 3)["def"], "Sandbags")
        two = self.write("two.xml", "<Defs><PrefabDef><defName>A</defName><size>(1,1)</size></PrefabDef>"
                                    "<PrefabDef><defName>B</defName><size>(1,1)</size></PrefabDef></Defs>")
        with self.assertRaisesRegex(BlueprintError, "choose one with --def"):
            self.convert(two)
        self.assertEqual(self.convert(two, def_name="B")[0]["name"], "B")

    def test_fields_the_game_does_not_have_are_noted_once(self):
        path = self.prefab("<prefabs><Inner><positions><li>(0,0,0)</li><li>(2,0,2)</li></positions></Inner>"
                           "</prefabs>", extra="<PrefabDef><defName>Inner</defName><size>(1,1)</size><things>"
                           "<Wall><stuff>Steel</stuff><paint>Red</paint></Wall></things></PrefabDef>")
        doc, report = self.convert(path)
        self.assertEqual([(t["x"], t["z"]) for t in doc["things"]], [(0, 0), (2, 2)])
        self.assertEqual(report["notes"], [{"where": "PrefabDef Inner things[0]",
                                            "note": "field <paint> is not a field of the game's class; ignored"}])

    def test_sub_prefab_lookup_and_cycles(self):
        missing = self.prefab("<prefabs><Elsewhere>(1,0,1)</Elsewhere></prefabs>")
        with self.assertRaisesRegex(BlueprintError, "add its file with --library"):
            self.convert(missing)
        library = self.write("library.xml", "<Defs><PrefabDef><defName>Elsewhere</defName><size>(1,1)</size>"
                                            "<things><Sandbags><stuff>Cloth</stuff></Sandbags></things></PrefabDef>"
                                            "</Defs>")
        doc, _ = self.convert(missing, libraries=[library])
        self.assertEqual(thing_at(doc, 1, 1)["def"], "Sandbags")
        cycle = self.prefab("<prefabs><Loop>(0,0,0)</Loop></prefabs>",
                            extra="<PrefabDef><defName>Loop</defName><size>(1,1)</size><prefabs><TestPrefab>"
                                  "(0,0,0)</TestPrefab></prefabs></PrefabDef>")
        with self.assertRaisesRegex(BlueprintError, "cycle"):
            self.convert(cycle, def_name="TestPrefab")


class KcsgTest(ConverterCase):
    def test_grids_rows_layers_and_generated_symbols(self):
        doc, report = self.convert(BUNKER)
        self.assertEqual((doc["width"], doc["height"]), (8, 6))
        # The first row is the south row: the door on the third row is at z 2.
        self.assertEqual(thing_at(doc, 0, 2), {"def": "Door", "stuff": "Steel", "x": 0, "z": 2, "faction": "defender"})
        # Two rows of 8, the side walls of three rows, and the embrasure mapped to a wall.
        self.assertEqual(len(defs_of(doc, "Wall")), 8 + 8 + 6 + 1)
        self.assertEqual(thing_at(doc, 3, 0)["stuff"], "BlocksGranite")
        # Turret_MiniTurret_Steel is VEF's Thing_Stuff name; KCSG refuels a building to full.
        self.assertEqual(thing_at(doc, 4, 1), {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 4, "z": 1,
                                               "faction": "defender", "fuel_ratio": 1.0})
        # Battery_East is the Battery symbol at rotation East.
        self.assertEqual(thing_at(doc, 5, 2)["rot"], "east")
        # A SymbolDef's fuelPercent and spawnPartOfFaction.
        self.assertEqual(thing_at(doc, 1, 1)["fuel_ratio"], 0.25)
        self.assertEqual(thing_at(doc, 3, 4)["faction"], "neutral")
        self.assertEqual(thing_at(doc, 6, 4)["stuff"], "Cloth")
        roofs = cell_map(doc, "roofs")
        self.assertEqual(len(roofs), 24)
        self.assertEqual(roofs[(6, 4)], "RoofRockThick")
        self.assertEqual(roofs[(1, 1)], "RoofConstructed")
        terrain = cell_map(doc, "terrain")
        self.assertEqual(len(terrain), 23)
        self.assertNotIn((2, 3), terrain)
        self.assertEqual(report["terrain"]["skipped"]["ModFloor"]["count"], 1)
        self.assertEqual(report["stripped"]["Filth_Dirt"]["count"], 1)
        self.assertIn("Mercenary_Gunner", report["notes"][0]["where"])
        self.assertCountsPartitionTheInput(report)

    def test_a_modded_symbol_keeps_its_stuff_through_a_pattern(self):
        doc, report = self.convert(BUNKER)
        self.assertEqual(thing_at(doc, 7, 2), {"def": "Wall", "stuff": "Steel", "x": 7, "z": 2,
                                               "faction": "defender"})
        self.assertEqual(report["fallback_mapped"]["ModEmbrasure -> Wall"]["count"], 1)

    def test_rotation_suffixes_and_library_symbols(self):
        layout = self.write("layout.xml", "<Defs><KCSG.StructureLayoutDef><defName>L</defName><layouts><li>"
                                          "<li>Cell_West,Wall_BlocksGranite_North,Turret_MiniTurret_South</li>"
                                          "</li></layouts></KCSG.StructureLayoutDef></Defs>")
        library = self.write("symbols.xml", "<Defs><KCSG.SymbolDef><defName>Cell</defName><thing>DiningChair</thing>"
                                            "<stuff>WoodLog</stuff></KCSG.SymbolDef></Defs>")
        doc, _ = self.convert(layout, libraries=[library])
        self.assertEqual(thing_at(doc, 0, 0), {"def": "DiningChair", "stuff": "WoodLog", "x": 0, "z": 0, "rot": "west",
                                               "faction": "defender"})
        self.assertEqual(thing_at(doc, 1, 0)["stuff"], "BlocksGranite")
        # The mini-turret cannot rotate and is square, so it faces its defaultPlacingRot.
        self.assertNotIn("rot", thing_at(doc, 2, 0))
        with self.assertRaisesRegex(BlueprintError, "Cell_West"):
            self.convert(layout)


class RealRuinsTest(ConverterCase):
    def test_plain_and_gzip_snapshots_convert_alike(self):
        plain, report = self.convert(HUT)
        packed, _ = self.convert(self.write("hut.bp", gzip.compress(HUT.read_bytes(), mtime=0), binary=True))
        self.assertEqual(plain["things"], packed["things"])
        self.assertEqual(plain["terrain"], packed["terrain"])
        self.assertEqual(plain["roofs"], packed["roofs"])
        self.assertCountsPartitionTheInput(report)

    def test_cells_roofs_and_the_mods_own_replacements(self):
        doc, report = self.convert(HUT)
        self.assertEqual((doc["width"], doc["height"]), (6, 5))
        self.assertEqual(thing_at(doc, 2, 0), {"def": "Door", "stuff": "WoodLog", "x": 2, "z": 0,
                                               "faction": "defender"})
        # A missing def that acts as a wall becomes a Wall of its stuff, one marked isDoor a Door;
        # CollapsedRocks becomes a granite wall (BlueprintLoader).
        self.assertEqual(thing_at(doc, 3, 0)["stuff"], "Plasteel")
        self.assertEqual(thing_at(doc, 0, 1)["def"], "Door")
        self.assertEqual(thing_at(doc, 4, 0)["stuff"], "BlocksGranite")
        self.assertEqual(report["fallback_mapped"]["ModPlasteelBlock -> Wall"]["rule"],
                         "fallback_mapping.json: roles.wall")
        # The shelf (2 x 1) turned east covers (1, 1..2); its steel is a content, not a thing.
        self.assertEqual(thing_at(doc, 1, 2)["rot"], "east")
        self.assertEqual(thing_at(doc, 4, 3)["rot"], "south")
        self.assertEqual(cell_map(doc, "roofs"), {(1, 2): "RoofConstructed", (3, 1): "RoofConstructed",
                                                  (1, 3): "RoofConstructed"})
        self.assertEqual(cell_map(doc, "terrain")[(0, 0)], "WoodPlankFloor")
        notes = [n["note"] for n in report["notes"]]
        self.assertTrue(any("corpse" in n for n in notes))
        self.assertTrue(any("contents" in n for n in notes))


class BlueprintsModTest(ConverterCase):
    def test_positions_are_offsets_from_the_centre(self):
        doc, report = self.convert(ROOM)
        # Size (5, 4): the centre is bottomLeft + (2, 1).
        self.assertEqual((doc["width"], doc["height"]), (5, 4))
        self.assertEqual([t["x"] for t in defs_of(doc, "Wall")[:2]], [0, 1])
        self.assertEqual(thing_at(doc, 2, 0)["def"], "Door")
        self.assertEqual(report["stuff_defaulted"]["Door <- none"]["stuff"], "WoodLog")
        # A left-out Position is the centre itself.
        self.assertEqual(thing_at(doc, 2, 1)["def"], "Turret_MiniTurret")
        self.assertEqual(thing_at(doc, 1, 2)["rot"], "east")
        self.assertEqual(thing_at(doc, 3, 2)["rot"], "south")
        self.assertEqual(cell_map(doc, "terrain"), {(1, 1): "MetalTile", (2, 1): "MetalTile"})
        self.assertCountsPartitionTheInput(report)


class MappingTest(ConverterCase):
    def test_role_from_properties(self):
        kept = ("Wall", "Door", "Sandbags", "Barricade", "Turret_MiniTurret", "Battery", "ChemfuelPoweredGenerator",
                "Bed", "SculptureSmall", "Plant_TreeOak", "Plant_Bush", "Chemfuel", "Granite", "TrapSpike",
                "AncientRazorWire", "PowerConduit", "HiddenConduit")
        stripped = ("Filth_Dirt", "Plant_Grass", "Steel", "CraftingSpot", "WallLamp",
                    "Gun_AssaultRifle", "Weapon_GrenadeFrag")
        for name in kept:
            self.assertIsNotNone(mapping.combat_role(self.catalog.thing(name)), name)
        for name in stripped:
            self.assertIsNone(mapping.combat_role(self.catalog.thing(name)), name)
        self.assertEqual(mapping.value_tag(self.catalog.thing("TableMachining")), "high_value")
        self.assertIsNone(mapping.value_tag(self.catalog.thing("Wall")))

    def test_committed_patterns_map_modded_structures(self):
        body = ("<things><VFES_ReinforcedWall><stuff>Plasteel</stuff><position>(0,0,0)</position>"
                "</VFES_ReinforcedWall><ModAutodoor><position>(1,0,0)</position></ModAutodoor>"
                "<ModHeavyTurret><position>(2,0,0)</position></ModHeavyTurret>"
                "<ModSandbagLine><position>(3,0,0)</position></ModSandbagLine>"
                "<Wall><stuff>BlocksBasalt</stuff><position>(4,0,0)</position></Wall>"
                "<AncientBlastDoor><position>(5,0,0)</position></AncientBlastDoor>"
                "<AncientSealedCrate><position>(0,0,2)</position></AncientSealedCrate></things>")
        doc, report = self.convert(self.prefab(body))
        self.assertEqual(thing_at(doc, 0, 0)["def"], "Wall")
        self.assertEqual(thing_at(doc, 0, 0)["stuff"], "Plasteel")
        self.assertEqual(thing_at(doc, 1, 0)["def"], "Door")
        self.assertEqual(thing_at(doc, 2, 0), {"def": "Turret_MiniTurret", "stuff": "Steel", "x": 2, "z": 0,
                                               "faction": "defender"})
        self.assertEqual(thing_at(doc, 3, 0)["def"], "Sandbags")
        # A modded stone block builds as granite blocks.
        self.assertEqual(thing_at(doc, 4, 0)["stuff"], "BlocksGranite")
        # Vanilla defs the sim cannot spawn: the hackable door becomes a steel door, the
        # glowing crate is skipped with its reason.
        self.assertEqual(thing_at(doc, 5, 0)["stuff"], "Steel")
        self.assertEqual(things_at(doc, 0, 2), [])
        self.assertIn("IThingGlower", report["skipped"]["AncientSealedCrate"]["reason"])
        self.assertEqual(report["counts"]["fallback_mapped"], 5)

    def test_a_user_table_comes_first(self):
        mapper = self.mapper_with({
            "format": "rwsim-blueprint-mapping-1",
            "things": {"Sandbags": {"skip": "the user drops sandbags"},
                       "ModWall": {"def": "Wall", "stuff": "Plasteel"}},
            "thing_patterns": [{"match": "mod*", "def": "Barricade"}],
            "stuff": {"ModSteel": "Steel"},
            "terrain": {"ModFloor": "MetalTile"}})
        body = ("<things><Sandbags><stuff>Cloth</stuff></Sandbags><ModWall><stuff>Steel</stuff>"
                "<position>(1,0,0)</position></ModWall><ModCrate><stuff>ModSteel</stuff><position>(2,0,0)</position>"
                "</ModCrate></things><terrain><ModFloor><rects><li>(0,1,1,1)</li></rects></ModFloor></terrain>")
        doc, report = self.convert(self.prefab(body), mapper=mapper)
        self.assertEqual(things_at(doc, 0, 0), [])
        self.assertEqual(report["skipped"]["Sandbags"]["reason"], "the user drops sandbags")
        # The table's stuff wins over the input's.
        self.assertEqual(thing_at(doc, 1, 0)["stuff"], "Plasteel")
        self.assertEqual(thing_at(doc, 2, 0), {"def": "Barricade", "stuff": "Steel", "x": 2, "z": 0,
                                               "faction": "defender"})
        self.assertEqual(cell_map(doc, "terrain"), {(0, 1): "MetalTile", (1, 1): "MetalTile"})

    def test_stuff_rules(self):
        body = ("<things><Wall><stuff>Cloth</stuff></Wall><ChemfuelPoweredGenerator><stuff>Steel</stuff>"
                "<position>(2,0,2)</position></ChemfuelPoweredGenerator></things>")
        doc, report = self.convert(self.prefab(body))
        # Cloth cannot make a wall: the default rule gives WoodLog. A generator takes no stuff.
        self.assertEqual(thing_at(doc, 0, 0)["stuff"], "WoodLog")
        self.assertEqual(report["stuff_defaulted"]["Wall <- Cloth"]["reason"], "Cloth cannot make Wall")
        self.assertNotIn("stuff", thing_at(doc, 2, 2))
        self.assertEqual(report["stuff_dropped"], {"ChemfuelPoweredGenerator": 1})

    def test_bad_tables_fail(self):
        base = {"format": "rwsim-blueprint-mapping-1"}
        for table, message in (
                ({"format": "other"}, "rwsim-blueprint-mapping-1"),
                (dict(base, things={"X": {"def": "NoSuchDef"}}), "not a ThingDef"),
                (dict(base, things={"X": {"def": "Wall", "stuff": "Cloth"}}), "can make Wall"),
                (dict(base, things={"X": {"def": "Wall", "skip": "both"}}), "exactly one"),
                (dict(base, things={"X": {"def": "Human"}}), "not a building"),
                (dict(base, terrain={"X": "ShallowFloodwater"}), "temporary"),
                (dict(base, colours={}), "unknown member")):
            with self.assertRaisesRegex(BlueprintError, message):
                MappingTable(table, "t", self.catalog)

    def test_the_game_wipe_rule(self):
        wall, door, tree, sandbags, chemfuel = (self.catalog.thing(n) for n in
                                                ("Wall", "Door", "Plant_TreeOak", "Sandbags", "Chemfuel"))
        self.assertTrue(spawning_wipes(door, wall))
        self.assertTrue(spawning_wipes(sandbags, tree))
        self.assertFalse(spawning_wipes(tree, sandbags))
        self.assertTrue(spawning_wipes(wall, chemfuel))
        self.assertFalse(spawning_wipes(chemfuel, chemfuel))


class MarginAndReportTest(ConverterCase):
    def test_margin_pads_every_side(self):
        bare, _ = self.convert(OUTPOST, margin=0)
        padded, report = self.convert(OUTPOST, margin=5)
        self.assertEqual((padded["width"], padded["height"]), (bare["width"] + 10, bare["height"] + 10))
        for before, after in zip(bare["things"], padded["things"]):
            self.assertEqual((after["x"], after["z"]), (before["x"] + 5, before["z"] + 5))
        self.assertEqual(cell_map(padded, "terrain")[(6, 6)], "Concrete")
        self.assertEqual(report["map"]["margin"], 5)
        with self.assertRaisesRegex(BlueprintError, "negative"):
            self.convert(OUTPOST, margin=-1)

    def test_things_outside_the_declared_size_widen_the_map(self):
        path = self.prefab("<things><Wall><stuff>Steel</stuff><position>(-3,0,9)</position></Wall></things>")
        doc, _ = self.convert(path, margin=1)
        # The declared (0..5, 0..5) and the wall at (-3, 9) span x -3..5 and z 0..9.
        self.assertEqual((doc["width"], doc["height"]), (9 + 2, 10 + 2))
        self.assertEqual(thing_at(doc, 1, 10)["def"], "Wall")

    def test_report_names_the_input_and_the_map(self):
        doc, report = self.convert(BUNKER, margin=3, name="bunker")
        self.assertEqual(report["format"], "rwsim-blueprint-report-1")
        self.assertEqual(report["input"], "tools/maps/testdata/kcsg_bunker.xml")
        self.assertEqual(report["input_format"], "kcsg-structure-layout")
        self.assertEqual(report["map"], {"name": "bunker", "width": 14, "height": 12, "margin": 3, "things": 29,
                                         "terrain_cells": 23, "roof_cells": 24, "foundation_cells": 0})
        self.assertEqual(doc["source"], "kcsg-structure-layout tools/maps/testdata/kcsg_bunker.xml RwsimTestBunker")


class FailureTest(ConverterCase):
    def test_unknown_defs_are_listed_together(self):
        path = self.prefab("<things><ModChair /><ModStatue><position>(1,0,1)</position></ModStatue>"
                           "<ModChair><position>(2,0,2)</position></ModChair></things>")
        with self.assertRaises(BlueprintError) as raised:
            self.convert(path)
        message = str(raised.exception)
        self.assertIn("unknown defs with no mapping", message)
        self.assertIn("ModChair (2:", message)
        self.assertIn("ModStatue (1:", message)

    def test_kept_things_sharing_a_cell_fail(self):
        # Two chemfuel stacks share a cell in the game; rwsim-map-1 holds one thing per cell.
        path = self.prefab("<things><Chemfuel><positions><li>(1,0,1)</li><li>(1,0,1)</li></positions></Chemfuel>"
                           "</things>")
        with self.assertRaisesRegex(BlueprintError, "share cells"):
            self.convert(path)

    def test_an_unreadable_input_fails(self):
        with self.assertRaisesRegex(BlueprintError, "not a PrefabDef"):
            self.convert(self.write("other.xml", "<Defs><ThingDef><defName>X</defName></ThingDef></Defs>"))
        with self.assertRaisesRegex(BlueprintError, "gzip"):
            self.convert(self.write("broken.bp", b"\x1f\x8b broken", binary=True))


class StructureFrameworkTest(ConverterCase):
    def test_imports_offset_things_and_leaves_spawned_pawns_to_the_scenario(self):
        source = self.write("structure.xml", """<Defs><StructureFramework.StructureDef>
          <defName>TestOutpost</defName><schemaVersion>1</schemaVersion>
          <things>
            <li><thingDef>Wall</thingDef><stuffDef>Steel</stuffDef><position>(-2,0,-1)</position></li>
            <li><thingDef>Door</thingDef><stuffDef>Steel</stuffDef><position>(-1,0,0)</position></li>
            <li><thingDef>Turret_AutoMiniTurret</thingDef><position>(0,0,1)</position></li>
          </things>
          <pawns><li><pawnKind>Mech_Militor</pawnKind><position>(-2,0,0)</position></li></pawns>
        </StructureFramework.StructureDef></Defs>""")
        doc, report = self.convert(source, margin=6)
        self.assertEqual(report["input_format"], "structure-framework-v1")
        self.assertEqual(thing_at(doc, 6, 6)["def"], "Wall")
        self.assertEqual(thing_at(doc, 7, 7)["def"], "Door")
        self.assertEqual(thing_at(doc, 8, 8)["def"], "Turret_MiniTurret")
        self.assertEqual(len(doc["things"]), 3)
        self.assertIn("pawns", report["notes"][0]["note"])


class BtdGravshipTest(ConverterCase):
    def test_foundation_floor_conduit_and_fuel(self):
        ship = self.write("ship.btd", """BTD_GRAVSHIP_V1
label:Ship
TILES_START
0,0,0|f:Substructure|t:RB_MetalGrateTile|b:GravshipHull,Steel;HiddenConduit,Steel|r:RoofConstructed
3,0,0|f:Substructure|t:MetalTile|b:ChemfuelPoweredGenerator,none,1
TILES_END
""")
        doc, report = self.convert(ship)
        self.assertEqual(cell_map(doc, "foundations"), {(0, 0): "Substructure", (3, 0): "Substructure"})
        self.assertEqual(cell_map(doc, "terrain"), {(0, 0): "MetalTile", (3, 0): "MetalTile"})
        self.assertEqual(cell_map(doc, "roofs"), {(0, 0): "RoofConstructed"})
        self.assertEqual([thing["def"] for thing in things_at(doc, 0, 0)], ["HiddenConduit", "GravshipHull"])
        self.assertEqual(defs_of(doc, "ChemfuelPoweredGenerator")[0]["fuel_ratio"], 1.0)
        self.assertEqual(report["map"]["foundation_cells"], 2)


class PlanningExtendedTest(ConverterCase):
    def test_colored_plan_marks_preserve_geometry_and_skip_untyped_objects(self):
        source = self.write("keep.pln", """<savedPlanInfo><planInfo><Name>Keep</Name><PlanLayout><cells>
          <li><position>(-2,6)</position><designation>PlanWallColored</designation></li>
          <li><position>(-1,6)</position><designation>PlanDoors</designation></li>
          <li><position>(-1,7)</position><designation>PlanFloorsColored</designation></li>
          <li><position>(-2,7)</position><designation>PlanObjects</designation></li>
        </cells></PlanLayout></planInfo></savedPlanInfo>""")
        doc, report = self.convert(source)
        self.assertEqual(report["input_format"], "planning-extended")
        self.assertEqual(thing_at(doc, 0, 0)["def"], "Wall")
        self.assertEqual(thing_at(doc, 1, 0)["def"], "Door")
        self.assertEqual(cell_map(doc, "terrain"), {(1, 1): "FlagstoneGranite"})
        self.assertIn("PlanObjects", report["notes"][0]["note"])

    def test_enclosed_room_uses_color_furnishing_and_optional_origin(self):
        wall = {(x, z) for x in range(4) for z in range(4) if x in (0, 3) or z in (0, 3)}
        marks = ''.join(
            f'<li>{f"<position>({x},{z})</position>" if (x, z) != (0, 0) else ""}'
            f'<designation>{"PlanDoors" if (x,z) == (1,0) else "PlanWall"}</designation></li>'
            for x, z in sorted(wall))
        marks += """<li><position>(1,1)</position><designation>PlanFloorsColored</designation>
                        <color>Structure_Black</color></li>
                    <li><position>(2,2)</position><designation>PlanObjects</designation></li>
                    <li><position>(1,0)</position><designation>PlanObjects</designation></li>"""
        source = self.write("room.pln", f"<savedPlanInfo><planInfo><PlanLayout><cells>{marks}</cells>"
                                       "</PlanLayout></planInfo></savedPlanInfo>")
        doc, _ = self.convert(source)
        self.assertEqual(thing_at(doc, 0, 0)["def"], "Wall")
        self.assertEqual(thing_at(doc, 1, 0)["def"], "Door")
        self.assertEqual(thing_at(doc, 2, 2)["def"], "Stool")
        self.assertEqual(cell_map(doc, "terrain")[(1, 1)], "TileGranite")
        self.assertEqual(cell_map(doc, "terrain")[(2, 1)], "WoodPlankFloor")
        self.assertEqual(cell_map(doc, "roofs")[(1, 0)], "RoofConstructed")
        ship, _ = self.convert(source, gravship=True)
        self.assertEqual(cell_map(ship, "foundations")[(2, 1)], "Substructure")
        self.assertEqual(cell_map(ship, "terrain")[(2, 1)], "MetalTile")


class CorpusTest(ConverterCase):
    def test_split_maps_are_valid_and_each_raid_uses_only_its_split(self):
        data = REPO_ROOT / "data"
        template = json.loads((data / "scenarios" / "raid_6_vs_4_colonists.json").read_text(encoding="utf-8"))
        names = set()
        for split in ("train", "eval"):
            paths = map_paths(split, data)
            self.assertTrue(paths)
            scenarios = list(corpus_scenarios(split, template, range(8), data))
            expected = {(path.as_posix(), transform) for path in paths for transform in range(8)}
            self.assertEqual({(s["map"]["map_file"], s["map"]["dihedral_transform"]) for s in scenarios}, expected)
            self.assertTrue(all("edges" not in s["raid"] for s in scenarios))
            for path in paths:
                doc = json.loads((data / path).read_text(encoding="utf-8"))
                validate_map(doc, self.catalog)
                self.assertNotIn(doc["name"], names)
                names.add(doc["name"])


class ValidationTest(ConverterCase):
    def doc(self, *things, **members):
        doc = {"format": "rwsim-map-1", "name": "t", "source": "test", "width": 6, "height": 6}
        doc.update(members)
        if things:
            doc["things"] = list(things)
        return doc

    def assertInvalid(self, doc, message):
        with self.assertRaisesRegex(BlueprintError, message):
            validate_map(doc, self.catalog)

    def test_a_valid_document_passes(self):
        validate_map(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "defender"},
                              {"def": "Battery", "x": 2, "z": 2, "rot": "east", "faction": "defender"},
                              zones={"attacker_edges": ["west"], "colony_center": {"x": 3, "z": 3}}), self.catalog)

    def test_names_stuff_and_members(self):
        self.assertInvalid(self.doc({"def": "NoSuchWall", "x": 0, "z": 0, "faction": "neutral"}), "unknown ThingDef")
        self.assertInvalid(self.doc({"def": "Wall", "x": 0, "z": 0, "faction": "neutral"}), "needs one")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Cloth", "x": 0, "z": 0, "faction": "neutral"}),
                           "cannot make")
        self.assertInvalid(self.doc({"def": "Battery", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral"}),
                           "not made from stuff")
        self.assertInvalid(self.doc({"def": "Human", "x": 0, "z": 0, "faction": "neutral"}), "buildings, plants")
        self.assertInvalid(self.doc({"def": "Battery", "x": 0, "z": 0, "faction": "pirates"}), "faction")
        self.assertInvalid(self.doc({"def": "Battery", "x": 0, "z": 0, "faction": "neutral", "stack": 3}),
                           "unknown member")
        self.assertInvalid(self.doc(weather="rain"), "unknown member")
        self.assertInvalid(self.doc(format="rwsim-map-2"), "format")
        self.assertInvalid(self.doc(terrain=[{"x": 0, "z": 0, "def": "ShallowFloodwater"}]), "temporary")
        self.assertInvalid(self.doc(foundations=[{"x": 0, "z": 0, "def": "MetalTile"}]), "foundation")
        self.assertInvalid(self.doc(roofs=[{"x": 0, "z": 0, "def": "Thatch"}]), "unknown RoofDef")

    def test_footprints_facings_and_state(self):
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral"},
                                    {"def": "Sandbags", "stuff": "Cloth", "x": 0, "z": 0, "faction": "neutral"}),
                           "overlaps")
        self.assertInvalid(self.doc({"def": "ChemfuelPoweredGenerator", "x": 5, "z": 0, "faction": "neutral"}),
                           "leaves the map")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "rot": "east",
                                     "faction": "neutral"}), "must face north")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "power_on": True}), "power_on")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "hp_ratio": 1.5}), "hp_ratio")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "fuel_ratio": 0.5}), "fuel_ratio")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "open": True}), "open needs a door")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "hold_open": True}), "hold_open")
        self.assertInvalid(self.doc({"def": "Wall", "stuff": "Steel", "x": 0, "z": 0, "faction": "neutral",
                                     "value_tag": "High"}), "value tag")
        self.assertInvalid(self.doc(zones={"attacker_edges": ["west", "west"]}), "twice")
        self.assertInvalid(self.doc(zones={"colony_center": {"x": 9, "z": 1}}), "colony_center")

    def test_a_combat_extended_turret_takes_an_ammo_ratio(self):
        # The vanilla mini-turret's gun has no CompAmmoUser (its barrel is a CompRefuelable).
        self.assertInvalid(self.doc({"def": "Turret_MiniTurret", "stuff": "Steel", "x": 1, "z": 1,
                                     "faction": "defender", "ammo_ratio": 1.0}), "ammo_ratio")
        # A turret whose gun has Combat Extended's CompProperties_AmmoUser takes a share in [0, 1].
        ce = DefCatalog({"format": "rwsim-defs-1", "defs": {"TerrainDef": [{"defName": "Soil"}], "ThingDef": [
            {"defName": "Steel", "category": "Item", "stuffProps": {"categories": ["Metallic"]}},
            {"defName": "Turret_Ce", "category": "Building", "stuffCategories": ["Metallic"],
             "building": {"turretGunDef": "Gun_Ce"}},
            {"defName": "Gun_Ce", "category": "Item",
             "comps": [{"@Class": "CombatExtended.CompProperties_AmmoUser", "magazineSize": "100"}]}]}})
        turret = {"def": "Turret_Ce", "stuff": "Steel", "x": 1, "z": 1, "faction": "defender", "ammo_ratio": 0.5}
        validate_map(self.doc(turret), ce)
        with self.assertRaisesRegex(BlueprintError, "ammo_ratio"):
            validate_map(self.doc(dict(turret, ammo_ratio=1.5)), ce)
        # Combat Extended's chunks carry an empty <stuffProps />: a stuff with no categories.
        chunk = DefCatalog({"format": "rwsim-defs-1", "defs": {"ThingDef": [
            {"defName": "ChunkCe", "category": "Item", "stuffProps": ""}]}}).thing("ChunkCe")
        self.assertTrue(chunk.is_stuff)
        self.assertEqual(chunk.stuff_props_categories, ())


class OutputTest(ConverterCase):
    def test_the_committed_sample_is_the_conversion_of_its_fixture(self):
        doc, _ = self.convert(OUTPOST, margin=12, name="imported_prefab_base")
        self.assertEqual(write_map(doc), SAMPLE.read_text(encoding="utf-8"))

    def test_conversion_is_deterministic(self):
        for path in (OUTPOST, BUNKER, HUT, ROOM):
            self.assertEqual(write_map(self.convert(path, margin=2)[0]), write_map(self.convert(path, margin=2)[0]))

    def test_main_writes_the_map_and_the_report(self):
        out, report_path = self.dir / "map.json", self.dir / "report.json"
        stdout, stderr = io.StringIO(), io.StringIO()
        code = import_blueprint.main([str(BUNKER), "-o", str(out), "--report", str(report_path), "--margin", "4",
                                      "--faction", "attacker", "--name", "bunker"], stdout, stderr)
        self.assertEqual(code, 0, stderr.getvalue())
        doc = json.loads(out.read_text(encoding="utf-8"))
        validate_map(doc, self.catalog)
        self.assertEqual(doc["name"], "bunker")
        self.assertEqual(thing_at(doc, 4, 6)["faction"], "attacker")
        report = json.loads(report_path.read_text(encoding="utf-8"))
        self.assertEqual(report["counts"]["kept"], len(doc["things"]))
        self.assertIn("29 things", stdout.getvalue())

    def test_main_reports_errors(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        bad = self.prefab("<things><ModChair /></things>")
        code = import_blueprint.main([str(bad), "-o", str(self.dir / "x.json")], stdout, stderr)
        self.assertEqual(code, 1)
        self.assertIn("import_blueprint: error: unknown defs", stderr.getvalue())
        self.assertFalse((self.dir / "x.json").exists())


@unittest.skipUnless(REFERENCE_PREFABS, "the reference game data is not on disk")
class ReferencePrefabTest(ConverterCase):
    def test_every_vanilla_prefab_converts_to_a_valid_map(self):
        from tools.maps import prefab
        prefabs = prefab.read_prefabs([str(p) for p in REFERENCE_PREFABS])
        self.assertGreater(len(prefabs), 100)
        for name, entry in prefabs.items():
            with self.subTest(prefab=name):
                _, report = self.convert(Path(entry.path), def_name=name, libraries=REFERENCE_PREFABS)
                self.assertCountsPartitionTheInput(report)

    def test_the_survey_scanner_site(self):
        path = paths.DATA_ROOT / "Odyssey" / "Defs" / "PrefabDefs" / "SitePrefabs.xml"
        doc, report = self.convert(path, def_name="SurveyScanner")
        # Steel barricades: MaxHitPoints 300 times steel's 1.0, so hp 230 is 230 / 300.
        self.assertEqual(thing_at(doc, 0, 0), {"def": "Barricade", "stuff": "Steel", "x": 0, "z": 0,
                                               "faction": "defender", "hp_ratio": round(230 / 300, 6)})
        self.assertEqual(thing_at(doc, 8, 8)["hp_ratio"], round(290 / 300, 6))
        self.assertNotIn("hp_ratio", thing_at(doc, 7, 8))
        self.assertEqual(report["mapped"], {"AncientAutocannonTurret": 1, "AncientRazorWire": 9, "Barricade": 8,
                                            "SurveyScanner": 1})
        self.assertEqual(report["stripped"]["Filth_OilSmear"]["count"], 3)
        # Concrete rects (6,0,7,8), (1,1,5,7), (0,4,0,6), (8,7,8,8), (4,8,5,8): 18 + 35 + 3 + 2 + 2 cells.
        self.assertEqual(len(doc["terrain"]), 60)


if __name__ == "__main__":
    unittest.main()
