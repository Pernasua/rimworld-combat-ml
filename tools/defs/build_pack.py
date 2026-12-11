"""Generates the rwsim-defs-1 pack from the reference game data (docs/data-pack.md).

The generator follows Verse.LoadedModManager.LoadAllActiveMods for a fixed mod
list: LoadModXML, CombineIntoUnifiedXML, ApplyPatches and ParseAndProcessXML
(XmlInheritance, the MayRequire filters and DefFromNodeNew's type lookup), then
DefDatabase<T>.AddAllInMods's ordering and replacement rules, and writes one
JSON object per def with a fixed member order so the file is byte-stable.

The pipeline is shared: tools/defs/ce_pack.py runs it with Combat Extended
after the DLCs and writes the difference as an overlay pack.

Run as `python3 -m tools.defs.build_pack` from the repository root.
"""

import argparse
import hashlib
import json
import os
import re
import sys
import time
from pathlib import Path

from tools.defs import deftypes
from tools.defs import patches
from tools.defs import xmldoc
from tools.defs.patches import Document, Origin, PatchContext, def_name_of
from tools.defs.xmldoc import BuildError, CData, Element, Text, XmlError
from tools.reference import paths

FORMAT = "rwsim-defs-1"
REPO_ROOT = Path(__file__).resolve().parents[2]
DEF_FWD_PATH = Path("sim/data/include/rwsim/data/def_fwd.hpp")
# Every file whose content decides the pack's content, relative to the repository root.
GENERATOR_SOURCES = (
    Path("tools/defs/build_pack.py"),
    Path("tools/defs/xmldoc.py"),
    Path("tools/defs/xpath.py"),
    Path("tools/defs/patches.py"),
    Path("tools/defs/deftypes.py"),
    Path("tools/reference/paths.py"),
    DEF_FWD_PATH,
)
DEFAULT_OUT = "data/packs/vanilla.json"
DEFAULT_MANIFEST = "data/manifest.json"
# Verse.ModContentPack.CoreModPackageId and the DLC package ids in ModsConfig's load order.
CORE_PACKAGE_ID = "ludeon.rimworld"
VANILLA_MODS = (
    CORE_PACKAGE_ID,
    "ludeon.rimworld.royalty",
    "ludeon.rimworld.ideology",
    "ludeon.rimworld.biotech",
    "ludeon.rimworld.anomaly",
    "ludeon.rimworld.odyssey",
)
# Attributes the pipeline consumes (XmlInheritance.TryRegister and
# RecursiveNodeCopyOverwriteElements, LoadedModManager.ParseAndProcessXML,
# DirectXmlToObjectNew.DefFromNodeNew and ValidateMayRequires). They are not
# members of any def, so they are absent from the output.
PIPELINE_ATTRIBUTES = frozenset({"Name", "ParentName", "Abstract", "Inherit", "MayRequire", "MayRequireAnyOf"})
BIOTECH_PACKAGE_ID = "ludeon.rimworld.biotech"
# The def types GeneDefGenerator.ImpliedGeneDefs reads. They go through the
# pipeline like registered types so their DefDatabase order is known; the ones
# the sim does not register are counted as skipped and not emitted.
IMPLIED_GENE_SOURCE_TYPES = ("GeneTemplateDef", "SkillDef", "ChemicalDef")

_SOURCE_HASH_HEAD = re.compile(r'"source_hash": "([0-9a-f]{64})"')
_ASSEMBLY_VERSION = re.compile(r'AssemblyVersion\("([^"]+)"\)')
_DEF_TYPE_ENTRY = re.compile(r"\bX\((\w+)\)")
# The field declaration after [XmlInheritanceAllowDuplicateNodes]: its name is
# the identifier before the terminating ';' or an initializer.
_ALLOW_DUPLICATE_NODES_FIELD = re.compile(r"\[XmlInheritanceAllowDuplicateNodes\]\s*\n[^\n;=]*?(\w+)\s*[;=]")
# A folder ModContentPack.InitLoadFolders loads without LoadFolders.xml: a version folder or Common.
_VERSION_FOLDER = re.compile(r"\d+\.\d+(\.\d+)*|Common")
_VERSION = re.compile(r"\d+(\.\d+)+")


class Warnings:
    """Conditions the game logs as errors and then skips. Each one is printed as it is found."""

    def __init__(self, stream=None):
        self.stream = sys.stderr if stream is None else stream
        self.lines = []

    def add(self, where, message):
        line = f"{where}: {message}"
        self.lines.append(line)
        print(f"build_pack: warning: {line}", file=self.stream)


class JsonObject:
    """A JSON object as a member list, because duplicate names are kept (docs/data-pack.md)."""

    __slots__ = ("members",)

    def __init__(self, members=None):
        self.members = [] if members is None else members

    def get(self, name):
        """The value of the first member with this name, or None."""
        for key, value in self.members:
            if key == name:
                return value
        return None

    def __repr__(self):
        return f"JsonObject({self.members!r})"


class Mod:
    """One active Verse.ModContentPack: its folder, package id, name, load order and load folders."""

    def __init__(self, folder, package_id, load_order, name=None, load_folders=None):
        self.folder = Path(folder)
        # ModMetaData.Name: About.xml's name, else the folder name (ModMetaData.Init); the
        # official content's names are its folder names.
        self.name = name or self.folder.name
        self.package_id = package_id  # ModMetaData.packageIdLowerCase
        self.load_order = load_order  # ModContentPack.loadOrder
        # ModContentPack.foldersToLoadDescendingOrder: the highest priority first.
        self.load_folders = [self.folder] if load_folders is None else list(load_folders)

    @property
    def overwrite_priority(self):
        """ModContentPack.OverwritePriority: the core mod's defs come first in every DefDatabase."""
        return 0 if self.package_id == CORE_PACKAGE_ID else 1

    def xml_assets(self, kind):
        """DirectXmlLoader.XmlAssetsInModFolder for Defs/ or Patches/.

        The load folders are read highest priority first, and a file whose path
        relative to its load folder was already seen is skipped. Within a folder
        the game takes Directory.GetFiles(..., AllDirectories) order, which depends
        on the file system; the pack fixes it to the ordinal order of that relative
        path. Names starting with "." (including "._") are skipped as the game
        skips them, and only names ending in ".xml" are read.
        """
        seen = set()
        assets = []
        for load_folder in self.load_folders:
            folder = load_folder / kind
            if not folder.is_dir():
                continue
            files = [p for p in folder.rglob("*.xml") if p.is_file() and not p.name.startswith(".")]
            for path in sorted(files, key=lambda p: p.relative_to(load_folder).as_posix()):
                key = path.relative_to(load_folder).as_posix()
                if key not in seen:
                    seen.add(key)
                    assets.append(path)
        return assets

    def asset_name(self, path):
        return f"{self.name}/{path.relative_to(self.folder).as_posix()}"

    def __repr__(self):
        return f"<Mod {self.package_id} {self.folder}>"


class ActiveMods:
    """Verse.ModLister's active-mod checks over the fixed mod list."""

    def __init__(self, package_ids, names=()):
        self.package_ids = frozenset(package_ids)
        self.names = frozenset(names)

    def is_active(self, identifier):
        # ModLister.GetActiveModWithIdentifier(id, ignorePostfix: true): the id is
        # trimmed and lowercased; Steam copy postfixes are not modelled.
        return identifier.strip().lower() in self.package_ids

    def all_active(self, identifiers):
        """ModLister.AllModsActiveNoSuffix."""
        return all(self.is_active(i) for i in identifiers)

    def any_active(self, identifiers):
        """ModLister.AnyModActiveNoSuffix."""
        return any(self.is_active(i) for i in identifiers)

    def has_mod_named(self, name):
        """ModLister.HasActiveModWithName: an exact ModMetaData.Name."""
        return name in self.names

    def requirement_met(self, element):
        """LoadedModManager.ParseAndProcessXML's checks on a def node, which
        DirectXmlToObjectNew.ValidateMayRequires repeats for list items."""
        may_require = element.attrs.get("MayRequire")
        if may_require is not None and not self.all_active(may_require.split(",")):
            return False
        any_of = element.attrs.get("MayRequireAnyOf")
        if any_of is not None and not self.any_active(any_of.split(",")):
            return False
        return True


def read_pack_def_types(text, macro="RWSIM_PACK_DEF_TYPES"):
    """The names in a def type list macro (`#define NAME(X) X(A) X(B) ...`), in order."""
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if line.startswith(f"#define {macro}(X)"):
            block = [line]
            while block[-1].rstrip().endswith("\\") and i + len(block) < len(lines):
                block.append(lines[i + len(block)])
            names = _DEF_TYPE_ENTRY.findall("\n".join(block))
            if not names:
                raise BuildError(f"{macro} lists no def types")
            if len(set(names)) != len(names):
                raise BuildError(f"{macro} lists a def type twice")
            return names
    raise BuildError(f"{macro} is not defined")


def read_about(path):
    """ModMetaData.Init's package id (lowercased) and name from an About.xml."""
    root = xmldoc.parse(path.read_bytes(), path)
    element = root.first_element("packageId")
    if element is None:
        raise BuildError(f"{path}: no packageId")
    name = root.first_element("name")
    return element.inner_text().strip().lower(), (name.inner_text() if name is not None else "")


def version_tuple(text):
    """System.Version's order over a dotted version string."""
    return tuple(int(part) for part in text.split("."))


def load_folders(folder, game_version, active):
    """ModContentPack.InitLoadFolders: the folders a mod loads, highest priority first.

    With a LoadFolders.xml (ModLoadFolders) the list is the one for the game's
    version, else for the highest defined version not above it, else `default`;
    each entry loads when its IfModActive, IfModActiveAll and IfModNotActive
    conditions hold, and the entries are taken last first. Without one a mod
    loads from its root; the version and Common folders the game would add then
    are not modelled and fail the build.
    """
    folder = Path(folder)
    path = folder / "LoadFolders.xml"
    if not path.is_file():
        extra = sorted(c.name for c in folder.iterdir() if c.is_dir() and _VERSION_FOLDER.fullmatch(c.name))
        if extra:
            raise BuildError(f"{folder}: the load folders {extra} without a LoadFolders.xml are not modelled")
        return [folder]
    versions = {}
    for version in xmldoc.parse(path.read_bytes(), path).elements():
        key = version.name.lower()
        if key.startswith("v"):
            key = key[1:]
        entries = versions.setdefault(key, [])
        for entry in version.elements():
            entries.append(entry)
    current = version_tuple(game_version)
    chosen = versions.get(game_version)
    if not chosen:
        defined = sorted((k for k in versions if "." in k and _VERSION.fullmatch(k) and version_tuple(k) <= current),
                         reverse=True)
        chosen = versions.get(defined[0]) if defined else versions.get("default")
    if chosen is None:
        raise BuildError(f"{path}: no load folders for version {game_version}")
    folders = []
    for entry in reversed(chosen):

        def ids(attribute):
            value = entry.attrs.get(attribute)
            return None if value is None else [part.strip() for part in value.split(",")]

        any_of, all_of, none_of = ids("IfModActive"), ids("IfModActiveAll"), ids("IfModNotActive")
        if any_of and not active.any_active(any_of):
            continue
        if all_of and not active.all_active(all_of):
            continue
        if none_of and active.any_active(none_of):
            continue
        name = entry.inner_text()
        # "/" or "\\" is the root; a backslash separates folders, as on Windows.
        folders.append(folder if name in ("/", "\\") else folder / name.replace("\\", "/"))
    return folders


def active_mods(data_root, package_ids, mod_folders=None, game_version=None):
    """The folders of the active package ids, in load order: Data/<Mod> for the official
    content, `mod_folders[package_id]` for the others."""
    by_id = {}
    for about in sorted(Path(data_root).glob("*/About/About.xml")):
        package_id, _ = read_about(about)
        if package_id in by_id:
            raise BuildError(f"{about}: package id {package_id} is also declared by {by_id[package_id]}")
        by_id[package_id] = about.parents[1]
    for package_id, folder in (mod_folders or {}).items():
        about = Path(folder) / "About" / "About.xml"
        declared, _ = read_about(about)
        if declared != package_id:
            raise BuildError(f"{about}: package id {declared}, expected {package_id}")
        if package_id in by_id:
            raise BuildError(f"{about}: package id {package_id} is also declared by {by_id[package_id]}")
        by_id[package_id] = Path(folder)
    active = ActiveMods(package_ids)
    mods = []
    for load_order, package_id in enumerate(package_ids):
        if package_id not in by_id:
            raise BuildError(f"active mod {package_id} has no folder under {data_root}")
        folder = by_id[package_id]
        _, name = read_about(folder / "About" / "About.xml")
        folders = None if game_version is None else load_folders(folder, game_version, active)
        mods.append(Mod(folder, package_id, load_order, name, folders))
    return mods


class GameAssembly:
    """Assembly-CSharp: its declarations come from the ilspycmd decompile, and it
    defines the Verse patch operations."""

    operations = patches.VERSE_OPERATIONS

    def __init__(self, reference):
        self.reference = Path(reference)
        self.root = self.reference / "Assembly-CSharp"

    def source_files(self):
        return sorted(self.root.rglob("*.cs"))

    def hash_files(self):
        """(label, path) for every file the assembly's part of the pack depends on."""
        return [(path.relative_to(self.reference).as_posix(), path) for path in self.source_files()]

    def declarations(self):
        return deftypes.scan(self.root)


class SourceAssembly:
    """A mod assembly built from C# source: the .cs files its SDK-style project
    compiles (every **/*.cs under the project folder but bin/, obj/ and the
    project's Compile Remove items), and the patch operation classes it defines."""

    def __init__(self, project, label, operations):
        self.project = Path(project)
        self.label = label  # The hash label prefix, such as the mod's package id.
        self.operations = operations

    def source_files(self):
        folder = self.project.parent
        removed = [re.compile(_msbuild_glob(item)) for item in compile_removals(self.project)]
        files = []
        for path in sorted(folder.rglob("*.cs")):
            relative = path.relative_to(folder).as_posix()
            if relative.split("/", 1)[0] in ("bin", "obj") or any(r.fullmatch(relative) for r in removed):
                continue
            files.append(path)
        return files

    def hash_files(self):
        folder = self.project.parent
        return [(f"{self.label}/{path.relative_to(folder).as_posix()}", path)
                for path in [self.project, *self.source_files()]]

    def declarations(self):
        folder = self.project.parent
        decls = []
        for path in self.source_files():
            text = path.read_text(encoding="utf-8-sig", errors="replace")
            decls.extend(deftypes.scan_source(text, path.relative_to(folder).as_posix()))
        return deftypes.merge_partials(decls)


def compile_removals(project):
    """The Compile Remove patterns of an SDK-style project, with / separators. A Compile
    Include item (a project that lists its own sources) is not modelled."""
    removals = []
    for group in xmldoc.parse(Path(project).read_bytes(), project).elements():
        for item in group.elements():
            if item.name != "Compile":
                continue
            if "Remove" not in item.attrs:
                raise BuildError(f"{project}: a Compile item without Remove is not modelled")
            removals.extend(part.strip().replace("\\", "/") for part in item.attrs["Remove"].split(";"))
    return removals


def _msbuild_glob(pattern):
    """An MSBuild item pattern as a regular expression over a relative path."""
    out = []
    i = 0
    while i < len(pattern):
        if pattern.startswith("**/", i):
            out.append("(?:.*/)?")
            i += 3
        elif pattern.startswith("**", i):
            out.append(".*")
            i += 2
        elif pattern[i] == "*":
            out.append("[^/]*")
            i += 1
        elif pattern[i] == "?":
            out.append("[^/]")
            i += 1
        else:
            out.append(re.escape(pattern[i]))
            i += 1
    return "".join(out)


class Inputs:
    """Everything the pack content depends on, and the hash that names that state.

    `mod_folders` gives the folders of active mods that do not live under Data/,
    `assemblies` the mod assemblies loaded after Assembly-CSharp, and `metadata`
    extra (label, bytes) entries the hash covers, such as a mod's version."""

    def __init__(self, reference, package_ids, def_types, repo_root=REPO_ROOT, mod_folders=None, assemblies=(),
                 generator_sources=GENERATOR_SOURCES, metadata=()):
        self.reference = Path(reference)
        self.decompile = self.reference / "Assembly-CSharp"
        self.package_ids = tuple(package_ids)
        self.def_types = tuple(def_types)
        self.repo_root = Path(repo_root)
        self.generator_sources = tuple(generator_sources)
        self.metadata = tuple(metadata)
        if not (self.reference / "Data").is_dir():
            raise BuildError(f"{self.reference} has no Data folder")
        if not self.decompile.is_dir():
            raise BuildError(f"{self.reference} has no Assembly-CSharp folder")
        self.assemblies = (GameAssembly(self.reference), *assemblies)
        self.mods = active_mods(self.reference / "Data", self.package_ids, mod_folders,
                                self.game_version().split()[0])
        self.source_hash = self._hash()

    def _hash(self):
        digest = hashlib.sha256()

        def add(label, data):
            digest.update(label.encode("utf-8"))
            digest.update(b"\0")
            digest.update(str(len(data)).encode("ascii"))
            digest.update(b"\0")
            digest.update(data)

        add("mods", ",".join(self.package_ids).encode("utf-8"))
        add("def_types", ",".join(self.def_types).encode("utf-8"))
        for mod in self.mods:
            files = [mod.folder / "About" / "About.xml"]
            if (mod.folder / "LoadFolders.xml").is_file():
                files.append(mod.folder / "LoadFolders.xml")
            files.extend([*mod.xml_assets("Defs"), *mod.xml_assets("Patches")])
            for path in files:
                if path.is_relative_to(self.reference):
                    label = path.relative_to(self.reference).as_posix()
                else:
                    label = f"{mod.package_id}/{path.relative_to(mod.folder).as_posix()}"
                add(label, path.read_bytes())
        add("GameVersion.txt", (self.reference / "GameVersion.txt").read_bytes())
        # Type resolution reads every declaration, so every source file of every assembly counts.
        for assembly in self.assemblies:
            for label, path in assembly.hash_files():
                add(label, path.read_bytes())
        for label, data in self.metadata:
            add(label, data)
        for source in self.generator_sources:
            add(source.as_posix(), (self.repo_root / source).read_bytes())
        return digest.hexdigest()

    def game_version(self):
        return (self.reference / "GameVersion.txt").read_text(encoding="utf-8-sig").strip()

    def assembly_version(self):
        path = self.decompile / "Properties" / "AssemblyInfo.cs"
        match = _ASSEMBLY_VERSION.search(path.read_text(encoding="utf-8-sig"))
        if match is None:
            raise BuildError(f"{path}: no AssemblyVersion attribute")
        return match.group(1)

    def operation_catalog(self):
        """The patch operation classes of every loaded assembly, by the names a Class attribute uses."""
        catalog = {}
        for assembly in self.assemblies:
            catalog.update(assembly.operations)
        return catalog

    def allow_duplicate_nodes_fields(self):
        """XmlInheritance.allowDuplicateNodesFieldNames: fields marked [XmlInheritanceAllowDuplicateNodes]."""
        names = set()
        for assembly in self.assemblies:
            for path in assembly.source_files():
                text = path.read_text(encoding="utf-8-sig", errors="replace")
                if "XmlInheritanceAllowDuplicateNodes]" in text:
                    names.update(_ALLOW_DUPLICATE_NODES_FIELD.findall(text))
        return frozenset(names)


class InheritanceNode:
    __slots__ = ("node", "resolved", "mod", "parent", "children")

    def __init__(self, node, mod):
        self.node = node
        self.resolved = None
        self.mod = mod
        self.parent = None
        self.children = []


class Inheritance:
    """Verse.XmlInheritance: registration by Name and ParentName, parent choice by
    load order, and the merge of each parent's resolved node into its children."""

    def __init__(self, active, allow_duplicate_nodes_fields, document, warnings):
        self.active = active
        self.allow_duplicate_nodes_fields = allow_duplicate_nodes_fields
        self.document = document
        self.warnings = warnings
        self.unresolved = []
        self.nodes_by_name = {}
        self.resolved_nodes = {}

    def try_register(self, node, mod):
        """XmlInheritance.TryRegister."""
        name = node.attrs.get("Name")
        parent_name = node.attrs.get("ParentName")
        may_require = node.attrs.get("MayRequire")
        if name is None and parent_name is None:
            return
        if may_require is not None and not self.active.all_active(may_require.split(",")):
            return
        same_name = self.nodes_by_name.get(name) if name is not None else None
        if same_name:
            for other in same_name:
                if other.mod is mod:
                    where = f" in mod {mod.package_id}" if mod is not None else ""
                    message = f"could not register node named {name!r} because this name is already used{where}"
                    self.warnings.add(self.document.describe(node), message)
                    return
        entry = InheritanceNode(node, mod)
        self.unresolved.append(entry)
        if name is not None:
            self.nodes_by_name.setdefault(name, []).append(entry)

    def resolve(self):
        """XmlInheritance.Resolve: ResolveParentsAndChildNodesLinks then ResolveXmlNodes."""
        for entry in self.unresolved:
            parent_name = entry.node.attrs.get("ParentName")
            if parent_name is not None:
                entry.parent = self._best_parent_for(entry, parent_name)
                if entry.parent is not None:
                    entry.parent.children.append(entry)
        roots = [e for e in self.unresolved if e.parent is None or e.parent.resolved is not None]
        for entry in roots:
            self._resolve_recursively(entry)
        for entry in self.unresolved:
            if entry.resolved is None:
                self.warnings.add(self.document.describe(entry.node), "cyclic inheritance hierarchy detected")
            else:
                self.resolved_nodes[entry.node] = entry
        self.unresolved = []

    def resolved_node_for(self, node):
        """XmlInheritance.GetResolvedNodeFor."""
        if "ParentName" in node.attrs:
            entry = self.resolved_nodes.get(node)
            if entry is not None:
                return entry.resolved
            self.warnings.add(self.document.describe(node),
                              "uses a ParentName attribute but was never registered or failed to resolve")
        return node

    def _best_parent_for(self, entry, parent_name):
        """XmlInheritance.GetBestParentFor: the latest-loading candidate at or before
        the node's mod, else a patched (mod-less) one; a patched node prefers a
        patched parent, else the earliest-loading one."""
        best = None
        candidates = self.nodes_by_name.get(parent_name, [])
        if entry.mod is None:
            best = next((c for c in candidates if c.mod is None), None)
            if best is None:
                for candidate in candidates:
                    if best is None or candidate.mod.load_order < best.mod.load_order:
                        best = candidate
        else:
            for candidate in candidates:
                if candidate.mod is not None and candidate.mod.load_order <= entry.mod.load_order and (
                        best is None or candidate.mod.load_order > best.mod.load_order):
                    best = candidate
            if best is None:
                best = next((c for c in candidates if c.mod is None), None)
        if best is None:
            self.warnings.add(self.document.describe(entry.node), f"could not find parent node named {parent_name!r}")
        return best

    def _resolve_recursively(self, entry):
        """XmlInheritance.ResolveXmlNodesRecursively."""
        if entry.resolved is not None:
            self.warnings.add(self.document.describe(entry.node), "cyclic inheritance hierarchy detected")
            return
        self._resolve_node(entry)
        for child in entry.children:
            self._resolve_recursively(child)

    def _resolve_node(self, entry):
        """XmlInheritance.ResolveXmlNodeFor. The game's CheckForDuplicateNodes clears
        its shared name set on every recursion, so it never reports anything and
        has no counterpart here."""
        if entry.parent is None:
            entry.resolved = entry.node
            return
        if entry.parent.resolved is None:
            # Unreachable through resolve(), as in the game; left unresolved so that
            # resolve() reports it the way ResolveXmlNodes does.
            self.warnings.add(self.document.describe(entry.node), "parent node will not be resolved now")
            return
        current = xmldoc.clone(entry.parent.resolved)
        self._copy_overwrite(entry.node, current)
        entry.resolved = current

    def _is_list_element(self, element):
        """XmlInheritance.IsListElement."""
        if element.name == "li":
            return True
        return element.parent is not None and element.parent.name in self.allow_duplicate_nodes_fields

    def _copy_overwrite(self, child, current):
        """XmlInheritance.RecursiveNodeCopyOverwriteElements: child is the node being
        resolved, current the clone of its parent's resolved node being edited."""
        inherit = child.attrs.get("Inherit")
        if inherit is not None and inherit.lower() == "false":
            current.children = []
            for item in child.children:
                current.append(xmldoc.clone(item, current))
            for name, value in child.attrs.items():
                if name != "Inherit":
                    # XmlAttributeCollection.Append replaces a same-named attribute and moves it to the end.
                    current.attrs.pop(name, None)
                    current.attrs[name] = value
            return
        current.attrs = dict(child.attrs)
        last_text = None
        has_element = False
        for item in child.children:
            if type(item) is Text:
                last_text = item
            elif type(item) is Element:
                has_element = True
        if last_text is not None:
            current.children = []
            current.append(Text(last_text.value))
            return
        if not has_element:
            if any(type(c) is Element for c in current.children):
                return
            current.children = []
            return
        for item in child.children:
            if type(item) is not Element:
                continue
            if self._is_list_element(item):
                current.append(xmldoc.clone(item, current))
                continue
            existing = current.first_element(item.name)
            if existing is not None:
                self._copy_overwrite(item, existing)
            else:
                current.append(xmldoc.clone(item, current))


class EmittedDef:
    __slots__ = ("database_type", "mod", "def_name", "json", "where")

    def __init__(self, database_type, mod, def_name, json_value, where):
        self.database_type = database_type
        self.mod = mod
        self.def_name = def_name
        self.json = json_value
        self.where = where


class Pack:
    """The generated content: header fields, the defs per registered type in
    DefDatabase order, and the counts of defs whose type the sim does not register."""

    def __init__(self, inputs, defs, skipped_def_types, warnings):
        self.format = FORMAT
        self.game_version = inputs.game_version()
        self.assembly_version = inputs.assembly_version()
        self.mods = list(inputs.package_ids)
        self.source_hash = inputs.source_hash
        self.def_types = list(inputs.def_types)
        self.defs = defs
        self.skipped_def_types = skipped_def_types
        self.warnings = warnings

    def def_counts(self):
        return {t: len(self.defs[t]) for t in self.def_types}


def convert_element(element, active, strip=PIPELINE_ATTRIBUTES):
    """An XML element as JSON by the rules in docs/data-pack.md, dropping every
    descendant whose MayRequire or MayRequireAnyOf fails."""
    members = [("@" + name, value) for name, value in element.attrs.items() if name not in strip]
    children = element.elements()
    if not children:
        text = element.inner_text()
        if not members:
            return text
        if text:
            members.append(("#text", text))
        return JsonObject(members)
    kept = [c for c in children if active.requirement_met(c)]
    own_text = "".join(c.value for c in element.children if type(c) is Text or type(c) is CData)
    if own_text:
        # Text beside child elements, which a patch can make: it stays as "#text",
        # where a loader that reads the first child's text finds it
        # (StatModifier.LoadDataFromXmlCustom).
        members.append(("#text", own_text))
    elif not members and all(c.name == "li" for c in children):
        return [convert_element(c, active) for c in kept]
    members.extend((c.name, convert_element(c, active)) for c in kept)
    return JsonObject(members)


def build(inputs, warnings=None):
    """Runs the pipeline over the inputs and returns the Pack."""
    warnings = Warnings() if warnings is None else warnings
    types = deftypes.TypeTable([decl for assembly in inputs.assemblies for decl in assembly.declarations()])
    active = ActiveMods(inputs.package_ids, [mod.name for mod in inputs.mods])
    document = Document()
    # LoadedModManager.LoadModXML and CombineIntoUnifiedXML.
    for mod in inputs.mods:
        for path in mod.xml_assets("Defs"):
            source = mod.asset_name(path)
            root = xmldoc.parse(path.read_bytes(), source)
            if root.name != "Defs":
                warnings.add(source, f"root element named {root.name}; should be named Defs")
            for child in root.elements():
                document.add_asset_node(child, Origin(mod, source))
    # ModContentPack.LoadPatches, LoadedModManager.ApplyPatches and ClearCachedPatches.
    catalog = inputs.operation_catalog()
    context = PatchContext(document, active, warnings)
    for mod in inputs.mods:
        operations = patches.load_patches(mod, warnings, catalog)
        for operation in operations:
            context.source = operation.source
            operation.apply(context)
        for operation in operations:
            if operation.never_succeeded:
                warnings.add(operation.source, f"[{mod.name}] patch operation {operation.describe()} failed")
    # LoadedModManager.ParseAndProcessXML.
    inheritance = Inheritance(active, inputs.allow_duplicate_nodes_fields(), document, warnings)
    nodes = document.root.elements()
    for node in nodes:
        origin = document.origins[node]
        inheritance.try_register(node, origin.mod)
    inheritance.resolve()
    collected = list(inputs.def_types) + [t for t in IMPLIED_GENE_SOURCE_TYPES if t not in inputs.def_types]
    per_mod = {mod: {t: [] for t in collected} for mod in inputs.mods}
    patched = {t: [] for t in collected}
    skipped = {}
    unknown_types = set()
    databases_by_name = {}
    for node in nodes:
        if not active.requirement_met(node):
            continue
        # DirectXmlToObjectNew.DefFromNodeNew: Abstract is read from the original node,
        # Class from the resolved one.
        if node.attrs.get("Abstract", "").lower() == "true":
            continue
        resolved = inheritance.resolved_node_for(node)
        type_name = resolved.attrs.get("Class", node.name)
        # HAR extends ThingDef with graphics and editor metadata. The
        # simulation reads the inherited combat fields through ThingDef.
        alien_race = type_name == "AlienRace.ThingDef_AlienRace"
        decl = types.lookup("ThingDef" if alien_race else type_name)
        chain = None if decl is None else types.def_chain(decl)
        database = None if chain is None else types.database_type(decl)
        if database is None or decl.abstract:
            if type_name not in unknown_types:
                unknown_types.add(type_name)
                reason = "is not a Def type or could not be found" if chain is None else "is abstract"
                warnings.add(document.describe(node), f"type {type_name} {reason}")
            continue
        if databases_by_name.setdefault(database.name, database) is not database:
            raise BuildError(f"{document.describe(node)}: two def types are named {database.name} "
                             f"({databases_by_name[database.name].full_name}, {database.full_name})")
        if database.name not in inputs.def_types:
            skipped[database.name] = skipped.get(database.name, 0) + 1
            if database.name not in patched:
                continue
        members = [("@source", document.origins[node].source)]
        if not alien_race and (database.name != decl.name or "Class" in resolved.attrs):
            members.append(("@Class", types.xml_name(decl)))
        converted = convert_element(resolved, active, PIPELINE_ATTRIBUTES | {"Class"})
        members.extend((name, value) for name, value in converted.members if not alien_race or name != "alienRace")
        def_name = def_name_of(resolved)
        if def_name is None:
            raise BuildError(f"{document.describe(node)}: the def has no defName (the game would give it a random one)")
        origin = document.origins[node]
        emitted = EmittedDef(database.name, origin.mod, def_name, JsonObject(members), document.describe(node))
        (patched if origin.mod is None else per_mod[origin.mod])[database.name].append(emitted)
    # DefDatabase<T>.AddAllInMods for each registered type.
    databases = {}
    ordered_mods = sorted(inputs.mods, key=lambda m: (m.overwrite_priority, m.load_order))
    for type_name in collected:
        registry = []
        by_name = {}

        def add(emitted):
            previous = by_name.get(emitted.def_name)
            if previous is not None:
                registry.remove(previous)
            by_name[emitted.def_name] = emitted
            registry.append(emitted)

        for mod in ordered_mods:
            seen = set()
            for emitted in per_mod[mod][type_name]:
                if emitted.def_name in seen:
                    warnings.add(emitted.where,
                                 f"mod {mod.package_id} has multiple {type_name}s named {emitted.def_name}; skipping")
                    continue
                seen.add(emitted.def_name)
                add(emitted)
        for emitted in patched[type_name]:
            add(emitted)
        databases[type_name] = registry
    defs = {t: databases[t] for t in inputs.def_types}
    # DefGenerator.GenerateImpliedDefs_PreResolve adds the implied genes to
    # DefDatabase<GeneDef> after the XML genes.
    if "GeneDef" in defs and BIOTECH_PACKAGE_ID in inputs.package_ids:
        genes = defs["GeneDef"]
        for implied in implied_gene_defs(databases["GeneTemplateDef"], databases["SkillDef"],
                                         databases["ChemicalDef"]):
            if any(existing.def_name == implied.def_name for existing in genes):
                raise BuildError(f"implied GeneDef {implied.def_name} has the name of an XML GeneDef")
            genes.append(implied)
    return Pack(inputs, defs, dict(sorted(skipped.items())), warnings)


def _text(value, default):
    return default if value is None or value == "" else value


def implied_gene_defs(templates, skills, chemicals):
    """GeneDefGenerator.ImpliedGeneDefs: one GeneDef per GeneTemplateDef and
    SkillDef (Skill templates) or ChemicalDef with generateAddictionGenes
    (Chemical templates), with the members GetFromTemplate sets. The text
    members the sim ignores (description, iconPath, labelShortAdj) are left out."""
    implied = []
    for template in templates:
        t = template.json
        kind = _text(t.get("geneTemplateType"), "Skill")
        if kind == "Skill":
            sources = list(enumerate(skills))
        elif kind == "Chemical":
            sources = [(i, c) for i, c in enumerate(chemicals)
                       if _text(c.json.get("generateAddictionGenes"), "true").lower() == "true"]
        else:
            raise BuildError(f"{template.where}: unknown geneTemplateType {kind}")
        for index, source in sources:
            implied.append(_gene_from_template(template, source, index * 1000, kind))
    return implied


def _gene_from_template(template, source, display_order_base, kind):
    t = template.json
    s = source.json
    def_name = f"{template.def_name}_{source.def_name}"
    gene_class = _text(t.get("geneClass"), "Gene")
    biostats = {"biostatCpx": _text(t.get("biostatCpx"), "0"), "biostatMet": _text(t.get("biostatMet"), "0")}
    if kind == "Chemical":
        overrides = t.get("chemicalBiostatOverrides")
        for entry in overrides if isinstance(overrides, list) else []:
            if entry.get("chemical") == source.def_name:
                for stat in ("biostatCpx", "biostatMet", "biostatArc"):
                    if entry.get(stat) is not None:
                        biostats[stat] = entry.get(stat)
    members = [("@source", "ImpliedDefs"), ("defName", def_name), ("geneClass", gene_class),
               ("label", _text(t.get("label"), "").replace("{0}", _text(s.get("label"), ""))),
               ("selectionWeight", _text(t.get("selectionWeight"), "1"))]
    members.extend(biostats.items())
    if t.get("displayCategory") is not None:
        members.append(("displayCategory", t.get("displayCategory")))
    offset = int(_text(t.get("displayOrderOffset"), "0"))
    members.append(("displayOrderInCategory", str(display_order_base + offset)))
    members.append(("minAgeActive", _text(t.get("minAgeActive"), "0")))
    prefix = _text(t.get("exclusionTagPrefix"), "")
    if prefix:
        members.append(("exclusionTags", [f"{prefix}_{source.def_name}"]))
    if kind == "Skill":
        aptitude = int(_text(t.get("aptitudeOffset"), "0"))
        if aptitude != 0:
            members.append(("aptitudes", JsonObject([(source.def_name, str(aptitude))])))
        passion = _text(t.get("passionModType"), "None")
        if passion != "None":
            members.append(("passionMod", JsonObject([("skill", source.def_name), ("modType", passion)])))
    else:
        addiction_chance_factor = _text(t.get("addictionChanceFactor"), "1")
        members.append(("chemical", source.def_name))
        members.append(("addictionChanceFactor", addiction_chance_factor))
        if gene_class != "Gene_ChemicalDependency":
            suffix = "Immune" if float(addiction_chance_factor) <= 0.0 else "Resist"
            members.append(("overdoseChanceFactor", _text(s.get(f"geneOverdoseChanceFactor{suffix}"), "1")))
            members.append(("toleranceBuildupFactor", _text(s.get(f"geneToleranceBuildupFactor{suffix}"), "1")))
    return EmittedDef("GeneDef", template.mod, def_name, JsonObject(members), template.where)


def _serialize(value, out):
    if type(value) is str:
        out.append(json.dumps(value, ensure_ascii=False))
    elif type(value) is list:
        out.append("[")
        for i, item in enumerate(value):
            if i:
                out.append(",")
            _serialize(item, out)
        out.append("]")
    else:
        out.append("{")
        for i, (key, item) in enumerate(value.members):
            if i:
                out.append(",")
            out.append(json.dumps(key, ensure_ascii=False))
            out.append(":")
            _serialize(item, out)
        out.append("}")


def serialize(value):
    """One def (or any converted element) as compact JSON text."""
    out = []
    _serialize(value, out)
    return "".join(out)


def write_pack(pack, path):
    """Writes the pack with a fixed member order: header fields, then one def per line per type."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    with open(temporary, "w", encoding="utf-8", newline="\n") as out:
        out.write("{\n")
        for key in ("format", "game_version", "assembly_version", "mods", "source_hash"):
            out.write(f"  {json.dumps(key)}: {json.dumps(getattr(pack, key), ensure_ascii=False)},\n")
        out.write('  "defs": {\n')
        for i, type_name in enumerate(pack.def_types):
            out.write(f"    {json.dumps(type_name)}: [")
            defs = pack.defs[type_name]
            if defs:
                out.write("\n      ")
                out.write(",\n      ".join(serialize(d.json) for d in defs))
                out.write("\n    ]")
            else:
                out.write("]")
            out.write(",\n" if i + 1 < len(pack.def_types) else "\n")
        out.write("  },\n")
        out.write('  "skipped_def_types": ')
        out.write(json.dumps(pack.skipped_def_types, indent=2).replace("\n", "\n  "))
        out.write("\n}\n")
    os.replace(temporary, path)


def embedded_source_hash(path):
    """The source_hash a pack file carries in its header, or None when unreadable."""
    try:
        with open(path, "rb") as pack:
            head = pack.read(4096).decode("utf-8", errors="replace")
    except OSError:
        return None
    match = _SOURCE_HASH_HEAD.search(head)
    return match.group(1) if match else None


def summary_of_pack(pack, pack_text):
    """The manifest content for a generated pack."""
    return {
        "format": pack.format,
        "pack": pack_text,
        "game_version": pack.game_version,
        "assembly_version": pack.assembly_version,
        "mods": list(pack.mods),
        "source_hash": pack.source_hash,
        "def_counts": pack.def_counts(),
        "skipped_def_types": dict(pack.skipped_def_types),
    }


def summary_of_file(path, pack_text):
    """The manifest content read back from an existing, fresh pack file."""
    with open(path, "r", encoding="utf-8") as pack:
        data = json.load(pack)
    if data.get("format") != FORMAT:
        raise BuildError(f"{path}: not a {FORMAT} pack")
    return {
        "format": data["format"],
        "pack": pack_text,
        "game_version": data["game_version"],
        "assembly_version": data["assembly_version"],
        "mods": list(data["mods"]),
        "source_hash": data["source_hash"],
        "def_counts": {t: len(defs) for t, defs in data["defs"].items()},
        "skipped_def_types": dict(data["skipped_def_types"]),
    }


def manifest_differences(manifest, summary):
    """Each difference between the committed manifest and the generated summary, one line per item."""
    lines = []
    for key, generated in summary.items():
        recorded = manifest.get(key)
        if isinstance(generated, dict):
            recorded = recorded if isinstance(recorded, dict) else {}
            for name in sorted(set(recorded) | set(generated)):
                if recorded.get(name) != generated.get(name):
                    lines.append(f"{key}.{name}: manifest {recorded.get(name)!r}, generated {generated.get(name)!r}")
        elif recorded != generated:
            lines.append(f"{key}: manifest {recorded!r}, generated {generated!r}")
    for key in manifest:
        if key not in summary:
            lines.append(f"{key}: manifest {manifest[key]!r}, generated nothing")
    return lines


def write_manifest(summary, path):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as out:
        out.write(json.dumps(summary, indent=2, ensure_ascii=False))
        out.write("\n")


def parse_args(argv):
    parser = argparse.ArgumentParser(prog="build_pack", description="Generate the rwsim-defs-1 pack.")
    parser.add_argument("--reference", default=paths.REFERENCE_ROOT, type=Path,
                        help="the reference folder (default: RWSIM_REFERENCE or the fixed path)")
    parser.add_argument("--out", default=DEFAULT_OUT, help=f"the pack to write (default: {DEFAULT_OUT})")
    parser.add_argument("--manifest", default=DEFAULT_MANIFEST,
                        help=f"the manifest to compare with (default: {DEFAULT_MANIFEST})")
    parser.add_argument("--update-manifest", action="store_true", help="rewrite the manifest from the result")
    parser.add_argument("--force", action="store_true", help="regenerate even when the pack is fresh")
    return parser.parse_args(argv)


def main(argv=None, stdout=None, stderr=None):
    stdout = sys.stdout if stdout is None else stdout
    stderr = sys.stderr if stderr is None else stderr
    args = parse_args(argv)
    started = time.monotonic()
    try:
        def_types = read_pack_def_types((REPO_ROOT / DEF_FWD_PATH).read_text(encoding="utf-8"))
        inputs = Inputs(args.reference, VANILLA_MODS, def_types)
        out = Path(args.out)
        pack_text = args.out if os.path.isabs(args.out) else Path(args.out).as_posix()
        if not args.force and out.is_file() and embedded_source_hash(out) == inputs.source_hash:
            summary = summary_of_file(out, pack_text)
            print(f"build_pack: {pack_text} is up to date (source_hash {inputs.source_hash[:12]})", file=stdout)
        else:
            pack = build(inputs, Warnings(stderr))
            write_pack(pack, out)
            summary = summary_of_pack(pack, pack_text)
            total = sum(summary["def_counts"].values())
            skipped = sum(summary["skipped_def_types"].values())
            print(f"build_pack: wrote {pack_text}: {total} defs in {len(pack.def_types)} types, {skipped} defs of "
                  f"{len(pack.skipped_def_types)} unregistered types skipped, {len(pack.warnings.lines)} warnings, "
                  f"{time.monotonic() - started:.1f}s", file=stdout)
        manifest_path = Path(args.manifest)
        if manifest_path.is_file():
            with open(manifest_path, "r", encoding="utf-8") as manifest_file:
                manifest = json.load(manifest_file)
            differences = manifest_differences(manifest, summary)
        else:
            manifest = None
            differences = [f"{manifest_path} does not exist"]
        if differences:
            if not args.update_manifest:
                print(f"build_pack: error: {manifest_path} does not match the generated pack:", file=stderr)
                for line in differences:
                    print(f"  {line}", file=stderr)
                print("build_pack: rerun with --update-manifest to record the new state", file=stderr)
                return 1
            write_manifest(summary, manifest_path)
            print(f"build_pack: {'wrote' if manifest is None else 'updated'} {manifest_path}", file=stdout)
    except (BuildError, XmlError) as error:
        print(f"build_pack: error: {error}", file=stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
