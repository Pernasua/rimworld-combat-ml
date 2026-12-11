"""The game's Def types, read from the type declarations of the decompiled assembly.

A def's element name (or its Class attribute) picks its C# type the way
Verse.GenTypes.GetTypeInAnyAssembly does, and the def goes into the
DefDatabase of the topmost non-abstract type between that type and Verse.Def
(Verse.GenDefDatabase.AllDefTypesWithDatabases and DefsToGoInDatabase, which
is mod.AllDefs.OfType<T>()).

Only declarations are read: each type's name, namespace, modifiers and first
base type. The decompile is ilspycmd's project output, one top-level type per
file under a file-scoped namespace, nested types indented inside it.
"""

import re

from tools.defs.xmldoc import XmlError

# Verse.GenTypes.IgnoredNamespaceNames, in declaration order. The set is only
# ever added to, so it enumerates in this order when
# GetTypeInAnyAssemblyInt tries each prefix.
IGNORED_NAMESPACES = (
    "RimWorld", "Verse", "LudeonTK", "Verse.AI", "Verse.AI.Group", "Verse.Sound", "Verse.Grammar",
    "RimWorld.Planet", "RimWorld.BaseGen", "RimWorld.QuestGen", "RimWorld.SketchGen", "System",
)
_IGNORED = frozenset(IGNORED_NAMESPACES)

_MODIFIERS = frozenset({
    "public", "internal", "private", "protected", "abstract", "sealed", "static", "partial", "unsafe", "new",
    "readonly", "ref", "file",
})
_KINDS = frozenset({"class", "struct", "interface", "enum", "record", "delegate"})
_DECLARATION = re.compile(r"(class|struct|interface|enum|record)\s+@?(\w+)\s*(<[^:{]*>)?\s*(?::\s*(.*))?$")
_DELEGATE_NAME = re.compile(r"@?(\w+)\s*(<[^(]*>)?\s*\($")


class TypeDecl:
    __slots__ = ("name", "namespace", "kind", "nested", "abstract", "base", "path", "usings", "partial")

    def __init__(self, name, namespace, kind, nested, abstract, base, path, usings, partial=False):
        self.name = name  # Type.Name: generic types carry their arity ("Foo`1").
        self.namespace = namespace  # None for the global namespace.
        self.kind = kind
        self.nested = nested
        self.abstract = abstract
        self.base = base  # The first entry of the base list as written, or None.
        self.path = path
        self.usings = usings
        self.partial = partial  # Declared partial: merge_partials joins its parts.

    @property
    def full_name(self):
        return self.name if self.namespace is None else f"{self.namespace}.{self.name}"

    def __repr__(self):
        return f"<TypeDecl {self.full_name} {self.kind}{' abstract' if self.abstract else ''} : {self.base}>"


def _generic_arity(parameters):
    if not parameters:
        return 0
    depth = 0
    count = 1
    for c in parameters[1:-1]:
        if c == "<":
            depth += 1
        elif c == ">":
            depth -= 1
        elif c == "," and depth == 0:
            count += 1
    return count


def _first_base(base_list, kind):
    if base_list is None or kind == "enum":
        return None
    base_list = base_list.rstrip("{ ").strip()
    depth = 0
    for i, c in enumerate(base_list):
        if c == "<":
            depth += 1
        elif c == ">":
            depth -= 1
        elif c == "," and depth == 0:
            base_list = base_list[:i]
            break
    first = base_list.strip()
    if first.startswith("global::"):
        first = first[len("global::"):]
    return first.split("<", 1)[0].strip() or None


_NAMESPACE = re.compile(r"^namespace ([^\n]*)$", re.M)
_USING = re.compile(r"^using ([\w.]+);", re.M)


def _declaration_lines(text):
    """Yields each line that holds a type keyword followed by a space, once, in file order."""
    starts = set()
    for keyword in _KINDS:
        needle = keyword + " "
        at = text.find(needle)
        while at >= 0:
            if at == 0 or text[at - 1] in " \t":
                starts.add(text.rfind("\n", 0, at) + 1)
            at = text.find(needle, at + 1)
    for start in sorted(starts):
        end = text.find("\n", start)
        yield text[start:] if end < 0 else text[start:end]


def scan_file(text, path):
    """Returns the type declarations of one decompiled file."""
    namespaces = _NAMESPACE.findall(text)
    if len(namespaces) > 1 or (namespaces and not namespaces[0].rstrip().endswith(";")):
        raise XmlError(f"{path}: only one file-scoped namespace per file is supported")
    namespace = namespaces[0].rstrip()[:-1].strip() if namespaces else None
    header = text[:text.find("\nnamespace ")] if namespaces else text
    usings = _USING.findall(header)
    decls = []
    for line in _declaration_lines(text):
        stripped = line.lstrip("\t ").rstrip("\r")
        words = stripped.split()
        i = 0
        modifiers = set()
        while i < len(words) and words[i] in _MODIFIERS:
            modifiers.add(words[i])
            i += 1
        if i == len(words) or words[i] not in _KINDS:
            continue
        nested = len(line) - len(line.lstrip("\t ")) > 0
        if words[i] == "delegate":
            signature = stripped.split("(", 1)[0]
            if len(signature.split()) < 3:
                continue  # An anonymous method, not a declaration.
            match = _DELEGATE_NAME.search(signature + "(")
            if match is None:
                raise XmlError(f"{path}: cannot read the delegate declaration {stripped!r}")
            name = match.group(1)
            arity = _generic_arity(match.group(2))
            kind = "delegate"
            base = None
        else:
            rest = " ".join(words[i:])
            if words[i] == "record" and len(words) > i + 1 and words[i + 1] in ("class", "struct"):
                rest = " ".join(words[i + 1:])
            match = _DECLARATION.match(_without_parameter_list(rest.split(" where ", 1)[0]).rstrip())
            if match is None:
                if words[i] == "record":
                    continue  # A contextual keyword, here an ordinary identifier.
                raise XmlError(f"{path}: cannot read the type declaration {stripped!r}")
            kind, name, parameters, base_list = match.groups()
            arity = _generic_arity(parameters)
            base = _first_base(base_list, kind)
        if arity:
            name = f"{name}`{arity}"
        decls.append(TypeDecl(name, namespace, kind, nested, "abstract" in modifiers or "static" in modifiers, base,
                              path, usings))
    return decls


def scan(root):
    """Reads every type declaration under the decompile root."""
    decls = []
    for path in sorted(root.rglob("*.cs")):
        text = path.read_text(encoding="utf-8-sig", errors="replace")
        decls.extend(scan_file(text, path.relative_to(root).as_posix()))
    return decls


def _skip_string(text, at, where):
    """The index after the string literal starting at `at` (its $ and @ prefixes included)."""
    prefix_end = at
    while text[prefix_end] in "$@":
        prefix_end += 1
    prefix = text[at:prefix_end]
    if text.startswith('"""', prefix_end):
        raise XmlError(f"{where}: raw string literals are not supported")
    interpolated = "$" in prefix
    verbatim = "@" in prefix
    i = prefix_end + 1
    while i < len(text):
        c = text[i]
        if c == '"':
            if verbatim and text.startswith('""', i):
                i += 2
                continue
            return i + 1
        if c == "\\" and not verbatim:
            i += 2
            continue
        if interpolated and c == "{":
            if text.startswith("{{", i):
                i += 2
                continue
            i = _skip_hole(text, i + 1, where)
            continue
        i += 1
    raise XmlError(f"{where}: unterminated string literal")


def _skip_hole(text, at, where):
    """The index after the '}' closing an interpolation hole whose code starts at `at`."""
    depth = 0
    i = at
    while i < len(text):
        c = text[i]
        if c == '"' or (c in "$@" and i + 1 < len(text) and text[i + 1] in '"$@'):
            i = _skip_string(text, i, where)
            continue
        if c == "'":
            i = _skip_char(text, i, where)
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                return i + 1
            depth -= 1
        i += 1
    raise XmlError(f"{where}: unterminated interpolation")


def _skip_char(text, at, where):
    i = at + 1
    while i < len(text) and text[i] != "'":
        i += 2 if text[i] == "\\" else 1
    if i >= len(text):
        raise XmlError(f"{where}: unterminated character literal")
    return i + 1


def code_only(text, where):
    """The text with comments, string and character literals and preprocessor lines
    blanked out, so that braces and semicolons left are the code's own."""
    out = []
    i = 0
    n = len(text)
    line_start = True
    while i < n:
        c = text[i]
        if c == "\n":
            out.append(c)
            line_start = True
            i += 1
            continue
        if c in " \t\r":
            out.append(c)
            i += 1
            continue
        if c == "#" and line_start:
            end = text.find("\n", i)
            i = n if end < 0 else end
            continue
        line_start = False
        if text.startswith("//", i):
            end = text.find("\n", i)
            i = n if end < 0 else end
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            if end < 0:
                raise XmlError(f"{where}: unterminated comment")
            out.append("\n" * text.count("\n", i, end))
            i = end + 2
        elif c == '"' or (c in "$@" and i + 1 < n and text[i + 1] in '"$@'):
            i = _skip_string(text, i, where)
            out.append(" ")
        elif c == "'":
            i = _skip_char(text, i, where)
            out.append(" ")
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strip_attributes(head):
    """The declaration head without its leading [Attribute] sections."""
    head = head.strip()
    while head.startswith("["):
        depth = 0
        for i, c in enumerate(head):
            if c == "[":
                depth += 1
            elif c == "]":
                depth -= 1
                if depth == 0:
                    head = head[i + 1:].strip()
                    break
        else:
            return head
    return head


def _without_parameter_list(text):
    """A declaration head without a primary constructor's parameter list."""
    start = text.find("(")
    if start < 0:
        return text
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return text[:start] + text[i + 1:]
    return text


_SOURCE_NAMESPACE = re.compile(r"namespace\s+([\w.]+)$")
_SOURCE_USING = re.compile(r"using\s+([\w.]+)$")


def scan_source(text, path):
    """Returns the type declarations of one hand-written C# file (a mod's source):
    file-scoped or block-scoped namespaces, any number of top-level and nested types,
    found by following the braces of the code outside comments and literals."""
    code = code_only(text, path)
    decls = []
    usings = []
    file_namespace = None
    scopes = []  # ("namespace", full name), ("type", None) or ("block", None)
    start = 0

    def namespace():
        names = [name for kind, name in scopes if kind == "namespace"]
        return names[-1] if names else file_namespace

    def declaration(head):
        words = strip_attributes(head).split()
        i = 0
        modifiers = set()
        while i < len(words) and words[i] in _MODIFIERS:
            modifiers.add(words[i])
            i += 1
        if i == len(words) or words[i] not in _KINDS:
            return None
        nested = any(kind_ == "type" for kind_, _ in scopes)
        if words[i] == "delegate":
            match = _DELEGATE_NAME.search(" ".join(words[i:]).split("(", 1)[0] + "(")
            if match is None or len(words) - i < 3:
                raise XmlError(f"{path}: cannot read the delegate declaration {head.strip()!r}")
            arity = _generic_arity(match.group(2))
            name = f"{match.group(1)}`{arity}" if arity else match.group(1)
            return TypeDecl(name, namespace(), "delegate", nested, False, None, path, list(usings))
        rest = " ".join(words[i:])
        if words[i] == "record" and len(words) > i + 1 and words[i + 1] in ("class", "struct"):
            rest = " ".join(words[i + 1:])
        match = _DECLARATION.match(_without_parameter_list(rest.split(" where ", 1)[0]).rstrip())
        if match is None:
            raise XmlError(f"{path}: cannot read the type declaration {head.strip()!r}")
        kind, name, parameters, base_list = match.groups()
        arity = _generic_arity(parameters)
        if arity:
            name = f"{name}`{arity}"
        return TypeDecl(name, namespace(), "class" if kind == "record" else kind, nested,
                        "abstract" in modifiers or "static" in modifiers, _first_base(base_list, kind), path,
                        list(usings), "partial" in modifiers)

    for i, c in enumerate(code):
        if c not in "{};":
            continue
        head = " ".join(code[start:i].split())
        start = i + 1
        at_declaration_level = not scopes or scopes[-1][0] != "block"
        if c == ";":
            if not at_declaration_level:
                continue
            match = _SOURCE_NAMESPACE.fullmatch(head)
            if match and not scopes:
                file_namespace = match.group(1)
            elif _SOURCE_USING.fullmatch(head):
                usings.append(_SOURCE_USING.fullmatch(head).group(1))
            else:
                decl = declaration(head)
                if decl is not None:
                    decls.append(decl)
        elif c == "{":
            if at_declaration_level:
                match = _SOURCE_NAMESPACE.fullmatch(head)
                if match:
                    outer = namespace()
                    full = match.group(1) if outer is None else f"{outer}.{match.group(1)}"
                    scopes.append(("namespace", full))
                    continue
                decl = declaration(head)
                if decl is not None:
                    decls.append(decl)
                    scopes.append(("type", None))
                    continue
            scopes.append(("block", None))
        else:
            if not scopes:
                raise XmlError(f"{path}: unbalanced braces")
            scopes.pop()
    if scopes:
        raise XmlError(f"{path}: unbalanced braces")
    return decls


def merge_partials(decls):
    """The declarations with each partial type's parts joined into one, at the place of
    its first part: abstract when any part says so, with the first base list given."""
    merged = []
    first_part = {}
    for decl in decls:
        if not decl.partial:
            merged.append(decl)
            continue
        key = (decl.namespace, decl.name, decl.kind, decl.nested)
        first = first_part.get(key)
        if first is None:
            first_part[key] = decl
            merged.append(decl)
            continue
        first.abstract = first.abstract or decl.abstract
        if first.base is None:
            first.base = decl.base
        first.usings = first.usings + [u for u in decl.usings if u not in first.usings]
    return merged


class TypeTable:
    """Name lookup and DefDatabase membership over the scanned declarations."""

    def __init__(self, decls):
        self.decls = decls
        self._by_name = {}
        self._by_full_name_folded = {}
        for decl in decls:
            self._by_name.setdefault(decl.name, []).append(decl)
            if not decl.nested:
                self._by_full_name_folded.setdefault(decl.full_name.casefold(), []).append(decl)
        defs = [d for d in self._by_name.get("Def", []) if d.namespace == "Verse" and not d.nested]
        if len(defs) != 1:
            raise XmlError("the decompile does not declare exactly one Verse.Def")
        self.def_decl = defs[0]
        self._chains = {}

    def lookup(self, type_name):
        """Verse.GenTypes.GetTypeInAnyAssembly(type_name) over Assembly-CSharp.

        Returns the declaration, or None when no type has the name. Raises when
        the answer depends on metadata order that the decompile does not keep.
        """
        # TryGetTypeInIgnoredNamespace: exact Type.Name among types in the
        # global or an ignored namespace, nested types included; the dictionary
        # keeps the last type in Assembly.GetTypes() order.
        exact = [d for d in self._by_name.get(type_name, []) if d.namespace is None or d.namespace in _IGNORED]
        if len(exact) == 1:
            return exact[0]
        if len(exact) > 1:
            raise XmlError(f"type name {type_name} is declared {len(exact)} times in the game's namespaces; "
                           "which one the game picks depends on metadata order")
        # GetTypeInAnyAssemblyInt: Assembly.GetType(name, ignoreCase: true), then
        # with each ignored namespace prefixed. Nested types need a '+' in the
        # name, which an XML name cannot hold.
        for candidate in (type_name, *(f"{ns}.{type_name}" for ns in IGNORED_NAMESPACES)):
            found = self._by_full_name_folded.get(candidate.casefold(), [])
            if len(found) == 1:
                return found[0]
            if len(found) > 1:
                raise XmlError(f"type name {candidate} matches {len(found)} types ignoring case")
        return None

    def _resolve_base(self, decl):
        name = decl.base
        if name is None:
            return None
        if "." in name:
            found = [d for d in self._by_name.get(name.rsplit(".", 1)[1], [])
                     if d.full_name == name and d.kind == "class"]
            return found[0] if len(found) == 1 else None
        candidates = [d for d in self._by_name.get(name, []) if d.kind == "class"]
        if len(candidates) <= 1:
            return candidates[0] if candidates else None
        # C# simple-name lookup from a file-scoped namespace: the namespace
        # itself, each enclosing namespace, then the global namespace and the
        # file's using directives together.
        scopes = []
        if decl.namespace is not None:
            parts = decl.namespace.split(".")
            scopes = [[".".join(parts[:n])] for n in range(len(parts), 0, -1)]
        scopes.append([None, *decl.usings])
        for scope in scopes:
            found = [d for d in candidates if d.namespace in scope and not d.nested]
            if len(found) == 1:
                return found[0]
            if len(found) > 1:
                break
        raise XmlError(f"{decl.path}: the base type {name} of {decl.full_name} is ambiguous")

    def def_chain(self, decl):
        """The declarations from decl up to Verse.Def, or None when decl is not a Def."""
        if decl in self._chains:
            return self._chains[decl]
        chain = []
        current = decl
        while current is not None and current is not self.def_decl:
            if current.kind != "class" or current in chain:
                current = None
                break
            chain.append(current)
            current = self._resolve_base(current)
        result = chain + [self.def_decl] if current is self.def_decl else None
        self._chains[decl] = result
        return result

    def xml_name(self, decl):
        """The name a Class attribute gives the type: its Type.Name when that name finds
        it (GetTypeInAnyAssembly), else its full name."""
        return decl.name if self.lookup(decl.name) is decl else decl.full_name

    def database_type(self, decl):
        """The type whose DefDatabase holds defs of this type, or None if there is none."""
        chain = self.def_chain(decl)
        if chain is None:
            return None
        below_def = [d for d in chain[:-1] if not d.abstract]
        return below_def[-1] if below_def else None
