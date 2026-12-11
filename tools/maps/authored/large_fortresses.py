"""Large-map opposite-corner fortified bases (200x200 to 250x250) for long-approach defense training.

Each map places a compact, heavily fortified colony (walls, sandbag/barricade firing lines,
powered mini-turrets, optional open-sky mortars, power core, interior fallback rooms) in one
corner of a full RimWorld-sized map while raiders spawn on the far opposite edges (140-235
cells away). Training under all 8 dihedral transforms rotates the fortress across all four
corners so defenders learn to hold fortifications instead of sallying out across open plains.
"""
import random
from pathlib import Path

from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.gen import findings
from tools.maps.catalog import REPO_ROOT

G, STEEL, WOOD = "BlocksGranite", "Steel", "WoodLog"
CONCRETE, PLANK, STERILE = "Concrete", "WoodPlankFloor", "SterileTile"


def _scatter_approach_terrain(b, seed, base_rect, tree_count, chunk_count, ruin_count):
    """Add sparse natural cover (trees, rock chunks, ruined walls) across the wide open approach."""
    rng = random.Random(seed)
    bx0, bz0, bx1, bz1 = base_rect
    pad = 10

    def in_open(x, z):
        if x < 6 or z < 6 or x >= b.w - 6 or z >= b.h - 6:
            return False
        if bx0 - pad <= x <= bx1 + pad and bz0 - pad <= z <= bz1 + pad:
            return False
        return (x, z) not in b.occ

    # Small weathered stone ruins far out in no-man's land (approach waypoints for attackers).
    for _ in range(ruin_count):
        for _attempt in range(30):
            rx = rng.randint(18, b.w - 28)
            rz = rng.randint(18, b.h - 28)
            rw = rng.randint(4, 7)
            rh = rng.randint(4, 6)
            if not all(in_open(rx + dx, rz + dz) for dx in range(-1, rw + 2) for dz in range(-1, rh + 2)):
                continue
            for x, z in outline((rx, rz, rx + rw, rz + rh)):
                if rng.random() < 0.62 and (x, z) not in b.occ:
                    b.put("Wall", x, z, stuff=G, faction="neutral", hp_ratio=0.55)
            break

    # Sparse oak copses (2-4 trees each) well outside the killfield.
    placed_trees = 0
    for _ in range(tree_count * 4):
        if placed_trees >= tree_count:
            break
        cx = rng.randint(10, b.w - 10)
        cz = rng.randint(10, b.h - 10)
        if not in_open(cx, cz):
            continue
        for dx, dz in ((0, 0), (2, 0), (0, 2), (2, 1)):
            if placed_trees >= tree_count:
                break
            if rng.random() < 0.65 and in_open(cx + dx, cz + dz):
                b.put("Plant_TreeOak", cx + dx, cz + dz, faction="neutral")
                placed_trees += 1

    # Scattered granite chunks for natural terrain texture.
    placed_chunks = 0
    for _ in range(chunk_count * 4):
        if placed_chunks >= chunk_count:
            break
        cx = rng.randint(8, b.w - 8)
        cz = rng.randint(8, b.h - 8)
        if in_open(cx, cz):
            b.put("ChunkGranite", cx, cz, faction="neutral")
            placed_chunks += 1


def _stock_counterkit_armory(b, rect):
    """Place both anti-mech (EMP, Charge, Sniper, Mace) and anti-humanoid (AR, Shotgun, SMG, Molotov, Sword) racks."""
    ax0, az0, ax1, az1 = rect
    # Anti-mech rack (top row inside armory)
    mech_items = [
        ("Weapon_GrenadeEMP", None),
        ("Weapon_GrenadeEMP", None),
        ("Gun_ChargeRifle", None),
        ("Gun_SniperRifle", None),
        ("MeleeWeapon_Mace", STEEL),
    ]
    # Anti-humanoid rack (bottom row inside armory)
    human_items = [
        ("Gun_AssaultRifle", None),
        ("Gun_ChainShotgun", None),
        ("Gun_HeavySMG", None),
        ("Weapon_GrenadeMolotov", None),
        ("MeleeWeapon_LongSword", STEEL),
    ]
    def clear_of_door(cell):
        x, z = cell
        return not any(b.at((x + dx, z + dz)) in ("Door", "Autodoor") for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)))

    placed = 0
    for defn, st in mech_items:
        for dx in range(1, ax1 - ax0):
            cell = (ax0 + dx, az1 - 1)
            if cell not in b.occ and clear_of_door(cell):
                b.item(defn, cell[0], cell[1], stuff=st)
                placed += 1
                break
    for defn, st in human_items:
        for dx in range(1, ax1 - ax0):
            cell = (ax0 + dx, az0 + 1)
            if cell not in b.occ and clear_of_door(cell):
                b.item(defn, cell[0], cell[1], stuff=st)
                break


def _stock_suitup_armory(b, rect, combat_extended):
    """An armory to suit up from: loose apparel along the back wall, loose weapons along the front wall and three
    outfit stands between them, an anti-mech kit, an anti-humanoid kit and a shielded melee breacher kit."""
    ax0, az0, ax1, az1 = rect
    vest = ("Apparel_FlakVest", STEEL) if combat_extended else "Apparel_FlakVest"
    helmet = ("Apparel_SimpleHelmet", STEEL)
    apparel = [("Apparel_ArmorRecon", None), (vest if isinstance(vest, tuple) else (vest, None)), helmet,
               ("Apparel_PowerArmorHelmet", None), ("Apparel_ShieldBelt", None), ("Apparel_SmokepopBelt", None),
               ("Apparel_PackJump", None)]
    weapons = [("Weapon_GrenadeEMP", None), ("Weapon_GrenadeEMP", None), ("MeleeWeapon_Mace", STEEL),
               ("Gun_AssaultRifle", None), ("Gun_ChainShotgun", None), ("Weapon_GrenadeMolotov", None)]
    # Each stand's storage takes weapons; the breacher's also its belt (a stand's default settings refuse
    # ApparelUtility).
    stands = [
        (["Apparel_ArmorRecon", "Apparel_ArmorHelmetRecon", "Gun_ChargeRifle"], ["Weapons"]),
        ([vest, helmet, "Gun_ChainShotgun"], ["Weapons"]),
        ([vest, "Apparel_ShieldBelt", ("MeleeWeapon_Mace", STEEL)], ["Weapons", "ApparelUtility"]),
    ]

    def clear_of_door(cell):
        x, z = cell
        return not any(b.at((x + dx, z + dz)) in ("Door", "Autodoor") for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)))

    def lay(entries, z):
        free = [(x, z) for x in range(ax0 + 1, ax1) if (x, z) not in b.occ and clear_of_door((x, z))]
        if len(free) < len(entries):
            raise ValueError(f"{b.name}: the armory row z={z} holds {len(free)} of {len(entries)} items")
        for (name, stuff), (x, cz) in zip(entries, free):
            b.item(name, x, cz, stuff=stuff)

    lay(apparel, az1 - 1)
    lay(weapons, az0 + 1)
    stand_z = az1 - 3
    stand_cells = [(x, stand_z) for x in range(ax0 + 2, ax1 - 1, 2)
                   if (x, stand_z) not in b.occ and clear_of_door((x, stand_z))]
    if len(stand_cells) < len(stands):
        raise ValueError(f"{b.name}: the armory holds {len(stand_cells)} of {len(stands)} outfit stands")
    for (contents, allow), (x, z) in zip(stands, stand_cells):
        b.outfit_stand(x, z, contents, storage_allow=allow)


def _place_enemy_siege_camp(b, camp_x, camp_z):
    """Place a sandbagged attacker-faction mortar siege camp far across the map from the colony."""
    # U-shaped sandbag parapet facing NE toward the colony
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


def _build_corner_fortress(name, size, seed, *, has_mortars=0, turrets=3, funnel_side="south", enemy_siege=False,
                           armory="counterkit", combat_extended=False):
    """Build a compact ~34x34 to ~38x38 fortified corner colony in the NE corner of a size x size map. The armory
    holds the counter-kit weapon racks, or with armory="suitup" apparel, weapons and outfit stands to suit up from
    (combat_extended: in the stuff Combat Extended makes them of)."""
    b = Builder(name, size, size, combat_extended=combat_extended)

    def stock_armory(rect):
        if armory == "suitup":
            _stock_suitup_armory(b, rect, combat_extended)
        else:
            _stock_counterkit_armory(b, rect)
    fw = 36 if has_mortars else 32
    fh = 36 if has_mortars else 32
    x1 = size - 8
    z1 = size - 8
    x0 = x1 - fw + 1
    z0 = z1 - fh + 1

    # Perimeter curtain wall with defended entrance funnel & firing line.
    b.fill((x0, z0, x1, z1), "Gravel")
    b.wall(outline((x0, z0, x1, z1)), G)

    if funnel_side == "south":
        # South-facing killbox mouth + staggered wall/sandbag firing line inside.
        entry_x = x0 + fw // 2
        for x in (entry_x - 1, entry_x, entry_x + 1):
            b.remove((x, z0))
        # Short killbox funnel walls leading in from the south.
        for z in range(z0 - 5, z0):
            b.wall([(entry_x - 2, z), (entry_x + 2, z)], G)
        b.sandbags([(entry_x, z0 - 4), (entry_x, z0 - 2)])  # slows raiders entering funnel
        # Secondary side steel door on the west wall (for flanking / counter-positioning).
        b.door(x0, z0 + fh // 2, STEEL, kind="Door")
        # Staggered wall + sandbag defensive firing arc 10 cells north of the mouth.
        line_z = z0 + 10
        for i, x in enumerate(range(x0 + 4, x1 - 3)):
            if i % 3 == 0:
                b.wall([(x, line_z)], G)
            else:
                b.sandbags([(x, line_z)])
        # Secondary west flank firing ports behind sandbags.
        for z in range(z0 + 13, z1 - 12):
            if (z - z0) % 2 == 0:
                b.barricade([(x0 + 3, z)], G)
        # Powered mini-turrets covering the killbox & flank.
        t_xs = [entry_x - 6, entry_x, entry_x + 6, entry_x - 3][:turrets]
        t_cells = [(tx, line_z + 2 if idx != 3 else line_z - 2) for idx, tx in enumerate(t_xs)]
        for tx, tz in t_cells:
            b.put("Turret_MiniTurret", tx, tz, stuff=STEEL, power_on=True, fuel_ratio=1)
        # Interior power room (NE corner) + barracks/aid room (NW corner).
        pwr = (x1 - 9, z1 - 8, x1 - 2, z1 - 2)
        b.room(pwr, G, CONCRETE, doors=[(x1 - 9, z1 - 5)], door_stuff=STEEL)
        b.generator(x1 - 7, z1 - 6, kind="ChemfuelPoweredGenerator")
        b.generator(x1 - 4, z1 - 6, kind="ChemfuelPoweredGenerator")
        b.put("Battery", x1 - 7, z1 - 3, rot="east")
        b.put("Battery", x1 - 4, z1 - 3, rot="east")
        armory_rect = (x0 + 2, z1 - 9, x0 + 10, z1 - 2)
        b.room(armory_rect, G, PLANK, doors=[(x0 + 6, z1 - 9)], door_stuff=STEEL)
        b.put("StandingLamp", x0 + 5, z1 - 5, power_on=True)
        stock_armory(armory_rect)
        b.put("StandingLamp", x1 - 5, z1 - 4, power_on=True)
        # Wire power from generator room straight to turrets & lamps.
        b.wire((x1 - 7, z1 - 6), (x1 - 9, z1 - 5), (entry_x + 6, line_z + 3), (entry_x - 6, line_z + 3), hidden=True)
        b.wire((x1 - 9, z1 - 5), (x0 + 6, z1 - 9), (x0 + 5, z1 - 6), hidden=True)
        # Optional open-sky mortar court tucked behind the firing line (north-central courtyard).
        mortar_crew = []
        if has_mortars >= 1:
            mx, mz = x0 + 13, z1 - 7
            b.mortar(mx, mz)
            b.items("Shell_HighExplosive", [(mx - 1, mz), (mx - 1, mz + 1), (mx + 2, mz)])
            mortar_crew.append((mx, mz - 1))
        if has_mortars >= 2:
            mx2, mz2 = x0 + 18, z1 - 7
            b.mortar(mx2, mz2)
            b.items("Shell_HighExplosive", [(mx2 + 2, mz2), (mx2 + 2, mz2 + 1)])
            mortar_crew.append((mx2, mz2 - 1))
        # Defender posts right behind the staggered firing line + fallback courtyard (+ mortar crew posts last).
        # Give >=16 free posts so 2-squad splits (up to 6 drafted + mortar crew) always have generous headroom.
        posts = [
            (entry_x - 4, line_z + 1),
            (entry_x - 1, line_z + 1),
            (entry_x + 2, line_z + 1),
            (entry_x + 5, line_z + 1),
            (entry_x - 7, line_z + 1),
            (entry_x + 8, line_z + 1),
            (entry_x - 5, line_z + 3),
            (entry_x - 2, line_z + 3),
            (entry_x + 1, line_z + 3),
            (entry_x + 4, line_z + 3),
            (entry_x + 7, line_z + 3),
            (x0 + 4, z0 + 15),
            (x0 + 4, z0 + 17),
            (x0 + 4, z0 + 19),
            (entry_x - 3, line_z + 5),
            (entry_x + 0, line_z + 5),
            (entry_x + 3, line_z + 5),
            (entry_x + 6, line_z + 5),
        ] + mortar_crew
    else:
        # West-facing killbox mouth + south-facing sandbag curtain wall (orthogonal geometry diversity!).
        entry_z = z0 + fh // 2
        for z in (entry_z - 1, entry_z, entry_z + 1):
            b.remove((x0, z))
        for x in range(x0 - 5, x0):
            b.wall([(x, entry_z - 2), (x, entry_z + 2)], G)
        b.sandbags([(x0 - 4, entry_z), (x0 - 2, entry_z)])
        b.door(x0 + fw // 2, z0, STEEL, kind="Door")
        line_x = x0 + 10
        for i, z in enumerate(range(z0 + 4, z1 - 3)):
            if i % 3 == 0:
                b.wall([(line_x, z)], G)
            else:
                b.sandbags([(line_x, z)])
        for x in range(x0 + 13, x1 - 12):
            if (x - x0) % 2 == 0:
                b.barricade([(x, z0 + 3)], G)
        t_zs = [entry_z - 6, entry_z, entry_z + 6, entry_z - 3][:turrets]
        t_cells = [(line_x + 2 if idx != 3 else line_x - 2, tz) for idx, tz in enumerate(t_zs)]
        for tx, tz in t_cells:
            b.put("Turret_MiniTurret", tx, tz, stuff=STEEL, power_on=True, fuel_ratio=1)
        pwr = (x1 - 9, z1 - 8, x1 - 2, z1 - 2)
        b.room(pwr, G, CONCRETE, doors=[(x1 - 9, z1 - 5)], door_stuff=STEEL)
        b.generator(x1 - 7, z1 - 6, kind="ChemfuelPoweredGenerator")
        b.generator(x1 - 4, z1 - 6, kind="ChemfuelPoweredGenerator")
        b.put("Battery", x1 - 7, z1 - 3, rot="east")
        b.put("Battery", x1 - 4, z1 - 3, rot="east")
        armory_rect = (x1 - 10, z0 + 2, x1 - 2, z0 + 9)
        b.room(armory_rect, G, PLANK, doors=[(x1 - 10, z0 + 5)], door_stuff=STEEL)
        b.put("StandingLamp", x1 - 6, z0 + 5, power_on=True)
        stock_armory(armory_rect)
        b.put("StandingLamp", x1 - 5, z1 - 4, power_on=True)
        b.wire((x1 - 7, z1 - 6), (x1 - 9, z1 - 5), (line_x + 3, entry_z + 6), (line_x + 3, entry_z - 6), hidden=True)
        b.wire((line_x + 3, entry_z - 6), (x1 - 10, z0 + 5), (x1 - 7, z0 + 5), hidden=True)
        mortar_crew = []
        if has_mortars >= 1:
            mx, mz = x1 - 15, z1 - 7
            b.mortar(mx, mz)
            b.items("Shell_HighExplosive", [(mx - 1, mz), (mx - 1, mz + 1), (mx + 2, mz)])
            mortar_crew.append((mx, mz - 1))
        if has_mortars >= 2:
            mx2, mz2 = x1 - 15, z1 - 12
            b.mortar(mx2, mz2)
            b.items("Shell_HighExplosive", [(mx2 + 2, mz2), (mx2 + 2, mz2 + 1)])
            mortar_crew.append((mx2, mz2 - 1))
        posts = [
            (line_x + 1, entry_z - 4),
            (line_x + 1, entry_z - 1),
            (line_x + 1, entry_z + 2),
            (line_x + 1, entry_z + 5),
            (line_x + 1, entry_z - 7),
            (line_x + 1, entry_z + 8),
            (line_x + 3, entry_z - 5),
            (line_x + 3, entry_z - 2),
            (line_x + 3, entry_z + 1),
            (line_x + 3, entry_z + 4),
            (line_x + 3, entry_z + 7),
            (x0 + 15, z0 + 4),
            (x0 + 17, z0 + 4),
            (x0 + 19, z0 + 4),
            (line_x + 5, entry_z - 3),
            (line_x + 5, entry_z + 0),
            (line_x + 5, entry_z + 3),
            (line_x + 5, entry_z + 6),
        ] + mortar_crew

    # Keep only free cells inside the fortress for defender posts.
    defender_cells = [c for c in posts if b.inside(c) and c not in b.occ]
    edges = ["south"] if enemy_siege else ["south", "west"]
    b.zones(defender_cells, edges, ((x0 + x1) // 2, (z0 + z1) // 2))

    # Optional enemy mortar siege camp right near the south edge (10-15 cells from attacker spawn,
    # 170-210 cells from the NE colony) so raiders can immediately crew mortars from tick 0!
    if enemy_siege:
        _place_enemy_siege_camp(b, size // 2 - 4, 10)

    # Sparse cover across the 140-235 cell approach so sallying out exposes pawns in open ground.
    _scatter_approach_terrain(
        b, seed, (x0 - 6, z0 - 6, x1, z1),
        tree_count=max(24, size // 5),
        chunk_count=max(30, size // 4),
        ruin_count=3,
    )
    return b


LARGE_LAYOUTS = {
    "redoubt_killbox_220": ("large/train", lambda: _build_corner_fortress("redoubt_killbox_220", 220, 7101, has_mortars=0, turrets=3, funnel_side="south")),
    "bastion_mortars_240": ("large/train", lambda: _build_corner_fortress("bastion_mortars_240", 240, 7202, has_mortars=2, turrets=2, funnel_side="south")),
    "outpost_bunker_200":  ("large/train", lambda: _build_corner_fortress("outpost_bunker_200",  200, 7303, has_mortars=0, turrets=2, funnel_side="west")),
    "citadel_corner_250":  ("large/train", lambda: _build_corner_fortress("citadel_corner_250",  250, 7404, has_mortars=1, turrets=4, funnel_side="west")),
    "siege_battery_220":   ("large/train", lambda: _build_corner_fortress("siege_battery_220",   220, 7455, has_mortars=0, turrets=2, funnel_side="south", enemy_siege=True)),
    "watchtower_fortress_250": ("large/eval", lambda: _build_corner_fortress("watchtower_fortress_250", 250, 7505, has_mortars=1, turrets=3, funnel_side="west")),
    "granite_keep_220":        ("large/eval", lambda: _build_corner_fortress("granite_keep_220",        220, 7606, has_mortars=0, turrets=3, funnel_side="south")),
    "siege_camp_240":          ("large/eval", lambda: _build_corner_fortress("siege_camp_240",          240, 7707, has_mortars=0, turrets=2, funnel_side="west", enemy_siege=True)),
    "armory_keep_250":         ("large/eval", lambda: _build_corner_fortress("armory_keep_250",         250, 7808, has_mortars=1, turrets=3, funnel_side="west", armory="suitup")),
    "armory_keep_ce_250":      ("large/eval", lambda: _build_corner_fortress("armory_keep_ce_250",      250, 7808, has_mortars=1, turrets=3, funnel_side="west", armory="suitup", combat_extended=True)),
}


def generate_all():
    out_paths = []
    for name, (subdir, fn) in LARGE_LAYOUTS.items():
        b = fn()
        errors, warnings = findings(b)
        if errors:
            raise RuntimeError(f"{name}: findings errors: {errors}")
        dst = REPO_ROOT / "data" / "maps" / subdir / f"{name}.json"
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(b.text(), encoding="utf-8")
        out_paths.append(dst)
        print(f"Wrote {dst.relative_to(REPO_ROOT)} ({b.w}x{b.h}, posts={len(b.defender_cells)}, warnings={len(warnings)})")
    return out_paths


if __name__ == "__main__":
    generate_all()
