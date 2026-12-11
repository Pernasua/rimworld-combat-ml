"""Pack sets for the Python tools: the vanilla pack with rwsim-mod-pack-1 overlay packs layered on it.

The simulator loads a pack set through sim/data's DataPack::load_set (docs/data-pack.md, "Overlay packs"); a tool
that draws or converts a fight of that pack set reads it here by the same rules, so it sees the defs the fight saw.
Each overlay, in order, is checked against the format and the vanilla pack it was made against, then layered type
by type: its removed_defs leave the lists, then each of its defs takes the place of the def of its name or joins
the end of its type's list.
"""

import json
from pathlib import Path, PurePath

MOD_PACK_FORMAT = "rwsim-mod-pack-1"
RULESETS = ("vanilla", "combat_extended")
MEMBERS = ("format", "mod_id", "ruleset", "mods", "mod_version", "mod_commit", "base_source_hash", "source_hash",
           "removed_defs", "defs", "skipped_def_types")
REQUIRED = ("format", "mod_id", "ruleset", "mods", "base_source_hash", "source_hash", "defs")


class PackSetError(Exception):
    """An overlay pack that is no rwsim-mod-pack-1 document or cannot layer on the pack; the message names the
    overlay and the member."""


def _fail(where, path, message):
    raise PackSetError(f"{where}: {path}: {message}")


def _name(where, path, value):
    if not isinstance(value, str) or not value:
        _fail(where, path, "expected a non-empty string")
    return value


def _check(overlay, where, base_source_hash):
    """The overlay's format, members and their types, and the vanilla pack it was made against."""
    if not isinstance(overlay, dict):
        _fail(where, "", "expected an object")
    if overlay.get("format") != MOD_PACK_FORMAT:
        _fail(where, "format", f'expected "{MOD_PACK_FORMAT}"')
    for key in overlay:
        if key not in MEMBERS:
            _fail(where, key, "unknown key")
    for key in REQUIRED:
        if key not in overlay:
            _fail(where, key, "missing")
    _name(where, "mod_id", overlay["mod_id"])
    if overlay["ruleset"] not in RULESETS:
        _fail(where, "ruleset", "expected " + ", ".join(RULESETS[:-1]) + " or " + RULESETS[-1])
    if not isinstance(overlay["mods"], list):
        _fail(where, "mods", "expected an array")
    for i, mod in enumerate(overlay["mods"]):
        _name(where, f"mods[{i}]", mod)
    for key in ("mod_version", "mod_commit"):
        if key in overlay and not isinstance(overlay[key], str):
            _fail(where, key, "expected a string")
    if _name(where, "base_source_hash", overlay["base_source_hash"]) != base_source_hash:
        loaded = base_source_hash or "a pack without a source_hash"
        _fail(where, "base_source_hash", f"the overlay was made against the vanilla pack "
                                         f"{overlay['base_source_hash']}, the loaded one is {loaded}; "
                                         f"regenerate the overlay")
    _name(where, "source_hash", overlay["source_hash"])
    removed = overlay.get("removed_defs", {})
    if not isinstance(removed, dict):
        _fail(where, "removed_defs", "expected an object")
    for def_type, names in removed.items():
        if not isinstance(names, list):
            _fail(where, f"removed_defs.{def_type}", "expected an array")
        for i, name in enumerate(names):
            _name(where, f"removed_defs.{def_type}[{i}]", name)
            if name in names[:i]:
                _fail(where, f"removed_defs.{def_type}[{i}]", f"{name} is listed twice")
    if not isinstance(overlay["defs"], dict):
        _fail(where, "defs", "expected an object")
    for def_type, items in overlay["defs"].items():
        if not isinstance(items, list):
            _fail(where, f"defs.{def_type}", "expected an array")
        seen = set()
        for i, item in enumerate(items):
            if not isinstance(item, dict):
                _fail(where, f"defs.{def_type}[{i}]", "expected a def object")
            if "defName" not in item:
                _fail(where, f"defs.{def_type}[{i}].defName", "missing")
            name = _name(where, f"defs.{def_type}[{i}].defName", item["defName"])
            if name in seen:
                _fail(where, f"defs.{def_type}[{i}].defName", f"{name} is defined twice")
            seen.add(name)
    skipped = overlay.get("skipped_def_types", {})
    if not isinstance(skipped, dict):
        _fail(where, "skipped_def_types", "expected an object")
    for def_type, count in skipped.items():
        if not isinstance(count, int) or isinstance(count, bool) or count < 0:
            _fail(where, f"skipped_def_types.{def_type}", "expected a count of at least 0")


def apply_mod_packs(pack, overlays):
    """Layers the overlays, (name, document) pairs in load order, on pack, an rwsim-defs-1 document changed in
    place; its "mods" gain each overlay's new mods and it gains "mod_packs" (the names) and "ruleset" (combat_extended
    exactly when an overlay declares it). Returns pack."""
    defs = pack["defs"]
    mods = pack.setdefault("mods", [])
    mod_ids = {}
    ruleset, ruleset_from = "vanilla", ""
    for name, overlay in overlays:
        where = f"{MOD_PACK_FORMAT} {name}"
        _check(overlay, where, pack.get("source_hash", ""))
        if overlay["mod_id"] in mod_ids:
            _fail(where, "mod_id", f"{overlay['mod_id']} is also the mod id of {mod_ids[overlay['mod_id']]}")
        mod_ids[overlay["mod_id"]] = name
        if overlay["ruleset"] != "vanilla":
            if ruleset not in ("vanilla", overlay["ruleset"]):
                _fail(where, "ruleset", f"{overlay['ruleset']} contradicts {ruleset}, which {ruleset_from} declares")
            ruleset, ruleset_from = overlay["ruleset"], name
        for def_type, names in overlay.get("removed_defs", {}).items():
            current = defs.get(def_type, [])
            present = {item.get("defName") for item in current}
            for removed in names:
                if removed not in present:
                    _fail(where, f"removed_defs.{def_type}", f"{removed} is not a def of the pack set the overlay "
                                                            f"layers on")
            doomed = set(names)
            defs[def_type] = [item for item in current if item.get("defName") not in doomed]
        for def_type, items in overlay["defs"].items():
            current = defs.setdefault(def_type, [])
            at = {}
            for i, item in enumerate(current):
                at.setdefault(item.get("defName"), i)
            for item in items:
                if item["defName"] in at:
                    current[at[item["defName"]]] = item
                else:
                    at[item["defName"]] = len(current)
                    current.append(item)
        mods.extend(mod for mod in overlay["mods"] if mod not in mods)
    pack["mod_packs"] = [name for name, _ in overlays]
    pack["ruleset"] = ruleset
    return pack


def load_pack_set(vanilla_path, mod_packs):
    """The vanilla pack at vanilla_path with the overlay packs mod_packs, paths relative to its folder
    (data/packs/), layered on it (apply_mod_packs). A file that cannot be read raises OSError, a document that is
    not JSON or cannot layer PackSetError."""
    vanilla_path = Path(vanilla_path)
    with open(vanilla_path, "r", encoding="utf-8") as pack_file:
        pack = json.load(pack_file)
    overlays = []
    for name in mod_packs:
        if not isinstance(name, str) or not name or PurePath(name).is_absolute():
            raise PackSetError(f"{MOD_PACK_FORMAT} {name!r}: expected a path relative to data/packs")
        try:
            with open(vanilla_path.parent / name, "r", encoding="utf-8") as overlay_file:
                overlays.append((name, json.load(overlay_file)))
        except json.JSONDecodeError as error:
            raise PackSetError(f"{MOD_PACK_FORMAT} {name}: {error}") from None
    return apply_mod_packs(pack, overlays)
