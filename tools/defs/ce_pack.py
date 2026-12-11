"""Generates the Combat Extended overlay pack (docs/data-pack.md, "The Combat Extended pack").

The pipeline of tools/defs/build_pack.py runs for the active list Core, the
five DLCs, then Combat Extended (its LoadFolders.xml folders, its Defs and
Patches after the DLCs', its assembly's types and patch operations), and the
result is written as the difference from the vanilla pack, an
rwsim-mod-pack-1 overlay. The generator checks that the overlay applied to
the vanilla pack's def lists gives the full pipeline's lists exactly.

Run as `python3 -m tools.defs.ce_pack` from the repository root, after
`python3 -m tools.defs.build_pack` has made the vanilla pack.
"""

import argparse
import json
import os
import re
import sys
import time
from pathlib import Path

from tools.defs import build_pack
from tools.defs import ce_startup
from tools.defs import deftypes
from tools.defs import overlay
from tools.defs import xmldoc
from tools.defs.build_pack import REPO_ROOT, Inputs, SourceAssembly, Warnings
from tools.defs.patches import Operation, position_of
from tools.defs.xmldoc import BuildError, Element, Text, XmlError
from tools.defs.xpath import XPath
from tools.reference import paths

CE_PACKAGE_ID = "ceteam.combatextended"
MOD_ID = "combat_extended"
RULESET = "combat_extended"
CE_REFERENCE_ROOT = Path(os.environ.get("RWSIM_CE_REFERENCE", Path.home() / "rimworld-reference" / "combat-extended-1.6"))
CE_DEF_FWD_PATH = Path("sim/data/include/rwsim/data/ce_def_fwd.hpp")
CE_DEF_TYPES_MACRO = "RWSIM_CE_PACK_DEF_TYPES"
# The project that builds CombatExtended.dll, and its mod settings (CombatExtended.Settings).
PROJECT = Path("Source/CombatExtended/CombatExtended.csproj")
SETTINGS = Path("Source/CombatExtended/CombatExtended/ModSettings/Settings.cs")
GENERATOR_SOURCES = build_pack.GENERATOR_SOURCES + (
    Path("tools/defs/ce_pack.py"),
    Path("tools/defs/ce_startup.py"),
    Path("tools/defs/overlay.py"),
    CE_DEF_FWD_PATH,
)
DEFAULT_BASE = "data/packs/vanilla.json"
DEFAULT_OUT = "data/packs/mods/combat_extended.json"
DEFAULT_MANIFEST = "data/mods/combat_extended.manifest.json"
# The vanilla stats PatchOperationMakeGunCECompatible drops from a gun's statBases.
_VANILLA_ACCURACY_STATS = ("AccuracyTouch", "AccuracyShort", "AccuracyMedium", "AccuracyLong")
# The verbs AddOrReplaceVerbPropertiesCE replaces.
_REPLACED_VERB_CLASSES = ("Verb_Shoot", "Verb_ShootOneUse", "Verb_LaunchProjectile")
_GIT_OBJECT = re.compile(r"[0-9a-f]{40}")


def _has_children(container):
    """XmlContainer.node.HasChildNodes on a member that may be absent."""
    return container is not None and bool(container.children)


def _get_or_create(document, node, name, source):
    """PatchOperationMakeGunCECompatible.GetOrCreateNode: the node's first child element of
    that name, else a new empty one appended; and whether it existed."""
    existing = node.first_element(name)
    if existing is not None:
        return existing, True
    element = Element(name, parent=node)
    document.insert(node, len(node.children), [element], source)
    return element, False


def _populate(document, reference, destination, source, override_existing=False):
    """PatchOperationMakeGunCECompatible.Populate: a copy of each child of the reference
    appended to the destination; with override_existing, the destination's children of
    the same name go first."""
    for child in reference.children:
        if override_existing:
            if type(child) is not Element:
                # SelectNodes("#text") is not a valid xpath, so the game's operation throws here.
                raise BuildError(f"{source}: PatchOperationMakeGunCECompatible overrides with a node that is not "
                                 "an element")
            for existing in [c for c in destination.children if type(c) is Element and c.name == child.name]:
                document.remove(existing)
        document.insert(destination, len(destination.children), [xmldoc.clone(child, destination)], source)


def _list_element(reference, class_name, parent):
    """CreateListElementAndPopulate: <li Class="..."> holding copies of the reference's children."""
    element = Element("li", {"Class": class_name}, parent)
    element.children = [xmldoc.clone(child, element) for child in reference.children]
    return element


def _set_inner_text(document, element, text):
    """XmlElement.InnerText's setter: the element's children become one text node."""
    for child in element.children:
        if type(child) is Element:
            child.parent = None
    element.children = [Text(text)]
    document.changed(element)


class PatchOperationMakeGunCECompatible(Operation):
    """CombatExtended.PatchOperationMakeGunCECompatible: rewrites each ThingDef of the
    defName in place, in ApplyWorker's order (the weapon platform, the texture path,
    attachment links, default graphic parts, statBases, costList, the verb as
    VerbPropertiesCE, the AmmoUser and FireModes comps, weaponClasses, weaponTags,
    the research prerequisite, then RunAndGun's extension)."""

    type_name = "CombatExtended.PatchOperationMakeGunCECompatible"
    members = {
        "defName": "string", "texPath": "string", "isWeaponPlatform": "bool", "AllowWithRunAndGun": "bool",
        "statBases": "container", "Properties": "container", "AmmoUser": "container", "FireModes": "container",
        "weaponTags": "container", "weaponClasses": "container", "costList": "container",
        "researchPrerequisite": "container", "attachmentLinks": "container", "defaultGraphicParts": "container",
    }
    defName = None
    texPath = None
    isWeaponPlatform = False
    AllowWithRunAndGun = True
    statBases = None
    Properties = None
    AmmoUser = None
    FireModes = None
    weaponTags = None
    weaponClasses = None
    costList = None
    researchPrerequisite = None
    attachmentLinks = None
    defaultGraphicParts = None

    def worker(self, context):
        if not self.defName:
            return False
        document = context.document
        source = context.source
        nodes = self.elements(document.select(XPath(f'Defs/ThingDef[defName="{self.defName}"]')))
        for node in nodes:
            if self.isWeaponPlatform or _has_children(self.attachmentLinks) or _has_children(self.defaultGraphicParts):
                self._make_weapon_platform(document, node, source)
            if self.texPath is not None:
                graphic, _ = _get_or_create(document, node, "graphicData", source)
                tex_path, _ = _get_or_create(document, graphic, "texPath", source)
                _set_inner_text(document, tex_path, self.texPath)
                graphic_class, _ = _get_or_create(document, graphic, "graphicClass", source)
                _set_inner_text(document, graphic_class, "Graphic_Single")
            for member in ("attachmentLinks", "defaultGraphicParts"):
                if _has_children(getattr(self, member)):
                    element, _ = _get_or_create(document, node, member, source)
                    _populate(document, getattr(self, member), element, source)
            if _has_children(self.statBases):
                stat_bases, _ = _get_or_create(document, node, "statBases", source)
                for stat in [c for c in stat_bases.children
                             if type(c) is Element and c.name in _VANILLA_ACCURACY_STATS]:
                    document.remove(stat)
                _populate(document, self.statBases, stat_bases, source, override_existing=True)
            if _has_children(self.costList):
                cost_list, _ = _get_or_create(document, node, "costList", source)
                if cost_list.children:
                    # XmlElement.RemoveAll: the children and the attributes.
                    for child in cost_list.children:
                        if type(child) is Element:
                            child.parent = None
                    cost_list.children = []
                    cost_list.attrs = {}
                    document.changed(cost_list)
                _populate(document, self.costList, cost_list, source)
            if _has_children(self.Properties):
                verbs, existed = _get_or_create(document, node, "verbs", source)
                if existed:
                    for verb in [c for c in verbs.children if type(c) is Element and c.name == "li"
                                 and _verb_class_in(c, _REPLACED_VERB_CLASSES)]:
                        document.remove(verb)
                document.insert(verbs, len(verbs.children),
                                [_list_element(self.Properties, "CombatExtended.VerbPropertiesCE", verbs)], source)
            if self.AmmoUser is not None or self.FireModes is not None:
                comps, _ = _get_or_create(document, node, "comps", source)
                if self.AmmoUser is not None:
                    document.insert(comps, len(comps.children),
                                    [_list_element(self.AmmoUser, "CombatExtended.CompProperties_AmmoUser", comps)],
                                    source)
                if self.FireModes is not None:
                    document.insert(comps, len(comps.children),
                                    [_list_element(self.FireModes, "CombatExtended.CompProperties_FireModes", comps)],
                                    source)
            for member in ("weaponClasses", "weaponTags"):
                if _has_children(getattr(self, member)):
                    element, _ = _get_or_create(document, node, member, source)
                    _populate(document, getattr(self, member), element, source)
            if self.researchPrerequisite is not None:
                recipe_maker, _ = _get_or_create(document, node, "recipeMaker", source)
                existing = recipe_maker.first_element(self.researchPrerequisite.name)
                copy = xmldoc.clone(self.researchPrerequisite, recipe_maker)
                if existing is not None:
                    document.insert(recipe_maker, position_of(recipe_maker, existing), [copy], source)
                    document.remove(existing)
                else:
                    document.insert(recipe_maker, len(recipe_maker.children), [copy], source)
            if context.active.has_mod_named("RunAndGun") and not self.AllowWithRunAndGun:
                extensions, _ = _get_or_create(document, node, "modExtensions", source)
                item = Element("li", {"Class": "RunAndGun.DefModExtension_SettingDefaults"}, extensions)
                forbidden = Element("weaponForbidden", parent=item)
                forbidden.children = [Text("true")]
                item.children = [forbidden]
                document.insert(extensions, len(extensions.children), [item], source)
        if not nodes:
            context.warnings.add(self.source, f"PatchOperationMakeGunCECompatible tried to find def {self.defName} "
                                              "by defName, but it doesn't exist")
        return bool(nodes)

    def _make_weapon_platform(self, document, node, source):
        """MakeWeaponPlatform: the def becomes a WeaponPlatformDef drawn in real time."""
        if "WeaponPlatformDef" in node.name:
            return
        node.attrs["Class"] = "CombatExtended.WeaponPlatformDef"
        document.changed(node)
        thing_class, _ = _get_or_create(document, node, "thingClass", source)
        if not thing_class.inner_text().startswith("CombatExtended"):
            _set_inner_text(document, thing_class, "CombatExtended.WeaponPlatform")
        drawer_type, _ = _get_or_create(document, node, "drawerType", source)
        _set_inner_text(document, drawer_type, "RealtimeOnly")


def _verb_class_in(verb, class_names):
    """li[verbClass="A" or verbClass="B" ...]: a verbClass child whose text is one of the names."""
    return any(type(c) is Element and c.name == "verbClass" and c.inner_text() in class_names for c in verb.children)


class PatchOperationSettingsConditional(Operation):
    """CombatExtended.PatchOperationSettingsConditional: match or nomatch by a bool field of
    CombatExtended.Settings, read with the field's initializer (the simulator runs CE with its
    default settings)."""

    type_name = "CombatExtended.PatchOperationSettingsConditional"
    members = {"match": "operation", "nomatch": "operation", "settingName": "string"}
    required = ("settingName",)
    match = None
    nomatch = None
    settingName = None
    settings = {}  # Field name -> its default, a bool, or None for a field of another type.

    def worker(self, context):
        if self.settingName not in self.settings:
            context.warnings.add(self.source, f"[Combat Extended] Cannot find the settings field named "
                                              f"{self.settingName}")
            return False
        value = self.settings[self.settingName]
        if value is None:
            context.warnings.add(self.source, f"[Combat Extended] Setting field named {self.settingName} is not a bool")
            return False
        if value:
            if self.match is not None:
                return self.match.apply(context)
        elif self.nomatch is not None:
            return self.nomatch.apply(context)
        if self.match is None:
            return self.nomatch is not None
        return True


def operations(settings):
    """The patch operation classes CombatExtended.dll defines, the settings conditional
    bound to the given CombatExtended.Settings defaults."""
    conditional = type("PatchOperationSettingsConditional", (PatchOperationSettingsConditional,),
                       {"settings": dict(settings)})
    return {
        PatchOperationMakeGunCECompatible.type_name: PatchOperationMakeGunCECompatible,
        conditional.type_name: conditional,
    }


def read_settings(path):
    """The fields of CombatExtended.Settings with their initial values: True or False for a
    bool field (no initializer is false), None for a field of any other type."""
    settings = {}
    for name, (kind, initial) in ce_startup.read_fields(path, "Settings").items():
        if kind != "bool":
            settings[name] = None
        elif initial in (None, "true", "false"):
            settings[name] = initial == "true"
        else:
            raise BuildError(f"{path}: the bool field {name} has the initializer {initial!r}")
    return settings


def read_release(root):
    """The commit the reference checkout is at and the version of the v<version> tag on it."""
    git = Path(root) / ".git"
    refs = {}
    packed = git / "packed-refs"
    if packed.is_file():
        last = None
        for line in packed.read_text(encoding="utf-8").splitlines():
            if line.startswith("^") and last is not None:
                refs[last] = line[1:].strip()  # The commit an annotated tag points at.
            elif line and not line.startswith("#"):
                sha, last = line.split(" ", 1)
                refs[last] = sha
    for path in sorted((git / "refs").rglob("*")) if (git / "refs").is_dir() else []:
        if path.is_file():
            refs[path.relative_to(git).as_posix()] = path.read_text(encoding="utf-8").strip()
    try:
        head = (git / "HEAD").read_text(encoding="utf-8").strip()
    except OSError:
        raise BuildError(f"{root} is not a git checkout (no .git/HEAD)") from None
    commit = refs.get(head[len("ref: "):]) if head.startswith("ref: ") else head
    if commit is None or not _GIT_OBJECT.fullmatch(commit):
        raise BuildError(f"{root}: cannot resolve HEAD ({head})")
    versions = sorted(name[len("refs/tags/v"):] for name, sha in refs.items()
                      if name.startswith("refs/tags/v") and sha == commit)
    if len(versions) != 1:
        raise BuildError(f"{root}: HEAD {commit} carries {len(versions)} v<version> tags, expected one")
    return versions[0], commit


def ce_inputs(reference, ce_reference, def_types, repo_root=REPO_ROOT):
    """The inputs of the full pipeline with Combat Extended, and the release they describe."""
    root = Path(ce_reference)
    if not (root / "About" / "About.xml").is_file():
        raise BuildError(f"{root} has no About/About.xml")
    version, commit = read_release(root)
    assembly = SourceAssembly(root / PROJECT, CE_PACKAGE_ID, operations(read_settings(root / SETTINGS)))
    inputs = Inputs(reference, build_pack.VANILLA_MODS + (CE_PACKAGE_ID,), def_types, repo_root,
                    mod_folders={CE_PACKAGE_ID: root}, assemblies=(assembly,), generator_sources=GENERATOR_SOURCES,
                    metadata=(("mod_version", version.encode("utf-8")), ("mod_commit", commit.encode("utf-8"))))
    return inputs, version, commit


def build_overlay(inputs, version, commit, base_document, base_lists, name, warnings):
    """Runs the full pipeline and takes its difference from the base pack's lists, then
    checks that pack_set, the simulator's layering, gives the pipeline's lists back from
    the overlay's text. Returns (overlay, its text, the full lists)."""
    pack = build_pack.build(inputs, warnings)
    # The def changes CE's static constructors make once the game has loaded its defs.
    [root] = [mod.folder for mod in inputs.mods if mod.package_id == CE_PACKAGE_ID]
    table = deftypes.TypeTable([decl for assembly in inputs.assemblies for decl in assembly.declarations()])
    for where, message in ce_startup.apply(pack.defs, table, read_settings(root / SETTINGS), root / PROJECT.parent,
                                           inputs.decompile, inputs.package_ids):
        warnings.add(where, message)
    def_types = list(inputs.def_types)
    full = {t: [(d.def_name, build_pack.serialize(d.json)) for d in pack.defs[t]] for t in def_types}
    removed, defs = overlay.difference(base_lists, full, def_types)
    header = [("format", overlay.FORMAT), ("mod_id", MOD_ID), ("ruleset", RULESET), ("mods", list(inputs.package_ids)),
              ("mod_version", version), ("mod_commit", commit), ("base_source_hash", base_document["source_hash"]),
              ("source_hash", inputs.source_hash)]
    content = overlay.Overlay(header, removed, defs, dict(sorted(pack.skipped_def_types.items())))
    text = overlay.text(content)
    mismatch = overlay.first_mismatch(full, overlay.layered_lists(base_document, text, name, def_types), def_types)
    if mismatch is not None:
        raise BuildError(f"the overlay layered on the vanilla pack does not give the pipeline's def lists: {mismatch}")
    return content, text, full


def summary(content, lists, pack_text):
    """The manifest content for an overlay and the def lists it gives."""
    header = dict(content.header)
    return {
        "format": header["format"],
        "pack": pack_text,
        "mod_id": header["mod_id"],
        "ruleset": header["ruleset"],
        "mods": list(header["mods"]),
        "mod_version": header["mod_version"],
        "mod_commit": header["mod_commit"],
        "base_source_hash": header["base_source_hash"],
        "source_hash": header["source_hash"],
        "def_counts": {t: len(entries) for t, entries in lists.items()},
        "overlay_def_counts": {t: len(entries) for t, entries in content.defs.items() if entries},
        "removed_def_counts": {t: len(names) for t, names in content.removed.items() if names},
        "skipped_def_types": dict(content.skipped_def_types),
    }


def parse_args(argv):
    parser = argparse.ArgumentParser(prog="ce_pack", description="Generate the Combat Extended overlay pack.")
    parser.add_argument("--reference", default=paths.REFERENCE_ROOT, type=Path,
                        help="the game reference folder (default: RWSIM_REFERENCE or the fixed path)")
    parser.add_argument("--ce-reference", default=CE_REFERENCE_ROOT, type=Path,
                        help="the Combat Extended checkout (default: RWSIM_CE_REFERENCE or the fixed path)")
    parser.add_argument("--base", default=DEFAULT_BASE, help=f"the vanilla pack (default: {DEFAULT_BASE})")
    parser.add_argument("--out", default=DEFAULT_OUT, help=f"the overlay to write (default: {DEFAULT_OUT})")
    parser.add_argument("--manifest", default=DEFAULT_MANIFEST,
                        help=f"the manifest to compare with (default: {DEFAULT_MANIFEST})")
    parser.add_argument("--update-manifest", action="store_true", help="rewrite the manifest from the result")
    parser.add_argument("--force", action="store_true", help="regenerate even when the overlay is fresh")
    return parser.parse_args(argv)


def main(argv=None, stdout=None, stderr=None):
    stdout = sys.stdout if stdout is None else stdout
    stderr = sys.stderr if stderr is None else stderr
    args = parse_args(argv)
    started = time.monotonic()
    try:
        vanilla_types = build_pack.read_pack_def_types((REPO_ROOT / build_pack.DEF_FWD_PATH).read_text("utf-8"))
        ce_types = build_pack.read_pack_def_types((REPO_ROOT / CE_DEF_FWD_PATH).read_text("utf-8"), CE_DEF_TYPES_MACRO)
        if set(ce_types) & set(vanilla_types):
            raise BuildError(f"{CE_DEF_TYPES_MACRO} repeats a type of RWSIM_PACK_DEF_TYPES")
        base_inputs = Inputs(args.reference, build_pack.VANILLA_MODS, vanilla_types)
        base_path = Path(args.base)
        if build_pack.embedded_source_hash(base_path) != base_inputs.source_hash:
            raise BuildError(f"{base_path} is missing or stale; run python3 -m tools.defs.build_pack first")
        base_document, base_lists = overlay.read_base(base_path)
        inputs, version, commit = ce_inputs(args.reference, args.ce_reference, vanilla_types + ce_types)
        out = Path(args.out)
        pack_text = args.out if os.path.isabs(args.out) else Path(args.out).as_posix()
        # The name a pack set gives the overlay: its path relative to the vanilla pack's folder.
        name = Path(os.path.relpath(out.resolve(), base_path.resolve().parent)).as_posix()
        if not args.force and out.is_file() and build_pack.embedded_source_hash(out) == inputs.source_hash:
            text = out.read_text(encoding="utf-8")
            content = overlay.Overlay.from_document(overlay.loads(text))
            lists = overlay.layered_lists(base_document, text, name, list(inputs.def_types))
            print(f"ce_pack: {pack_text} is up to date (source_hash {inputs.source_hash[:12]})", file=stdout)
        else:
            warnings = Warnings(stderr)
            content, text, lists = build_overlay(inputs, version, commit, base_document, base_lists, name, warnings)
            overlay.write(text, out)
            changed = sum(len(entries) for entries in content.defs.values())
            removed = sum(len(names) for names in content.removed.values())
            print(f"ce_pack: wrote {pack_text}: {changed} defs and {removed} removals over the vanilla pack "
                  f"({sum(len(entries) for entries in lists.values())} defs in {len(inputs.def_types)} types after), "
                  f"{sum(content.skipped_def_types.values())} defs of {len(content.skipped_def_types)} unregistered "
                  f"types skipped, {len(warnings.lines)} warnings, {time.monotonic() - started:.1f}s", file=stdout)
        generated = summary(content, lists, pack_text)
        manifest_path = Path(args.manifest)
        if manifest_path.is_file():
            with open(manifest_path, "r", encoding="utf-8") as manifest_file:
                manifest = json.load(manifest_file)
            differences = build_pack.manifest_differences(manifest, generated)
        else:
            manifest = None
            differences = [f"{manifest_path} does not exist"]
        if differences:
            if not args.update_manifest:
                print(f"ce_pack: error: {manifest_path} does not match the generated overlay:", file=stderr)
                for line in differences:
                    print(f"  {line}", file=stderr)
                print("ce_pack: rerun with --update-manifest to record the new state", file=stderr)
                return 1
            build_pack.write_manifest(generated, manifest_path)
            print(f"ce_pack: {'wrote' if manifest is None else 'updated'} {manifest_path}", file=stdout)
    except (BuildError, XmlError) as error:
        print(f"ce_pack: error: {error}", file=stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
