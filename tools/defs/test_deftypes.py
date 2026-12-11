"""Tests for the hand-written C# reader of tools/defs/deftypes.py (scan_source, merge_partials),
which finds a mod assembly's type declarations in its source (docs/data-pack.md, "Def types")."""

import unittest

from tools.defs import deftypes
from tools.defs.xmldoc import XmlError

SOURCE = r'''using System;
using Verse;
using CombatExtended.Utilities;

namespace CombatExtended;

// class Commented : Def { }
/* class AlsoCommented : Def { */
[StaticConstructorOnStartup, Attr(typeof(int), "}")]
public abstract class AmmoBase<T, U> : Def, IExposable where T : class
{
    private string text = "a { b";
    private string verbatim = @"c "" { d";
    private string formatted = $"{(text.Length > 0 ? "{" : "}")} and {{ literal";
    private char brace = '{';
    private char quote = '\'';
#if DEBUG
    private int debug = 0;
#endif
    public int Value { get; set; } = 3;
    public int Get() { Func<int> f = () => { return 1; }; return f(); }

    public class Nested : ThingDef
    {
        public enum Kind { A, B }
    }
}

public sealed record Settings(int A) : ModSettings;
public delegate void Handler<TArg>(TArg value);
public static partial class Utility { }
'''

BLOCK = r'''namespace Outer
{
    using System;
    namespace Inner
    {
        public class Deep : Def { }
    }
    internal struct Plain { }
}
'''


class ScanFileTest(unittest.TestCase):
    def test_decompiled_primary_constructor(self):
        source = "namespace Verse;\n\ninternal class Entry<T>(int id, T value) : Def\n{\n}\n"
        decls = deftypes.scan_file(source, "Verse/Entry.cs")
        self.assertEqual([(d.full_name, d.base) for d in decls], [("Verse.Entry`1", "Def")])


class ScanSourceTest(unittest.TestCase):
    def test_declarations_outside_comments_and_literals(self):
        decls = deftypes.scan_source(SOURCE, "Ammo.cs")
        found = [(d.full_name, d.kind, d.base, d.abstract, d.nested) for d in decls]
        self.assertEqual(found, [
            ("CombatExtended.AmmoBase`2", "class", "Def", True, False),
            ("CombatExtended.Nested", "class", "ThingDef", False, True),
            ("CombatExtended.Kind", "enum", None, False, True),
            ("CombatExtended.Settings", "class", "ModSettings", False, False),
            ("CombatExtended.Handler`1", "delegate", None, False, False),
            ("CombatExtended.Utility", "class", None, True, False),
        ])
        self.assertEqual(decls[0].usings, ["System", "Verse", "CombatExtended.Utilities"])
        self.assertTrue(decls[-1].partial)

    def test_block_scoped_namespaces(self):
        decls = deftypes.scan_source(BLOCK, "Block.cs")
        self.assertEqual([(d.full_name, d.kind, d.nested) for d in decls],
                         [("Outer.Inner.Deep", "class", False), ("Outer.Plain", "struct", False)])
        self.assertEqual(decls[0].usings, ["System"])

    def test_broken_source_fails(self):
        for text in ("namespace A;\nclass B : Def {\n", "namespace A;\n}\n", 'namespace A;\nclass B { string s = "x; }',
                     "namespace A;\n/* open"):
            with self.assertRaises(XmlError, msg=text):
                deftypes.scan_source(text, "Broken.cs")

    def test_partial_parts_merge(self):
        parts = deftypes.scan_source("namespace N;\npublic partial class P { }\n", "One.cs") + \
            deftypes.scan_source("namespace N;\npublic abstract partial class P : Def { }\n"
                                 "public class Q : Def { }\n", "Two.cs")
        merged = deftypes.merge_partials(parts)
        self.assertEqual([(d.full_name, d.base, d.abstract, d.path) for d in merged],
                         [("N.P", "Def", True, "One.cs"), ("N.Q", "Def", False, "Two.cs")])
        table = deftypes.TypeTable(merged + deftypes.scan_file("namespace Verse;\n\npublic class Def\n{\n}\n",
                                                               "Verse/Def.cs"))
        self.assertIs(table.lookup("N.P"), merged[0])
        self.assertIsNone(table.lookup("P"))
        self.assertEqual(table.xml_name(merged[1]), "N.Q")
        self.assertEqual(table.database_type(merged[1]).full_name, "N.Q")


if __name__ == "__main__":
    unittest.main()
