"""Tests for tools.defs.build_pack over small synthetic reference trees, plus one
check against the installed reference (docs/data-pack.md)."""

import io
import json
import tempfile
import unittest
from pathlib import Path

from tools.defs import build_pack
from tools.defs import xmldoc
from tools.defs.build_pack import (ActiveMods, BuildError, Inputs, JsonObject, SourceAssembly, Warnings, build,
                                   convert_element)
from tools.defs.xpath import XPath
from tools.reference import paths

CORE = "ludeon.rimworld"
ROYALTY = "ludeon.rimworld.royalty"
IDEOLOGY = "ludeon.rimworld.ideology"
DEF_TYPES = ("ThingDef", "PawnKindDef", "StatDef")
# The folder names of the installed game, used when main() needs every vanilla mod.
VANILLA_FOLDERS = {
    CORE: "Core",
    ROYALTY: "Royalty",
    IDEOLOGY: "Ideology",
    "ludeon.rimworld.biotech": "Biotech",
    "ludeon.rimworld.anomaly": "Anomaly",
    "ludeon.rimworld.odyssey": "Odyssey",
}

# Just enough of a decompile: Verse.Def, an abstract base (BuildableDef), a
# subclass that lives in its base's DefDatabase (CreepJoinerFormKindDef), a Def
# type outside DEF_TYPES (SoundDef), a non-Def class and one field marked
# [XmlInheritanceAllowDuplicateNodes], in the ilspy layout deftypes.py reads.
DECOMPILE = {
    "Properties/AssemblyInfo.cs": '[assembly: AssemblyVersion("1.6.0.1")]\n',
    "Verse/Def.cs": "namespace Verse;\n\npublic class Def\n{\n\tpublic string defName;\n}\n",
    "Verse/BuildableDef.cs": "namespace Verse;\n\npublic abstract class BuildableDef : Def\n{\n}\n",
    "Verse/ThingDef.cs": "namespace Verse;\n\npublic class ThingDef : BuildableDef\n{\n}\n",
    "Verse/PawnKindDef.cs": ("namespace Verse;\n\npublic class PawnKindDef : Def\n{\n"
                             "\t[XmlInheritanceAllowDuplicateNodes]\n"
                             "\tpublic List<TraitRequirement> forcedTraits;\n}\n"),
    "RimWorld/CreepJoinerFormKindDef.cs": ("namespace RimWorld;\n\n"
                                           "public class CreepJoinerFormKindDef : PawnKindDef\n{\n}\n"),
    "RimWorld/StatDef.cs": "namespace RimWorld;\n\npublic class StatDef : Def\n{\n}\n",
    "Verse/SoundDef.cs": "namespace Verse;\n\npublic class SoundDef : Def\n{\n}\n",
    "Verse/CompProperties.cs": "namespace Verse;\n\npublic class CompProperties\n{\n}\n",
}


class Reference:
    """A synthetic reference folder: mods with About.xml, Defs and Patches files, the decompile and version files."""

    def __init__(self, root, mods=((CORE, "Core"), (ROYALTY, "Royalty"))):
        self.root = Path(root)
        self.root.mkdir(parents=True, exist_ok=True)
        (self.root / "GameVersion.txt").write_text("1.6.0 rev1\n", encoding="utf-8")
        for relative, text in DECOMPILE.items():
            path = self.root / "Assembly-CSharp" / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        self.folders = {}
        for package_id, folder in mods:
            self.add_mod(package_id, folder)

    def add_mod(self, package_id, folder):
        # The About.xml carries the id in the game's mixed case; the pack lowercases it.
        shown = ".".join(part.capitalize() for part in package_id.split("."))
        about = self.root / "Data" / folder / "About" / "About.xml"
        about.parent.mkdir(parents=True, exist_ok=True)
        about.write_text(f'<?xml version="1.0" encoding="utf-8"?>\n<ModMetaData>\n  <packageId>{shown}</packageId>\n'
                         "</ModMetaData>\n", encoding="utf-8")
        self.folders[package_id] = folder

    def write(self, mod, relative, text):
        path = self.root / "Data" / self.folders[mod] / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def defs(self, mod, name, body, root="Defs"):
        return self.write(mod, f"Defs/{name}",
                          f'<?xml version="1.0" encoding="utf-8"?>\n<{root}>\n{body}\n</{root}>\n')

    def patch(self, mod, name, body, root="Patch"):
        return self.write(mod, f"Patches/{name}",
                          f'<?xml version="1.0" encoding="utf-8"?>\n<{root}>\n{body}\n</{root}>\n')

    def inputs(self, package_ids=(CORE, ROYALTY), def_types=DEF_TYPES):
        return Inputs(self.root, package_ids, def_types)

    def build(self, package_ids=(CORE, ROYALTY), def_types=DEF_TYPES):
        warnings = Warnings(io.StringIO())
        return build(self.inputs(package_ids, def_types), warnings), warnings


def plain(value):
    """A converted value as dicts and lists; a duplicate member name keeps the last value."""
    if isinstance(value, JsonObject):
        return {key: plain(item) for key, item in value.members}
    if isinstance(value, list):
        return [plain(item) for item in value]
    return value


def members(value):
    return [(key, plain(item)) for key, item in value.members]


def by_name(pack, type_name):
    return {emitted.def_name: emitted for emitted in pack.defs[type_name]}


def names(pack, type_name):
    return [emitted.def_name for emitted in pack.defs[type_name]]


def convert(xml, active_ids=(CORE, ROYALTY)):
    return convert_element(xmldoc.parse(xml.encode("utf-8"), "test"), ActiveMods(active_ids))


class SyntheticCase(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.reference = Reference(Path(self.temporary.name) / "reference")


class LoadOrderTest(SyntheticCase):
    def test_mod_order_then_ordinal_path_order(self):
        # "Defs/a.xml" sorts before "Defs/a/c.xml" ('.' < '/') and both before "Defs/b.xml".
        self.reference.defs(CORE, "b.xml", "<ThingDef><defName>Third</defName></ThingDef>")
        self.reference.defs(CORE, "a/c.xml", "<ThingDef><defName>Second</defName></ThingDef>")
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>First</defName></ThingDef>")
        self.reference.defs(ROYALTY, "a.xml", "<ThingDef><defName>Fourth</defName></ThingDef>")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["First", "Second", "Third", "Fourth"])
        self.assertEqual(by_name(pack, "ThingDef")["Second"].json.get("@source"), "Core/Defs/a/c.xml")
        self.assertEqual(by_name(pack, "ThingDef")["Fourth"].json.get("@source"), "Royalty/Defs/a.xml")
        self.assertEqual(warnings.lines, [])

    def test_core_defs_come_first_whatever_the_load_order(self):
        # ModContentPack.OverwritePriority puts the core mod first in every DefDatabase.
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>FromCore</defName></ThingDef>")
        self.reference.defs(ROYALTY, "a.xml", "<ThingDef><defName>FromRoyalty</defName></ThingDef>")
        pack, _ = self.reference.build(package_ids=(ROYALTY, CORE))
        self.assertEqual(names(pack, "ThingDef"), ["FromCore", "FromRoyalty"])

    def test_later_mod_replaces_a_def_of_the_same_name(self):
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Shared</defName><label>core</label></ThingDef>"
                                           "<ThingDef><defName>Other</defName></ThingDef>")
        self.reference.defs(ROYALTY, "a.xml", "<ThingDef><defName>Shared</defName><label>royalty</label></ThingDef>")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["Other", "Shared"])
        self.assertEqual(plain(by_name(pack, "ThingDef")["Shared"].json)["label"], "royalty")
        self.assertEqual(warnings.lines, [])

    def test_duplicate_def_name_within_a_mod_keeps_the_first_and_warns(self):
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Dup</defName><label>first</label></ThingDef>")
        self.reference.defs(CORE, "b.xml", "<ThingDef><defName>Dup</defName><label>second</label></ThingDef>")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["Dup"])
        self.assertEqual(plain(by_name(pack, "ThingDef")["Dup"].json)["label"], "first")
        self.assertEqual(warnings.lines, ["Core/Defs/b.xml: ThingDef Dup: "
                                          "mod ludeon.rimworld has multiple ThingDefs named Dup; skipping"])

    def test_root_not_named_defs_warns_but_imports(self):
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Kept</defName></ThingDef>", root="Things")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["Kept"])
        self.assertEqual(warnings.lines, ["Core/Defs/a.xml: root element named Things; should be named Defs"])

    def test_dotfiles_are_skipped(self):
        self.reference.defs(CORE, ".hidden.xml", "<ThingDef><defName>Hidden</defName></ThingDef>")
        self.reference.defs(CORE, "._resource.xml", "not xml at all")
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Shown</defName></ThingDef>")
        pack, _ = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["Shown"])

    def test_unparsable_file_fails(self):
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Broken</defName>")
        with self.assertRaises(xmldoc.XmlError):
            self.reference.build()

    def test_missing_def_name_fails(self):
        self.reference.defs(CORE, "a.xml", "<ThingDef><label>no name</label></ThingDef>")
        with self.assertRaisesRegex(BuildError, "has no defName"):
            self.reference.build()

    def test_missing_active_mod_fails(self):
        with self.assertRaisesRegex(BuildError, "active mod ludeon.rimworld.ideology has no folder"):
            self.reference.inputs(package_ids=(CORE, IDEOLOGY))


class InheritanceTest(SyntheticCase):
    def test_parent_chain_merges_and_abstract_parents_are_not_emitted(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True">
    <label>base</label>
    <description>from base</description>
    <tags><li>a</li></tags>
    <graphicData><texPath>base</texPath><color>red</color></graphicData>
  </ThingDef>
  <ThingDef Name="Mid" ParentName="Base" Abstract="True">
    <label>mid</label>
    <tags><li>b</li></tags>
  </ThingDef>
  <ThingDef ParentName="Mid">
    <defName>Child</defName>
    <tags><li>c</li></tags>
    <graphicData><texPath>child</texPath></graphicData>
  </ThingDef>""")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["Child"])
        child = plain(by_name(pack, "ThingDef")["Child"].json)
        self.assertEqual(child["label"], "mid")
        self.assertEqual(child["description"], "from base")
        self.assertEqual(child["tags"], ["a", "b", "c"])
        self.assertEqual(child["graphicData"], {"texPath": "child", "color": "red"})
        self.assertNotIn("@Name", child)
        self.assertNotIn("@ParentName", child)
        self.assertEqual(warnings.lines, [])

    def test_power_properties_survive_thingdef_inheritance(self):
        self.reference.defs(CORE, "power.xml", """
  <ThingDef Name="GridCell" Abstract="True">
    <category>Building</category>
    <selectable>true</selectable>
    <destroyable>true</destroyable>
    <building><allowWireConnection>true</allowWireConnection><isPowerConduit>true</isPowerConduit></building>
    <comps><li Class="CompProperties_Power">
      <compClass>CompPowerTransmitter</compClass>
      <transmitsPower>true</transmitsPower>
    </li></comps>
  </ThingDef>
  <ThingDef ParentName="GridCell">
    <defName>FixtureHiddenBus</defName>
    <building><isTargetable>false</isTargetable><canBeDamagedByAttacks>false</canBeDamagedByAttacks></building>
  </ThingDef>""")
        pack, warnings = self.reference.build()
        bus = plain(by_name(pack, "ThingDef")["FixtureHiddenBus"].json)
        self.assertEqual(bus["comps"], [{"@Class": "CompProperties_Power", "compClass": "CompPowerTransmitter",
                                        "transmitsPower": "true"}])
        self.assertEqual(bus["building"], {"allowWireConnection": "true", "isPowerConduit": "true",
                                           "isTargetable": "false", "canBeDamagedByAttacks": "false"})
        self.assertEqual((bus["selectable"], bus["destroyable"]), ("true", "true"))
        self.assertEqual(warnings.lines, [])

    def test_inherit_false_replaces_the_parent_member(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True">
    <tags><li>a</li><li>b</li></tags>
    <comps><li Class="CompProperties_A"/></comps>
  </ThingDef>
  <ThingDef ParentName="Base">
    <defName>Child</defName>
    <tags Inherit="False"><li>c</li></tags>
    <comps Inherit="False"><li Class="CompProperties_B"><x>1</x></li></comps>
  </ThingDef>""")
        pack, _ = self.reference.build()
        child = plain(by_name(pack, "ThingDef")["Child"].json)
        self.assertEqual(child["tags"], ["c"])
        self.assertEqual(child["comps"], [{"@Class": "CompProperties_B", "x": "1"}])

    def test_child_text_replaces_parent_elements_and_attributes_are_the_childs(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True">
    <stuff><a>1</a><b>2</b></stuff>
    <label Note="base">base</label>
    <empty><a>1</a></empty>
    <kept><a>1</a></kept>
  </ThingDef>
  <ThingDef ParentName="Base">
    <defName>Child</defName>
    <stuff>text</stuff>
    <label>child</label>
    <empty></empty>
    <kept/>
  </ThingDef>""")
        pack, _ = self.reference.build()
        child = plain(by_name(pack, "ThingDef")["Child"].json)
        self.assertEqual(child["stuff"], "text")
        self.assertEqual(child["label"], "child")
        # A child element without text or elements keeps the parent's elements.
        self.assertEqual(child["empty"], {"a": "1"})
        self.assertEqual(child["kept"], {"a": "1"})

    def test_attributes_on_members_and_list_items(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True">
    <comps><li Class="CompProperties_A"><x>1</x></li></comps>
    <label Note="base">base</label>
  </ThingDef>
  <ThingDef ParentName="Base">
    <defName>Child</defName>
    <comps><li Class="CompProperties_B"/></comps>
    <label Note="child">child</label>
    <thing IsNull="True"/>
  </ThingDef>""")
        pack, _ = self.reference.build()
        child = by_name(pack, "ThingDef")["Child"].json
        self.assertEqual(plain(child)["comps"],
                         [{"@Class": "CompProperties_A", "x": "1"}, {"@Class": "CompProperties_B"}])
        self.assertEqual(members(child.get("label")), [("@Note", "child"), ("#text", "child")])
        self.assertEqual(plain(child)["thing"], {"@IsNull": "True"})

    def test_fields_marked_allow_duplicate_nodes_append(self):
        self.reference.defs(CORE, "a.xml", """
  <PawnKindDef Name="Base" Abstract="True">
    <forcedTraits><Beauty>2</Beauty></forcedTraits>
    <apparelMoney><min>1</min></apparelMoney>
  </PawnKindDef>
  <PawnKindDef ParentName="Base">
    <defName>Child</defName>
    <forcedTraits><Beauty>1</Beauty></forcedTraits>
    <apparelMoney><min>2</min></apparelMoney>
  </PawnKindDef>""")
        pack, _ = self.reference.build()
        child = by_name(pack, "PawnKindDef")["Child"].json
        self.assertEqual(members(child.get("forcedTraits")), [("Beauty", "2"), ("Beauty", "1")])
        self.assertEqual(members(child.get("apparelMoney")), [("min", "2")])

    def test_parent_is_the_latest_at_or_before_the_childs_mod(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True"><label>core</label></ThingDef>
  <ThingDef ParentName="Base"><defName>CoreChild</defName></ThingDef>""")
        self.reference.defs(ROYALTY, "a.xml", """
  <ThingDef Name="Base" Abstract="True"><label>royalty</label></ThingDef>
  <ThingDef ParentName="Base"><defName>RoyaltyChild</defName></ThingDef>""")
        pack, warnings = self.reference.build()
        self.assertEqual(plain(by_name(pack, "ThingDef")["CoreChild"].json)["label"], "core")
        self.assertEqual(plain(by_name(pack, "ThingDef")["RoyaltyChild"].json)["label"], "royalty")
        self.assertEqual(warnings.lines, [])

    def test_duplicate_name_in_one_mod_warns_and_keeps_the_first(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="Base" Abstract="True"><label>first</label></ThingDef>
  <ThingDef Name="Base" Abstract="True"><label>second</label></ThingDef>
  <ThingDef ParentName="Base"><defName>Child</defName></ThingDef>""")
        pack, warnings = self.reference.build()
        self.assertEqual(plain(by_name(pack, "ThingDef")["Child"].json)["label"], "first")
        self.assertEqual(warnings.lines, ["Core/Defs/a.xml: ThingDef Base: could not register node named 'Base' "
                                          "because this name is already used in mod ludeon.rimworld"])

    def test_missing_parent_warns_and_the_node_resolves_to_itself(self):
        self.reference.defs(CORE, "a.xml",
                            '<ThingDef ParentName="Nope"><defName>Orphan</defName><label>o</label></ThingDef>')
        pack, warnings = self.reference.build()
        self.assertEqual(plain(by_name(pack, "ThingDef")["Orphan"].json),
                         {"@source": "Core/Defs/a.xml", "defName": "Orphan", "label": "o"})
        self.assertEqual(warnings.lines, ["Core/Defs/a.xml: ThingDef Orphan: could not find parent node named 'Nope'"])

    def test_inheritance_cycle_warns_and_the_nodes_resolve_to_themselves(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef Name="A" ParentName="B"><defName>A</defName></ThingDef>
  <ThingDef Name="B" ParentName="A"><defName>B</defName></ThingDef>""")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["A", "B"])
        cyclic = [line for line in warnings.lines if "cyclic" in line]
        self.assertEqual(cyclic, ["Core/Defs/a.xml: ThingDef A: cyclic inheritance hierarchy detected",
                                  "Core/Defs/a.xml: ThingDef B: cyclic inheritance hierarchy detected"])


class PatchTest(SyntheticCase):
    def setUp(self):
        super().setUp()
        self.reference.defs(CORE, "things.xml", """
  <ThingDef Name="Base" Abstract="True">
    <recipeMaker><workSpeedStat>GeneralLaborSpeed</workSpeedStat></recipeMaker>
  </ThingDef>
  <ThingDef>
    <defName>Gun</defName>
    <label>old</label>
    <tags><li>x</li><li>y</li></tags>
  </ThingDef>""")

    def gun(self, pack):
        return by_name(pack, "ThingDef")["Gun"].json

    def test_replace(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Gun"]/label</xpath>
    <value><label>new</label></value>
  </Operation>
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Gun"]/tags/li[2]</xpath>
    <value><li>Y</li><li>z</li></value>
  </Operation>""")
        pack, warnings = self.reference.build()
        gun = plain(self.gun(pack))
        self.assertEqual(gun["label"], "new")
        self.assertEqual(gun["tags"], ["x", "Y", "z"])
        self.assertEqual(gun["@source"], "Core/Defs/things.xml")
        self.assertEqual(warnings.lines, [])

    def test_add_append_prepend_and_a_new_top_level_def(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="Verse.PatchOperationAdd">
    <xpath>Defs/ThingDef[defName="Gun"]/tags</xpath>
    <value><li>z</li></value>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>Defs/ThingDef[defName="Gun"]/tags</xpath>
    <order>Prepend</order>
    <value><li>a</li><li>b</li></value>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>/Defs</xpath>
    <value><ThingDef ParentName="Base"><defName>Patched</defName></ThingDef></value>
  </Operation>""")
        self.reference.defs(ROYALTY, "more.xml", "<ThingDef><defName>Royal</defName></ThingDef>")
        pack, warnings = self.reference.build()
        self.assertEqual(plain(self.gun(pack))["tags"], ["a", "b", "x", "y", "z"])
        # LoadedModManager.patchedDefs come after every mod's defs and inherit like any node.
        self.assertEqual(names(pack, "ThingDef"), ["Gun", "Royal", "Patched"])
        patched = plain(by_name(pack, "ThingDef")["Patched"].json)
        self.assertEqual(patched["@source"], "Royalty/Patches/p.xml")
        self.assertEqual(patched["recipeMaker"], {"workSpeedStat": "GeneralLaborSpeed"})
        self.assertEqual(warnings.lines, [])

    def test_attribute_set_makes_a_def_inherit(self):
        # Royalty/Patches/Recipes_Prosthetics.xml's pattern: set ParentName, then add a member.
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationAttributeSet">
    <xpath>/Defs/ThingDef[defName="Gun"]</xpath>
    <attribute>ParentName</attribute>
    <value>Base</value>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>/Defs/ThingDef[defName="Gun"]</xpath>
    <value><recipeMaker><researchPrerequisite>Gunsmithing</researchPrerequisite></recipeMaker></value>
  </Operation>""")
        pack, warnings = self.reference.build()
        gun = plain(self.gun(pack))
        self.assertEqual(gun["recipeMaker"],
                         {"workSpeedStat": "GeneralLaborSpeed", "researchPrerequisite": "Gunsmithing"})
        self.assertNotIn("@ParentName", gun)
        self.assertEqual(warnings.lines, [])

    def test_attribute_set_on_a_list_item_and_an_unsupported_predicate(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationAttributeSet">
    <xpath>/Defs/ThingDef[@Name!="Base"]</xpath>
    <attribute>Name</attribute>
    <value>Renamed</value>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "unsupported xpath"):
            self.reference.build()
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationAttributeSet">
    <xpath>/Defs/ThingDef[defName="Gun"]/tags/li[1]</xpath>
    <attribute>Class</attribute>
    <value>Tag</value>
  </Operation>""")
        pack, _ = self.reference.build()
        self.assertEqual(plain(self.gun(pack))["tags"], [{"@Class": "Tag", "#text": "x"}, "y"])

    def test_patch_matching_nothing_warns_unless_success_says_otherwise(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Missing"]/label</xpath>
    <value><label>new</label></value>
  </Operation>
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Missing"]/label</xpath>
    <success>Always</success>
    <value><label>new</label></value>
  </Operation>
  <Operation Class="PatchOperationAttributeSet">
    <xpath>/Defs/ThingDef[defName="Gun"]</xpath>
    <success>Invert</success>
    <attribute>Note</attribute>
    <value>set anyway</value>
  </Operation>""")
        pack, warnings = self.reference.build()
        self.assertEqual(plain(self.gun(pack))["label"], "old")
        self.assertEqual(plain(self.gun(pack))["@Note"], "set anyway")
        self.assertEqual(warnings.lines, [
            "Royalty/Patches/p.xml: [Royalty] patch operation "
            'PatchOperationReplace(/Defs/ThingDef[defName="Missing"]/label) failed',
            "Royalty/Patches/p.xml: [Royalty] patch operation "
            'PatchOperationAttributeSet(/Defs/ThingDef[defName="Gun"])(Note) failed',
        ])

    def test_unsupported_operation_class_or_member_fails(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationAttributeRemove">
    <xpath>/Defs/ThingDef[defName="Gun"]</xpath>
    <attribute>Name</attribute>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "PatchOperationAttributeRemove is not supported"):
            self.reference.build()
        # A mod assembly's operation exists only when that assembly is loaded.
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="CombatExtended.PatchOperationMakeGunCECompatible">
    <defName>Gun</defName>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "CombatExtended.PatchOperationMakeGunCECompatible is not supported"):
            self.reference.build()
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Gun"]/label</xpath>
    <value><label>new</label></value>
    <order>Prepend</order>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "PatchOperationReplace has no member order"):
            self.reference.build()

    def test_patch_file_or_element_of_the_wrong_kind_is_skipped(self):
        self.reference.patch(ROYALTY, "a.xml", """
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Gun"]/label</xpath>
    <value><label>skipped</label></value>
  </Operation>""", root="Defs")
        self.reference.patch(ROYALTY, "b.xml", """
  <Thing>not an operation</Thing>
  <Operation Class="PatchOperationReplace">
    <xpath>/Defs/ThingDef[defName="Gun"]/label</xpath>
    <value><label>applied</label></value>
  </Operation>""")
        pack, warnings = self.reference.build()
        self.assertEqual(plain(self.gun(pack))["label"], "applied")
        self.assertEqual(warnings.lines, ["Royalty/Patches/a.xml: unexpected document element Defs, expected Patch",
                                          "Royalty/Patches/b.xml: unexpected element Thing, expected Operation"])


class XPathTest(unittest.TestCase):
    def setUp(self):
        self.root = xmldoc.parse(b"""<Defs>
  <ThingDef><defName>A</defName><tags><li>1</li><li>2</li></tags></ThingDef>
  <ThingDef><defName>B</defName><tags><li>3</li></tags></ThingDef>
  <StatDef><defName>A</defName></StatDef>
</Defs>""", "test")

    def texts(self, xpath):
        return [node.inner_text() for node in XPath(xpath).select(self.root)]

    def test_vanilla_forms(self):
        self.assertEqual(self.texts('/Defs/ThingDef[defName="A"]/defName'), ["A"])
        self.assertEqual(self.texts("Defs/ThingDef[defName='B']/tags/li"), ["3"])
        self.assertEqual(self.texts("/Defs/ThingDef/tags/li[2]"), ["2"])
        self.assertEqual(self.texts("/Defs/ThingDef/tags/li[1]"), ["1", "3"])
        self.assertEqual(self.texts("/Defs/ThingDef[defName=\"A\"][1]/defName"), ["A"])
        self.assertEqual(len(XPath("/Defs").select(self.root)), 1)
        self.assertEqual(self.texts("/Things/ThingDef"), [])
        self.assertEqual(self.texts('/Defs/ThingDef[defName="C"]'), [])

    def test_unsupported_forms_fail(self):
        # tools/defs/test_xpath.py covers the supported forms; these stay outside the subset.
        for text in ("/Defs/ThingDef/..", "", "/", "/Defs/ThingDef[position()=1]", "/Defs/ThingDef[defName and label]",
                     "/Defs/ThingDef[defName!='A']", "/Defs/ThingDef/node()", "ancestor::Defs",
                     "/Defs/ThingDef[starts-with(defName,'A')]", "/Defs/ThingDef[1.5]", "/Defs/x:ThingDef",
                     "/Defs/ThingDef[not(label)]", "/Defs/ThingDef[/Defs]"):
            with self.assertRaisesRegex(BuildError, "unsupported xpath", msg=text):
                XPath(text)


class MayRequireTest(SyntheticCase):
    def setUp(self):
        super().setUp()
        self.reference.defs(CORE, "a.xml", """
  <ThingDef MayRequire="Ludeon.RimWorld.Royalty"><defName>NeedsRoyalty</defName></ThingDef>
  <ThingDef MayRequire="Ludeon.RimWorld.Royalty, Ludeon.RimWorld.Ideology"><defName>NeedsBoth</defName></ThingDef>
  <ThingDef MayRequireAnyOf="Ludeon.RimWorld.Royalty,Ludeon.RimWorld.Ideology"><defName>NeedsEither</defName></ThingDef>
  <ThingDef>
    <defName>Plain</defName>
    <label MayRequire="Ludeon.RimWorld.Royalty">royal label</label>
    <description MayRequireAnyOf="Ludeon.RimWorld.Ideology">ideological</description>
    <tags>
      <li MayRequire="Ludeon.RimWorld.Royalty">royal</li>
      <li>common</li>
      <li MayRequireAnyOf="Ludeon.RimWorld.Royalty,Ludeon.RimWorld.Ideology">either</li>
    </tags>
    <costs><Steel MayRequire="Ludeon.RimWorld.Royalty">1</Steel><Wood>2</Wood></costs>
    <onlyRoyal><li MayRequire="Ludeon.RimWorld.Royalty">r</li></onlyRoyal>
  </ThingDef>
  <ThingDef Name="RoyalBase" Abstract="True" MayRequire="Ludeon.RimWorld.Royalty"><label>royal base</label></ThingDef>
  <ThingDef ParentName="RoyalBase"><defName>RoyalChild</defName></ThingDef>""")

    def test_dropped_without_the_required_mods(self):
        pack, warnings = self.reference.build(package_ids=(CORE,))
        self.assertEqual(names(pack, "ThingDef"), ["Plain", "RoyalChild"])
        plain_def = plain(by_name(pack, "ThingDef")["Plain"].json)
        self.assertEqual(plain_def, {"@source": "Core/Defs/a.xml", "defName": "Plain", "tags": ["common"],
                                     "costs": {"Wood": "2"}, "onlyRoyal": []})
        # XmlInheritance.TryRegister skips a parent whose MayRequire fails.
        self.assertEqual(plain(by_name(pack, "ThingDef")["RoyalChild"].json), {"@source": "Core/Defs/a.xml",
                                                                               "defName": "RoyalChild"})
        self.assertEqual(warnings.lines,
                         ["Core/Defs/a.xml: ThingDef RoyalChild: could not find parent node named 'RoyalBase'"])

    def test_kept_with_the_required_mods_and_the_attributes_are_absent(self):
        pack, warnings = self.reference.build(package_ids=(CORE, ROYALTY))
        self.assertEqual(names(pack, "ThingDef"), ["NeedsRoyalty", "NeedsEither", "Plain", "RoyalChild"])
        plain_def = plain(by_name(pack, "ThingDef")["Plain"].json)
        self.assertEqual(plain_def, {"@source": "Core/Defs/a.xml", "defName": "Plain", "label": "royal label",
                                     "tags": ["royal", "common", "either"], "costs": {"Steel": "1", "Wood": "2"},
                                     "onlyRoyal": ["r"]})
        self.assertEqual(plain(by_name(pack, "ThingDef")["RoyalChild"].json)["label"], "royal base")
        self.assertEqual(warnings.lines, [])
        self.reference.add_mod(IDEOLOGY, "Ideology")
        pack, _ = self.reference.build(package_ids=(CORE, ROYALTY, IDEOLOGY))
        self.assertEqual(names(pack, "ThingDef"), ["NeedsRoyalty", "NeedsBoth", "NeedsEither", "Plain", "RoyalChild"])
        self.assertEqual(plain(by_name(pack, "ThingDef")["Plain"].json)["description"], "ideological")


class ConversionTest(unittest.TestCase):
    def test_text_and_empty_elements(self):
        self.assertEqual(convert("<a>x</a>"), "x")
        self.assertEqual(convert("<a/>"), "")
        self.assertEqual(convert("<a>  spaced  </a>"), "  spaced  ")
        self.assertEqual(convert("<a><![CDATA[<raw>]]></a>"), "<raw>")

    def test_attributes_with_text(self):
        self.assertEqual(members(convert('<a K="v" L="w">x</a>')), [("@K", "v"), ("@L", "w"), ("#text", "x")])
        self.assertEqual(members(convert('<a K="v"/>')), [("@K", "v")])
        self.assertEqual(members(convert('<a IsNull="True"/>')), [("@IsNull", "True")])

    def test_li_arrays(self):
        self.assertEqual(plain(convert("<a><li>1</li><li>2</li></a>")), ["1", "2"])
        self.assertEqual(plain(convert('<a><li><x>1</x></li><li Class="C"/></a>')), [{"x": "1"}, {"@Class": "C"}])
        self.assertEqual(plain(convert("<a><li><li>1</li></li></a>")), [["1"]])
        # Attributes on the list element make it an object with li members.
        self.assertEqual(members(convert('<a K="v"><li>1</li></a>')), [("@K", "v"), ("li", "1")])
        # A mix of li and named children is an object too.
        self.assertEqual(members(convert("<a><li>1</li><b>2</b></a>")), [("li", "1"), ("b", "2")])

    def test_text_beside_child_elements_stays(self):
        # A patch that adds <ArmorRating_Sharp>6</ArmorRating_Sharp> inside <ArmorRating_Sharp>0.5</...>.
        self.assertEqual(members(convert("<ArmorRating_Sharp>0.5<ArmorRating_Sharp>6</ArmorRating_Sharp>"
                                         "</ArmorRating_Sharp>")),
                         [("#text", "0.5"), ("ArmorRating_Sharp", "6")])
        self.assertEqual(members(convert('<a K="v">t<li>1</li></a>')), [("@K", "v"), ("#text", "t"), ("li", "1")])

    def test_objects_keep_duplicates_in_document_order_with_attributes_first(self):
        converted = convert('<a K="v"><b>1</b><c>2</c><b>3</b></a>')
        self.assertEqual(members(converted), [("@K", "v"), ("b", "1"), ("c", "2"), ("b", "3")])
        self.assertEqual(converted.get("b"), "1")

    def test_pipeline_attributes_are_stripped_everywhere(self):
        converted = convert('<a Name="n" ParentName="p" Abstract="True" Inherit="False" '
                            'MayRequire="ludeon.rimworld" MayRequireAnyOf="ludeon.rimworld" Class="C">'
                            '<b Inherit="False" Class="D">1</b></a>')
        self.assertEqual(members(converted), [("@Class", "C"), ("b", {"@Class": "D", "#text": "1"})])


class TypeResolutionTest(SyntheticCase):
    def test_element_name_class_attribute_and_case(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef><defName>ByName</defName></ThingDef>
  <thingDef><defName>ByCase</defName></thingDef>
  <PawnKindDef><defName>Kind</defName></PawnKindDef>
  <PawnKindDef Class="CreepJoinerFormKindDef"><defName>FormByAttribute</defName></PawnKindDef>
  <CreepJoinerFormKindDef><defName>FormByName</defName></CreepJoinerFormKindDef>
  <ThingDef Class="ThingDef"><defName>SameClass</defName></ThingDef>
  <PawnKindDef Name="Base" Abstract="True" Class="CreepJoinerFormKindDef"/>
  <PawnKindDef ParentName="Base"><defName>ParentClass</defName></PawnKindDef>
  <SoundDef><defName>Noise</defName></SoundDef>
  <SoundDef><defName>Noise</defName></SoundDef>
  <NotAType><defName>Unknown</defName></NotAType>
  <NotAType><defName>UnknownAgain</defName></NotAType>
  <CompProperties><defName>NotADef</defName></CompProperties>
  <BuildableDef><defName>Abstract</defName></BuildableDef>""")
        pack, warnings = self.reference.build()
        self.assertEqual(names(pack, "ThingDef"), ["ByName", "ByCase", "SameClass"])
        self.assertEqual(names(pack, "PawnKindDef"), ["Kind", "FormByAttribute", "FormByName", "ParentClass"])
        kinds = by_name(pack, "PawnKindDef")
        self.assertIsNone(kinds["Kind"].json.get("@Class"))
        self.assertEqual(members(kinds["FormByAttribute"].json)[:2], [("@source", "Core/Defs/a.xml"),
                                                                       ("@Class", "CreepJoinerFormKindDef")])
        self.assertEqual(kinds["FormByName"].json.get("@Class"), "CreepJoinerFormKindDef")
        # RecursiveNodeCopyOverwriteElements replaces the parent's attributes with the child's.
        self.assertIsNone(kinds["ParentClass"].json.get("@Class"))
        self.assertEqual(by_name(pack, "ThingDef")["SameClass"].json.get("@Class"), "ThingDef")
        self.assertEqual(pack.skipped_def_types, {"SoundDef": 2})
        self.assertEqual(pack.def_counts(), {"ThingDef": 3, "PawnKindDef": 4, "StatDef": 0})
        # The game logs each unknown type once (Log.ErrorOnce) and skips the def without counting it.
        self.assertEqual(warnings.lines, [
            "Core/Defs/a.xml: NotAType Unknown: type NotAType is not a Def type or could not be found",
            "Core/Defs/a.xml: CompProperties NotADef: type CompProperties is not a Def type or could not be found",
            "Core/Defs/a.xml: BuildableDef Abstract: type BuildableDef is abstract",
        ])

    def test_alien_race_keeps_the_inherited_combat_definition(self):
        self.reference.defs(CORE, "races.xml", """
  <ThingDef Name="PawnBase" Abstract="True"><race><intelligence>Humanlike</intelligence></race></ThingDef>
  <AlienRace.ThingDef_AlienRace ParentName="PawnBase">
    <defName>TestAlien</defName>
    <race><body>TestBody</body></race>
    <statBases><VacuumResistance>0.5</VacuumResistance></statBases>
    <comps><li Class="ExampleCosmetics"><compClass>ExampleRenderer</compClass></li></comps>
    <alienRace><generalSettings><alienPartGenerator /></generalSettings></alienRace>
  </AlienRace.ThingDef_AlienRace>
  <PawnKindDef><defName>TestAlienSoldier</defName><race>TestAlien</race></PawnKindDef>""")
        pack, warnings = self.reference.build()
        alien = by_name(pack, "ThingDef")["TestAlien"].json
        self.assertIsNone(alien.get("@Class"))
        self.assertIsNone(alien.get("alienRace"))
        self.assertEqual(alien.get("race").get("body"), "TestBody")
        self.assertEqual(alien.get("race").get("intelligence"), "Humanlike")
        self.assertEqual(alien.get("statBases").get("VacuumResistance"), "0.5")
        self.assertEqual(alien.get("comps")[0].get("@Class"), "ExampleCosmetics")
        self.assertFalse(warnings.lines)

    def test_read_pack_def_types(self):
        text = "#define RWSIM_PACK_DEF_TYPES(X) \\\n  X(ThingDef)   \\\n  X(StatDef)\n\nX(NotListed)\n"
        self.assertEqual(build_pack.read_pack_def_types(text), ["ThingDef", "StatDef"])
        with self.assertRaisesRegex(BuildError, "twice"):
            build_pack.read_pack_def_types("#define RWSIM_PACK_DEF_TYPES(X) X(A) X(A)\n")
        with self.assertRaisesRegex(BuildError, "not defined"):
            build_pack.read_pack_def_types("#define OTHER(X) X(A)\n")
        def_fwd = (build_pack.REPO_ROOT / build_pack.DEF_FWD_PATH).read_text(encoding="utf-8")
        real = build_pack.read_pack_def_types(def_fwd)
        self.assertIn("ThingDef", real)
        self.assertEqual(len(real), len(set(real)))


class WriterTest(SyntheticCase):
    def test_two_runs_are_byte_identical_and_the_layout_is_fixed(self):
        self.reference.defs(CORE, "a.xml", """
  <ThingDef><defName>Gun</defName><label>fusil élégant</label><tags><li>a</li></tags></ThingDef>
  <SoundDef><defName>Noise</defName></SoundDef>""")
        first = Path(self.temporary.name) / "first.json"
        second = Path(self.temporary.name) / "second.json"
        build_pack.write_pack(self.reference.build()[0], first)
        build_pack.write_pack(self.reference.build()[0], second)
        self.assertEqual(first.read_bytes(), second.read_bytes())
        text = first.read_text(encoding="utf-8")
        self.assertIn('"label":"fusil élégant"', text)
        self.assertEqual(text.splitlines()[:5], [
            "{",
            '  "format": "rwsim-defs-1",',
            '  "game_version": "1.6.0 rev1",',
            '  "assembly_version": "1.6.0.1",',
            '  "mods": ["ludeon.rimworld", "ludeon.rimworld.royalty"],',
        ])
        data = json.loads(text)
        self.assertEqual(list(data), ["format", "game_version", "assembly_version", "mods", "source_hash", "defs",
                                      "skipped_def_types"])
        self.assertEqual(list(data["defs"]), list(DEF_TYPES))
        self.assertEqual(data["defs"]["StatDef"], [])
        self.assertEqual(data["defs"]["ThingDef"], [{"@source": "Core/Defs/a.xml", "defName": "Gun",
                                                     "label": "fusil élégant", "tags": ["a"]}])
        self.assertEqual(data["skipped_def_types"], {"SoundDef": 1})
        self.assertEqual(build_pack.embedded_source_hash(first), data["source_hash"])
        self.assertEqual(len(data["source_hash"]), 64)


class MainTest(SyntheticCase):
    """build_pack.main over a synthetic tree with every vanilla mod folder, as check.sh runs it."""

    def setUp(self):
        super().setUp()
        self.reference = Reference(Path(self.temporary.name) / "reference", mods=tuple(VANILLA_FOLDERS.items()))
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Gun</defName></ThingDef>")
        self.out = Path(self.temporary.name) / "packs" / "vanilla.json"
        self.manifest = Path(self.temporary.name) / "manifest.json"

    def run_main(self, *flags):
        stdout, stderr = io.StringIO(), io.StringIO()
        status = build_pack.main(["--reference", str(self.reference.root), "--out", str(self.out),
                                  "--manifest", str(self.manifest), *flags], stdout, stderr)
        return status, stdout.getvalue(), stderr.getvalue()

    def test_staleness_and_manifest_comparison(self):
        status, out, err = self.run_main()
        self.assertEqual(status, 1)
        self.assertIn(f"build_pack: wrote {self.out}: 1 defs in ", out)
        self.assertIn(" types, 0 defs of 0 unregistered types skipped, 0 warnings, ", out)
        self.assertIn(f"{self.manifest} does not exist", err)
        self.assertIn("rerun with --update-manifest", err)
        self.assertFalse(self.manifest.exists())

        status, out, err = self.run_main("--update-manifest")
        self.assertEqual((status, err), (0, ""))
        self.assertIn(f"build_pack: wrote {self.manifest}", out)
        manifest = json.loads(self.manifest.read_text(encoding="utf-8"))
        self.assertEqual(manifest["pack"], str(self.out))
        self.assertEqual(manifest["mods"], list(build_pack.VANILLA_MODS))
        self.assertEqual(manifest["def_counts"]["ThingDef"], 1)
        self.assertEqual(manifest["skipped_def_types"], {})
        self.assertEqual(manifest["source_hash"], build_pack.embedded_source_hash(self.out))
        written = self.out.stat().st_mtime_ns

        # Same inputs: the pack is left alone and still compared with the manifest.
        status, out, err = self.run_main()
        self.assertEqual((status, err), (0, ""))
        self.assertIn(f"build_pack: {self.out} is up to date (source_hash {manifest['source_hash'][:12]})", out)
        self.assertEqual(self.out.stat().st_mtime_ns, written)

        # --force regenerates the same bytes.
        before = self.out.read_bytes()
        status, out, _ = self.run_main("--force")
        self.assertEqual(status, 0)
        self.assertIn("build_pack: wrote", out)
        self.assertEqual(self.out.read_bytes(), before)

        # A changed input regenerates the pack, and the manifest no longer matches.
        self.reference.defs(CORE, "a.xml", "<ThingDef><defName>Gun</defName></ThingDef>"
                                           "<ThingDef><defName>Knife</defName></ThingDef>")
        status, out, err = self.run_main()
        self.assertEqual(status, 1)
        self.assertIn("build_pack: wrote", out)
        self.assertIn(f"build_pack: error: {self.manifest} does not match the generated pack:", err)
        self.assertIn("  def_counts.ThingDef: manifest 1, generated 2", err)
        self.assertIn("  source_hash: manifest ", err)
        self.assertNotIn("game_version:", err)
        self.assertEqual(json.loads(self.manifest.read_text(encoding="utf-8")), manifest)

        status, out, err = self.run_main("--update-manifest")
        self.assertEqual((status, err), (0, ""))
        self.assertIn(f"build_pack: updated {self.manifest}", out)
        self.assertEqual(json.loads(self.manifest.read_text(encoding="utf-8"))["def_counts"]["ThingDef"], 2)

    def test_errors_are_reported_and_fail(self):
        self.reference.defs(CORE, "b.xml", "<ThingDef><label>no name</label></ThingDef>")
        status, out, err = self.run_main("--update-manifest")
        self.assertEqual((status, out), (1, ""))
        self.assertIn("build_pack: error: Core/Defs/b.xml: ThingDef: the def has no defName", err)
        self.assertFalse(self.out.exists())


BIOTECH = "ludeon.rimworld.biotech"
# The def types GeneDefGenerator.ImpliedGeneDefs reads and writes.
GENE_DECOMPILE = {
    "Verse/GeneDef.cs": "namespace Verse;\n\npublic class GeneDef : Def\n{\n}\n",
    "RimWorld/SkillDef.cs": "namespace RimWorld;\n\npublic class SkillDef : Def\n{\n}\n",
    "RimWorld/ChemicalDef.cs": "namespace RimWorld;\n\npublic class ChemicalDef : Def\n{\n}\n",
    "RimWorld/GeneTemplateDef.cs": "namespace RimWorld;\n\npublic class GeneTemplateDef : Def\n{\n}\n",
}
GENE_TEMPLATES = """
<GeneTemplateDef Name="AptitudeBase" Abstract="True">
  <exclusionTagPrefix>Aptitude</exclusionTagPrefix>
  <geneTemplateType>Skill</geneTemplateType>
  <displayCategory>Aptitudes</displayCategory>
  <selectionWeight>0.2</selectionWeight>
</GeneTemplateDef>
<GeneTemplateDef ParentName="AptitudeBase">
  <defName>AptitudeRemarkable</defName>
  <label>great {0}</label>
  <aptitudeOffset>8</aptitudeOffset>
  <passionModType>AddOneLevel</passionModType>
  <displayOrderOffset>30</displayOrderOffset>
  <biostatCpx>2</biostatCpx>
  <biostatMet>-3</biostatMet>
</GeneTemplateDef>
<GeneTemplateDef>
  <defName>Dependency</defName>
  <label>{0} dependency</label>
  <geneClass>Gene_ChemicalDependency</geneClass>
  <geneTemplateType>Chemical</geneTemplateType>
  <addictionChanceFactor>0</addictionChanceFactor>
  <minAgeActive>13</minAgeActive>
  <chemicalBiostatOverrides>
    <li><chemical>Alcohol</chemical><biostatMet>3</biostatMet><biostatArc>1</biostatArc></li>
  </chemicalBiostatOverrides>
  <biostatCpx>1</biostatCpx>
  <biostatMet>4</biostatMet>
</GeneTemplateDef>
<GeneTemplateDef>
  <defName>Immune</defName>
  <label>{0} impervious</label>
  <geneTemplateType>Chemical</geneTemplateType>
  <addictionChanceFactor>0</addictionChanceFactor>
  <displayOrderOffset>20</displayOrderOffset>
</GeneTemplateDef>
<GeneTemplateDef>
  <defName>Resistant</defName>
  <label>{0} resistant</label>
  <geneTemplateType>Chemical</geneTemplateType>
  <addictionChanceFactor>0.5</addictionChanceFactor>
</GeneTemplateDef>"""


class ImpliedGeneTest(SyntheticCase):
    def setUp(self):
        super().setUp()
        for relative, text in GENE_DECOMPILE.items():
            (self.reference.root / "Assembly-CSharp" / relative).write_text(text, encoding="utf-8")
        self.reference.add_mod(BIOTECH, "Biotech")
        self.reference.defs(CORE, "Skills.xml",
                            "<SkillDef><defName>Shooting</defName><label>shooting</label></SkillDef>\n"
                            "<SkillDef><defName>Melee</defName><label>melee</label></SkillDef>")
        self.reference.defs(CORE, "Chemicals.xml",
                            "<ChemicalDef><defName>Alcohol</defName><label>alcohol</label></ChemicalDef>\n"
                            "<ChemicalDef><defName>Luciferium</defName><label>luciferium</label>"
                            "<generateAddictionGenes>false</generateAddictionGenes></ChemicalDef>\n"
                            "<ChemicalDef><defName>GoJuice</defName><label>go-juice</label>"
                            "<geneOverdoseChanceFactorImmune>0.5</geneOverdoseChanceFactorImmune>"
                            "<geneToleranceBuildupFactorResist>0.75</geneToleranceBuildupFactorResist></ChemicalDef>")
        self.reference.defs(CORE, "Genes.xml", "<GeneDef><defName>Robust</defName></GeneDef>")
        self.reference.defs(CORE, "Templates.xml", GENE_TEMPLATES)

    def build_genes(self, package_ids=(CORE, ROYALTY, BIOTECH)):
        pack, warnings = self.reference.build(package_ids, ("SkillDef", "GeneDef"))
        self.assertEqual(warnings.lines, [])
        return pack

    def test_each_template_over_the_skills_or_the_addictive_chemicals_after_the_xml_genes(self):
        pack = self.build_genes()
        self.assertEqual(names(pack, "GeneDef"), [
            "Robust", "AptitudeRemarkable_Shooting", "AptitudeRemarkable_Melee", "Dependency_Alcohol",
            "Dependency_GoJuice", "Immune_Alcohol", "Immune_GoJuice", "Resistant_Alcohol", "Resistant_GoJuice"])
        # The source types are read but, being unregistered, counted as skipped.
        self.assertEqual(pack.skipped_def_types, {"ChemicalDef": 3, "GeneTemplateDef": 4})

    def test_members_follow_get_from_template(self):
        genes = by_name(self.build_genes(), "GeneDef")
        # Melee is SkillDef 1: display order 1 * 1000 + 30.
        self.assertEqual(members(genes["AptitudeRemarkable_Melee"].json), [
            ("@source", "ImpliedDefs"), ("defName", "AptitudeRemarkable_Melee"), ("geneClass", "Gene"),
            ("label", "great melee"), ("selectionWeight", "0.2"), ("biostatCpx", "2"), ("biostatMet", "-3"),
            ("displayCategory", "Aptitudes"), ("displayOrderInCategory", "1030"), ("minAgeActive", "0"),
            ("exclusionTags", ["Aptitude_Melee"]), ("aptitudes", {"Melee": "8"}),
            ("passionMod", {"skill": "Melee", "modType": "AddOneLevel"})])
        # The Alcohol override replaces the met and arc biostats; a dependency
        # gene keeps the overdose and tolerance defaults.
        self.assertEqual(members(genes["Dependency_Alcohol"].json), [
            ("@source", "ImpliedDefs"), ("defName", "Dependency_Alcohol"), ("geneClass", "Gene_ChemicalDependency"),
            ("label", "alcohol dependency"), ("selectionWeight", "1"), ("biostatCpx", "1"), ("biostatMet", "3"),
            ("biostatArc", "1"), ("displayOrderInCategory", "0"), ("minAgeActive", "13"), ("chemical", "Alcohol"),
            ("addictionChanceFactor", "0")])
        # GoJuice is ChemicalDef 2 (Luciferium keeps its index though it makes no genes).
        self.assertEqual(plain(genes["Dependency_GoJuice"].json)["displayOrderInCategory"], "2000")
        immune = plain(genes["Immune_GoJuice"].json)
        self.assertEqual((immune["displayOrderInCategory"], immune["overdoseChanceFactor"],
                          immune["toleranceBuildupFactor"]), ("2020", "0.5", "1"))
        resistant = plain(genes["Resistant_GoJuice"].json)
        self.assertEqual((resistant["overdoseChanceFactor"], resistant["toleranceBuildupFactor"]), ("1", "0.75"))

    def test_none_without_biotech(self):
        self.assertEqual(names(self.build_genes((CORE, ROYALTY)), "GeneDef"), ["Robust"])

    def test_a_name_taken_by_an_xml_gene_fails(self):
        self.reference.defs(CORE, "Genes.xml", "<GeneDef><defName>Immune_GoJuice</defName></GeneDef>")
        with self.assertRaisesRegex(BuildError, "Immune_GoJuice"):
            self.reference.build((CORE, ROYALTY, BIOTECH), ("SkillDef", "GeneDef"))


MOD = "test.mymod"
LOAD_FOLDERS = """<?xml version="1.0" encoding="utf-8"?>
<loadFolders>
  <v1.5><li>Old</li></v1.5>
  <v1.6>
    <li>/</li>
    <li IfModActive="Ludeon.RimWorld.Royalty">Royalty</li>
    <li IfModActive="Ludeon.RimWorld.Ideology">Ideology</li>
    <li IfModNotActive="Ludeon.RimWorld.Royalty">NoRoyalty</li>
    <li IfModActiveAll="Ludeon.RimWorld.Royalty, Ludeon.RimWorld">Both</li>
  </v1.6>
</loadFolders>
"""


class ModFolderCase(SyntheticCase):
    """A mod outside Data/ with About.xml's name, a LoadFolders.xml and conditional folders."""

    def setUp(self):
        super().setUp()
        self.mod = Path(self.temporary.name) / "Mods" / "my-mod-checkout"
        self.write("About/About.xml", '<?xml version="1.0" encoding="utf-8"?>\n<ModMetaData><name>My Mod</name>'
                                      "<packageId>Test.MyMod</packageId></ModMetaData>\n")
        self.write("LoadFolders.xml", LOAD_FOLDERS)

    def write(self, relative, text):
        path = self.mod / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def defs(self, folder, name, body):
        """A Defs file in the load folder `folder` ("" for the mod's root)."""
        return self.write(f"{folder}/Defs/{name}".lstrip("/"), f"<Defs>{body}</Defs>")

    def inputs(self, assemblies=()):
        return Inputs(self.reference.root, (CORE, ROYALTY, MOD), DEF_TYPES, mod_folders={MOD: self.mod},
                      assemblies=assemblies)

    def build(self, assemblies=()):
        warnings = Warnings(io.StringIO())
        return build(self.inputs(assemblies), warnings), warnings


class LoadFolderTest(ModFolderCase):
    def test_folders_follow_the_version_and_conditions_highest_priority_first(self):
        mod = self.inputs().mods[2]
        self.assertEqual((mod.package_id, mod.name, mod.load_order), (MOD, "My Mod", 2))
        self.assertEqual(mod.load_folders, [self.mod / "Both", self.mod / "Royalty", self.mod])

    def test_version_choice(self):
        active = ActiveMods((CORE,))
        self.write("LoadFolders.xml", "<loadFolders><v1.4><li>A</li></v1.4><v1.6.0><li>B</li></v1.6.0>"
                                      "<default><li>C</li></default><v2.0><li>D</li></v2.0></loadFolders>")
        # The game's exact version string, else the highest defined version not above it, else default.
        self.assertEqual(build_pack.load_folders(self.mod, "1.6.0", active), [self.mod / "B"])
        self.assertEqual(build_pack.load_folders(self.mod, "1.5.3", active), [self.mod / "A"])
        self.assertEqual(build_pack.load_folders(self.mod, "1.3", active), [self.mod / "C"])
        self.write("LoadFolders.xml", "<loadFolders><v1.6><li>\\</li><li>Sub\\Dir</li></v1.6></loadFolders>")
        self.assertEqual(build_pack.load_folders(self.mod, "1.6.0", active), [self.mod / "Sub/Dir", self.mod])

    def test_version_folders_without_load_folders_are_not_modelled(self):
        (self.mod / "LoadFolders.xml").unlink()
        self.assertEqual(build_pack.load_folders(self.mod, "1.6.0", ActiveMods((CORE,))), [self.mod])
        (self.mod / "1.6").mkdir()
        with self.assertRaisesRegex(BuildError, "without a LoadFolders.xml are not modelled"):
            build_pack.load_folders(self.mod, "1.6.0", ActiveMods((CORE,)))

    def test_assets_by_folder_priority_and_a_shadowed_path_loads_once(self):
        self.defs("", "a.xml", "<ThingDef><defName>RootA</defName></ThingDef>")
        self.defs("", "shared.xml", "<ThingDef><defName>RootShared</defName></ThingDef>")
        self.defs("Royalty", "shared.xml", "<ThingDef><defName>RoyalShared</defName></ThingDef>")
        self.defs("Ideology", "b.xml", "<ThingDef><defName>Inactive</defName></ThingDef>")
        self.defs("Both", "z.xml", "<ThingDef><defName>BothZ</defName></ThingDef>")
        self.write("Royalty/Patches/p.xml", "<Patch><Operation Class=\"PatchOperationTest\">"
                                            "<xpath>Defs/ThingDef[defName=\"Nothing\"]</xpath></Operation></Patch>")
        self.reference.defs(CORE, "core.xml", "<ThingDef><defName>CoreDef</defName></ThingDef>")
        pack, warnings = self.build()
        self.assertEqual(names(pack, "ThingDef"), ["CoreDef", "BothZ", "RoyalShared", "RootA"])
        self.assertEqual([by_name(pack, "ThingDef")[n].json.get("@source") for n in ("BothZ", "RoyalShared")],
                         ["My Mod/Both/Defs/z.xml", "My Mod/Royalty/Defs/shared.xml"])
        # The failure message names the mod by ModMetaData.Name.
        self.assertEqual(warnings.lines, ["My Mod/Royalty/Patches/p.xml: [My Mod] patch operation "
                                          'PatchOperationTest(Defs/ThingDef[defName="Nothing"]) failed'])

    def test_the_hash_covers_the_loaded_folders_only(self):
        self.defs("Royalty", "a.xml", "<ThingDef><defName>A</defName></ThingDef>")
        before = self.inputs().source_hash
        self.defs("Ideology", "a.xml", "<ThingDef><defName>Ignored</defName></ThingDef>")
        self.assertEqual(self.inputs().source_hash, before)
        self.defs("Royalty", "a.xml", "<ThingDef><defName>Changed</defName></ThingDef>")
        self.assertNotEqual(self.inputs().source_hash, before)

    def test_mismatched_package_id_fails(self):
        with self.assertRaisesRegex(BuildError, "package id test.mymod, expected other.mod"):
            build_pack.active_mods(self.reference.root / "Data", (CORE, "other.mod"), {"other.mod": self.mod})


class SourceAssemblyTest(ModFolderCase):
    def setUp(self):
        super().setUp()
        project = self.write("Source/Proj/Proj.csproj", """<Project Sdk="Microsoft.NET.Sdk">
  <ItemGroup><Compile Remove="Skip\\**" /><None Remove="Other.cs" /></ItemGroup>
  <ItemGroup><Compile Remove="Other.cs;Dir\\Also.cs" /></ItemGroup>
</Project>""")
        self.write("Source/Proj/Defs.cs", "namespace MyMod;\n\npublic class MyDef : Def\n{\n}\n"
                                          "public class MyThingDef : ThingDef\n{\n}\n")
        for skipped in ("Skip/A.cs", "Other.cs", "Dir/Also.cs", "bin/B.cs", "obj/C.cs"):
            self.write(f"Source/Proj/{skipped}", "namespace MyMod;\npublic class Unwanted : Def { }\n")
        self.assembly = SourceAssembly(project, MOD, {})

    def test_files_are_the_projects_compile_items(self):
        folder = self.mod / "Source" / "Proj"
        self.assertEqual([p.relative_to(folder).as_posix() for p in self.assembly.source_files()], ["Defs.cs"])
        self.assertEqual([label for label, _ in self.assembly.hash_files()],
                         ["test.mymod/Proj.csproj", "test.mymod/Defs.cs"])
        self.assertEqual(build_pack.compile_removals(folder / "Proj.csproj"), ["Skip/**", "Other.cs", "Dir/Also.cs"])

    def test_mod_types_resolve_by_full_name(self):
        self.defs("", "a.xml", "<MyMod.MyDef><defName>Mine</defName></MyMod.MyDef>"
                               '<ThingDef Class="MyMod.MyThingDef"><defName>Special</defName></ThingDef>'
                               "<MyDef><defName>BareName</defName></MyDef>")
        pack, warnings = self.build(assemblies=(self.assembly,))
        # A type outside the game's namespaces is found by its full name only, and a def
        # names it so in "@Class".
        self.assertEqual(by_name(pack, "ThingDef")["Special"].json.get("@Class"), "MyMod.MyThingDef")
        self.assertEqual(pack.skipped_def_types, {"MyDef": 1})
        self.assertEqual(warnings.lines, ["My Mod/Defs/a.xml: MyDef BareName: type MyDef is not a Def type or "
                                          "could not be found"])


@unittest.skipUnless((paths.REFERENCE_ROOT / "Data").is_dir() and (paths.REFERENCE_ROOT / "Assembly-CSharp").is_dir(),
                     f"the reference is not installed at {paths.REFERENCE_ROOT} (set RWSIM_REFERENCE)")
class RealReferenceTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.def_types = build_pack.read_pack_def_types(
            (build_pack.REPO_ROOT / build_pack.DEF_FWD_PATH).read_text(encoding="utf-8"))
        cls.warnings = Warnings(io.StringIO())
        cls.pack = build(Inputs(paths.REFERENCE_ROOT, build_pack.VANILLA_MODS, cls.def_types), cls.warnings)

    def test_bolt_action_rifle_is_resolved_through_its_abstract_parents(self):
        rifle = plain(by_name(self.pack, "ThingDef")["Gun_BoltActionRifle"].json)
        self.assertEqual(rifle["@source"], "Core/Defs/ThingDefs_Misc/Weapons/RangedIndustrial.xml")
        self.assertEqual(rifle["thingClass"], "ThingWithComps")  # From BaseWeapon, three parents up.
        self.assertEqual(rifle["equipmentType"], "Primary")
        verb = rifle["verbs"][0]
        self.assertEqual((verb["verbClass"], verb["defaultProjectile"]), ("Verb_Shoot", "Bullet_BoltActionRifle"))
        self.assertEqual(verb["warmupTime"], "1.7")
        self.assertIn("CompProperties_Biocodable", [comp.get("@Class") for comp in rifle["comps"]])
        self.assertTrue(any(tool["label"] == "stock" for tool in rifle["tools"]))

    def test_every_concrete_def_and_no_abstract_def_is_emitted(self):
        # With every DLC active and no warning, each concrete top-level node is
        # either emitted or counted as skipped, so matching the concrete count
        # shows that no abstract node was emitted in place of one. The defNames
        # alone cannot show it: a child may inherit its defName from an abstract
        # parent (PawnKinds_Mercenary.xml's MercenarySlasherBase).
        self.assertEqual(self.warnings.lines, [])
        concrete = 0
        abstract_names = set()
        for mod in build_pack.active_mods(paths.REFERENCE_ROOT / "Data", self.pack.mods):
            for path in mod.xml_assets("Defs"):
                for node in xmldoc.parse(path.read_bytes(), path).elements():
                    if node.attrs.get("Abstract", "").lower() == "true":
                        abstract_names.add(node.attrs.get("Name"))
                    else:
                        concrete += 1
        implied = sum(1 for gene in self.pack.defs["GeneDef"] if gene.json.get("@source") == "ImpliedDefs")
        self.assertEqual(concrete + implied,
                         sum(self.pack.def_counts().values()) + sum(self.pack.skipped_def_types.values()))
        self.assertIn("BaseGun", abstract_names)
        self.assertNotIn("BaseGun", {d.def_name for d in self.pack.defs["ThingDef"]})

    def test_the_implied_genes_follow_the_xml_genes(self):
        genes = self.pack.defs["GeneDef"]
        first = next(i for i, gene in enumerate(genes) if gene.json.get("@source") == "ImpliedDefs")
        self.assertTrue(all(gene.json.get("@source") == "ImpliedDefs" for gene in genes[first:]))
        self.assertEqual(genes[first].def_name, "AptitudeTerrible_Shooting")
        shooting = plain(by_name(self.pack, "GeneDef")["AptitudeRemarkable_Shooting"].json)
        self.assertEqual((shooting["aptitudes"], shooting["passionMod"]["modType"]), ({"Shooting": "8"}, "AddOneLevel"))

    def test_mods_are_the_lowercased_package_ids(self):
        self.assertEqual(self.pack.mods, list(build_pack.VANILLA_MODS))
        for mod in self.pack.mods:
            self.assertEqual(mod, mod.lower())
        for about in (paths.REFERENCE_ROOT / "Data").glob("*/About/About.xml"):
            package_id = xmldoc.parse(about.read_bytes(), about).first_element("packageId").inner_text()
            self.assertIn(package_id.lower(), self.pack.mods)

    def test_skipped_types_are_outside_the_registered_list_and_nothing_warned(self):
        self.assertEqual(set(self.pack.skipped_def_types) & set(self.def_types), set())
        self.assertTrue(all(count > 0 for count in self.pack.skipped_def_types.values()))
        self.assertEqual(self.warnings.lines, [])
        self.assertEqual(self.pack.format, build_pack.FORMAT)
        self.assertRegex(self.pack.assembly_version, r"^\d+\.\d+\.\d+\.\d+$")


if __name__ == "__main__":
    unittest.main()
