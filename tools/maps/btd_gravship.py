"""Read the furnished ships exported by Beeteedubs Gaming's gravship blueprint mod."""

from tools.maps.layout import BlueprintError, SourceLayout, SourceThing


def place_gravship(data, path, mapper):
    try:
        lines = data.decode("utf-8-sig").splitlines()
        if lines[0] != "BTD_GRAVSHIP_V1":
            raise ValueError("expected BTD_GRAVSHIP_V1")
        start = lines.index("TILES_START") + 1
        end = lines.index("TILES_END", start)
    except ValueError as error:
        raise BlueprintError(f"{path}: {error}") from None

    label = next((line[6:].strip() for line in lines[1:start] if line.startswith("label:")), "")
    layout = SourceLayout(name=label or path.stem, format="btd-gravship-v1", declared_rect=None)
    seen = set()
    layers = {"f": layout.foundations, "t": layout.terrain, "r": layout.roofs}
    conduits = []
    for lineno, line in enumerate(lines[start:end], start + 1):
        origin = f"tile line {lineno}"
        try:
            pos, *fields = line.split("|")
            x, y, z = (int(part) for part in pos.split(","))
            cell = x, z
            if y != 0 or cell in seen:
                raise ValueError(f"invalid or duplicate tile {pos}")
            seen.add(cell)
            for field in fields:
                key, value = field.split(":", 1)
                if key in layers:
                    layers[key][cell] = value
                elif key == "b":
                    for record in value.split(";"):
                        name, stuff, *options = record.split(",")
                        rot = int(options[0]) if options else 0
                        if rot not in range(4):
                            raise ValueError(f"{name} rotation {rot} is outside 0..3")
                        info = mapper.resolve_thing(name).info
                        thing = SourceThing(name, stuff or None, cell, rot, origin=origin, fuel_ratio=1.0)
                        target = conduits if info is not None and info.is_power_conduit else layout.things
                        target.append(thing)
                elif key != "p":
                    raise ValueError(f"unknown tile field {key!r}")
        except ValueError as error:
            raise BlueprintError(f"{path}:{lineno}: {error}") from None
    if not seen:
        raise BlueprintError(f"{path}: no ship tiles")
    layout.things[:0] = conduits
    layout.declared_rect = (min(x for x, z in seen), min(z for x, z in seen),
                            max(x for x, z in seen), max(z for x, z in seen))
    return layout
