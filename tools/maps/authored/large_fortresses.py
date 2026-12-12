"""Corner forts for long approaches. Each fort has its own gate plan and landscape.

Coordinates on the front run across the gate, then into the courtyard. The two
orientations share the same front builder. The rear rooms and seats stay aligned
with the map grid, since not every building can rotate.
"""
from tools.maps.authored import approaches
from tools.maps.authored.builder import Builder, outline

G, STEEL, WOOD = "BlocksGranite", "Steel", "WoodLog"
CONCRETE, PLANK = "Concrete", "WoodPlankFloor"


def _stock_armory(b, rect, suitup):
    """The door needs a clear landing, even where the whole fort faces west."""
    x0, z0, x1, z1 = rect

    def usable(x, z):
        return (x, z) not in b.occ and not any(
            b.at(cell) in ("Door", "Autodoor") for cell in ((x + 1, z), (x - 1, z), (x, z + 1), (x, z - 1)))

    def lay(entries, z):
        free = [x for x in range(x0 + 1, x1) if usable(x, z)]
        if len(free) < len(entries):
            raise ValueError(f"{b.name}: the armory row z={z} holds {len(free)} of {len(entries)} items")
        for (name, stuff), x in zip(entries, free):
            b.item(name, x, z, stuff=stuff)

    if not suitup:
        # The two rows offer different kits depending on the arriving faction.
        lay([("Weapon_GrenadeEMP", None), ("Weapon_GrenadeEMP", None), ("Gun_ChargeRifle", None),
             ("Gun_SniperRifle", None), ("MeleeWeapon_Mace", STEEL)], z1 - 1)
        lay([("Gun_AssaultRifle", None), ("Gun_ChainShotgun", None), ("Gun_HeavySMG", None),
             ("Weapon_GrenadeMolotov", None), ("MeleeWeapon_LongSword", STEEL)], z0 + 1)
        return

    vest = ("Apparel_FlakVest", STEEL if "Apparel_FlakVest" in b.made_from_stuff else None)
    helmet = ("Apparel_SimpleHelmet", STEEL)
    lay([("Apparel_ArmorRecon", None), vest, helmet, ("Apparel_PowerArmorHelmet", None),
         ("Apparel_ShieldBelt", None), ("Apparel_SmokepopBelt", None), ("Apparel_PackJump", None)], z1 - 1)
    lay([("Weapon_GrenadeEMP", None), ("Weapon_GrenadeEMP", None), ("MeleeWeapon_Mace", STEEL),
         ("Gun_AssaultRifle", None), ("Gun_ChainShotgun", None), ("Weapon_GrenadeMolotov", None)], z0 + 1)
    stands = [
        (["Apparel_ArmorRecon", "Apparel_ArmorHelmetRecon", "Gun_ChargeRifle"], ["Weapons"]),
        ([vest, helmet, "Gun_ChainShotgun"], ["Weapons"]),
        ([vest, "Apparel_ShieldBelt", ("MeleeWeapon_Mace", STEEL)], ["Weapons", "ApparelUtility"]),
    ]
    z = z1 - 3
    free = [x for x in range(x0 + 2, x1 - 1, 2) if usable(x, z)]
    if len(free) < len(stands):
        raise ValueError(f"{b.name}: the armory holds {len(free)} of {len(stands)} outfit stands")
    for (contents, allow), x in zip(stands, free):
        b.outfit_stand(x, z, contents, storage_allow=allow)


def _place_enemy_siege_camp(b, camp_x, camp_z):
    """Place a sandbagged attacker-faction mortar siege camp far across the map from the colony."""
    b.fill((camp_x - 2, camp_z - 2, camp_x + 9, camp_z + 7), "Gravel")
    parapet = (
        [(x, camp_z + 6) for x in range(camp_x - 1, camp_x + 9)]
        + [(camp_x + 8, z) for z in range(camp_z - 1, camp_z + 6)]
    )
    b.each("Sandbags", parapet, stuff="Cloth", faction="attacker")
    # Two attacker-owned steel mortars with open sky, crew cell (x, z - 1) clear, and ready HE shells
    for mx, mz in ((camp_x, camp_z + 2), (camp_x + 4, camp_z + 2)):
        b.put("Turret_Mortar", mx, mz, stuff=STEEL, faction="attacker", fuel_ratio=1)
        b.items("Shell_HighExplosive", [(mx - 1, mz), (mx - 1, mz + 1), (mx + 2, mz)])


def _redoubt(b, p):
    # A straight entry with a pair of low, angled wings and an open centre.
    for sign in (-1, 1):
        b.barricade([p(sign * (3 + i), 2 + i) for i in range(5)])
        b.wall([p(sign * 8, 6), p(sign * 9, 6)])


def _ice_court(b, p):
    # Two dark spurs break up the ice. The outer lanes keep their footing.
    b.fill((*p(-10, 3), *p(10, 7)), "Ice")
    for sign in (-1, 1):
        b.wall([p(5 * sign, d) for d in range(2, 6)], "BlocksSlate")
        b.ground([p(sign * i, d) for i in (6, 7) for d in range(1, 9)], "FlagstoneSlate")
        b.barricade([p(sign * i, 5) for i in (3, 4)], STEEL)


def _well_court(b, p):
    # A sunken pool separates the gate from the long arcade to its right.
    b.fill((*p(-1, 2), *p(6, 7)), "FlagstoneSandstone")
    b.fill((*p(0, 3), *p(5, 6)), "WaterShallow")
    b.fill((*p(1, 4), *p(4, 5)), "WaterDeep")
    for u in (-10, -7, 7, 10):
        b.wall([p(u, d) for d in (2, 5)], "BlocksSandstone")
    b.each("Plant_TreePalm", [p(-1, 2), p(-1, 6), p(6, 2), p(6, 6)], faction="neutral")


def _cloister(b, p):
    # Each gate leads to its own vaulted walk through the orchard.
    for sign in (-1, 1):
        b.fill((*p(4 * sign, 1), *p(9 * sign, 7)), "FlagstoneLimestone")
        b.roof([p(sign * u, d) for u in range(4, 10) for d in range(1, 7)])
        for u in (4, 9):
            b.wall([p(u * sign, d) for d in (2, 5)], "BlocksLimestone")
    b.fill((*p(-2, 2), *p(2, 7)), "SoilRich")
    b.each("Plant_TreeMaple", [p(u, d) for u in (-2, 2) for d in (2, 4, 6)], faction="neutral")


def _loading_bays(b, p):
    # Short loading platforms run across the first lane and along the second.
    b.fill((*p(-12, 3), *p(12, 6)), CONCRETE)
    for d in (3, 6):
        b.ground([p(u, d) for u in range(-12, 13)], "MetalTile")
    for u, d in ((-11, 6), (-3, 3), (3, 5), (9, 3)):
        b.wall([p(u, d), p(u + 1, d)], STEEL)
        b.barricade([p(u + 2, d), p(u + 3, d)], STEEL)


def _water_gate(b, p):
    # An inner tidal channel with two short bridges and a wading route in the middle.
    b.fill((*p(-14, 4), *p(14, 6)), "WaterDeep")
    b.fill((*p(-2, 4), *p(0, 6)), "WaterShallow")
    for u in (-9, 5):
        b.bridge([p(u + x, d) for x in (-1, 0, 1) for d in range(4, 7)])
        b.barricade([p(u + x, 3) for x in (-2, 2)], WOOD)


def _stone_cut(b, p):
    # The stepped walls follow the sides of the pit. The two entrances face its shallow shelves.
    for sign in (-1, 1):
        b.wall([p(sign * (8 + i), 3 + i // 2) for i in range(6)])
        b.chunks([p(sign * u, 6) for u in (9, 12)])
        b.ground([p(sign * u, 7) for u in range(3, 13)], "FlagstoneGranite")
    b.fill((*p(-4, 3), *p(4, 5)), "WaterShallow")
    b.fill((*p(-2, 4), *p(2, 4)), "WaterDeep")


def _lava_court(b, p):
    for sign in (-1, 1):
        b.fill((*p(sign * 4, 1), *p(sign * 10, 7)), "VolcanicRock_Smooth")
        b.ground([p(sign * (5 + i), d) for i in range(5) for d in range(2 + i // 2, 6)], "LavaDeep")
        b.wall([p(sign * 4, 4), p(sign * 4, 5)], "BlocksSlate")


def _salt_store(b, p):
    # Bins of drying salt between the three lanes leave a narrow crossing at the back.
    for u in (-12, -4, 6):
        b.fill((*p(u - 1, 2), *p(u + 1, 6)), "Sand")
        b.wall([p(u, d) for d in (2, 3, 6)], "BlocksSlate")
        b.barricade([p(u, d) for d in (4, 5)], WOOD)


def _front(b, p, width, entries, bend, stone, court, gallery):
    """Entries are (offset from the middle, width in cells). A bend moves the outer opening."""
    mid = width // 2
    for offset, span in entries:
        left = mid + offset - span // 2
        right = left + span - 1
        for u in range(left, right + 1):
            b.remove(p(u, 0))
        for depth in range(-7, 4):
            shift = bend if depth < -3 else 0
            b.ground([p(u + shift, depth) for u in range(left, right + 1)], "PavedTile")
        for u in (left - 1, right + 1):
            b.wall([p(u, d) for d in range(-3, 0)], stone)
            b.wall([p(u + bend, d) for d in range(-6, -4)], stone)
        if bend:
            # The open landing between the walls is wide enough to turn the corner.
            b.ground([p(u, -4) for u in range(left + min(bend, 0), right + max(bend, 0) + 1)], CONCRETE)
        if span > 2:
            b.sandbags([p(mid + offset, -2)])
    court(b, lambda offset, d: p(mid + offset, d))
    for u in range(4, width - 4):
        offset = abs(u - mid)
        depth = 10 - (offset // 5 if bend and not gallery else 0)
        pier = offset in (2, 5, 9, 12) if gallery else u % 3 == 1
        if pier:
            b.wall([p(u, depth)], stone)
        else:
            b.sandbags([p(u, depth)])
    for side in (2, width - 3):
        b.barricade([p(side, d) for d in (7, 8, 9, 13, 14)], stone)
        b.wall([p(side, 10), p(side, 11)], stone)
    for u in (mid - 6, mid + 6):
        b.put("StandingLamp", *p(u, 11))
    if gallery:
        b.barricade([p(mid + i, 12) for i in (-9, -8, -5, -4, -2, -1, 1, 2, 4, 5, 8, 9)], "BlocksSlate")
        return [p(mid + i, d) for d in (11, 13) for i in (-8, -5, -4, -2, -1, 1, 2, 4, 5, 8)]
    return [p(mid + i, d) for d in (11, 13, 15) for i in (-7, -4, -1, 2, 5, 8)]


def _wards(b, p, width, west, turrets, mortars, suitup):
    mid = width // 2
    for offset in (-6, 0, 6, -3)[:turrets]:
        b.put("Turret_MiniTurret", *p(mid + offset, 12), stuff=STEEL, power_on=True, fuel_ratio=1)

    # A roofed aid post faces the court. A separate gate opens onto the side path.
    b.door(*p(0, mid), STEEL)
    b.room((*p(5, 16), *p(11, 21)), G, "SterileTile", doors=[p(8, 16), p(5, 19)], door_stuff=STEEL)
    b.put("Bed", *p(10, 18), stuff=WOOD, rot="east" if west else "north")
    b.item("MedicineIndustrial", *p(9, 20))
    b.put("StandingLamp", *p(7, 20))

    x1, z1 = b.w - 8, b.h - 8
    b.room((x1 - 9, z1 - 8, x1 - 2, z1 - 2), G, CONCRETE, doors=[(x1 - 9, z1 - 5)], door_stuff=STEEL)
    for x in (x1 - 7, x1 - 4):
        b.generator(x, z1 - 6, kind="ChemfuelPoweredGenerator")
        b.put("Battery", x, z1 - 3, rot="east")
    b.put("StandingLamp", x1 - 5, z1 - 4)
    if west:
        store = (x1 - 10, z1 - width + 3, x1 - 2, z1 - width + 10)
        door = (store[0], store[1] + 3)
        lamp = (x1 - 6, store[1] + 3)
    else:
        store = (x1 - width + 3, z1 - 9, x1 - width + 11, z1 - 2)
        door = (store[0] + 4, store[1])
        lamp = (store[0] + 3, z1 - 5)
    b.room(store, G, PLANK, doors=[door], door_stuff=STEEL)
    b.put("StandingLamp", *lamp)
    _stock_armory(b, store, suitup)

    seats = []
    for i in range(mortars):
        x, z = (x1 - 15, z1 - 7 - i * 5) if west else p(13 + i * 5, width - 8)
        b.fill((x - 1, z - 1, x + 2, z + 2), CONCRETE)
        b.mortar(x, z)
        b.items("Shell_HighExplosive", [(x - 1, z), (x - 1, z + 1), (x + 2, z)])
        seats.append((x, z - 1))

    # Join both generators and batteries, including the one by the far wall.
    b.wire((x1 - 4, z1 - 3), (x1 - 4, z1 - 6), (x1 - 7, z1 - 6), (x1 - 7, z1 - 3), hidden=True)
    b.wire((x1 - 7, z1 - 6), (x1 - 9, z1 - 5), p(mid + 6, 13), p(mid - 6, 13), hidden=True)
    b.wire(p(mid - 6, 13), p(8, 16), p(8, 21), door, hidden=True)
    return seats


def build(name, size, landscape, court, entries, bend=0, west=False, turrets=3, mortars=0, gallery=False,
          siege=False, suitup=False, combat_extended=False, stone=G):
    b = Builder(name, size, size, combat_extended=combat_extended)
    # At 34 cells the rear stores still have a walkable aisle behind the aid post.
    width = 36 if mortars else 34
    origin = size - 7 - width
    mid = width // 2

    def p(u, depth):
        if west:
            return origin + depth, origin + u
        return origin + u, origin + depth

    yard = (*p(0, 0), *p(width - 1, width - 1))
    b.fill(yard, "Gravel")
    b.wall(outline(yard), stone)
    for u in (3, mid, width - 4):
        b.ground([p(u, d) for d in range(3, width - 2)], "FlagstoneSlate")
    for d in (5, 14, 22):
        b.ground([p(u, d) for u in range(3, width - 3)], "FlagstoneSlate")
    posts = _front(b, p, width, entries, bend, stone, court, gallery)
    seats = _wards(b, p, width, west, turrets, mortars, suitup)
    b.zones(posts + seats, ["south"] if siege else ["south", "west"], p(mid - 1, mid - 1))
    if siege:
        _place_enemy_siege_camp(b, size // 2 - 4, 10)
    landscape(b, [p(mid + offset + bend, -7) for offset, _ in entries])
    return b


# Ruleset-specific stocks live outside large/train. The trainer samples every file there under both packs.
CITADEL = dict(size=250, landscape=approaches.orchards, court=_cloister, west=True,
               entries=[(-7, 3), (6, 3)], turrets=4, mortars=1, stone="BlocksLimestone")
KEEP = dict(size=250, landscape=approaches.salterns, court=_salt_store, west=True,
            entries=[(-8, 2), (2, 4), (10, 2)], mortars=1, gallery=True, suitup=True, stone="BlocksSlate")
LARGE_LAYOUTS = {
    "redoubt_killbox_220": ("large/train", dict(
        size=220, landscape=approaches.river_valley, court=_redoubt, entries=[(0, 3)])),
    "bastion_mortars_240": ("large/train", dict(
        size=240, landscape=approaches.glacier, court=_ice_court, entries=[(3, 4)], bend=-4,
        turrets=2, mortars=2, stone="BlocksSlate")),
    "outpost_bunker_200": ("large/train", dict(
        size=200, landscape=approaches.mesa, court=_well_court, west=True, entries=[(-4, 3)],
        bend=4, turrets=2, stone="BlocksSandstone")),
    "citadel_corner_250": ("large/train", CITADEL),
    "siege_battery_220": ("large/train", dict(
        size=220, landscape=approaches.rail_yard, court=_loading_bays, entries=[(-5, 5)],
        turrets=2, siege=True, gallery=True)),
    "watchtower_fortress_250": ("large/eval", dict(
        size=250, landscape=approaches.delta, court=_water_gate, west=True, entries=[(-9, 3), (5, 4)],
        bend=3, mortars=1, gallery=True)),
    "granite_keep_220": ("large/eval", dict(
        size=220, landscape=approaches.pit, court=_stone_cut, entries=[(-3, 2), (3, 2)], gallery=True)),
    "siege_camp_240": ("large/eval", dict(
        size=240, landscape=approaches.caldera, court=_lava_court, west=True, entries=[(1, 5)],
        bend=-5, turrets=2, siege=True, stone="BlocksSlate")),
    "citadel_armory_250": ("gear/train", dict(CITADEL, suitup=True)),
    "citadel_armory_ce_250": ("gear/train", dict(CITADEL, suitup=True, combat_extended=True)),
    "armory_keep_250": ("gear/eval", KEEP),
    "armory_keep_ce_250": ("gear/eval", dict(KEEP, combat_extended=True)),
}


if __name__ == "__main__":
    from tools.maps.authored.gen import main
    raise SystemExit(main(["--write", "--quiet", *LARGE_LAYOUTS]))
