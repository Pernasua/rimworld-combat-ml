"""Reads the placed things in Structure Framework v1 exports from Structure Editor."""

from tools.maps.catalog import parse_rot
from tools.maps.layout import BlueprintError, SourceLayout, SourceThing
from tools.maps.prefab import parse_int_vec3

TAG = "StructureFramework.StructureDef"


def _fields(element):
    return {child.name: child.inner_text().strip() for child in element.elements()}


def place_layout(root, path, def_name):
    layouts = [element for element in root.elements() if element.name == TAG]
    if def_name is not None:
        layouts = [element for element in layouts if _fields(element).get("defName") == def_name]
    if len(layouts) != 1:
        choice = f"named {def_name}" if def_name is not None else "(select with --def)"
        raise BlueprintError(f"{path}: expected one {TAG} {choice}, found {len(layouts)}")
    element = layouts[0]
    fields = _fields(element)
    if not fields.get("defName") or fields.get("schemaVersion") != "1":
        raise BlueprintError(f"{path}: expected a named Structure Framework v1 layout")
    layout = SourceLayout(name=fields["defName"], format="structure-framework-v1", declared_rect=None)
    things = element.first_element("things")
    if things is None:
        raise BlueprintError(f"{path}: {layout.name} has no <things>")
    for index, item in enumerate(things.elements()):
        thing = _fields(item)
        origin = f"{layout.name} things[{index}]"
        if item.name != "li" or not thing.get("thingDef") or not thing.get("position"):
            raise BlueprintError(f"{path}: {origin} requires thingDef and position")
        cell = parse_int_vec3(thing["position"], f"{path}: {origin}")
        try:
            rotation = parse_rot(thing.get("rotation", "0"))
        except ValueError as error:
            raise BlueprintError(f"{path}: {origin}: {error}") from None
        layout.things.append(SourceThing(thing["thingDef"], thing.get("stuffDef"), cell, rotation, origin=origin))
        if "modifiers" in thing:
            layout.notes.append((origin, "Structure Framework spawn modifiers are left to the scenario"))
    if element.first_element("pawns") is not None:
        layout.notes.append((layout.name, "Structure Framework pawns are left to the scenario"))
    return layout
