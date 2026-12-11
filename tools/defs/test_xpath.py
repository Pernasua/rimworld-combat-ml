"""Tests for tools/defs/xpath.py: the XPath subset of the loaded patches, with XPath 1.0's
meaning, on small documents (docs/data-pack.md, "ApplyPatches")."""

import unittest

from tools.defs import xmldoc
from tools.defs.xmldoc import BuildError, Element, Text
from tools.defs.xpath import DocumentIndex, XPath

DOCUMENT = b"""<Defs>
  <ThingDef Name="Base" Abstract="True"><tags><li>base</li></tags></ThingDef>
  <ThingDef ParentName="Base" Class="Special">
    <defName>A</defName>
    <label>assault rifle</label>
    <tags><li>1</li><li>2</li><li>3</li></tags>
    <comps><li Class="C1"><x>one</x></li><li Class="C2"><x>two</x></li></comps>
  </ThingDef>
  <ThingDef ParentName="Other">
    <defName>B</defName>
    <label>bolt-action rifle</label>
    <tags><li>3</li></tags>
    <weaponTags><li>SpacerGun</li><li>Mech<![CDATA[Gun]]></li></weaponTags>
  </ThingDef>
  <StatDef><defName>A</defName><bluntA>1</bluntA><bluntB>2</bluntB><other>3</other></StatDef>
  <BodyDef>
    <defName>Body</defName>
    <corePart>
      <groups><li>Torso</li></groups>
      <parts>
        <li><def>Leg</def><groups><li>Leg</li><li>Torso</li></groups><parts><li><def>Foot</def></li></parts></li>
        <li><def>Arm</def><groups><li>Arm</li></groups></li>
      </parts>
    </corePart>
  </BodyDef>
  <ThingSetMakerDef>
    <defName>Reward</defName>
    <root><options>
      <li><thingSetMaker><filter><tags><li>low</li></tags></filter></thingSetMaker></li>
      <li><thingSetMaker Class="Market"><filter><tags><li>high</li><li>mid</li></tags></filter></thingSetMaker></li>
    </options></root>
  </ThingSetMakerDef>
</Defs>"""


def _identity(node):
    """An element itself; an attribute or text node (made per select) by its place."""
    if type(node) is Element:
        return id(node)
    owner = getattr(node, "owner", None) or node.parent
    return (id(owner), getattr(node, "name", None), getattr(node, "at", None))


class XPathCase(unittest.TestCase):
    def setUp(self):
        self.root = xmldoc.parse(DOCUMENT, "test")

    def select(self, text):
        """The selection's string-values, with and without the top-level index, which must agree."""
        plain = XPath(text).select(self.root)
        indexed = XPath(text).select(self.root, DocumentIndex(self.root))
        self.assertEqual([_identity(n) for n in plain], [_identity(n) for n in indexed], text)
        return [n.inner_text() if type(n) is Element else n.value for n in plain]

    def defnames(self, text):
        """Each selected def's defName, or "@" and its Name for an abstract one."""
        return [node.first_element("defName").inner_text() if node.first_element("defName") is not None
                else "@" + node.attrs["Name"] for node in XPath(text).select(self.root)]


class StepTest(XPathCase):
    def test_absolute_relative_and_names_with_dots(self):
        self.assertEqual(self.select('/Defs/ThingDef[defName="A"]/label'), ["assault rifle"])
        self.assertEqual(self.select('Defs/ThingDef[defName="A"]/label'), ["assault rifle"])
        self.assertEqual(XPath("Defs").select(self.root), [self.root])
        self.assertEqual(self.select("Things/ThingDef"), [])
        dotted = xmldoc.parse(b"<Defs><CombatExtended.AmmoSetDef><defName>S</defName>"
                              b"</CombatExtended.AmmoSetDef></Defs>", "t")
        self.assertEqual(len(XPath("Defs/CombatExtended.AmmoSetDef[defName='S']").select(dotted)), 1)

    def test_any_name_and_self(self):
        self.assertEqual(self.defnames('Defs/*[defName="A"]'), ["A", "A"])
        self.assertEqual(self.select('Defs/StatDef[defName="A"]/*[self::bluntA or self::bluntB]'), ["1", "2"])
        self.assertEqual(self.select('Defs/StatDef/*[self::other]'), ["3"])

    def test_text_and_context_node(self):
        self.assertEqual(self.select('Defs/ThingDef/tags/li[text()="3"]'), ["3", "3"])
        self.assertEqual(self.select('Defs/ThingDef/tags/li[.="3"]'), ["3", "3"])
        # Adjacent text and CDATA form one text node.
        self.assertEqual(self.select('Defs/ThingDef/weaponTags/li[text()="MechGun"]'), ["MechGun"])
        self.assertEqual(self.select('Defs/ThingDef[defName="B"]/weaponTags/li/text()'), ["SpacerGun", "MechGun"])

    def test_positions(self):
        self.assertEqual(self.select("Defs/ThingDef/tags/li[1]"), ["base", "1", "3"])
        self.assertEqual(self.select("Defs/ThingDef/tags/li[2]"), ["2"])
        self.assertEqual(self.select("Defs/ThingDef/tags/li[last()]"), ["base", "3", "3"])
        self.assertEqual(self.select("Defs/ThingDef/tags/li[9]"), [])
        # A position counts the candidates the earlier predicates kept.
        self.assertEqual(self.defnames('Defs/ThingDef[defName="B"][1]'), ["B"])
        self.assertEqual(self.defnames('Defs/ThingDef[1][defName="B"]'), [])

    def test_attributes(self):
        self.assertEqual(self.select('Defs/ThingDef[@Name="Base"]/tags/li'), ["base"])
        self.assertEqual(self.defnames('Defs/ThingDef[@ParentName="Base" or @ParentName="Other"]'), ["A", "B"])
        self.assertEqual(self.select('Defs/ThingDef/comps/li[@Class="C2"]/x'), ["two"])
        self.assertEqual(self.defnames("Defs/ThingDef[@Class]"), ["A"])
        self.assertEqual(self.select('Defs/ThingDef[defName="A"]/comps/li/@Class'), ["C1", "C2"])


class PredicateTest(XPathCase):
    def test_or_and_child_comparisons(self):
        self.assertEqual(self.defnames('Defs/ThingDef[defName="A" or defName="B"]'), ["A", "B"])
        self.assertEqual(self.defnames('Defs/ThingDef[defName="B" or @Name="Base" or label="x"]'), ["@Base", "B"])
        self.assertEqual(self.defnames("Defs/ThingDef[defName='C']"), [])
        # A node-set equals a string when any of its nodes does.
        self.assertEqual(self.defnames('Defs/ThingDef[tags/li="2"]'), ["A"])
        self.assertEqual(self.defnames('Defs/*["A"=defName]'), ["A", "A"])

    def test_contains(self):
        self.assertEqual(self.select('Defs/ThingDef/weaponTags/li[contains(.,"Spacer")]'), ["SpacerGun"])
        self.assertEqual(self.defnames('Defs/ThingDef[contains(label, "rifle")]'), ["A", "B"])
        # contains() reads the first node of a node-set.
        self.assertEqual(self.defnames('Defs/ThingDef[contains(tags/li, "2")]'), [])
        # Every string contains the empty one, the empty string-value of a missing defName too.
        self.assertEqual(self.defnames('Defs/ThingDef[contains(defName, "")]'), ["@Base", "A", "B"])

    def test_nested_paths_as_conditions(self):
        nodes = self.select('Defs/ThingSetMakerDef[defName="Reward"]/root/options/li['
                            'thingSetMaker[@Class="Market"]/filter/tags/li[text()="high" or text()="low"]]'
                            '/thingSetMaker/filter/tags/li[1]')
        self.assertEqual(nodes, ["high"])
        self.assertEqual(self.select('Defs/ThingDef[comps/li[@Class="C1"]]/label'), ["assault rifle"])


class DescendantAndUnionTest(XPathCase):
    def test_descendant_steps_in_document_order(self):
        self.assertEqual(self.select('Defs/BodyDef//li[.="Torso"]'), ["Torso", "Torso"])
        self.assertEqual(self.select("Defs/BodyDef//groups/li"), ["Torso", "Leg", "Torso", "Arm"])
        self.assertEqual(self.select("Defs/BodyDef//def"), ["Leg", "Foot", "Arm"])
        self.assertEqual(self.select('//li[.="Arm"]'), ["Arm"])
        # Nested matches come once, the outer one first.
        self.assertEqual(len(XPath("Defs/BodyDef//parts/li").select(self.root)), 3)

    def test_union_in_document_order_without_duplicates(self):
        self.assertEqual(self.select('Defs/StatDef/other | Defs/StatDef/bluntA | Defs/StatDef/bluntA'), ["1", "3"])
        self.assertEqual(self.select('Defs/ThingDef[defName="B"]/label | Defs/ThingDef[defName="A"]/label'),
                         ["assault rifle", "bolt-action rifle"])

    def test_whitespace_between_tokens(self):
        self.assertEqual(self.select('Defs/ThingDef[\n\t defName="B" or\n\t defName="A"\n ]\n /label'),
                         ["assault rifle", "bolt-action rifle"])
        self.assertEqual(self.select(' Defs / ThingDef [ 1 ] / tags / li [ last ( ) ] '), ["base"])

    def test_select_first(self):
        self.assertEqual(XPath("Defs/ThingDef/tags/li").select_first(self.root).inner_text(), "base")
        self.assertIsNone(XPath('Defs/ThingDef[defName="Z"]').select_first(self.root))


class UnsupportedTest(unittest.TestCase):
    def test_forms_outside_the_subset_fail(self):
        for text in ("..", "/Defs/ThingDef/..", "/Defs/ThingDef[position()=2]", "/Defs/ThingDef[a and b]",
                     "/Defs/ThingDef[a!='x']", "/Defs/ThingDef/node()", "/Defs/ThingDef/comment()",
                     "parent::Defs", "/Defs/ThingDef[starts-with(a,'b')]", "/Defs/ThingDef[count(a)=1]",
                     "/Defs/ThingDef[1+1]", "/Defs/ThingDef[a<b]", "$x", "/Defs/ThingDef[.[1]]",
                     "/Defs/ThingDef[contains(a)]", "/Defs/ThingDef[/Defs/x]", "/Defs/ThingDef]", "/Defs/[a]",
                     "/Defs/ThingDef['unterminated]", "/Defs/ThingDef[last()=1]"):
            with self.assertRaisesRegex(BuildError, "unsupported xpath", msg=text):
                XPath(text)


class IndexTest(unittest.TestCase):
    def test_touch_keeps_the_index_current(self):
        root = xmldoc.parse(b"<Defs><ThingDef><defName>A</defName></ThingDef>"
                            b"<ThingDef><defName>B</defName></ThingDef></Defs>", "t")
        index = DocumentIndex(root)
        by_name = XPath('Defs/ThingDef[defName="C" or defName="A"]')
        first = by_name.select(root, index)
        self.assertEqual(len(first), 1)
        # A defName edited in place: the edit touches the defName element.
        name = root.elements()[1].first_element("defName")
        name.children = [Text("C")]
        index.touch(name)
        self.assertEqual([n.first_element("defName").inner_text() for n in by_name.select(root, index)], ["A", "C"])
        # A new top-level def: the edit touches the root.
        added = Element("ThingDef", parent=root)
        added.children = [Element("defName", parent=added)]
        added.children[0].children = [Text("A")]
        root.children.insert(0, added)
        index.touch(root)
        self.assertEqual(len(by_name.select(root, index)), 3)
        self.assertIs(by_name.select(root, index)[0], added)


if __name__ == "__main__":
    unittest.main()
