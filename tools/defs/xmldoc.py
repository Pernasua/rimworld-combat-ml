"""The XML node model the def loader works on.

A parsed file holds what the game's XmlDocument holds after
Verse.LoadableXmlAsset reads it with IgnoreComments, IgnoreWhitespace and
CheckCharacters off:

- A leading UTF-8 byte order mark is skipped and the bytes are read as UTF-8
  whatever the XML declaration says, because the game decodes the file itself
  (Encoding.UTF8.GetString) and hands the reader a string.
- Comments are dropped. A comment still ends a text node, so text on both sides
  of it becomes two text nodes, as System.Xml's reader reports them.
- A text node made only of XML whitespace (space, tab, CR, LF) is dropped. Any
  other text is kept exactly, leading and trailing spaces included.
- Entity and character references are expanded, line ends become LF and
  attribute values are normalized, as any conforming reader does.
- CDATA sections stay separate nodes; the game's loader treats them
  differently from text.
- A document type declaration is an error, as it is for the game's reader
  (DtdProcessing.Prohibit, the XmlReaderSettings default).
"""

from xml.parsers import expat

_XML_WHITESPACE = " \t\n\r"


class XmlError(Exception):
    """A file the game's reader would reject, or that the extractor cannot represent."""


class BuildError(Exception):
    """A condition that stops the generator: the game would throw, or the inputs are unusable."""


class Element:
    __slots__ = ("name", "attrs", "children", "parent")

    def __init__(self, name, attrs=None, parent=None):
        self.name = name
        # Attribute order is kept; System.Xml keeps it and some rules move an
        # attribute to the end (XmlAttributeCollection.Append).
        self.attrs = {} if attrs is None else attrs
        self.children = []
        self.parent = parent

    def elements(self):
        return [c for c in self.children if type(c) is Element]

    def first_element(self, name):
        """XmlNode[name]: the first child element with this name, or None."""
        for c in self.children:
            if type(c) is Element and c.name == name:
                return c
        return None

    def inner_text(self):
        """XmlNode.InnerText: the text of every text and CDATA descendant, in order."""
        parts = []
        _collect_text(self, parts)
        return "".join(parts)

    def append(self, node):
        if type(node) is Element:
            node.parent = self
        self.children.append(node)

    def __repr__(self):
        return f"<Element {self.name} {self.attrs!r} children={len(self.children)}>"


class Text:
    __slots__ = ("value",)

    def __init__(self, value):
        self.value = value

    def __repr__(self):
        return f"Text({self.value!r})"


class CData:
    __slots__ = ("value",)

    def __init__(self, value):
        self.value = value

    def __repr__(self):
        return f"CData({self.value!r})"


class ProcessingInstruction:
    __slots__ = ("target", "data")

    def __init__(self, target, data):
        self.target = target
        self.data = data

    def __repr__(self):
        return f"ProcessingInstruction({self.target!r}, {self.data!r})"


def _collect_text(element, parts):
    for c in element.children:
        t = type(c)
        if t is Element:
            _collect_text(c, parts)
        elif t is Text or t is CData:
            parts.append(c.value)


def clone(node, parent=None):
    """XmlNode.CloneNode(deep: true) and XmlDocument.ImportNode(node, deep: true)."""
    t = type(node)
    if t is Element:
        copy = Element(node.name, dict(node.attrs), parent)
        copy.children = [clone(c, copy) for c in node.children]
        return copy
    if t is Text:
        return Text(node.value)
    if t is CData:
        return CData(node.value)
    return ProcessingInstruction(node.target, node.data)


def parse(data, where):
    """Parses one file's bytes and returns its document element."""
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    # The encoding argument overrides the declaration, as the game's decoding does.
    parser = expat.ParserCreate("UTF-8")
    parser.ordered_attributes = True
    parser.buffer_text = True
    stack = []
    pending = []
    state = {"root": None, "cdata": False}

    def flush_text():
        if not pending:
            return
        value = "".join(pending)
        pending.clear()
        if stack and value.strip(_XML_WHITESPACE):
            stack[-1].children.append(Text(value))

    def start_element(name, attributes):
        flush_text()
        attrs = dict(zip(attributes[0::2], attributes[1::2]))
        if attrs.get("xml:space") == "preserve":
            raise XmlError(f"{where}: xml:space=\"preserve\" is not supported (line {parser.CurrentLineNumber})")
        parent = stack[-1] if stack else None
        element = Element(name, attrs, parent)
        if parent is None:
            state["root"] = element
        else:
            parent.children.append(element)
        stack.append(element)

    def end_element(name):
        flush_text()
        stack.pop()

    def character_data(value):
        pending.append(value)

    def comment(value):
        flush_text()

    def processing_instruction(target, value):
        flush_text()
        if stack:
            stack[-1].children.append(ProcessingInstruction(target, value))

    def start_cdata():
        flush_text()
        state["cdata"] = True

    def end_cdata():
        stack[-1].children.append(CData("".join(pending)))
        pending.clear()
        state["cdata"] = False

    def doctype(*args):
        raise XmlError(f"{where}: a document type declaration is prohibited, as in the game's XML reader")

    parser.StartElementHandler = start_element
    parser.EndElementHandler = end_element
    parser.CharacterDataHandler = character_data
    parser.CommentHandler = comment
    parser.ProcessingInstructionHandler = processing_instruction
    parser.StartCdataSectionHandler = start_cdata
    parser.EndCdataSectionHandler = end_cdata
    parser.StartDoctypeDeclHandler = doctype
    try:
        parser.Parse(data, True)
    except expat.ExpatError as e:
        raise XmlError(f"{where}: {e}") from None
    return state["root"]
