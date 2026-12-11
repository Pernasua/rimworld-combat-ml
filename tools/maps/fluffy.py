"""Reads a Blueprints mod file (Fluffy's Blueprints, and its 1.6 continuation) into a SourceLayout.

The mod saves `<Blueprint><meta/><Blueprint>...</Blueprint></Blueprint>` with
Scribe (Blueprints.Blueprint.ExposeData, Blueprints.BuildableInfo.ExposeData):

    <BuildableThings>
      <li><ThingDef>Wall</ThingDef> <Stuff>Steel</Stuff> <Position>(x, 0, z)</Position> <Rotation>1</Rotation></li>
      <li><TerrainDef>Concrete</TerrainDef> <Position>(x, 0, z)</Position></li>
    </BuildableThings>
    <Name>...</Name> <Size>(w, h)</Size>

Scribe leaves out default values: a missing Position is (0, 0, 0), a missing
Rotation North, a missing Stuff none. A position is the offset of the thing's
Position from the blueprint's centre cell, bottomLeft + ((w - 1) / 2, (h - 1) / 2)
(Blueprints.Blueprint.CenterPosition), so the converter adds that half size back.
A rotation is Rot4's number or its name. Each thing is listed once.
"""

from tools.maps.catalog import parse_int_vec2, parse_rot
from tools.maps.layout import BlueprintError, SourceLayout, SourceThing
from tools.maps.prefab import parse_int_vec3

FORMAT = "blueprints-mod"


def find_blueprint(root):
    """The element holding BuildableThings: the inner Blueprint of a saved file."""
    if root is None or root.name != "Blueprint":
        return None
    inner = root.first_element("Blueprint")
    if inner is not None and inner.first_element("BuildableThings") is not None:
        return inner
    return root if root.first_element("BuildableThings") is not None else None


def place_blueprint(blueprint, path):
    where = str(path)
    size_element = blueprint.first_element("Size")
    if size_element is None:
        raise BlueprintError(f"{where}: the blueprint has no <Size>")
    try:
        width, height = parse_int_vec2(size_element.inner_text())
    except ValueError as error:
        raise BlueprintError(f"{where}: {error}") from None
    name_element = blueprint.first_element("Name")
    name = name_element.inner_text().strip() if name_element is not None else "blueprint"
    layout = SourceLayout(name=name, format=FORMAT, declared_rect=(0, 0, width - 1, height - 1))
    half = ((width - 1) // 2, (height - 1) // 2)
    for index, item in enumerate(blueprint.first_element("BuildableThings").elements()):
        origin = f"BuildableThings[{index}]"
        fields = {child.name: child.inner_text().strip() for child in item.elements()}
        position = parse_int_vec3(fields.get("Position", "(0, 0, 0)"), f"{where}: {origin}")
        cell = (position[0] + half[0], position[1] + half[1])
        if "TerrainDef" in fields:
            layout.terrain[cell] = fields["TerrainDef"]
            continue
        if "ThingDef" not in fields:
            raise BlueprintError(f"{where}: {origin}: neither a ThingDef nor a TerrainDef")
        try:
            rot = parse_rot(fields.get("Rotation", "North"))
        except ValueError:
            raise BlueprintError(f"{where}: {origin}: unknown Rotation {fields['Rotation']!r}") from None
        layout.things.append(SourceThing(def_name=fields["ThingDef"], stuff=fields.get("Stuff"), cell=cell, rot=rot,
                                         origin=f"{origin} ({fields['ThingDef']})"))
    return layout
