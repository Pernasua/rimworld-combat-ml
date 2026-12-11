"""Tests for tools.defs.pack_set: overlay packs layered on a pack as the simulator layers them (replaced in place,
removed, moved to the end, appended, overlay by overlay), every refusal with its message, the files read beside the
vanilla pack, and the committed overlay fixture on the generated vanilla pack."""

import copy
import json
import tempfile
import unittest
from pathlib import Path

from tools.defs.pack_set import PackSetError, apply_mod_packs, load_pack_set

REPO = Path(__file__).resolve().parents[2]
VANILLA = REPO / "data" / "packs" / "vanilla.json"
FIXTURE = REPO / "sim" / "data" / "tests" / "data" / "overlay_fixture.json"


def base():
    return {
        "format": "rwsim-defs-1", "source_hash": "base", "mods": ["ludeon.rimworld"],
        "defs": {
            "StatDef": [{"defName": "Mass"}],
            "ThingDef": [{"defName": "A"}, {"defName": "B"}, {"defName": "C", "label": "c"}, {"defName": "D"}],
        },
    }


def overlay(**members):
    document = {"format": "rwsim-mod-pack-1", "mod_id": "test", "ruleset": "vanilla",
                "mods": ["ludeon.rimworld", "test.mod"], "base_source_hash": "base", "source_hash": "test",
                "removed_defs": {"ThingDef": ["B", "D"]},
                "defs": {"ThingDef": [{"defName": "C", "label": "c2"}, {"defName": "D", "label": "d2"},
                                      {"defName": "E"}]}}
    document.update(members)
    return document


def names(pack, def_type="ThingDef"):
    return [item["defName"] for item in pack["defs"][def_type]]


class ApplyTest(unittest.TestCase):
    def test_replaces_in_place_removes_moves_and_appends(self):
        pack = apply_mod_packs(base(), [("mods/test.json", overlay())])
        self.assertEqual(names(pack), ["A", "C", "D", "E"])
        self.assertEqual(pack["defs"]["ThingDef"][1], {"defName": "C", "label": "c2"})
        self.assertEqual(pack["defs"]["ThingDef"][2]["label"], "d2")
        self.assertEqual(names(pack, "StatDef"), ["Mass"])
        self.assertEqual(pack["mods"], ["ludeon.rimworld", "test.mod"])
        self.assertEqual(pack["mod_packs"], ["mods/test.json"])
        self.assertEqual(pack["ruleset"], "vanilla")
        self.assertEqual(pack["source_hash"], "base")

    def test_overlays_apply_in_order_and_a_declared_ruleset_holds(self):
        second = overlay(mod_id="second", ruleset="combat_extended", removed_defs={"ThingDef": ["E"]},
                         defs={"ThingDef": [{"defName": "A", "label": "a3"}], "AmmoSetDef": [{"defName": "Set"}]})
        pack = apply_mod_packs(base(), [("mods/test.json", overlay()), ("mods/second.json", second)])
        self.assertEqual(names(pack), ["A", "C", "D"])
        self.assertEqual(pack["defs"]["ThingDef"][0]["label"], "a3")
        self.assertEqual(names(pack, "AmmoSetDef"), ["Set"])
        self.assertEqual(pack["ruleset"], "combat_extended")
        self.assertEqual(pack["mod_packs"], ["mods/test.json", "mods/second.json"])

    def refusal(self, document, overlays=None):
        with self.assertRaises(PackSetError) as caught:
            apply_mod_packs(base(), overlays or [("mods/test.json", document)])
        return str(caught.exception)

    def test_refuses_what_cannot_layer_naming_the_member(self):
        where = "rwsim-mod-pack-1 mods/test.json: "
        self.assertEqual(self.refusal([]), where + ": expected an object")
        self.assertEqual(self.refusal(overlay(format="rwsim-defs-1")), where + 'format: expected "rwsim-mod-pack-1"')
        self.assertEqual(self.refusal(overlay(pack=1)), where + "pack: unknown key")
        for key in ("mod_id", "ruleset", "mods", "base_source_hash", "source_hash", "defs"):
            document = overlay()
            del document[key]
            self.assertEqual(self.refusal(document), where + key + ": missing")
        self.assertEqual(self.refusal(overlay(ruleset="ce")), where + "ruleset: expected vanilla or combat_extended")
        self.assertEqual(self.refusal(overlay(mods=[1])), where + "mods[0]: expected a non-empty string")
        self.assertEqual(self.refusal(overlay(mod_commit=1)), where + "mod_commit: expected a string")
        self.assertEqual(self.refusal(overlay(base_source_hash="other")),
                         where + "base_source_hash: the overlay was made against the vanilla pack other, the "
                                 "loaded one is base; regenerate the overlay")
        self.assertEqual(self.refusal(overlay(removed_defs={"ThingDef": ["Z"]})),
                         where + "removed_defs.ThingDef: Z is not a def of the pack set the overlay layers on")
        self.assertEqual(self.refusal(overlay(removed_defs={"ThingDef": ["B", "B"]})),
                         where + "removed_defs.ThingDef[1]: B is listed twice")
        self.assertEqual(self.refusal(overlay(defs={"ThingDef": [{"label": "x"}]})),
                         where + "defs.ThingDef[0].defName: missing")
        self.assertEqual(self.refusal(overlay(defs={"ThingDef": [{"defName": "E"}, {"defName": "E"}]})),
                         where + "defs.ThingDef[1].defName: E is defined twice")
        self.assertEqual(self.refusal(overlay(skipped_def_types={"X": -1})),
                         where + "skipped_def_types.X: expected a count of at least 0")
        self.assertEqual(self.refusal(None, [("mods/a.json", overlay()), ("mods/b.json", overlay())]),
                         "rwsim-mod-pack-1 mods/b.json: mod_id: test is also the mod id of mods/a.json")


class LoadTest(unittest.TestCase):
    def test_reads_the_overlays_beside_the_vanilla_pack(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "mods").mkdir()
            (folder / "vanilla.json").write_text(json.dumps(base()), encoding="utf-8")
            (folder / "mods" / "test.json").write_text(json.dumps(overlay()), encoding="utf-8")
            (folder / "mods" / "broken.json").write_text("{", encoding="utf-8")
            pack = load_pack_set(folder / "vanilla.json", ["mods/test.json"])
            self.assertEqual(names(pack), ["A", "C", "D", "E"])
            self.assertEqual(load_pack_set(folder / "vanilla.json", [])["mod_packs"], [])
            with self.assertRaises(OSError):
                load_pack_set(folder / "vanilla.json", ["mods/none.json"])
            with self.assertRaises(PackSetError):
                load_pack_set(folder / "vanilla.json", ["mods/broken.json"])
            with self.assertRaises(PackSetError):
                load_pack_set(folder / "vanilla.json", [str(folder / "mods" / "test.json")])

    @unittest.skipUnless(VANILLA.is_file(), "scripts/check.sh generates data/packs/vanilla.json")
    def test_the_committed_fixture_on_the_vanilla_pack(self):
        vanilla = json.loads(VANILLA.read_text(encoding="utf-8"))
        fixture = json.loads(FIXTURE.read_text(encoding="utf-8"))
        with self.assertRaises(PackSetError):
            apply_mod_packs(copy.deepcopy(vanilla), [("mods/overlay_fixture.json", fixture)])
        fixture["base_source_hash"] = vanilla["source_hash"]
        expected = [name for name in names(vanilla) if name not in ("Gun_PumpShotgun", "Gun_ChainShotgun")]
        expected += ["Gun_ChainShotgun", "Gun_FixtureCarbine"]
        pack = apply_mod_packs(vanilla, [("mods/overlay_fixture.json", fixture)])
        self.assertEqual(names(pack), expected)
        bullet = next(item for item in pack["defs"]["ThingDef"] if item["defName"] == "Bullet_Revolver")
        self.assertEqual(bullet["projectile"]["damageAmountBase"], "20")


if __name__ == "__main__":
    unittest.main()
