"""Tests for tools/defs/ce_pack.py and tools/defs/overlay.py: Combat Extended's patch
operations on small documents, its settings and release readers, the overlay rule, the
generator over a synthetic Combat Extended checkout, and the real Combat Extended pack
against numbers read from its XML (docs/data-pack.md, "The Combat Extended pack")."""

import io
import json
import tempfile
import unittest
from pathlib import Path

from tools.defs import build_pack, ce_pack, overlay, patches, xmldoc
from tools.defs.build_pack import ActiveMods, BuildError, JsonObject, Warnings, convert_element
from tools.defs.test_build_pack import CORE, VANILLA_FOLDERS, Reference, SyntheticCase, members, plain
from tools.reference import paths

SETTINGS = {"realWeaponNames": True, "genericAmmo": False, "opportunisticReloadMode": None}


def run_operation(defs, operation, names=("Core",), settings=SETTINGS):
    """Applies one operation (XML text) to a document of the given defs; returns the
    document's defs as {defName: converted element}, the operation's result and the warnings."""
    document = patches.Document()
    for node in xmldoc.parse(f"<Defs>{defs}</Defs>".encode("utf-8"), "defs.xml").elements():
        document.add_asset_node(node, patches.Origin(None, "defs.xml"))
    catalog = dict(patches.VERSE_OPERATIONS)
    catalog.update(ce_pack.operations(settings))
    element = xmldoc.parse(operation.encode("utf-8"), "op.xml")
    warnings = Warnings(io.StringIO())
    context = patches.PatchContext(document, ActiveMods((CORE,), names), warnings)
    context.source = "op.xml"
    result = patches.read_operation(element, "op.xml", catalog).apply(context)
    active = ActiveMods((CORE,))
    converted = {patches.def_name_of(node): convert_element(node, active) for node in document.root.elements()}
    return converted, result, warnings


GUN = """
<ThingDef ParentName="BaseGun">
  <defName>Gun_Test</defName>
  <statBases>
    <WorkToMake>100</WorkToMake>
    <Mass>2</Mass>
    <AccuracyTouch>0.8</AccuracyTouch>
    <AccuracyShort>0.7</AccuracyShort>
    <AccuracyMedium>0.6</AccuracyMedium>
    <AccuracyLong>0.5</AccuracyLong>
    <RangedWeapon_Cooldown>1</RangedWeapon_Cooldown>
  </statBases>
  <costList Inherit="False"><Steel>40</Steel><ComponentIndustrial>2</ComponentIndustrial></costList>
  <verbs>
    <li><verbClass>Verb_Shoot</verbClass><defaultProjectile>Bullet_Test</defaultProjectile></li>
    <li><verbClass>Verb_Other</verbClass></li>
  </verbs>
  <weaponTags><li>Gun</li></weaponTags>
  <recipeMaker><researchPrerequisite>Gunsmithing</researchPrerequisite><skill>4</skill></recipeMaker>
</ThingDef>
<ThingDef><defName>Gun_Bare</defName><thingClass>CombatExtended.Turret</thingClass></ThingDef>"""

MAKE_GUN = """<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
  <defName>Gun_Test</defName>
  <statBases><Mass>3.5</Mass><Bulk>9</Bulk><SwayFactor>1.2</SwayFactor></statBases>
  <costList><Steel>50</Steel></costList>
  <Properties><verbClass>CombatExtended.Verb_ShootCE</verbClass><range>30</range></Properties>
  <AmmoUser><magazineSize>10</magazineSize><ammoSet>AmmoSet_Test</ammoSet></AmmoUser>
  <FireModes><aiAimMode>AimedShot</aiAimMode></FireModes>
  <weaponTags><li>CE_AI_AR</li></weaponTags>
  <researchPrerequisite>PrecisionRifling</researchPrerequisite>
  <AllowWithRunAndGun>false</AllowWithRunAndGun>
</Operation>"""


class MakeGunCECompatibleTest(unittest.TestCase):
    def test_a_vanilla_gun_becomes_a_ce_gun_in_apply_workers_order(self):
        defs, result, warnings = run_operation(GUN, MAKE_GUN)
        gun = defs["Gun_Test"]
        self.assertTrue(result)
        self.assertEqual(warnings.lines, [])
        # Members keep their places; comps did not exist and comes last.
        self.assertEqual([key for key, _ in gun.members],
                         ["defName", "statBases", "costList", "verbs", "weaponTags", "recipeMaker", "comps"])
        # The vanilla accuracies go, each patched stat replaces its namesake at the end.
        self.assertEqual(members(gun.get("statBases")), [("WorkToMake", "100"), ("RangedWeapon_Cooldown", "1"),
                                                         ("Mass", "3.5"), ("Bulk", "9"), ("SwayFactor", "1.2")])
        # XmlElement.RemoveAll clears the attributes too, Inherit included.
        self.assertEqual(members(gun.get("costList")), [("Steel", "50")])
        self.assertEqual(plain(gun.get("verbs")), [
            {"verbClass": "Verb_Other"},
            {"@Class": "CombatExtended.VerbPropertiesCE", "verbClass": "CombatExtended.Verb_ShootCE", "range": "30"}])
        self.assertEqual(plain(gun.get("comps")), [
            {"@Class": "CombatExtended.CompProperties_AmmoUser", "magazineSize": "10", "ammoSet": "AmmoSet_Test"},
            {"@Class": "CombatExtended.CompProperties_FireModes", "aiAimMode": "AimedShot"}])
        # weaponTags append; the research prerequisite is replaced in place.
        self.assertEqual(plain(gun.get("weaponTags")), ["Gun", "CE_AI_AR"])
        self.assertEqual(members(gun.get("recipeMaker")), [("researchPrerequisite", "PrecisionRifling"),
                                                           ("skill", "4")])
        self.assertIsNone(gun.get("modExtensions"))

    def test_missing_members_are_created_and_run_and_gun_only_when_active(self):
        operation = """<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
  <defName>Gun_Bare</defName>
  <Properties><range>5</range></Properties>
  <FireModes/>
  <researchPrerequisite>Smithing</researchPrerequisite>
  <AllowWithRunAndGun>False</AllowWithRunAndGun>
</Operation>"""
        defs, _, _ = run_operation(GUN, operation, names=("Core", "RunAndGun"))
        bare = defs["Gun_Bare"]
        self.assertEqual([key for key, _ in bare.members],
                         ["defName", "thingClass", "verbs", "comps", "recipeMaker", "modExtensions"])
        self.assertEqual(plain(bare.get("verbs")), [{"@Class": "CombatExtended.VerbPropertiesCE", "range": "5"}])
        # An empty FireModes still adds the comp (the container exists).
        self.assertEqual(plain(bare.get("comps")), [{"@Class": "CombatExtended.CompProperties_FireModes"}])
        self.assertEqual(plain(bare.get("recipeMaker")), {"researchPrerequisite": "Smithing"})
        self.assertEqual(plain(bare.get("modExtensions")),
                         [{"@Class": "RunAndGun.DefModExtension_SettingDefaults", "weaponForbidden": "true"}])
        defs, _, _ = run_operation(GUN, operation)
        self.assertIsNone(defs["Gun_Bare"].get("modExtensions"))

    def test_weapon_platform_and_texture(self):
        operation = """<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
  <defName>%s</defName>
  <isWeaponPlatform>true</isWeaponPlatform>
  <texPath>Things/Gun</texPath>
  <attachmentLinks><li><attachment>Scope</attachment></li></attachmentLinks>
</Operation>"""
        defs, _, _ = run_operation(GUN, operation % "Gun_Test")
        gun = defs["Gun_Test"]
        self.assertEqual(members(gun)[:2], [("@Class", "CombatExtended.WeaponPlatformDef"), ("defName", "Gun_Test")])
        self.assertEqual((gun.get("thingClass"), gun.get("drawerType")),
                         ("CombatExtended.WeaponPlatform", "RealtimeOnly"))
        self.assertEqual(members(gun.get("graphicData")),
                         [("texPath", "Things/Gun"), ("graphicClass", "Graphic_Single")])
        self.assertEqual(plain(gun.get("attachmentLinks")), [{"attachment": "Scope"}])
        # A CombatExtended thing class stays.
        defs, _, _ = run_operation(GUN, operation % "Gun_Bare")
        self.assertEqual(defs["Gun_Bare"].get("thingClass"), "CombatExtended.Turret")

    def test_a_missing_def_warns_and_fails(self):
        defs, result, warnings = run_operation(GUN, """
<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible"><defName>Gun_Missing</defName></Operation>""")
        self.assertFalse(result)
        self.assertEqual(warnings.lines, ["op.xml: PatchOperationMakeGunCECompatible tried to find def Gun_Missing by "
                                          "defName, but it doesn't exist"])
        empty = '<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible"/>'
        _, result, warnings = run_operation(GUN, empty)
        self.assertEqual((result, warnings.lines), (False, []))

    def test_an_override_with_text_fails_as_the_game_throws(self):
        with self.assertRaisesRegex(BuildError, "overrides with a node that is not an element"):
            run_operation(GUN, """<Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
  <defName>Gun_Test</defName><statBases>text</statBases></Operation>""")


class SettingsConditionalTest(unittest.TestCase):
    OPERATION = """<Operation Class="CombatExtended.PatchOperationSettingsConditional">
  <settingName>%s</settingName>
  <match Class="PatchOperationReplace">
    <xpath>Defs/ThingDef[defName="Gun_Bare"]/thingClass</xpath>
    <value><thingClass>Matched</thingClass></value>
  </match>
  %s
</Operation>"""
    NOMATCH = """<nomatch Class="PatchOperationReplace">
    <xpath>Defs/ThingDef[defName="Gun_Bare"]/thingClass</xpath>
    <value><thingClass>NotMatched</thingClass></value>
  </nomatch>"""

    def test_branches_follow_the_default_settings(self):
        defs, result, _ = run_operation(GUN, self.OPERATION % ("realWeaponNames", self.NOMATCH))
        self.assertEqual((defs["Gun_Bare"].get("thingClass"), result), ("Matched", True))
        defs, result, _ = run_operation(GUN, self.OPERATION % ("genericAmmo", self.NOMATCH))
        self.assertEqual((defs["Gun_Bare"].get("thingClass"), result), ("NotMatched", True))
        # A false setting with only a match branch does nothing and fails, as the vanilla conditional does.
        defs, result, _ = run_operation(GUN, self.OPERATION % ("genericAmmo", ""))
        self.assertEqual((defs["Gun_Bare"].get("thingClass"), result), ("CombatExtended.Turret", True))

    def test_an_unknown_or_non_bool_setting_warns_and_fails(self):
        _, result, warnings = run_operation(GUN, self.OPERATION % ("noSuchSetting", ""))
        self.assertFalse(result)
        self.assertEqual(warnings.lines,
                         ["op.xml: [Combat Extended] Cannot find the settings field named noSuchSetting"])
        _, result, warnings = run_operation(GUN, self.OPERATION % ("opportunisticReloadMode", ""))
        self.assertEqual(warnings.lines,
                         ["op.xml: [Combat Extended] Setting field named opportunisticReloadMode is not a bool"])


class SettingsTest(SyntheticCase):
    def test_bool_fields_with_their_initializers(self):
        path = Path(self.temporary.name) / "Settings.cs"
        path.write_text("""namespace CombatExtended;
public class Settings : ModSettings, ISettingsCE
{
    #region Settings
    private bool alpha = true;   // a comment { with a brace
    [Unsaved] public bool beta;
    private float gamma = 1.5f;
    private OpportunisticReloadMode mode = OpportunisticReloadMode.Any;
    public bool Alpha => alpha;
    public bool Delta { get; set; } = true;
    public void ExposeData() { bool local = true; }
    private List<int> list = new List<int> { 1 };
    private bool epsilon = false;
}
public class Other { private bool alpha = false; }
""", encoding="utf-8")
        self.assertEqual(ce_pack.read_settings(path),
                         {"alpha": True, "beta": False, "gamma": None, "mode": None, "epsilon": False})

    @unittest.skipUnless((ce_pack.CE_REFERENCE_ROOT / ce_pack.SETTINGS).is_file(),
                         f"the Combat Extended reference is not at {ce_pack.CE_REFERENCE_ROOT}")
    def test_the_real_defaults(self):
        settings = ce_pack.read_settings(ce_pack.CE_REFERENCE_ROOT / ce_pack.SETTINGS)
        # CombatExtended.Settings' initializers (ModSettings/Settings.cs).
        self.assertEqual({name: settings[name] for name in ("genericAmmo", "realWeaponNames", "enableAmmoSystem",
                                                            "bipodMechanics", "enableCIWS", "fragmentsFromWalls")},
                         {"genericAmmo": False, "realWeaponNames": True, "enableAmmoSystem": True,
                          "bipodMechanics": True, "enableCIWS": False, "fragmentsFromWalls": False})
        self.assertIsNone(settings["explosionPenMultiplier"])


COMMIT = "0123456789abcdef0123456789abcdef01234567"


def write_git(root, head, packed=None, loose=None):
    git = Path(root) / ".git"
    git.mkdir(parents=True, exist_ok=True)
    (git / "HEAD").write_text(head + "\n", encoding="utf-8")
    if packed is not None:
        (git / "packed-refs").write_text(packed, encoding="utf-8")
    for name, sha in (loose or {}).items():
        path = git / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(sha + "\n", encoding="utf-8")


class ReleaseTest(SyntheticCase):
    def test_detached_head_and_its_version_tag(self):
        root = Path(self.temporary.name) / "ce"
        write_git(root, COMMIT, packed=f"# pack-refs with: peeled fully-peeled sorted\n{COMMIT} refs/tags/v1.2.3\n"
                                       f"{'f' * 40} refs/tags/v0.9\n")
        self.assertEqual(ce_pack.read_release(root), ("1.2.3", COMMIT))

    def test_branch_head_and_annotated_tag(self):
        root = Path(self.temporary.name) / "ce"
        write_git(root, "ref: refs/heads/main", packed=f"{'a' * 40} refs/tags/v2.0\n^{COMMIT}\n",
                  loose={"refs/heads/main": COMMIT})
        self.assertEqual(ce_pack.read_release(root), ("2.0", COMMIT))

    def test_head_without_one_version_tag_fails(self):
        root = Path(self.temporary.name) / "ce"
        write_git(root, COMMIT, packed=f"{COMMIT} refs/tags/release\n")
        with self.assertRaisesRegex(BuildError, "carries 0 v<version> tags"):
            ce_pack.read_release(root)
        with self.assertRaisesRegex(BuildError, "is not a git checkout"):
            ce_pack.read_release(Path(self.temporary.name) / "nothing")


def def_text(name, value, *more):
    """One def's text as build_pack.serialize writes it."""
    return build_pack.serialize(JsonObject([("defName", name), ("v", value), *more]))


def round_trip(base, full, types):
    """The overlay of full over base, written and layered on base by pack_set: (removed, defs, layered lists)."""
    removed, defs = overlay.difference(base, full, types)
    base_text = json.dumps({"format": "rwsim-defs-1", "mods": ["ludeon.rimworld"], "source_hash": "b" * 64,
                            "defs": {t: [json.loads(text) for _, text in base.get(t, [])] for t in types}})
    content = overlay.Overlay([("format", overlay.FORMAT), ("mod_id", "m"), ("ruleset", "vanilla"),
                               ("mods", ["ludeon.rimworld", "m"]), ("base_source_hash", "b" * 64),
                               ("source_hash", "o" * 64)], removed, defs, {})
    layered = overlay.layered_lists(overlay.loads(base_text), overlay.text(content), "mods/m.json", types)
    return removed, defs, layered


class OverlayRuleTest(unittest.TestCase):
    TYPES = ["ThingDef", "AmmoSetDef"]

    def test_difference_and_its_layering(self):
        a, b, b2, c, d, d2, e, f, s = (def_text("A", "a"), def_text("B", "b"), def_text("B", "b2"),
                                       def_text("C", "c"), def_text("D", "d"), def_text("D", "d2"),
                                       def_text("E", "e"), def_text("F", "f"), def_text("S", "s"))
        base = {"ThingDef": [("A", a), ("B", b), ("C", c), ("D", d), ("E", e)]}
        # A kept, B changed in place, C removed, D redefined by the mod (moved to the end), E kept;
        # F and a new type's def added.
        full = {"ThingDef": [("A", a), ("B", b2), ("E", e), ("F", f), ("D", d2)], "AmmoSetDef": [("S", s)]}
        removed, defs, layered = round_trip(base, full, self.TYPES)
        self.assertEqual(removed, {"ThingDef": ["C", "D"], "AmmoSetDef": []})
        self.assertEqual(defs, {"ThingDef": [("B", b2), ("F", f), ("D", d2)], "AmmoSetDef": [("S", s)]})
        self.assertEqual(layered, full)
        self.assertIsNone(overlay.first_mismatch(full, layered, self.TYPES))

    def test_an_unchanged_def_after_a_moved_one_is_moved_too(self):
        # The defs kept in place are the full list's start; whatever follows is appended.
        a, b, c = def_text("A", "a"), def_text("B", "b"), def_text("C", "c")
        base = {"ThingDef": [("A", a), ("B", b), ("C", c)]}
        full = {"ThingDef": [("A", a), ("C", c), ("B", b)]}
        removed, defs, layered = round_trip(base, full, ["ThingDef"])
        self.assertEqual((removed["ThingDef"], defs["ThingDef"]), (["B"], [("B", b)]))
        self.assertEqual(layered, full)

    def test_duplicate_members_survive_the_layering_byte_for_byte(self):
        # A keyed list may repeat a name; pack_set reads dicts, overlay.Pairs keeps the members.
        twice = def_text("A", "a", ("statBases", JsonObject([("Mass", "1"), ("Mass", "2")])))
        removed, defs, layered = round_trip({"ThingDef": []}, {"ThingDef": [("A", twice)]}, ["ThingDef"])
        self.assertEqual(layered, {"ThingDef": [("A", twice)]})
        self.assertIn('"statBases":{"Mass":"1","Mass":"2"}', layered["ThingDef"][0][1])

    def test_a_bad_overlay_fails_through_pack_set_and_mismatches_are_named(self):
        content = overlay.Overlay([("format", overlay.FORMAT), ("mod_id", "m"), ("ruleset", "vanilla"),
                                   ("mods", []), ("base_source_hash", "x" * 64), ("source_hash", "o")], {}, {}, {})
        base = overlay.loads(json.dumps({"format": "rwsim-defs-1", "mods": [], "source_hash": "b" * 64,
                                         "defs": {}}))
        with self.assertRaisesRegex(BuildError, "base_source_hash: the overlay was made against"):
            overlay.layered_lists(base, overlay.text(content), "mods/m.json", [])
        self.assertEqual(overlay.first_mismatch({"ThingDef": [("A", "a")]}, {"ThingDef": [("A", "x")]}, ["ThingDef"]),
                         "ThingDef A: the def text differs")
        self.assertEqual(overlay.first_mismatch({"ThingDef": [("A", "a")]}, {"ThingDef": []}, ["ThingDef"]),
                         "ThingDef: 1 defs expected, 0 found")


CE_SOURCES = {
    "Source/CombatExtended/CombatExtended.csproj": """<Project Sdk="Microsoft.NET.Sdk">
  <ItemGroup><Compile Remove="AI\\**" /></ItemGroup>
</Project>""",
    "Source/CombatExtended/CombatExtended/Defs/Defs.cs": """namespace CombatExtended;
public class AmmoSetDef : Def { }
public class AmmoCategoryDef : Def { }
public class AmmoDef : ThingDef { }
public class BodyShapeDef : Def { }
public class BipodCategoryDef : Def { }
public class ShellingResponseDef : Def { }
public class Verb_LaunchProjectileCE : Verb { }
public class Verb_ShootCE : Verb_LaunchProjectileCE { }
public class VerbPropertiesCE : VerbProperties { public float recoilAmount = 0; }
public class CompProperties_BipodComp : CompProperties { }
public class JobDefBipodCancelExtension : DefModExtension { }
public class Comp_BurnDamageCalc : ThingComp { }
public class CompMeleeTargettingGizmo : ThingComp { }
public class CompAmmoUser : ThingComp { }
public class CompProperties_AmmoUser : CompProperties
{
    public int AmmoGenPerMagOverride = 0;
    public float reloadTime = 1;
    public CompProperties_AmmoUser() { compClass = typeof(CompAmmoUser); }
}
public class CompProperties_UnderBarrel : CompProperties { }
""",
    "Source/CombatExtended/AI/Ignored.cs": "namespace CombatExtended.AI;\npublic class RaidGoalDef : Def { }\n",
    "Source/CombatExtended/CombatExtended/ModSettings/Settings.cs": """namespace CombatExtended;
public class Settings : ModSettings
{
    private bool realWeaponNames = true;
    private bool genericAmmo = false;
    // Off: the synthetic game has no ArmorRating_Sharp, races or pawn kinds for them
    // (tools/defs/test_ce_startup.py runs them).
    private bool enableWeaponToughnessAutopatcher = false;
    private bool enablePawnKindAutopatcher = false;
    private bool enableRaceAutopatcher = false;
    private bool enableAmmoSystem = true;
}
""",
}

# The game's types the startup changes name, beside test_build_pack's DECOMPILE, one per
# file as the decompile has them.
GAME_SOURCES = {
    "Verse/Verb.cs": "namespace Verse;\n\npublic abstract class Verb\n{\n}\n",
    "Verse/ThingComp.cs": "namespace Verse;\n\npublic class ThingComp\n{\n}\n",
    "Verse/DefModExtension.cs": "namespace Verse;\n\npublic class DefModExtension\n{\n}\n",
    "Verse/VerbProperties.cs": ("namespace Verse;\n\npublic class VerbProperties\n{\n"
                                "\tpublic int burstShotCount = 1;\n\n\tpublic int ticksBetweenBurstShots = 15;\n}\n"),
    "RimWorld/CompUniqueWeapon.cs": ("using Verse;\n\nnamespace RimWorld;\n\n"
                                     "public class CompUniqueWeapon : ThingComp\n{\n}\n"),
}

CE_DEFS = """<Defs>
  <CombatExtended.AmmoCategoryDef><defName>FullMetalJacket</defName></CombatExtended.AmmoCategoryDef>
  <CombatExtended.AmmoSetDef>
    <defName>AmmoSet_Test</defName>
    <ammoTypes><Ammo_Test>Bullet_Test</Ammo_Test></ammoTypes>
  </CombatExtended.AmmoSetDef>
  <ThingDef Class="CombatExtended.AmmoDef"><defName>Ammo_Test</defName><ammoClass>FullMetalJacket</ammoClass></ThingDef>
  <ThingDef><defName>Moved</defName><label>ce</label></ThingDef>
  <CombatExtended.ShellingResponseDef><defName>Shelling</defName></CombatExtended.ShellingResponseDef>
</Defs>"""

CE_PATCHES = """<Patch>
  <Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
    <defName>Gun</defName>
    <Properties><verbClass>CombatExtended.Verb_ShootCE</verbClass></Properties>
    <AmmoUser><ammoSet>AmmoSet_Test</ammoSet></AmmoUser>
  </Operation>
  <Operation Class="PatchOperationRemove">
    <xpath>Defs/ThingDef[defName="Old"]</xpath>
  </Operation>
  <Operation Class="CombatExtended.PatchOperationSettingsConditional">
    <settingName>realWeaponNames</settingName>
    <match Class="PatchOperationReplace">
      <xpath>Defs/ThingDef[defName="Gun"]/label</xpath>
      <value><label>M16</label></value>
    </match>
  </Operation>
</Patch>"""


class GeneratorTest(SyntheticCase):
    """build_pack.main then ce_pack.main over a synthetic game and Combat Extended checkout, as check.sh runs them."""

    def setUp(self):
        super().setUp()
        self.reference = Reference(Path(self.temporary.name) / "reference", mods=tuple(VANILLA_FOLDERS.items()))
        for relative, text in GAME_SOURCES.items():
            path = self.reference.root / "Assembly-CSharp" / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        self.reference.defs(CORE, "things.xml", """
  <ThingDef><defName>Gun</defName><label>gun</label><verbs><li><verbClass>Verb_Shoot</verbClass></li></verbs>
    <statBases><Mass>3</Mass></statBases></ThingDef>
  <ThingDef><defName>Old</defName></ThingDef>
  <ThingDef><defName>Moved</defName><label>vanilla</label></ThingDef>
  <ThingDef><defName>Knife</defName></ThingDef>""")
        self.ce = Path(self.temporary.name) / "combat-extended"
        self.write("About/About.xml", "<ModMetaData><name>Combat Extended</name>"
                                      "<packageId>CETeam.CombatExtended</packageId></ModMetaData>")
        self.write("LoadFolders.xml", '<loadFolders><v1.6><li>/</li><li IfModActive="Ludeon.Rimworld.Royalty">'
                                      "Royalty</li><li IfModActive=\"Someone.Else\">ModPatches/Other</li></v1.6>"
                                      "</loadFolders>")
        for relative, text in CE_SOURCES.items():
            self.write(relative, text)
        self.write("Defs/Ammo.xml", CE_DEFS)
        self.write("Royalty/Defs/Royal.xml", "<Defs><ThingDef><defName>RoyalCE</defName></ThingDef></Defs>")
        self.write("ModPatches/Other/Defs/Other.xml", "<Defs><ThingDef><defName>NotLoaded</defName></ThingDef></Defs>")
        self.write("Patches/Core.xml", CE_PATCHES)
        write_git(self.ce, COMMIT, packed=f"{COMMIT} refs/tags/v1.6.7.4.0\n")
        packs = Path(self.temporary.name) / "packs"
        self.base = packs / "vanilla.json"
        self.out = packs / "mods" / "combat_extended.json"
        self.manifest = Path(self.temporary.name) / "ce.manifest.json"
        status = build_pack.main(["--reference", str(self.reference.root), "--out", str(self.base), "--manifest",
                                  str(Path(self.temporary.name) / "manifest.json"), "--update-manifest"],
                                 io.StringIO(), io.StringIO())
        self.assertEqual(status, 0)

    def write(self, relative, text):
        path = self.ce / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def run_main(self, *flags):
        stdout, stderr = io.StringIO(), io.StringIO()
        status = ce_pack.main(["--reference", str(self.reference.root), "--ce-reference", str(self.ce),
                               "--base", str(self.base), "--out", str(self.out), "--manifest", str(self.manifest),
                               *flags], stdout, stderr)
        return status, stdout.getvalue(), stderr.getvalue()

    def test_overlay_content_manifest_and_staleness(self):
        status, out, err = self.run_main()
        self.assertEqual(status, 1)
        # Four ThingDefs, the ammo set and the ammo category; Old and Moved removed.
        self.assertIn(f"ce_pack: wrote {self.out}: 6 defs and 2 removals over the vanilla pack (7 defs in 56 types "
                      "after), 1 defs of 1 unregistered types skipped, 0 warnings", out)
        self.assertIn(f"{self.manifest} does not exist", err)
        data = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual(list(data), ["format", "mod_id", "ruleset", "mods", "mod_version", "mod_commit",
                                      "base_source_hash", "source_hash", "removed_defs", "defs", "skipped_def_types"])
        self.assertEqual((data["format"], data["mod_id"], data["ruleset"], data["mod_version"], data["mod_commit"]),
                         ("rwsim-mod-pack-1", "combat_extended", "combat_extended", "1.6.7.4.0", COMMIT))
        self.assertEqual(data["mods"], [*build_pack.VANILLA_MODS, "ceteam.combatextended"])
        self.assertEqual(data["base_source_hash"], build_pack.embedded_source_hash(self.base))
        # Old is removed by the patch; Moved is CE's redefinition, which the game moves to the end.
        self.assertEqual(data["removed_defs"], {"ThingDef": ["Old", "Moved"]})
        things = data["defs"]["ThingDef"]
        self.assertEqual([d["defName"] for d in things], ["Gun", "RoyalCE", "Ammo_Test", "Moved"])
        gun = things[0]
        self.assertEqual((gun["@source"], gun["label"]), ("Core/Defs/things.xml", "M16"))
        self.assertEqual(gun["verbs"], [{"@Class": "CombatExtended.VerbPropertiesCE",
                                         "verbClass": "CombatExtended.Verb_ShootCE"}])
        self.assertEqual(gun["comps"],
                         [{"@Class": "CombatExtended.CompProperties_AmmoUser", "ammoSet": "AmmoSet_Test"}])
        # DefUtility.ProcessWeapons over the defaults of the CE verb and ammo user.
        self.assertEqual(gun["statBases"], {"Mass": "3", "TicksBetweenBurstShots": "15", "BurstShotCount": "1",
                                            "Recoil": "0", "ReloadTime": "1", "AmmoGenPerMagOverride": "0"})
        self.assertEqual(things[1]["@source"], "Combat Extended/Royalty/Defs/Royal.xml")
        self.assertEqual(things[2]["@Class"], "CombatExtended.AmmoDef")
        self.assertEqual(things[3], {"@source": "Combat Extended/Defs/Ammo.xml", "defName": "Moved", "label": "ce"})
        self.assertEqual(list(data["defs"])[-5:],
                         ["AmmoCategoryDef", "AmmoSetDef", "BipodCategoryDef", "BodyShapeDef", "GameSetupStepDef"])
        self.assertEqual(data["defs"]["AmmoSetDef"], [{"@source": "Combat Extended/Defs/Ammo.xml",
                                                       "defName": "AmmoSet_Test",
                                                       "ammoTypes": {"Ammo_Test": "Bullet_Test"}}])
        self.assertEqual(data["skipped_def_types"], {"ShellingResponseDef": 1})

        status, out, err = self.run_main("--update-manifest")
        self.assertEqual((status, err), (0, ""))
        manifest = json.loads(self.manifest.read_text(encoding="utf-8"))
        self.assertEqual(manifest["pack"], str(self.out))
        self.assertEqual(manifest["def_counts"]["ThingDef"], 5)  # Gun, Knife, then RoyalCE, Ammo_Test and Moved
        self.assertEqual((manifest["overlay_def_counts"]["ThingDef"], manifest["removed_def_counts"]),
                         (4, {"ThingDef": 2}))
        self.assertEqual(manifest["source_hash"], build_pack.embedded_source_hash(self.out))

        # The same inputs leave the overlay alone and still compare it with the manifest.
        written = self.out.stat().st_mtime_ns
        status, out, err = self.run_main()
        self.assertEqual((status, err), (0, ""))
        self.assertIn("is up to date", out)
        self.assertEqual(self.out.stat().st_mtime_ns, written)
        before = self.out.read_bytes()
        self.assertEqual(self.run_main("--force")[0], 0)
        self.assertEqual(self.out.read_bytes(), before)

        # A changed CE input regenerates the overlay; the manifest then differs.
        self.write("Royalty/Defs/Royal.xml", "<Defs><ThingDef><defName>RoyalCE</defName></ThingDef>"
                                             "<CombatExtended.BodyShapeDef><defName>Humanoid</defName>"
                                             "</CombatExtended.BodyShapeDef></Defs>")
        status, out, err = self.run_main()
        self.assertEqual(status, 1)
        self.assertIn("  def_counts.BodyShapeDef: manifest 0, generated 1", err)

    def test_a_stale_base_pack_fails(self):
        self.reference.defs(CORE, "more.xml", "<ThingDef><defName>New</defName></ThingDef>")
        status, out, err = self.run_main("--update-manifest")
        self.assertEqual((status, out), (1, ""))
        self.assertIn("is missing or stale; run python3 -m tools.defs.build_pack first", err)


@unittest.skipUnless((paths.REFERENCE_ROOT / "Data").is_dir()
                     and (ce_pack.CE_REFERENCE_ROOT / ce_pack.PROJECT).is_file(),
                     "the game or Combat Extended reference is not installed (RWSIM_REFERENCE, RWSIM_CE_REFERENCE)")
class RealCombatExtendedTest(unittest.TestCase):
    """The full pipeline with Combat Extended 1.6.7.4.0. Expected values are read from the CE
    XML at the cited files (Patches/... and Defs/... under the CE checkout)."""

    @classmethod
    def setUpClass(cls):
        vanilla_types = build_pack.read_pack_def_types(
            (build_pack.REPO_ROOT / build_pack.DEF_FWD_PATH).read_text(encoding="utf-8"))
        ce_types = build_pack.read_pack_def_types(
            (build_pack.REPO_ROOT / ce_pack.CE_DEF_FWD_PATH).read_text(encoding="utf-8"), ce_pack.CE_DEF_TYPES_MACRO)
        base_inputs = build_pack.Inputs(paths.REFERENCE_ROOT, build_pack.VANILLA_MODS, vanilla_types)
        base_pack = build_pack.build(base_inputs, Warnings(io.StringIO()))
        with tempfile.TemporaryDirectory() as folder:
            base_path = Path(folder) / "vanilla.json"
            build_pack.write_pack(base_pack, base_path)
            cls.base_document, cls.base = overlay.read_base(base_path)
        inputs, cls.version, cls.commit = ce_pack.ce_inputs(paths.REFERENCE_ROOT, ce_pack.CE_REFERENCE_ROOT,
                                                            vanilla_types + ce_types)
        cls.warnings = Warnings(io.StringIO())
        cls.content, cls.text, cls.full = ce_pack.build_overlay(inputs, cls.version, cls.commit, cls.base_document,
                                                                cls.base, "mods/combat_extended.json", cls.warnings)
        cls.def_types = list(inputs.def_types)
        cls.defs = {t: {name: json.loads(text) for name, text in entries} for t, entries in cls.full.items()}

    def thing(self, name):
        return self.defs["ThingDef"][name]

    def verb(self, name):
        [verb] = [v for v in self.thing(name)["verbs"] if v.get("@Class") == "CombatExtended.VerbPropertiesCE"]
        return verb

    def comp(self, name, class_name):
        [comp] = [c for c in self.thing(name).get("comps", []) if c.get("@Class") == class_name]
        return comp

    def projectile(self, name):
        projectile = self.thing(name)["projectile"]
        self.assertEqual(projectile["@Class"], "CombatExtended.ProjectilePropertiesCE")
        return projectile

    def stats(self, name, *stats):
        bases = self.thing(name)["statBases"]
        return tuple(bases.get(stat) for stat in stats)

    def test_the_overlay_on_the_vanilla_lists_gives_the_pipeline_lists(self):
        # pack_set, the simulator's layering, on the overlay's text gives the pipeline's lists.
        layered = overlay.layered_lists(self.base_document, self.text, "mods/combat_extended.json", self.def_types)
        self.assertIsNone(overlay.first_mismatch(self.full, layered, self.def_types))
        self.assertEqual((self.version, self.commit), ("1.6.7.4.0", "979aed6f0dfe8d73775f0ef687445c6350bb120b"))
        self.assertEqual(self.warnings.lines, [])
        # Defs CE drops (PatchOperationRemove at the top level), and redefinitions moved to the end.
        removed = self.content.removed["ThingDef"]
        self.assertIn("Gun_SmokeLauncher", removed)
        self.assertNotIn("Gun_SmokeLauncher", self.defs["ThingDef"])
        self.assertEqual(self.thing("Shell_HighExplosive")["@source"], "Combat Extended/Defs/Ammo/Shell/81mmMortar.xml")

    def test_autopistol(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Guns.xml (Gun_Autopistol), Defs/Ammo/Pistols/45ACP.xml.
        verbs = self.thing("Gun_Autopistol")["verbs"]
        self.assertEqual(len(verbs), 1)  # The vanilla Verb_Shoot is gone.
        verb = self.verb("Gun_Autopistol")
        self.assertEqual((verb["verbClass"], verb["defaultProjectile"], verb["warmupTime"], verb["range"],
                          verb["recoilAmount"]),
                         ("CombatExtended.Verb_ShootCE", "Bullet_45ACP_FMJ", "0.6", "12", "2.72"))
        ammo = self.comp("Gun_Autopistol", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"]), ("7", "4", "AmmoSet_45ACP"))
        modes = self.comp("Gun_Autopistol", "CombatExtended.CompProperties_FireModes")
        self.assertEqual((modes["aiUseBurstMode"], modes["aiAimMode"]), ("FALSE", "Snapshot"))
        self.assertEqual(self.stats("Gun_Autopistol", "Mass", "Bulk", "SwayFactor", "ShotSpread", "SightsEfficiency",
                                    "RangedWeapon_Cooldown", "AccuracyTouch", "AccuracyLong"),
                         ("1.11", "2.10", "1.07", "0.17", "0.7", "0.38", None, None))
        ammo_set = self.defs["AmmoSetDef"]["AmmoSet_45ACP"]
        self.assertEqual(ammo_set["ammoTypes"], {"Ammo_45ACP_FMJ": "Bullet_45ACP_FMJ",
                                                 "Ammo_45ACP_AP": "Bullet_45ACP_AP",
                                                 "Ammo_45ACP_HP": "Bullet_45ACP_HP"})
        self.assertEqual(ammo_set["similarTo"], "AmmoSet_Pistol")
        bullet = self.projectile("Bullet_45ACP_FMJ")
        # damageAmountBase, armorPenetrationSharp in mm RHA, armorPenetrationBlunt in MPa; speed from Base45ACPBullet.
        self.assertEqual((bullet["damageDef"], bullet["damageAmountBase"], bullet["armorPenetrationSharp"],
                          bullet["armorPenetrationBlunt"], bullet["speed"]), ("Bullet", "12", "3.5", "10.860", "67"))
        self.assertEqual(self.thing("Bullet_45ACP_FMJ")["thingClass"], "CombatExtended.BulletCE")  # BaseBulletCE
        cartridge = self.thing("Ammo_45ACP_FMJ")
        self.assertEqual((cartridge["@Class"], cartridge["ammoClass"], cartridge["statBases"]["Bulk"]),
                         ("CombatExtended.AmmoDef", "FullMetalJacket", "0.02"))
        # Defs/Ammo/AmmoCategoryDefs/AmmoCategories_General.xml.
        self.assertEqual(self.defs["AmmoCategoryDef"]["FullMetalJacket"]["labelShort"], "FMJ")

    def test_pump_shotgun(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Guns.xml (Gun_PumpShotgun), Defs/Ammo/Shotgun/12Gauge.xml.
        verb = self.verb("Gun_PumpShotgun")
        self.assertEqual((verb["defaultProjectile"], verb["range"], verb["warmupTime"]),
                         ("Bullet_12Gauge_Buck", "16", "0.6"))
        ammo = self.comp("Gun_PumpShotgun", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadOneAtATime"], ammo["reloadTime"], ammo["ammoSet"]),
                         ("5", "true", "0.85", "AmmoSet_12Gauge"))
        modes = self.comp("Gun_PumpShotgun", "CombatExtended.CompProperties_FireModes")
        self.assertEqual(modes["aiAimMode"], "Snapshot")
        buck = self.projectile("Bullet_12Gauge_Buck")
        self.assertEqual((buck["damageAmountBase"], buck["pelletCount"], buck["armorPenetrationSharp"],
                          buck["armorPenetrationBlunt"], buck["spreadMult"], buck["speed"]),
                         ("8", "9", "4", "4.52", "8.9", "83"))

    def test_assault_rifle(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Guns.xml (Gun_AssaultRifle), Defs/Ammo/Rifle/556x45mmNATO.xml.
        verb = self.verb("Gun_AssaultRifle")
        self.assertEqual((verb["defaultProjectile"], verb["burstShotCount"], verb["ticksBetweenBurstShots"],
                          verb["range"], verb["warmupTime"], verb["recoilAmount"]),
                         ("Bullet_556x45mmNATO_FMJ", "6", "4", "55", "1.1", "1.50"))
        modes = self.comp("Gun_AssaultRifle", "CombatExtended.CompProperties_FireModes")
        self.assertEqual((modes["aimedBurstShotCount"], modes["aiUseBurstMode"], modes["aiAimMode"]),
                         ("3", "TRUE", "AimedShot"))
        ammo = self.comp("Gun_AssaultRifle", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"]),
                         ("30", "4", "AmmoSet_556x45mmNATO"))
        bullet = self.projectile("Bullet_556x45mmNATO_FMJ")
        self.assertEqual((bullet["damageAmountBase"], bullet["armorPenetrationSharp"], bullet["armorPenetrationBlunt"],
                          bullet["speed"]), ("14", "6", "34.18", "168"))
        self.assertEqual(self.stats("Gun_AssaultRifle", "Mass", "Bulk"), ("3.26", "10.03"))

    def test_bolt_action_and_sniper_rifles(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Guns.xml, Defs/Ammo/Rifle/303British.xml and 762x51mmNATO.xml.
        verb = self.verb("Gun_BoltActionRifle")
        self.assertEqual((verb["defaultProjectile"], verb["range"], verb["warmupTime"], verb["recoilAmount"]),
                         ("Bullet_303British_FMJ", "55", "1.1", "2.04"))
        ammo = self.comp("Gun_BoltActionRifle", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"]),
                         ("10", "4.3", "AmmoSet_303British"))
        british = self.projectile("Bullet_303British_FMJ")
        self.assertEqual((british["damageAmountBase"], british["armorPenetrationSharp"],
                          british["armorPenetrationBlunt"], british["speed"]), ("20", "6.5", "67", "147"))
        verb = self.verb("Gun_SniperRifle")
        self.assertEqual((verb["defaultProjectile"], verb["range"], verb["warmupTime"]),
                         ("Bullet_762x51mmNATO_FMJ", "75", "1.8"))
        ammo = self.comp("Gun_SniperRifle", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"]),
                         ("5", "4", "AmmoSet_762x51mmNATO"))
        modes = self.comp("Gun_SniperRifle", "CombatExtended.CompProperties_FireModes")
        self.assertEqual(modes["aiAimMode"], "AimedShot")
        nato = self.projectile("Bullet_762x51mmNATO_FMJ")
        self.assertEqual((nato["damageAmountBase"], nato["armorPenetrationSharp"], nato["armorPenetrationBlunt"],
                          nato["speed"]), ("20", "7", "66.72", "156"))
        self.assertEqual(self.stats("Gun_SniperRifle", "SightsEfficiency", "Mass"), ("2.6", "7.30"))

    def test_lmg(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Guns.xml (Gun_LMG).
        verb = self.verb("Gun_LMG")
        self.assertEqual((verb["defaultProjectile"], verb["burstShotCount"], verb["ticksBetweenBurstShots"],
                          verb["range"], verb["warmupTime"], verb["recoilAmount"], verb["recoilPattern"]),
                         ("Bullet_303British_FMJ", "10", "7", "62", "1.3", "1.38", "Mounted"))
        self.assertEqual(verb["targetParams"], {"canTargetLocations": "true"})
        ammo = self.comp("Gun_LMG", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"]),
                         ("50", "4.9", "AmmoSet_303British"))
        modes = self.comp("Gun_LMG", "CombatExtended.CompProperties_FireModes")
        self.assertEqual((modes["aimedBurstShotCount"], modes["aiUseBurstMode"], modes["aiAimMode"]),
                         ("5", "FALSE", "SuppressFire"))

    def test_frag_grenade(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Grenades.xml (Weapon_GrenadeFrag, Proj_GrenadeFrag).
        verb = self.verb("Weapon_GrenadeFrag")
        self.assertEqual((verb["verbClass"], verb["range"], verb["minRange"], verb["warmupTime"],
                          verb["defaultProjectile"], verb["ai_AvoidFriendlyFireRadius"]),
                         ("CombatExtended.Verb_ShootCEOneUse", "10.0", "4", "0.8", "Proj_GrenadeFrag", "7"))
        self.assertEqual(self.stats("Weapon_GrenadeFrag", "Mass", "Bulk"), ("0.4", "0.87"))
        self.assertEqual(self.comp("Weapon_GrenadeFrag", "CombatExtended.CompProperties_Fragments")["fragments"],
                         {"Fragment_Small": "40"})
        grenade = self.projectile("Proj_GrenadeFrag")
        self.assertEqual((grenade["damageDef"], grenade["damageAmountBase"], grenade["explosionRadius"],
                          grenade["explosionDelay"], grenade["suppressionFactor"], grenade["dangerFactor"],
                          grenade["airborneSuppressionFactor"], grenade["speed"]),
                         ("Bomb", "56", "1.5", "60", "3.0", "2.0", "0.25", "12"))
        self.assertEqual(self.thing("Proj_GrenadeFrag")["thingClass"], "CombatExtended.ProjectileCE_Explosive")
        self.assertEqual(self.comp("Proj_GrenadeFrag", "CombatExtended.CompProperties_Fragments")["fragments"],
                         {"Fragment_Small": "40"})

    def test_grenade_launcher(self):
        # Defs/ThingDefs_Misc/Weapons_Ranged.xml (CE_GrenadeLauncher), Defs/Ammo/Grenade/40x46mmGrenade.xml,
        # Defs/Ammo/AmmoBases.xml (BaseExplosiveBullet's suppressionFactor) and the Biotech folder's
        # Patches/Biotech/ThingDefs_Misc/Weapons/RangedIndustrial_Biotech.xml (the tox grenade).
        verb = self.verb("CE_GrenadeLauncher")
        self.assertEqual((verb["defaultProjectile"], verb["range"], verb["minRange"], verb["warmupTime"],
                          verb["recoilAmount"]), ("Bullet_40x46mmGrenade_HE", "44", "5", "1.1", "3.28"))
        ammo = self.comp("CE_GrenadeLauncher", "CombatExtended.CompProperties_AmmoUser")
        self.assertEqual((ammo["magazineSize"], ammo["reloadTime"], ammo["ammoSet"], ammo["AmmoGenPerMagOverride"]),
                         ("1", "2.2", "AmmoSet_40x46mmGrenade", "4"))
        modes = self.comp("CE_GrenadeLauncher", "CombatExtended.CompProperties_FireModes")
        self.assertEqual((modes["aiUseBurstMode"], modes["aiAimMode"]), ("FALSE", "SuppressFire"))
        self.assertEqual(list(self.defs["AmmoSetDef"]["AmmoSet_40x46mmGrenade"]["ammoTypes"]),
                         ["Ammo_40x46mmGrenade_HE", "Ammo_40x46mmGrenade_HE_TFuzed", "Ammo_40x46mmGrenade_HEDP",
                          "Ammo_40x46mmGrenade_EMP", "Ammo_40x46mmGrenade_Smoke", "Ammo_40x46mmGrenade_Tox"])
        shell = self.projectile("Bullet_40x46mmGrenade_HE")
        self.assertEqual((shell["damageDef"], shell["damageAmountBase"], shell["explosionRadius"], shell["speed"],
                          shell["suppressionFactor"], shell["dangerFactor"]), ("Bomb", "22", "1.0", "27", "3.0", "2.0"))
        self.assertEqual(self.comp("Bullet_40x46mmGrenade_HE", "CombatExtended.CompProperties_Fragments")["fragments"],
                         {"Fragment_Small": "20"})

    def test_longsword(self):
        # Patches/Core/ThingDefs_Misc/Weapons_Melee.xml (MeleeWeapon_LongSword).
        tools = [(t["@Class"], t["label"], t["capacities"], t["power"], t["cooldownTime"],
                  t.get("armorPenetrationSharp"), t["armorPenetrationBlunt"])
                 for t in self.thing("MeleeWeapon_LongSword")["tools"]]
        self.assertEqual(tools, [("CombatExtended.ToolCE", "handle", ["Poke"], "4", "1.78", None, "1.0"),
                                 ("CombatExtended.ToolCE", "point", ["Stab"], "18", "1.78", "2.0", "1.0"),
                                 ("CombatExtended.ToolCE", "edge", ["Cut"], "40", "1.64", "0.72", "3.24")])
        self.assertEqual(self.stats("MeleeWeapon_LongSword", "Bulk", "MeleeCounterParryBonus"), ("8", "0.8"))
        self.assertEqual(self.thing("MeleeWeapon_LongSword")["equippedStatOffsets"],
                         {"MeleeCritChance": "0.5", "MeleeParryChance": "0.6", "MeleeDodgeChance": "0.4"})
        self.assertNotIn("Woody", self.thing("MeleeWeapon_LongSword")["stuffCategories"])

    def test_armor(self):
        # Patches/Core/ThingDefs_Misc/Apparel_Various.xml and the Royalty folder's
        # Patches/Royalty/ThingDefs_Misc/Apparel_RoyaltyArmor.xml: ArmorRating_Sharp in mm RHA,
        # ArmorRating_Blunt in MPa.
        stats = ("ArmorRating_Sharp", "ArmorRating_Blunt", "Bulk", "WornBulk", "Mass")
        self.assertEqual(self.stats("Apparel_FlakJacket", *stats), ("2", "1.5", "5", "2.5", "4"))
        self.assertEqual(self.stats("Apparel_ArmorRecon", *stats), ("16", "34", "80", "12", "30"))
        self.assertEqual(self.stats("Apparel_PowerArmor", *stats), ("20", "45", "100", "15", "50"))
        self.assertEqual(self.stats("Apparel_ArmorCataphract", *stats), ("28", "60", "100", "15", "80"))
        # The flak vest's armor comes from its steel stuff: no own rating, a stuff multiplier.
        self.assertEqual(self.stats("Apparel_FlakVest", *stats, "StuffEffectMultiplierArmor"),
                         (None, None, "5", "3", "11", "8"))
        self.assertEqual(self.thing("Apparel_FlakVest")["stuffCategories"], ["Steeled"])
        [partial] = [e for e in self.thing("Apparel_FlakVest")["modExtensions"]
                     if e["@Class"] == "CombatExtended.PartialArmorExt"]
        self.assertEqual(partial["stats"][0], {"ArmorRating_Sharp": "0.60", "parts": ["Neck"]})

    def test_cover(self):
        # Defs/ThingDefs_Buildings/Buildings_Defenses.xml (CE_Embrasure, inheriting the vanilla Wall),
        # Patches/Core/ThingDefs_Buildings/Buildings_Security.xml (sandbags and barricades).
        embrasure = self.thing("CE_Embrasure")
        self.assertEqual((embrasure["@source"], embrasure["fillPercent"], embrasure["passability"]),
                         ("Combat Extended/Defs/ThingDefs_Buildings/Buildings_Defenses.xml", "0.7", "Impassable"))
        for name in ("Sandbags", "Barricade"):
            self.assertEqual((self.thing(name)["fillPercent"], self.thing(name)["passability"]),
                             ("0.6", "PassThroughOnly"))

    def test_ce_def_types(self):
        # Defs/Bodies/BodyShapes.xml, Defs/BipodCategoryDefs/BipodCategories.xml.
        humanoid = self.defs["BodyShapeDef"]["Humanoid"]
        self.assertEqual((humanoid["width"], humanoid["height"], humanoid["heightLaying"]), ("0.25", "1", "0.3"))
        self.assertEqual(self.thing("Human")["modExtensions"],
                         [{"@Class": "CombatExtended.RacePropertiesExtensionCE", "bodyShape": "Humanoid"}])
        rifle = self.defs["BipodCategoryDef"]["bipodRifle"]
        self.assertEqual((rifle["bipod_id"], rifle["ad_Range"], rifle["setuptime"]), ("Bipod_Rifle", "3", "150"))
        self.assertEqual(self.content.skipped_def_types["ShellingResponseDef"], 9)

    def test_startup_bipods(self):
        # CombatExtended.Bipod_Injector.Add_and_change_all with Defs/BipodCategoryDefs/BipodCategories.xml: the
        # guns whose weaponTags hold Bipod_LMG or Bipod_DMR (Patches/Core/ThingDefs_Misc/Weapons_Guns.xml).
        fields = ("swayMult", "swayPenalty", "additionalrange", "recoilMulton", "recoilMultoff", "ticksToSetUp",
                  "warmupMult", "warmupPenalty")
        lmg = ("0.9", "1.4", "7", "0.9", "1.5", "240", "0.85", "1.5")
        dmr = ("0.5", "1", "10", "0.7", "1", "180", "0.75", "1")
        guns = {"Gun_LMG": ("bipodLMG", lmg, "3.591657"), "Gun_LMG_Unique": ("bipodLMG", lmg, "3.591657"),
                "Gun_SniperRifle": ("bipodDMR", dmr, "3.4525354"),
                "Gun_SniperRifle_Unique": ("bipodDMR", dmr, "3.4525354")}
        with_bipods = sorted(name for name, thing in self.defs["ThingDef"].items()
                             if any(c.get("@Class") == "CombatExtended.CompProperties_BipodComp"
                                    for c in thing.get("comps", [])))
        self.assertEqual(with_bipods, sorted(guns))
        for name, (category, values, toughness) in guns.items():
            self.assertEqual(len(self.thing(name)["verbs"]), 1)
            comp = self.comp(name, "CombatExtended.CompProperties_BipodComp")
            self.assertEqual((comp["catDef"], tuple(comp[f] for f in fields)), (category, values))
            # Bipod_Injector runs before WeaponToughnessAutoPatcher, whose namespace is a child of its own;
            # DefUtility.ProcessWeapons, a long event, adds its five stats after both.
            stats = [key for key, _ in self.thing(name)["statBases"].items()]
            self.assertEqual(stats[-7:], ["BipodStats", "ToughnessRating", "TicksBetweenBurstShots", "BurstShotCount",
                                          "Recoil", "ReloadTime", "AmmoGenPerMagOverride"])
            self.assertEqual(self.thing(name)["statBases"]["ToughnessRating"], toughness)

    def test_startup_wait_jobs_burn_comps_and_pawn_kind_loadouts(self):
        # Bipod_Injector.AddJobModExts: the JobDefs whose names contain "Wait" or "wait".
        cancel = {"@Class": "CombatExtended.JobDefBipodCancelExtension"}
        self.assertEqual([name for name, job in self.defs["JobDef"].items() if cancel in job.get("modExtensions", [])],
                         ["Wait", "Wait_MaintainPosture", "Wait_Asleep", "Wait_AsleepDormancy", "Wait_Downed",
                          "Wait_SafeTemperature", "Wait_Wander", "Wait_Combat", "Wait_WithSleeping", "WaitKnockdown"])
        # BurnCompAdder: a Comp_BurnDamageCalc on each of the 158 races.
        burn = {"compClass": "CombatExtended.Comp_BurnDamageCalc"}
        races = [thing for thing in self.defs["ThingDef"].values() if "race" in thing]
        self.assertEqual((len(races), sum(thing["comps"].count(burn) for thing in races)), (158, 158))
        self.assertEqual(self.thing("Human")["comps"][-2], burn)  # MeleeTargettingAdd's follows
        # PawnKindPatcher: two to five primary magazines for the 77 kinds of non-animal races with
        # CompProperties_Inventory that CE gives no loadout, from Core and every DLC.
        loadout = {"@Class": "CombatExtended.LoadoutPropertiesExtension", "primaryMagazineCount": "2~5"}
        kinds = [name for name, kind in self.defs["PawnKindDef"].items() if loadout in kind.get("modExtensions", [])]
        self.assertEqual(len(kinds), 77)
        for name in ("Colonist", "Drifter", "Empire_Royal_Knight", "Mech_Centurion", "Revenant", "Drone_Hunter"):
            self.assertIn(name, kinds)
        # Core/Defs/PawnKindDefs_Humanlikes/PawnKinds_Mercenary.xml as CE patches it keeps its own.
        [gunner] = self.defs["PawnKindDef"]["Mercenary_Gunner"]["modExtensions"]
        self.assertEqual(gunner["primaryMagazineCount"], {"min": "2", "max": "4"})

    def test_startup_melee_targetting(self):
        # MeleeTargettingAdd: the humanlike races (RaceProperties.Humanlike) get CompMeleeTargettingGizmo last.
        gizmo = {"compClass": "CombatExtended.CompMeleeTargettingGizmo"}
        with_gizmo = [name for name, thing in self.defs["ThingDef"].items()
                      if isinstance(thing.get("comps"), list) and gizmo in thing["comps"]]
        self.assertEqual(with_gizmo, ["Human", "CreepJoiner"])
        self.assertEqual(self.thing("Human")["comps"][-1], gizmo)

    def test_startup_ammo_injector(self):
        # AmmoInjector.InjectAmmos: the ammo of the weapons' sets (Defs/Ammo/Rifle/556x45mmNATO.xml, whose
        # AmmoBase in Defs/Ammo/AmmoBases.xml hides it and destroys it on drop) is shown and kept with the
        # ammo system on; ammo no weapon uses keeps the base's flags.
        for name in ("Ammo_556x45mmNATO_FMJ", "Ammo_556x45mmNATO_AP", "Ammo_12Gauge_Buck", "Ammo_12Gauge_Slug"):
            self.assertEqual((self.thing(name)["menuHidden"], self.thing(name)["destroyOnDrop"]), ("false", "false"))
        self.assertEqual((self.thing("Ammo_12mmRailgun_Sabot")["menuHidden"],
                          self.thing("Ammo_12mmRailgun_Sabot")["destroyOnDrop"]), ("True", "True"))
        ammo = [thing for thing in self.defs["ThingDef"].values() if "ammoClass" in thing or "cookOffSpeed" in thing]
        self.assertEqual(sum(thing.get("menuHidden") == "false" for thing in ammo), 106)

    def test_startup_process_weapons(self):
        # DefUtility.ProcessWeapons: the 86 weapons with a CE shooting verb get the verbs' largest burst,
        # burst interval and recoil (Patches/Core/ThingDefs_Misc/Weapons_Guns.xml), and the 64 with an ammo
        # user its reloadTime and AmmoGenPerMagOverride.
        stats = ("TicksBetweenBurstShots", "BurstShotCount", "Recoil", "ReloadTime", "AmmoGenPerMagOverride")
        self.assertEqual(self.stats("Gun_AssaultRifle", *stats), ("4", "6", "1.5", "4", "0"))
        self.assertEqual(self.stats("Gun_PumpShotgun", *stats), ("15", "1", "2.72", "0.85", "0"))
        self.assertEqual(self.stats("Gun_LMG", *stats), ("7", "10", "1.38", "4.9", "0"))
        # One-use weapons have no ammo user.
        self.assertEqual(self.stats("Weapon_GrenadeFrag", *stats), ("15", "1", "0", None, None))
        # Defs/ThingDefs_Misc/Weapons_Turrets.xml: an empty <burstShotCount /> reads as 0.
        self.assertEqual(self.stats("Gun_FlakTurret", "BurstShotCount"), ("0",))
        processed = [thing for thing in self.defs["ThingDef"].values()
                     if isinstance(thing.get("statBases"), dict) and "TicksBetweenBurstShots" in thing["statBases"]]
        self.assertEqual((len(processed), sum("ReloadTime" in thing["statBases"] for thing in processed)), (86, 64))

    def test_startup_weapon_toughness(self):
        # WeaponToughnessAutoPatcher: the square root of Bulk, times 2, 4, 8 for Spacer, Ultra, Archotech and 2 for
        # a melee weapon with no sharp maneuver; StuffEffectMultiplierToughness on a stuffable weapon, else
        # ToughnessRating times the biggest ingredient's StuffPower_Armor_Sharp and toughnessMultiplier
        # (Patches/Core/ThingDefs_Items/Items_Resource_Stuff.xml: Steel 1, WoodLog 0.1 times 5).
        expected = {
            "MeleeWeapon_LongSword": ("StuffEffectMultiplierToughness", "2.828427"),  # CE's comment: about 2.83mm
            "MeleeWeapon_Knife": ("StuffEffectMultiplierToughness", "1"),  # knives get 1mm
            "MeleeWeapon_Spear": ("StuffEffectMultiplierToughness", "3.1622777"),  # spears about 3.162mm
            "MeleeWeapon_Mace": ("StuffEffectMultiplierToughness", "3.7416575"),  # Bulk 3.5, blunt only
            "MeleeWeapon_MonoSword": ("ToughnessRating", "8"),  # Bulk 4, Ultra, no recipe
            "Gun_Autopistol": ("ToughnessRating", "1.4491377"),  # Bulk 2.10, Make_ recipe's Steel 25
            "Bow_Short": ("ToughnessRating", "0.8660254"),  # Bulk 3, WoodLog 15
            "Gun_BeamRepeater": ("ToughnessRating", "6.164414"),  # Bulk 9.50, Spacer, Steel 80 before Plasteel 80
            "Weapon_GrenadeMolotov": ("ToughnessRating", "0"),  # MakeMolotovCocktail's Prometheum 10 has none
            "CE_Weapon_GrenadeFirefoam": ("ToughnessRating", "1.024695"),  # biggest ingredient the MeatRaw category
            "Gun_ChargeLance_Unique": ("ToughnessRating", "7.2111025"),  # Bulk 13, Spacer, recipeMaker null
        }
        for name, (stat, value) in expected.items():
            self.assertEqual(self.thing(name)["statBases"][stat], value, name)
        stats = [stat for thing in self.defs["ThingDef"].values() if isinstance(thing.get("statBases"), dict)
                 for stat in thing["statBases"] if stat in ("ToughnessRating", "StuffEffectMultiplierToughness")]
        self.assertEqual((stats.count("StuffEffectMultiplierToughness"), stats.count("ToughnessRating")), (10, 73))


if __name__ == "__main__":
    unittest.main()
