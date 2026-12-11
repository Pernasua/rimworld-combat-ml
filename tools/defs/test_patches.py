"""Tests for the patch operations of tools/defs/patches.py, run through the def pipeline over
synthetic reference trees (docs/data-pack.md, "ApplyPatches")."""

import unittest

from tools.defs import patches
from tools.defs.test_build_pack import CORE, ROYALTY, SyntheticCase, by_name, names, plain
from tools.defs.xmldoc import BuildError

THINGS = """
  <ThingDef Name="Base" Abstract="True">
    <recipeMaker><workSpeedStat>GeneralLaborSpeed</workSpeedStat></recipeMaker>
  </ThingDef>
  <ThingDef>
    <defName>Gun</defName>
    <label>old</label>
    <tags><li>x</li><li>y</li></tags>
    <comps><li Class="A"/><li Class="B"/></comps>
  </ThingDef>
  <ThingDef>
    <defName>Knife</defName>
    <tags><li>y</li></tags>
  </ThingDef>"""


class PatchCase(SyntheticCase):
    def setUp(self):
        super().setUp()
        self.reference.defs(CORE, "things.xml", THINGS)

    def patch(self, body):
        self.reference.patch(ROYALTY, "p.xml", body)
        return self.reference.build()

    def thing(self, pack, name="Gun"):
        return plain(by_name(pack, "ThingDef")[name].json)


class RemoveInsertTest(PatchCase):
    def test_remove_every_match_and_a_whole_def(self):
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationRemove">
    <xpath>Defs/ThingDef/tags/li[.="y"]</xpath>
  </Operation>
  <Operation Class="PatchOperationRemove">
    <xpath>Defs/ThingDef[defName="Knife"]</xpath>
  </Operation>""")
        self.assertEqual(names(pack, "ThingDef"), ["Gun"])
        self.assertEqual(self.thing(pack)["tags"], ["x"])
        self.assertEqual(warnings.lines, [])

    def test_insert_prepends_by_default_and_append_reverses(self):
        # PatchOperationInsert's order defaults to Prepend. With Append each child goes
        # right after the node (XmlNode.InsertAfter), so they land in reverse order.
        pack, _ = self.patch("""
  <Operation Class="PatchOperationInsert">
    <xpath>Defs/ThingDef[defName="Gun"]/tags/li[.="y"]</xpath>
    <value><li>p1</li><li>p2</li></value>
  </Operation>
  <Operation Class="PatchOperationInsert">
    <xpath>Defs/ThingDef[defName="Gun"]/tags/li[.="x"]</xpath>
    <order>Append</order>
    <value><li>a1</li><li>a2</li></value>
  </Operation>""")
        self.assertEqual(self.thing(pack)["tags"], ["x", "a2", "a1", "p1", "p2", "y"])

    def test_insert_beside_a_def_makes_a_patched_def(self):
        pack, _ = self.patch("""
  <Operation Class="PatchOperationInsert">
    <xpath>Defs/ThingDef[defName="Gun"]</xpath>
    <value><ThingDef ParentName="Base"><defName>Inserted</defName></ThingDef></value>
  </Operation>""")
        # A node without an asset goes after every mod's defs (LoadedModManager.patchedDefs).
        self.assertEqual(names(pack, "ThingDef"), ["Gun", "Knife", "Inserted"])
        inserted = plain(by_name(pack, "ThingDef")["Inserted"].json)
        self.assertEqual(inserted["@source"], "Royalty/Patches/p.xml")
        self.assertEqual(inserted["recipeMaker"], {"workSpeedStat": "GeneralLaborSpeed"})

    def test_insert_that_its_own_selection_reaches_fails(self):
        # The game iterates the selection while inserting, so an li[.="x"] appended after
        # its match is visited in turn (without end); the generator refuses such an edit.
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationInsert">
    <xpath>Defs/ThingDef[defName="Gun"]/tags/li[.="x"]</xpath>
    <order>Append</order>
    <value><li>x</li></value>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "adds nodes its own selection reaches"):
            self.reference.build()

    def test_replace_with_text_and_elements_and_a_non_element_selection_fails(self):
        pack, _ = self.patch("""
  <Operation Class="PatchOperationReplace">
    <xpath>Defs/ThingDef[defName="Gun"]/comps/li[@Class="A"]</xpath>
    <value><li Class="C"><x>1</x></li><li Class="D"/></value>
  </Operation>""")
        self.assertEqual(self.thing(pack)["comps"], [{"@Class": "C", "x": "1"}, {"@Class": "D"}, {"@Class": "B"}])
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationRemove">
    <xpath>Defs/ThingDef[defName="Gun"]/comps/li/@Class</xpath>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "selects a node that is not an element"):
            self.reference.build()


class AttributeAndExtensionTest(PatchCase):
    def test_attribute_add_only_where_absent(self):
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationAttributeAdd">
    <xpath>Defs/ThingDef[defName="Gun"]/comps/li</xpath>
    <attribute>Class</attribute>
    <value>Z</value>
  </Operation>
  <Operation Class="PatchOperationAttributeAdd">
    <xpath>Defs/ThingDef[defName="Gun"]/tags/li</xpath>
    <attribute>Note</attribute>
    <value>n</value>
  </Operation>""")
        self.assertEqual(self.thing(pack)["comps"], [{"@Class": "A"}, {"@Class": "B"}])
        self.assertEqual(self.thing(pack)["tags"], [{"@Note": "n", "#text": "x"}, {"@Note": "n", "#text": "y"}])
        # Adding nowhere is a failure (every li already had a Class).
        self.assertEqual(warnings.lines, ["Royalty/Patches/p.xml: [Royalty] patch operation "
                                          'PatchOperationAttributeAdd(Defs/ThingDef[defName="Gun"]/comps/li)(Class) '
                                          "failed"])

    def test_add_mod_extension_makes_the_list_once(self):
        pack, _ = self.patch("""
  <Operation Class="PatchOperationAddModExtension">
    <xpath>Defs/ThingDef</xpath>
    <value><li Class="E1"><v>1</v></li></value>
  </Operation>
  <Operation Class="Verse.PatchOperationAddModExtension">
    <xpath>Defs/ThingDef[defName="Gun"]</xpath>
    <value><li Class="E2"/></value>
  </Operation>""")
        self.assertEqual(self.thing(pack)["modExtensions"], [{"@Class": "E1", "v": "1"}, {"@Class": "E2"}])
        self.assertEqual(self.thing(pack, "Knife")["modExtensions"], [{"@Class": "E1", "v": "1"}])


class CompositeTest(PatchCase):
    def test_sequence_stops_at_the_first_failure_and_names_it(self):
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationSequence">
    <operations>
      <li Class="PatchOperationReplace">
        <xpath>Defs/ThingDef[defName="Gun"]/label</xpath>
        <value><label>first</label></value>
      </li>
      <li Class="PatchOperationTest">
        <xpath>Defs/ThingDef[defName="Missing"]</xpath>
      </li>
      <li Class="PatchOperationReplace">
        <xpath>Defs/ThingDef[defName="Gun"]/label</xpath>
        <value><label>never</label></value>
      </li>
    </operations>
  </Operation>
  <Operation Class="PatchOperationSequence">
    <success>Always</success>
    <operations>
      <li Class="PatchOperationTest"><xpath>Defs/ThingDef[defName="Missing"]</xpath></li>
    </operations>
  </Operation>""")
        self.assertEqual(self.thing(pack)["label"], "first")
        self.assertEqual(warnings.lines, [
            "Royalty/Patches/p.xml: [Royalty] patch operation PatchOperationSequence(count=3, lastFailedOperation="
            'PatchOperationTest(Defs/ThingDef[defName="Missing"])) failed'])

    def test_conditional_branches_and_results(self):
        # PatchOperationConditional: a match without a match branch succeeds only when
        # there is a nomatch branch; no match without a nomatch branch fails unless there
        # is a match branch.
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationConditional">
    <xpath>Defs/ThingDef[defName="Gun"]/comps</xpath>
    <match Class="PatchOperationAdd">
      <xpath>Defs/ThingDef[defName="Gun"]/comps</xpath>
      <value><li Class="M"/></value>
    </match>
    <nomatch Class="PatchOperationAdd">
      <xpath>Defs/ThingDef[defName="Gun"]</xpath>
      <value><comps/></value>
    </nomatch>
  </Operation>
  <Operation Class="PatchOperationConditional">
    <xpath>Defs/ThingDef[defName="Knife"]/comps</xpath>
    <nomatch Class="PatchOperationAdd">
      <xpath>Defs/ThingDef[defName="Knife"]</xpath>
      <value><comps><li Class="N"/></comps></value>
    </nomatch>
  </Operation>
  <Operation Class="PatchOperationConditional">
    <xpath>Defs/ThingDef[defName="Gun"]</xpath>
    <nomatch Class="PatchOperationTest"><xpath>Defs</xpath></nomatch>
  </Operation>
  <Operation Class="PatchOperationConditional">
    <xpath>Defs/ThingDef[defName="Missing"]</xpath>
    <match Class="PatchOperationTest"><xpath>Defs</xpath></match>
  </Operation>
  <Operation Class="PatchOperationConditional">
    <xpath>Defs/ThingDef[defName="Missing"]</xpath>
  </Operation>""")
        self.assertEqual(self.thing(pack)["comps"], [{"@Class": "A"}, {"@Class": "B"}, {"@Class": "M"}])
        self.assertEqual(self.thing(pack, "Knife")["comps"], [{"@Class": "N"}])
        self.assertEqual(warnings.lines, ["Royalty/Patches/p.xml: [Royalty] patch operation "
                                          'PatchOperationConditional(Defs/ThingDef[defName="Missing"]) failed'])

    def test_find_mod_by_the_mods_name(self):
        # ModLister.HasActiveModWithName compares ModMetaData.Name: the folder name for the
        # official content (no About.xml name), not the package id.
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationFindMod">
    <mods><li>Nonexistent</li><li>Royalty</li></mods>
    <match Class="PatchOperationReplace">
      <xpath>Defs/ThingDef[defName="Gun"]/label</xpath>
      <value><label>royal</label></value>
    </match>
  </Operation>
  <Operation Class="PatchOperationFindMod">
    <mods><li>Ludeon.RimWorld.Royalty</li></mods>
    <match Class="PatchOperationReplace">
      <xpath>Defs/ThingDef[defName="Gun"]/label</xpath>
      <value><label>by id</label></value>
    </match>
    <nomatch Class="PatchOperationTest"><xpath>Defs/ThingDef[defName="Missing"]</xpath></nomatch>
  </Operation>""")
        self.assertEqual(self.thing(pack)["label"], "royal")
        self.assertEqual(warnings.lines, ["Royalty/Patches/p.xml: [Royalty] patch operation "
                                          "PatchOperationFindMod(Ludeon.RimWorld.Royalty) failed"])

    def test_nested_members_need_their_class_and_li_items(self):
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationConditional">
    <xpath>Defs</xpath>
    <match><xpath>Defs</xpath></match>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "an Operation has no Class attribute"):
            self.reference.build()
        self.reference.patch(ROYALTY, "p.xml", """
  <Operation Class="PatchOperationSequence">
    <operations><op Class="PatchOperationTest"><xpath>Defs</xpath></op></operations>
  </Operation>""")
        with self.assertRaisesRegex(BuildError, "PatchOperationSequence.operations holds an element that is not li"):
            self.reference.build()
        self.reference.patch(ROYALTY, "p.xml", '<Operation Class="PatchOperationSequence"/>')
        with self.assertRaisesRegex(BuildError, "PatchOperationSequence is missing a member"):
            self.reference.build()


class IndexTest(PatchCase):
    def test_selections_see_the_edits_of_earlier_operations(self):
        # The top-level index the selections use follows defName and top-level edits.
        pack, warnings = self.patch("""
  <Operation Class="PatchOperationReplace">
    <xpath>Defs/ThingDef[defName="Knife"]/defName</xpath>
    <value><defName>Dagger</defName></value>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>Defs/ThingDef[defName="Dagger"]</xpath>
    <value><label>renamed</label></value>
  </Operation>
  <Operation Class="PatchOperationTest">
    <xpath>Defs/ThingDef[defName="Knife"]</xpath>
    <success>Invert</success>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>Defs</xpath>
    <value><ThingDef><defName>Late</defName></ThingDef></value>
  </Operation>
  <Operation Class="PatchOperationAdd">
    <xpath>Defs/ThingDef[defName="Late" or defName="Gun"]</xpath>
    <value><note>n</note></value>
  </Operation>""")
        self.assertEqual(names(pack, "ThingDef"), ["Gun", "Dagger", "Late"])
        self.assertEqual(self.thing(pack, "Dagger")["label"], "renamed")
        self.assertEqual((self.thing(pack, "Late")["note"], self.thing(pack)["note"]), ("n", "n"))
        self.assertEqual(warnings.lines, [])


class ReadTest(unittest.TestCase):
    def test_bool_members(self):
        self.assertTrue(patches.read_bool(" TRUE ", "here"))
        self.assertFalse(patches.read_bool("False", "here"))
        with self.assertRaisesRegex(BuildError, "here: 'yes' is not a bool"):
            patches.read_bool("yes", "here")

    def test_catalog_names(self):
        self.assertIs(patches.VERSE_OPERATIONS["PatchOperationInsert"], patches.PatchOperationInsert)
        self.assertIs(patches.VERSE_OPERATIONS["Verse.PatchOperationInsert"], patches.PatchOperationInsert)
        self.assertNotIn("PatchOperationSetName", patches.VERSE_OPERATIONS)


if __name__ == "__main__":
    unittest.main()
