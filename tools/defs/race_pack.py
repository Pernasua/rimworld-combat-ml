"""Build an XML race overlay on the vanilla pack, with mod folders in load order."""

import argparse
from pathlib import Path

from tools.defs import build_pack, overlay
from tools.defs.xmldoc import BuildError, XmlError
from tools.reference import paths


def build_race_overlay(reference, base_path, mod_folders):
    base, base_lists = overlay.read_base(base_path)
    folders = {}
    for folder in mod_folders:
        package, _ = build_pack.read_about(folder / "About" / "About.xml")
        if package in folders:
            raise BuildError(f"duplicate active package: {package}")
        folders[package] = folder
    inputs = build_pack.Inputs(
        reference, (*base["mods"], *folders), list(base_lists), mod_folders=folders,
        generator_sources=(*build_pack.GENERATOR_SOURCES,
                           Path("tools/defs/overlay.py"), Path("tools/defs/race_pack.py")),
    )
    pack = build_pack.build(inputs)
    full = {kind: [(d.def_name, build_pack.serialize(d.json)) for d in defs]
            for kind, defs in pack.defs.items()}
    removed, defs = overlay.difference(base_lists, full, inputs.def_types)
    header = [
        ("format", overlay.FORMAT), ("mod_id", next(reversed(folders))), ("ruleset", "vanilla"),
        ("mods", list(inputs.package_ids)), ("base_source_hash", base["source_hash"]),
        ("source_hash", inputs.source_hash),
    ]
    text = overlay.text(overlay.Overlay(header, removed, defs, pack.skipped_def_types))
    mismatch = overlay.first_mismatch(
        full, overlay.layered_lists(base, text, "race overlay", inputs.def_types), inputs.def_types)
    if mismatch is not None:
        raise BuildError(mismatch)
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=paths.REFERENCE_ROOT)
    parser.add_argument("--base", type=Path, default=Path("data/packs/vanilla.json"))
    parser.add_argument("--mod", action="append", required=True, type=Path,
                        help="mod directory containing About/About.xml, in load order")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    try:
        overlay.write(build_race_overlay(args.reference, args.base, args.mod), args.out)
    except (BuildError, XmlError, OSError, ValueError) as error:
        parser.exit(1, f"race_pack: {error}\n")
    print(f"race_pack: wrote {args.out}")


if __name__ == "__main__":
    main()
