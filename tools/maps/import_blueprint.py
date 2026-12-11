"""Converts RimWorld base blueprints and prefabs into validated rwsim-map-1 maps.

    python3 -m tools.maps.import_blueprint INPUT -o OUT.json [--pack data/packs/vanilla.json]
        [--mapping TABLE.json] [--faction defender|attacker|neutral] [--margin N] [--name NAME]
        [--report REPORT.json] [--def DEFNAME] [--library PATH ...]

Inputs, told apart by their content: RimWorld 1.6 PrefabDef XML, Vanilla
Expanded Framework KCSG StructureLayoutDef XML, Structure Framework exports,
Planning Extended files, Real Ruins snapshots (.bp, gzip or unpacked), and
Blueprints mod files. docs/scenario.md ("Blueprint converter")
describes the formats, the mapping rules, the table and the report; the map is
checked by tools/maps/validate.py before it is written, and the C++ loader
(sim/scenario/src/map_file.cpp) reads it.
"""

import argparse
import json
import sys
from pathlib import Path

from tools.defs import xmldoc
from tools.defs.xmldoc import XmlError
from tools.maps import btd_gravship, fluffy, kcsg, planning_extended, prefab, realruins, structure_framework
from tools.maps.catalog import DEFAULT_PACK, REPO_ROOT, CatalogError, DefCatalog
from tools.maps.convert import DEFAULT_MARGIN, OWNERS, convert_layout
from tools.maps.layout import BlueprintError
from tools.maps.mapping import COMMITTED_TABLE, Mapper, MappingTable
from tools.maps.validate import validate_map, write_map


def library_files(paths):
    """The XML files of the given files and directories (directories searched recursively, sorted)."""
    files = []
    for path in paths:
        path = Path(path)
        if path.is_dir():
            files.extend(sorted(p for p in path.rglob("*.xml") if p.is_file()))
        elif path.is_file():
            files.append(path)
        else:
            raise BlueprintError(f"no library file or directory {path}")
    return files


def _display(path):
    """The path as the map's source records it: relative to the repository when inside it."""
    path = Path(path)
    try:
        return path.resolve().relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return path.as_posix()


def _def_info(mapper):
    def info(name):
        resolution = mapper.resolve_thing(name)
        if resolution.info is None:
            return None
        thing = resolution.info
        return thing.size, thing.rotatable, thing.default_placing_rot, thing.is_attachment
    return info


def read_layout(input_path, mapper, def_name=None, libraries=(), *, gravship=False):
    """The SourceLayout of the input, whose format is told from its content."""
    input_path = Path(input_path)
    try:
        data = input_path.read_bytes()
    except OSError as error:
        raise BlueprintError(f"cannot read {input_path}: {error.strerror}") from None
    if realruins.is_gzip(data):
        return realruins.place_snapshot(realruins.read_snapshot(input_path, data), input_path)
    if data.removeprefix(b"\xef\xbb\xbf").startswith(b"BTD_GRAVSHIP_V1"):
        return btd_gravship.place_gravship(data, input_path, mapper)
    root = xmldoc.parse(data, str(input_path))
    if root is None:
        raise BlueprintError(f"{input_path}: an empty document")
    if root.name == "snapshot":
        return realruins.place_snapshot(root, input_path)
    if root.name == "savedPlanInfo":
        return planning_extended.place_plan(root, input_path, gravship=gravship)
    blueprint = fluffy.find_blueprint(root)
    if blueprint is not None:
        return fluffy.place_blueprint(blueprint, input_path)
    names = {element.name for element in root.elements()}
    if structure_framework.TAG in names:
        return structure_framework.place_layout(root, input_path, def_name)
    files = [str(input_path)] + [str(p) for p in library_files(libraries) if p.resolve() != input_path.resolve()]
    if names & set(kcsg.LAYOUT_TAGS):
        layouts, symbols = kcsg.read_layouts(files)
        return kcsg.place_layout(kcsg.choose_layout(layouts, str(input_path), def_name), symbols, mapper)
    if "PrefabDef" in names:
        prefabs = prefab.read_prefabs(files)
        chosen = prefab.choose_prefab(prefabs, str(input_path), def_name)
        return prefab.place_prefab(chosen, prefabs, _def_info(mapper))
    raise BlueprintError(f"{input_path}: not a PrefabDef, KCSG StructureLayoutDef, Structure Framework layout, "
                         f"Planning Extended plan, Real Ruins snapshot or Blueprints file (root <{root.name}>)")


def load_mapper(catalog, mapping_path=None):
    tables = []
    if mapping_path is not None:
        tables.append(MappingTable.load(mapping_path, catalog))
    tables.append(MappingTable.load(COMMITTED_TABLE, catalog))
    return Mapper(catalog, tables)


def convert_file(input_path, catalog, mapper, owner="defender", margin=DEFAULT_MARGIN, name=None, def_name=None,
                 libraries=(), *, gravship=False):
    """(document, report): the validated rwsim-map-1 document of the input and the conversion report."""
    layout = read_layout(input_path, mapper, def_name, libraries, gravship=gravship)
    document, report = convert_layout(layout, catalog, mapper, _display(input_path), owner, margin, name)
    validate_map(document, catalog)
    return document, report


def parse_args(argv):
    parser = argparse.ArgumentParser(prog="import_blueprint",
                                     description="Convert a RimWorld blueprint or prefab into an rwsim-map-1 map.")
    parser.add_argument("input", type=Path, help="a prefab, structure layout, blueprint export or plan")
    parser.add_argument("-o", "--out", required=True, type=Path, help="the rwsim-map-1 file to write")
    parser.add_argument("--pack", type=Path, default=DEFAULT_PACK,
                        help="the rwsim-defs-1 pack (default: data/packs/vanilla.json)")
    parser.add_argument("--mapping", type=Path, help="a mapping table that comes before the committed one")
    parser.add_argument("--faction", choices=OWNERS, default="defender", help="the owner of the layout's buildings")
    parser.add_argument("--margin", type=int, default=DEFAULT_MARGIN,
                        help=f"cells of open ground around the layout for a walk-in raid (default {DEFAULT_MARGIN})")
    parser.add_argument("--name", help="the map's name (default: the layout's)")
    parser.add_argument("--report", type=Path, help="write the conversion report (rwsim-blueprint-report-1) here")
    parser.add_argument("--def", dest="def_name", help="the layout def to convert from an XML file")
    parser.add_argument("--library", action="append", default=[], type=Path,
                        help="an XML file or directory with the sub-prefabs or SymbolDefs the input uses (repeatable)")
    return parser.parse_args(argv)


def main(argv=None, stdout=None, stderr=None):
    stdout = sys.stdout if stdout is None else stdout
    stderr = sys.stderr if stderr is None else stderr
    args = parse_args(argv)
    try:
        catalog = DefCatalog.load(args.pack)
        mapper = load_mapper(catalog, args.mapping)
        document, report = convert_file(args.input, catalog, mapper, args.faction, args.margin, args.name,
                                        args.def_name, args.library)
        report["output"] = _display(args.out)
        args.out.write_text(write_map(document), encoding="utf-8")
        if args.report is not None:
            args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    except (BlueprintError, CatalogError, XmlError) as error:
        print(f"import_blueprint: error: {error}", file=stderr)
        return 1
    counts = report["counts"]
    print(f"import_blueprint: wrote {_display(args.out)}: {document['width']} x {document['height']}, "
          f"{counts['kept']} things ({counts['mapped']} mapped, {counts['fallback_mapped']} fallback-mapped) from "
          f"{counts['read']} read ({counts['skipped']} skipped, {counts['stripped']} stripped, "
          f"{counts['wiped']} wiped, {counts['blocked']} blocked)", file=stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
