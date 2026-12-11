"""The unified document and the patch operations that edit it (docs/data-pack.md).

LoadedModManager.ApplyPatches runs every mod's patch operations, in mod order,
on the document CombineIntoUnifiedXML made. ModContentPack.LoadPatches reads
each Operation element with DirectXmlToObject: its Class attribute names the
PatchOperation subclass and each child element sets the field of its name.
This module holds the document, the edits the operations make to it, and the
operations of Verse; a mod assembly adds its own operation classes to the
catalog (tools/defs/ce_pack.py for Combat Extended's).

The game evaluates a selection lazily while some operations edit the document
(XPathNodeList); the generator selects first and edits after. The two agree
unless an edit adds a node the selection itself reaches; the operations that
can do that check, and fail when it happens.
"""

from tools.defs import xmldoc
from tools.defs.xmldoc import BuildError, Element
from tools.defs.xpath import DocumentIndex, XPath

# PatchOperation.Success and the Order enums of PatchOperationAdd and PatchOperationInsert, parsed by name.
PATCH_SUCCESS = ("Normal", "Invert", "Always", "Never")
PATCH_ORDER = ("Append", "Prepend")
_TRUE_FALSE = {"true": True, "false": False}


class Origin:
    """Where a top-level node of the unified document came from (LoadedModManager's assetlookup)."""

    __slots__ = ("mod", "source")

    def __init__(self, mod, source):
        self.mod = mod  # None for a node a patch inserted, as the game's lookup has no asset for it.
        self.source = source


def def_name_of(element):
    """The defName the deserializer ends with: the last defName child sets the field last."""
    name = None
    for child in element.children:
        if type(child) is Element and child.name == "defName":
            name = child.inner_text()
    return name


class Document:
    """LoadedModManager.CombineIntoUnifiedXML's document: one Defs root, each top node's
    origin, and the index its selections use. Patches edit it only through the methods
    below, which keep the origins and the index current."""

    def __init__(self):
        self.root = Element("Defs")
        self.origins = {}
        self.index = DocumentIndex(self.root)

    def describe(self, node):
        origin = self.origins.get(node)
        where = "(patched)" if origin is None else origin.source
        ident = node.attrs.get("Name") or def_name_of(node) or ""
        return f"{where}: {node.name} {ident}".rstrip()

    def add_asset_node(self, node, origin):
        """CombineIntoUnifiedXML: a root child of a Defs file, appended to the root."""
        self.root.append(node)
        self.origins[node] = origin
        self.index.touch(self.root)

    def select(self, xpath):
        return xpath.select(self.root, self.index)

    def select_first(self, xpath):
        return xpath.select_first(self.root, self.index)

    def insert(self, parent, at, nodes, source):
        """Inserts nodes made for parent (xmldoc.clone(node, parent)) at position `at`.
        A node inserted at the top level is a patched def: it has no asset, and its
        source is the patch file."""
        parent.children[at:at] = nodes
        for node in nodes:
            if type(node) is Element:
                node.parent = parent
                if parent is self.root:
                    self.origins[node] = Origin(None, source)
        self.index.touch(parent)

    def remove(self, node):
        """XmlNode.RemoveChild on the node's parent."""
        parent = node.parent
        del parent.children[position_of(parent, node)]
        node.parent = None
        self.index.touch(parent)

    def changed(self, element):
        """After an edit of the element's attributes, or of its children made in place."""
        self.index.touch(element)


def position_of(parent, node):
    for i, child in enumerate(parent.children):
        if child is node:
            return i
    raise BuildError(f"{node!r} is not a child of {parent!r}")


class PatchContext:
    """What a running operation reads besides its own fields."""

    def __init__(self, document, active, warnings):
        self.document = document
        self.active = active  # build_pack.ActiveMods
        self.warnings = warnings
        self.source = None  # The file of the top-level operation being applied.


class Operation:
    """Verse.PatchOperation: the success rule around one subclass's worker.

    `members` maps each XML member to how DirectXmlToObject reads it; `required`
    lists the members without which the game's worker would throw."""

    type_name = "PatchOperation"
    members = {}
    required = ()

    def __init__(self, source):
        self.source = source
        self.success = "Normal"
        self.never_succeeded = True

    def apply(self, context):
        """PatchOperation.Apply."""
        result = self.worker(context)
        if self.success == "Always":
            result = True
        elif self.success == "Never":
            result = False
        elif self.success == "Invert":
            result = not result
        if result:
            self.never_succeeded = False
        return result

    def worker(self, context):
        raise NotImplementedError

    def describe(self):
        """The operation's ToString(), as the game's failure message prints it."""
        return self.type_name

    def elements(self, nodes):
        """The selected nodes, which the editing operations require to be elements."""
        for node in nodes:
            if type(node) is not Element:
                raise BuildError(f"{self.source}: {self.describe()} selects a node that is not an element")
        return nodes

    def check_live_selection(self, context, selected):
        """Fails when the edit added a node this operation's own selection now reaches,
        where the game's lazy iteration and the generator's would differ."""
        before = {id(node) for node in selected}
        added = [node for node in context.document.select(self.xpath) if id(node) not in before]
        if added:
            raise BuildError(f"{self.source}: {self.describe()} adds nodes its own selection reaches; "
                             "the game's live iteration over them is not modelled")


def _one_line(text):
    return " ".join(text.split())


class Pathed(Operation):
    """Verse.PatchOperationPathed."""

    members = {"xpath": "xpath"}
    required = ("xpath",)

    def describe(self):
        return f"{self.type_name}({_one_line(self.xpath.text)})"


class PatchOperationAdd(Pathed):
    type_name = "PatchOperationAdd"
    members = {"xpath": "xpath", "value": "container", "order": "order"}
    required = ("xpath", "value")
    order = "Append"

    def worker(self, context):
        document = context.document
        nodes = self.elements(document.select(self.xpath))
        for node in nodes:
            clones = [xmldoc.clone(child, node) for child in self.value.children]
            document.insert(node, len(node.children) if self.order == "Append" else 0, clones, context.source)
        if self.xpath.has_descendant_step:
            self.check_live_selection(context, nodes)
        return bool(nodes)


class PatchOperationInsert(Pathed):
    type_name = "PatchOperationInsert"
    members = {"xpath": "xpath", "value": "container", "order": "order"}
    required = ("xpath", "value")
    order = "Prepend"

    def worker(self, context):
        document = context.document
        nodes = self.elements(document.select(self.xpath))
        for node in nodes:
            parent = node.parent
            if parent is None:
                raise BuildError(f"{self.source}: {self.describe()} would insert beside the document root")
            clones = [xmldoc.clone(child, parent) for child in self.value.children]
            at = position_of(parent, node)
            if self.order == "Append":
                # Each child goes in right after the node, so they end up in reverse order.
                clones.reverse()
                at += 1
            document.insert(parent, at, clones, context.source)
        self.check_live_selection(context, nodes)
        return bool(nodes)


class PatchOperationReplace(Pathed):
    type_name = "PatchOperationReplace"
    members = {"xpath": "xpath", "value": "container"}
    required = ("xpath", "value")

    def worker(self, context):
        document = context.document
        nodes = self.elements(document.select(self.xpath))
        for node in nodes:
            parent = node.parent
            if parent is None:
                raise BuildError(f"{self.source}: {self.describe()} would replace the document root")
            clones = [xmldoc.clone(child, parent) for child in self.value.children]
            document.insert(parent, position_of(parent, node), clones, context.source)
            document.remove(node)
        return bool(nodes)


class PatchOperationRemove(Pathed):
    type_name = "PatchOperationRemove"

    def worker(self, context):
        document = context.document
        nodes = self.elements(document.select(self.xpath))
        for node in nodes:
            if node.parent is None:
                raise BuildError(f"{self.source}: {self.describe()} would remove the document root")
            document.remove(node)
        return bool(nodes)


class _Attribute(Pathed):
    """Verse.PatchOperationAttribute."""

    members = {"xpath": "xpath", "attribute": "string", "value": "string"}
    required = ("xpath", "attribute", "value")

    def describe(self):
        return f"{super().describe()}({self.attribute})"


class PatchOperationAttributeSet(_Attribute):
    type_name = "PatchOperationAttributeSet"

    def worker(self, context):
        nodes = self.elements(context.document.select(self.xpath))
        for node in nodes:
            # An existing attribute keeps its place; a new one goes last (XmlAttributeCollection.Append).
            node.attrs[self.attribute] = self.value
            context.document.changed(node)
        if self.xpath.has_descendant_step:
            self.check_live_selection(context, nodes)
        return bool(nodes)


class PatchOperationAttributeAdd(_Attribute):
    type_name = "PatchOperationAttributeAdd"

    def worker(self, context):
        nodes = self.elements(context.document.select(self.xpath))
        added = False
        for node in nodes:
            if self.attribute not in node.attrs:
                node.attrs[self.attribute] = self.value
                context.document.changed(node)
                added = True
        if self.xpath.has_descendant_step:
            self.check_live_selection(context, nodes)
        return added


class PatchOperationAddModExtension(Pathed):
    type_name = "PatchOperationAddModExtension"
    members = {"xpath": "xpath", "value": "container"}
    required = ("xpath", "value")

    def worker(self, context):
        document = context.document
        nodes = self.elements(document.select(self.xpath))
        for node in nodes:
            extensions = node.first_element("modExtensions")
            if extensions is None:
                extensions = Element("modExtensions", parent=node)
                document.insert(node, len(node.children), [extensions], context.source)
            clones = [xmldoc.clone(child, extensions) for child in self.value.children]
            document.insert(extensions, len(extensions.children), clones, context.source)
        if self.xpath.has_descendant_step:
            self.check_live_selection(context, nodes)
        return bool(nodes)


class PatchOperationTest(Pathed):
    type_name = "PatchOperationTest"

    def worker(self, context):
        return context.document.select_first(self.xpath) is not None


class PatchOperationConditional(Pathed):
    type_name = "PatchOperationConditional"
    members = {"xpath": "xpath", "match": "operation", "nomatch": "operation"}
    match = None
    nomatch = None

    def worker(self, context):
        if context.document.select_first(self.xpath) is not None:
            if self.match is not None:
                return self.match.apply(context)
        elif self.nomatch is not None:
            return self.nomatch.apply(context)
        if self.match is None:
            return self.nomatch is not None
        return True


class PatchOperationFindMod(Operation):
    type_name = "PatchOperationFindMod"
    members = {"mods": "strings", "match": "operation", "nomatch": "operation"}
    required = ("mods",)
    match = None
    nomatch = None

    def worker(self, context):
        # ModLister.HasActiveModWithName: by ModMetaData.Name, which is the folder name
        # for the official content and About.xml's name for a mod.
        if any(context.active.has_mod_named(name) for name in self.mods):
            if self.match is not None:
                return self.match.apply(context)
        elif self.nomatch is not None:
            return self.nomatch.apply(context)
        return True

    def describe(self):
        return f"{self.type_name}({', '.join(self.mods)})"


class PatchOperationSequence(Operation):
    type_name = "PatchOperationSequence"
    members = {"operations": "operations"}
    required = ("operations",)
    last_failed = None

    def worker(self, context):
        for operation in self.operations:
            if not operation.apply(context):
                self.last_failed = operation
                return False
        return True

    def describe(self):
        text = f"{self.type_name}(count={len(self.operations)}"
        if self.last_failed is not None:
            text += f", lastFailedOperation={self.last_failed.describe()}"
        return text + ")"


# The Verse operations, under the names a Class attribute may give them
# (GenTypes resolves both the bare name and the namespaced one).
VERSE_OPERATIONS = {}
for _operation in (PatchOperationAdd, PatchOperationInsert, PatchOperationReplace, PatchOperationRemove,
                   PatchOperationAttributeSet, PatchOperationAttributeAdd, PatchOperationAddModExtension,
                   PatchOperationTest, PatchOperationConditional, PatchOperationFindMod, PatchOperationSequence):
    VERSE_OPERATIONS[_operation.type_name] = _operation
    VERSE_OPERATIONS["Verse." + _operation.type_name] = _operation


def read_bool(text, where):
    """ParseHelper's bool: true or false, any case, surrounding whitespace ignored."""
    value = _TRUE_FALSE.get(text.strip().lower())
    if value is None:
        raise BuildError(f"{where}: {text!r} is not a bool")
    return value


def read_operation(element, source, catalog):
    """DirectXmlToObject.ObjectFromXml<PatchOperation> for one Operation (or nested) element."""
    class_name = element.attrs.get("Class")
    if class_name is None:
        raise BuildError(f"{source}: an Operation has no Class attribute")
    implementation = catalog.get(class_name)
    if implementation is None:
        raise BuildError(f"{source}: patch operation class {class_name} is not supported")
    operation = implementation(source)
    kind = implementation.type_name
    for child in element.elements():
        if child.name == "success":
            reader = "success"
        else:
            reader = implementation.members.get(child.name)
            if reader is None:
                raise BuildError(f"{source}: {kind} has no member {child.name}")
        setattr(operation, child.name, _read_member(reader, child, source, catalog, kind))
    for name in implementation.required:
        if getattr(operation, name, None) is None:
            raise BuildError(f"{source}: {kind} is missing a member")
    return operation


def _read_member(reader, element, source, catalog, kind):
    text = element.inner_text
    if reader == "xpath":
        return XPath(text())
    if reader == "container":
        return element  # XmlContainer.node
    if reader == "string":
        return text()
    if reader == "bool":
        return read_bool(text(), f"{source}: {kind}.{element.name}")
    if reader in ("order", "success"):
        value = text()
        if value not in (PATCH_ORDER if reader == "order" else PATCH_SUCCESS):
            raise BuildError(f"{source}: unknown {reader} {value!r}")
        return value
    if reader == "operation":
        return read_operation(element, source, catalog)
    items = element.elements()
    if any(item.name != "li" for item in items):
        raise BuildError(f"{source}: {kind}.{element.name} holds an element that is not li")
    if reader == "operations":
        return [read_operation(item, source, catalog) for item in items]
    if reader == "strings":
        return [item.inner_text() for item in items]
    raise BuildError(f"{source}: {kind}.{element.name}: unknown member reader {reader}")


def load_patches(mod, warnings, catalog):
    """ModContentPack.LoadPatches: every Operation of every Patches/**/*.xml file of the mod."""
    operations = []
    for path in mod.xml_assets("Patches"):
        source = mod.asset_name(path)
        root = xmldoc.parse(path.read_bytes(), source)
        if root.name != "Patch":
            warnings.add(source, f"unexpected document element {root.name}, expected Patch")
            continue
        for child in root.elements():
            if child.name != "Operation":
                warnings.add(source, f"unexpected element {child.name}, expected Operation")
                continue
            operations.append(read_operation(child, source, catalog))
    return operations
