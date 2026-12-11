"""Writing overlay packs, rwsim-mod-pack-1 (docs/data-pack.md, "Overlay packs" and "Generating an overlay").

An overlay holds what loading a mod changes in the def lists of the vanilla
pack: the defs it removes and the whole defs it adds or changes. A def list
here is the DefDatabase order of one def type as [(defName, def JSON text)],
the text being build_pack.serialize of the def object, so two lists compare
byte for byte. Layering an overlay is tools/defs/pack_set.py's, the
simulator's rule; the generator checks its result against the full pipeline.
"""

import json
import os
from pathlib import Path

from tools.defs import build_pack
from tools.defs import pack_set
from tools.defs.xmldoc import BuildError

FORMAT = pack_set.MOD_PACK_FORMAT


class Pairs(dict):
    """A JSON object as pack_set reads it, a dict, that also keeps every member in order
    with duplicate names (`members`, as build_pack.JsonObject), so build_pack.serialize
    writes it back exactly."""

    __slots__ = ("members",)

    def __init__(self, pairs):
        super().__init__(pairs)
        self.members = pairs


def loads(text):
    """A pack or overlay document with every object a Pairs."""
    return json.loads(text, object_pairs_hook=Pairs)


def def_lists(defs):
    """A document's "defs" object as {type: [(defName, text)]}, in its type order."""
    return {type_name: [(item.get("defName"), build_pack.serialize(item)) for item in items]
            for type_name, items in defs.members}


def read_base(path):
    """An rwsim-defs-1 pack's document (Pairs objects) and its def lists."""
    document = loads(Path(path).read_text(encoding="utf-8"))
    if document.get("format") != build_pack.FORMAT:
        raise BuildError(f"{path}: not a {build_pack.FORMAT} pack")
    return document, def_lists(document["defs"])


def difference(base, full, def_types):
    """The removed_defs and defs that turn the base lists into the full ones.

    The defs at the start of a full list that the base list holds in the same
    order stay where they are, replaced when their text changed. Every other def
    of the base list is removed, and the rest of the full list is appended in
    order, so a def the mod redefined, which the game moves to the end of the
    database, is both removed and appended. Returns (removed, defs): per type,
    the removed defNames in base order and the [(defName, text)] to put, in the
    full list's order.
    """
    removed = {}
    defs = {}
    for type_name in def_types:
        base_list = base.get(type_name, [])
        full_list = full.get(type_name, [])
        base_at = {name: i for i, (name, _) in enumerate(base_list)}
        kept = 0
        last = -1
        while kept < len(full_list):
            at = base_at.get(full_list[kept][0])
            if at is None or at <= last:
                break
            last = at
            kept += 1
        kept_names = {name for name, _ in full_list[:kept]}
        base_text = dict(base_list)
        removed[type_name] = [name for name, _ in base_list if name not in kept_names]
        defs[type_name] = [(name, text) for i, (name, text) in enumerate(full_list)
                           if i >= kept or text != base_text[name]]
    return removed, defs


class Overlay:
    """An overlay's content: header members in order, removed names, defs and skipped counts."""

    def __init__(self, header, removed, defs, skipped_def_types):
        self.header = header  # [(name, value)], the members before removed_defs
        self.removed = removed  # {type: [defName]}
        self.defs = defs  # {type: [(defName, text)]}, every type of the pack in order
        self.skipped_def_types = skipped_def_types

    @classmethod
    def from_document(cls, document):
        header = []
        for name, value in document.members:
            if name == "removed_defs":
                break
            header.append((name, value))
        removed = {type_name: list(names) for type_name, names in document["removed_defs"].members}
        return cls(header, removed, def_lists(document["defs"]), dict(document["skipped_def_types"]))


def layered_lists(base_document, overlay_text, name, def_types):
    """The def lists of the base pack (a document from read_base, left as it is) with the
    overlay layered on it by pack_set, the simulator's rule, for every type in def_types."""
    base = dict(base_document)
    base["defs"] = {type_name: list(items) for type_name, items in base_document["defs"].items()}
    base["mods"] = list(base_document["mods"])
    try:
        layered = pack_set.apply_mod_packs(base, [(name, loads(overlay_text))])
    except pack_set.PackSetError as error:
        raise BuildError(str(error)) from None
    defs = layered["defs"]
    return {type_name: [(item["defName"], build_pack.serialize(item)) for item in defs.get(type_name, [])]
            for type_name in def_types}


def first_mismatch(expected, actual, def_types):
    """A line naming the first place two sets of def lists differ, or None."""
    for type_name in def_types:
        left, right = expected.get(type_name, []), actual.get(type_name, [])
        for i, (a, b) in enumerate(zip(left, right)):
            if a[0] != b[0]:
                return f"{type_name}[{i}]: {a[0]} expected, {b[0]} found"
            if a[1] != b[1]:
                return f"{type_name} {a[0]}: the def text differs"
        if len(left) != len(right):
            return f"{type_name}: {len(left)} defs expected, {len(right)} found"
    return None


def text(content):
    """The overlay in a fixed layout: the header members one per line, then removed_defs
    one type per line (only types with removals), defs one def per line under every type
    of the pack, and skipped_def_types sorted by name, as build_pack.write_pack lays out
    a pack."""
    out = ["{\n"]
    for name, value in content.header:
        out.append(f"  {json.dumps(name)}: {json.dumps(value, ensure_ascii=False)},\n")
    removed = [(type_name, names) for type_name, names in content.removed.items() if names]
    if removed:
        out.append('  "removed_defs": {\n')
        out.append(",\n".join(f"    {json.dumps(type_name)}: {json.dumps(names, ensure_ascii=False)}"
                              for type_name, names in removed))
        out.append("\n  },\n")
    else:
        out.append('  "removed_defs": {},\n')
    out.append('  "defs": {\n')
    types = list(content.defs)
    for i, type_name in enumerate(types):
        out.append(f"    {json.dumps(type_name)}: [")
        entries = content.defs[type_name]
        if entries:
            out.append("\n      ")
            out.append(",\n      ".join(entry for _, entry in entries))
            out.append("\n    ]")
        else:
            out.append("]")
        out.append(",\n" if i + 1 < len(types) else "\n")
    out.append("  },\n")
    out.append('  "skipped_def_types": ')
    out.append(json.dumps(dict(sorted(content.skipped_def_types.items())), indent=2).replace("\n", "\n  "))
    out.append("\n}\n")
    return "".join(out)


def write(overlay_text, path):
    """Writes the overlay's text, replacing the file at once."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    with open(temporary, "w", encoding="utf-8", newline="\n") as out:
        out.write(overlay_text)
    os.replace(temporary, path)
