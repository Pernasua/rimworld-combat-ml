"""Lists the instance fields of a decompiled C# class with their declared defaults.

Usage: python3 -m tools.reference.cs_fields ThingDef [--bases]

Def structs bind fields by these names and must reproduce these defaults. The
output is for reading; nothing from the decompile is written into the repo.
"""

import argparse
import re
import sys
from pathlib import Path

from tools.reference.paths import DECOMPILE_ROOT

_MODIFIERS = {"public", "private", "protected", "internal", "readonly", "new", "volatile", "unsafe"}
_SKIP_WORDS = {"static", "const", "event", "delegate", "abstract", "override", "virtual", "extern", "operator"}


def _find_class(name, root):
    pattern = re.compile(r"\b(?:class|struct)\s+" + re.escape(name) + r"\b(?:<[^>]*>)?\s*(?::\s*([^{]+?))?\s*\{")
    candidates = sorted(root.rglob(name + ".cs"))
    for path in candidates + sorted(root.rglob("*.cs")):
        text = path.read_text(encoding="utf-8-sig", errors="replace")
        match = pattern.search(text)
        if match:
            return path, text, match
    return None


def _skip_literal(text, i):
    """Returns the index just past a string, char literal or comment starting at i, or i."""
    if text.startswith("//", i):
        end = text.find("\n", i)
        return len(text) if end < 0 else end
    if text.startswith("/*", i):
        end = text.find("*/", i + 2)
        return len(text) if end < 0 else end + 2
    if text.startswith('@"', i):
        j = i + 2
        while j < len(text):
            if text[j] == '"':
                if j + 1 < len(text) and text[j + 1] == '"':
                    j += 2
                    continue
                return j + 1
            j += 1
        return j
    if text[i] in "\"'":
        quote = text[i]
        j = i + 1
        while j < len(text) and text[j] != quote:
            j += 2 if text[j] == "\\" else 1
        return j + 1
    return i


def _statements(text, start):
    """Yields the top-level statements of the class body whose '{' is at start - 1."""
    depth = 0
    current = []
    i = start
    while i < len(text):
        j = _skip_literal(text, i)
        if j != i:
            current.append(text[i:j])
            i = j
            continue
        c = text[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
        elif c == "{":
            statement = "".join(current)
            if depth == 0 and "=" not in statement.split("(")[0] and "=>" not in statement:
                # A method, property, accessor or nested type body: skip it.
                block_depth = 0
                while i < len(text):
                    j = _skip_literal(text, i)
                    if j != i:
                        i = j
                        continue
                    if text[i] == "{":
                        block_depth += 1
                    elif text[i] == "}":
                        block_depth -= 1
                        if block_depth == 0:
                            break
                    i += 1
                current = []
                i += 1
                continue
            depth += 1
        elif c == "}":
            if depth == 0:
                return
            depth -= 1
        elif c == ";" and depth == 0:
            yield "".join(current).strip()
            current = []
            i += 1
            continue
        current.append(c)
        i += 1


def _field(statement):
    statement = re.sub(r"//[^\n]*|/\*.*?\*/", " ", statement, flags=re.S)
    attributes = re.findall(r"^\s*\[([^\]]*)\]", statement)
    while re.match(r"^\s*\[", statement):
        statement = re.sub(r"^\s*\[[^\]]*\]", "", statement, count=1)
    statement = " ".join(statement.split())
    if not statement or "=>" in statement:
        return None
    head = statement.split("=", 1)[0]
    if "(" in head:
        return None
    words = head.split()
    if any(w in _SKIP_WORDS for w in words):
        return None
    mods = []
    while words and words[0] in _MODIFIERS:
        mods.append(words.pop(0))
    if len(words) < 2:
        return None
    name = words[-1]
    type_name = " ".join(words[:-1])
    init = statement.split("=", 1)[1].strip() if "=" in statement else None
    access = "private" if "private" in mods or not ({"public", "protected", "internal"} & set(mods)) else "public"
    return access, type_name, name, init, attributes


def describe(name, root=DECOMPILE_ROOT, bases=False, out=sys.stdout):
    found = _find_class(name, root)
    if found is None:
        print(f"{name}: not found under {root}", file=out)
        return False
    path, text, match = found
    base = (match.group(1) or "").strip()
    print(f"{name} : {base}  ({path.relative_to(root)})", file=out)
    for statement in _statements(text, match.end()):
        field = _field(statement)
        if field is None:
            continue
        access, type_name, field_name, init, attributes = field
        line = f"  {type_name} {field_name}"
        if init is not None:
            line += f" = {init}"
        notes = [access] if access == "private" else []
        notes += [a for a in attributes if a.split("(")[0] in ("LoadAlias", "Unsaved", "NoTranslate", "MustTranslate")]
        if notes:
            line += "    [" + ", ".join(notes) + "]"
        print(line, file=out)
    if bases and base:
        first = base.split(",")[0].strip().split("<")[0]
        if first not in ("Def", "Editable", "object") and not first.startswith("I"):
            print(file=out)
            describe(first, root, bases, out)
    return True


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("classes", nargs="+")
    parser.add_argument("--bases", action="store_true", help="also list base classes (stops at Def)")
    args = parser.parse_args(argv)
    ok = True
    for name in args.classes:
        ok = describe(name, bases=args.bases) and ok
        print()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
