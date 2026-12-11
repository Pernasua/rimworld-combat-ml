"""The XPath 1.0 subset the patch operations of the active mods use (docs/data-pack.md).

Patch operations select nodes with XmlNode.SelectNodes and SelectSingleNode
against the unified document. The generator evaluates the forms the loaded
patches of the five DLCs and Combat Extended use, with XPath 1.0's meaning,
and nothing else: any other form fails the build.

- An expression is a location path or a union of them (`a | b`).
- A location path is absolute (`/Defs/...`) or relative to the context node
  (`Defs/...`). Steps are separated by `/`, or by `//`, which stands for
  `/descendant-or-self::node()/`.
- A step is a name test (`ThingDef`, `CombatExtended.AmmoSetDef`), `*`,
  `text()`, `.`, `@name` or `self::name`, each but `.` followed by any number
  of predicates.
- A predicate is a number (a position, `li[2]`), `last()`, or a boolean
  expression: terms joined by `or`, each term an `=` comparison of two
  operands or one operand on its own. An operand is a string literal, a
  relative location path or `contains(a, b)`.

A node-set compared with a string is true when the string-value of one of its
nodes equals the string; a node-set on its own is true when it is not empty;
contains() reads the string-value of a node-set's first node. Whitespace
between tokens is allowed anywhere. Nodes come back in document order without
duplicates. Adjacent text and CDATA children form one text node, as in the
XPath data model.
"""

import re

from tools.defs.xmldoc import BuildError, CData, Element, Text

_TOKEN = re.compile(r"""\s*(?:
    (?P<literal>"[^"]*"|'[^']*')
  | (?P<number>[0-9]+)
  | (?P<op>//|::|\.\.|!=|[/\[\]()@,|=*.])
  | (?P<name>[A-Za-z_][\w.\-]*)
  )""", re.X)


class _Document:
    """The document node: its only child is the root element."""

    def __repr__(self):
        return "<document>"


DOCUMENT = _Document()


class Attribute:
    """An attribute node: its owner element, name and value."""

    __slots__ = ("owner", "name", "value")

    def __init__(self, owner, name, value):
        self.owner = owner
        self.name = name
        self.value = value


class TextNode:
    """A text node of the XPath data model: a run of adjacent Text and CDATA children
    of `parent`, the first of them at `at`."""

    __slots__ = ("parent", "at", "value")

    def __init__(self, parent, at, value):
        self.parent = parent
        self.at = at
        self.value = value


class _Step:
    __slots__ = ("axis", "test", "predicates")

    def __init__(self, axis, test, predicates):
        self.axis = axis  # "child", "attribute", "self" or "descendant-or-self"
        self.test = test  # ("name", name), ("any",), ("text",) or ("node",)
        self.predicates = predicates


# The step a "//" separator stands for.
_DESCENDANT_OR_SELF = _Step("descendant-or-self", ("node",), [])


class _Path:
    __slots__ = ("absolute", "steps")

    def __init__(self, absolute, steps):
        self.absolute = absolute
        self.steps = steps


class _Literal:
    __slots__ = ("value",)

    def __init__(self, value):
        self.value = value


class _Or:
    __slots__ = ("terms",)

    def __init__(self, terms):
        self.terms = terms


class _Equals:
    __slots__ = ("left", "right")

    def __init__(self, left, right):
        self.left = left
        self.right = right


class _Contains:
    __slots__ = ("haystack", "needle")

    def __init__(self, haystack, needle):
        self.haystack = haystack
        self.needle = needle


def _tokenize(text):
    tokens = []
    at = 0
    while True:
        match = _TOKEN.match(text, at)
        if match is None or match.end() == at:
            if text[at:].strip():
                raise BuildError(f"unsupported xpath {text!r}")
            return tokens
        kind = match.lastgroup
        tokens.append((kind, match.group(kind)))
        at = match.end()


class _Parser:
    def __init__(self, text):
        self.text = text
        self.tokens = _tokenize(text)
        self.at = 0

    def fail(self):
        raise BuildError(f"unsupported xpath {self.text!r}")

    def peek(self, offset=0):
        at = self.at + offset
        return self.tokens[at] if at < len(self.tokens) else (None, None)

    def accept(self, kind, value=None):
        token = self.peek()
        if token[0] == kind and (value is None or token[1] == value):
            self.at += 1
            return token[1]
        return None

    def expect(self, kind, value=None):
        taken = self.accept(kind, value)
        if taken is None:
            self.fail()
        return taken

    def parse(self):
        paths = [self.location_path()]
        while self.accept("op", "|"):
            paths.append(self.location_path())
        if self.at != len(self.tokens):
            self.fail()
        return paths

    def location_path(self):
        absolute = False
        steps = []
        if self.accept("op", "/"):
            absolute = True
        elif self.accept("op", "//"):
            absolute = True
            steps.append(_DESCENDANT_OR_SELF)
        steps.append(self.step())
        while True:
            if self.accept("op", "/"):
                steps.append(self.step())
            elif self.accept("op", "//"):
                steps.append(_DESCENDANT_OR_SELF)
                steps.append(self.step())
            else:
                return _Path(absolute, steps)

    def step(self):
        if self.accept("op", "."):
            return _Step("self", ("node",), [])
        if self.accept("op", "@"):
            axis = "attribute"
            test = self.name_test()
        elif self.peek()[0] == "name" and self.peek(1) == ("op", "::"):
            if self.peek()[1] != "self":
                self.fail()
            self.at += 2
            axis = "self"
            test = self.name_test()
        elif self.peek()[0] == "name" and self.peek(1) == ("op", "("):
            if self.peek()[1] != "text":
                self.fail()
            self.at += 1
            self.expect("op", "(")
            self.expect("op", ")")
            axis = "child"
            test = ("text",)
        else:
            axis = "child"
            test = self.name_test()
        predicates = []
        while self.accept("op", "["):
            predicates.append(self.predicate())
            self.expect("op", "]")
        return _Step(axis, test, predicates)

    def name_test(self):
        if self.accept("op", "*"):
            return ("any",)
        return ("name", self.expect("name"))

    def predicate(self):
        kind, value = self.peek()
        if kind == "number" and self.peek(1) == ("op", "]"):
            self.at += 1
            return ("position", int(value))
        if (kind, value) == ("name", "last") and self.peek(1) == ("op", "(") and self.peek(2) == ("op", ")") \
                and self.peek(3) == ("op", "]"):
            self.at += 3
            return ("last",)
        return ("bool", self.or_expression())

    def or_expression(self):
        terms = [self.equality()]
        while self.accept("name", "or"):
            terms.append(self.equality())
        return terms[0] if len(terms) == 1 else _Or(terms)

    def equality(self):
        left = self.operand()
        if self.accept("op", "="):
            return _Equals(left, self.operand())
        return left

    def operand(self):
        kind, value = self.peek()
        if kind == "literal":
            self.at += 1
            return _Literal(value[1:-1])
        if (kind, value) == ("name", "contains") and self.peek(1) == ("op", "("):
            self.at += 2
            haystack = self.operand()
            self.expect("op", ",")
            needle = self.operand()
            self.expect("op", ")")
            return _Contains(haystack, needle)
        if kind == "name" or (kind == "op" and value in (".", "@", "*")):
            return self.location_path()
        self.fail()


def string_value(node):
    """The XPath string-value of a node."""
    if type(node) is Element:
        return node.inner_text()
    return node.value


def _text_nodes(element):
    runs = []
    current = None
    for at, child in enumerate(element.children):
        if type(child) is Text or type(child) is CData:
            if current is None:
                current = (at, [])
                runs.append(current)
            current[1].append(child.value)
        else:
            current = None
    return [TextNode(element, at, "".join(parts)) for at, parts in runs]


def _matches(test, element):
    return test[0] == "any" or test[0] == "node" or (test[0] == "name" and element.name == test[1])


class _Evaluation:
    """One select: the document's root element and the optional top-level index."""

    def __init__(self, root, index):
        self.root = root
        self.index = index

    def path(self, path, context):
        nodes = [DOCUMENT] if path.absolute else context
        # Whether a node of `nodes` may be another's ancestor. Steps from disjoint
        # nodes in document order give disjoint nodes in document order; after a
        # descendant-or-self step the results are sorted again.
        nested = False
        for step in path.steps:
            if step is _DESCENDANT_OR_SELF:
                out = []
                for node in nodes:
                    out.append(node)
                    if node is DOCUMENT:
                        out.append(self.root)
                        _collect_descendants(self.root, out)
                    elif type(node) is Element:
                        _collect_descendants(node, out)
                nodes = self.document_order(out) if nested else out
                nested = True
                continue
            selected = []
            for node in nodes:
                candidates, predicates = self.axis(step, node)
                for predicate in predicates:
                    candidates = self.filter(candidates, predicate)
                selected.extend(candidates)
            nodes = self.document_order(selected) if nested and len(nodes) > 1 else selected
        return nodes

    def axis(self, step, node):
        """The step's candidates from one context node, in document order, and the
        predicates still to filter them with."""
        test = step.test
        if step.axis == "self":
            if node is DOCUMENT:
                return ([node] if test[0] == "node" else []), step.predicates
            if test[0] == "node" or (type(node) is Element and _matches(test, node)):
                return [node], step.predicates
            return [], step.predicates
        if type(node) is not Element:
            if node is DOCUMENT and step.axis == "child" and test[0] != "text" and _matches(test, self.root):
                return [self.root], step.predicates
            return [], step.predicates
        if step.axis == "attribute":
            if test[0] == "any":
                return [Attribute(node, name, value) for name, value in node.attrs.items()], step.predicates
            value = node.attrs.get(test[1])
            return ([] if value is None else [Attribute(node, test[1], value)]), step.predicates
        if test[0] == "text":
            return _text_nodes(node), step.predicates
        if node is self.root and self.index is not None and test[0] == "name":
            # The root's children through the index, which also answers a first
            # predicate comparing child elements with literals.
            if step.predicates:
                pairs = _child_literal_pairs(step.predicates[0])
                if pairs is not None:
                    return self.index.matching(test[1], pairs), step.predicates[1:]
            return list(self.index.top_level(test[1])), step.predicates
        return [c for c in node.children if type(c) is Element and _matches(test, c)], step.predicates

    def filter(self, candidates, predicate):
        if predicate[0] == "position":
            position = predicate[1]
            return [candidates[position - 1]] if 1 <= position <= len(candidates) else []
        if predicate[0] == "last":
            return candidates[-1:]
        expression = predicate[1]
        return [c for c in candidates if self.truth(expression, c)]

    def value(self, expression, node):
        """("nodes", list), ("string", str) or ("boolean", bool)."""
        kind = type(expression)
        if kind is _Literal:
            return ("string", expression.value)
        if kind is _Path:
            return ("nodes", self.path(expression, [node]))
        if kind is _Or:
            return ("boolean", any(self.truth(term, node) for term in expression.terms))
        if kind is _Equals:
            return ("boolean", _equals(self.value(expression.left, node), self.value(expression.right, node)))
        haystack = _string(self.value(expression.haystack, node))
        return ("boolean", _string(self.value(expression.needle, node)) in haystack)

    def truth(self, expression, node):
        kind, value = self.value(expression, node)
        return bool(value)

    def document_order(self, nodes):
        """The nodes without duplicates, sorted into document order."""
        seen = set()
        unique = []
        for node in nodes:
            if id(node) not in seen:
                seen.add(id(node))
                unique.append(node)
        if len(unique) < 2:
            return unique
        return sorted(unique, key=self.order_key)

    def order_key(self, node):
        if node is DOCUMENT:
            return ()
        if type(node) is Attribute:
            # An element's attributes come after it and before its children.
            return self.order_key(node.owner) + (-1, list(node.owner.attrs).index(node.name))
        if type(node) is TextNode:
            return self.order_key(node.parent) + (node.at,)
        path = []
        while node.parent is not None:
            parent = node.parent
            if parent is self.root and self.index is not None:
                path.append(self.index.position(node))
            else:
                path.append(next(i for i, c in enumerate(parent.children) if c is node))
            node = parent
        path.append(0)  # The root element, the document's only child.
        path.reverse()
        return tuple(path)


def _collect_descendants(element, out):
    for child in element.children:
        if type(child) is Element:
            out.append(child)
            _collect_descendants(child, out)


def _child_literal_pairs(predicate):
    """[(child name, literal), ...] when the predicate is `name="v"` or an `or` of such
    comparisons, the form the top-level index answers; otherwise None."""
    if predicate[0] != "bool":
        return None
    expression = predicate[1]
    terms = expression.terms if type(expression) is _Or else [expression]
    pairs = []
    for term in terms:
        if type(term) is not _Equals:
            return None
        path, literal = term.left, term.right
        if type(path) is _Literal:
            path, literal = literal, path
        if type(path) is not _Path or type(literal) is not _Literal or path.absolute or len(path.steps) != 1:
            return None
        step = path.steps[0]
        if step.axis != "child" or step.test[0] != "name" or step.predicates:
            return None
        pairs.append((step.test[1], literal.value))
    return pairs


def _string(value):
    kind, item = value
    if kind == "nodes":
        return string_value(item[0]) if item else ""
    if kind == "boolean":
        return "true" if item else "false"
    return item


def _equals(left, right):
    if left[0] == "boolean" or right[0] == "boolean":
        return bool(left[1]) == bool(right[1])
    if left[0] == "nodes" and right[0] == "nodes":
        values = {string_value(n) for n in right[1]}
        return any(string_value(n) in values for n in left[1])
    if left[0] == "nodes":
        return any(string_value(n) == right[1] for n in left[1])
    if right[0] == "nodes":
        return any(string_value(n) == left[1] for n in right[1])
    return left[1] == right[1]


class XPath:
    """One parsed xpath of the supported subset."""

    def __init__(self, text):
        self.text = text
        self._paths = _Parser(text).parse()
        self.has_descendant_step = any(step is _DESCENDANT_OR_SELF for p in self._paths for step in p.steps)

    def select(self, root, index=None):
        """XmlDocument.SelectNodes: the matching nodes in document order. The index, when
        given, must describe root's current top level (DocumentIndex)."""
        evaluation = _Evaluation(root, index)
        if len(self._paths) == 1:
            return evaluation.path(self._paths[0], [DOCUMENT])
        nodes = []
        for path in self._paths:
            nodes.extend(evaluation.path(path, [DOCUMENT]))
        return evaluation.document_order(nodes)

    def select_first(self, root, index=None):
        """XmlDocument.SelectSingleNode: the first match in document order, or None."""
        nodes = self.select(root, index)
        return nodes[0] if nodes else None


class DocumentIndex:
    """The unified document's top level by element name and by the text of named
    children, for the steps that open almost every patch (`Defs/ThingDef[defName="X"]`).

    Whoever edits the document calls touch(element) after changing that element's
    children, text or attributes; the index then refreshes what the change can reach.
    """

    def __init__(self, root):
        self.root = root
        self._reset()

    def _reset(self):
        self._by_name = None
        self._positions = None
        self._tables = {}  # (element name, child name) -> {text: [elements in document order]}
        self._values = {}  # (element name, child name, element) -> the texts it is listed under

    def _build(self):
        self._by_name = {}
        self._positions = {}
        for position, child in enumerate(self.root.children):
            if type(child) is Element:
                self._by_name.setdefault(child.name, []).append(child)
                self._positions[child] = position

    def top_level(self, name):
        if self._by_name is None:
            self._build()
        return self._by_name.get(name, ())

    def position(self, element):
        if self._positions is None:
            self._build()
        return self._positions[element]

    def matching(self, name, pairs):
        """The root's children named `name` with a child element named pairs[i][0] whose
        string-value is pairs[i][1], for some i, in document order."""
        found = []
        for child_name, text in pairs:
            found.extend(self._table(name, child_name).get(text, ()))
        if len(pairs) == 1:
            return found
        unique = {id(e): e for e in found}
        return sorted(unique.values(), key=self.position)

    def _table(self, name, child_name):
        key = (name, child_name)
        table = self._tables.get(key)
        if table is None:
            table = {}
            for element in self.top_level(name):
                texts = _child_texts(element, child_name)
                self._values[(name, child_name, element)] = texts
                for text in texts:
                    table.setdefault(text, []).append(element)
            self._tables[key] = table
        return table

    def touch(self, element):
        """Called after element's children, text or attributes changed."""
        if element is self.root:
            self._reset()
            return
        top = element
        while top.parent is not None and top.parent is not self.root:
            top = top.parent
        if top.parent is not self.root or self._by_name is None:
            return  # Detached, or nothing indexed yet.
        for (name, child_name), table in self._tables.items():
            if name != top.name:
                continue
            for text in self._values[(name, child_name, top)]:
                table[text] = [e for e in table[text] if e is not top]
            texts = _child_texts(top, child_name)
            self._values[(name, child_name, top)] = texts
            for text in texts:
                listed = table.setdefault(text, [])
                listed.append(top)
                if len(listed) > 1:
                    listed.sort(key=self.position)


def _child_texts(element, child_name):
    texts = []
    for child in element.children:
        if type(child) is Element and child.name == child_name:
            text = child.inner_text()
            if text not in texts:
                texts.append(text)
    return tuple(texts)
