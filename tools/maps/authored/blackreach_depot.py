"""Blackreach Depot: a walled supply yard in an industrial estate on a drainage canal, 120 by 100.

The depot runs on its own generators. Its west gate opens on a chicane between two turret
nests; the south wall is breached and held by a sandbag line. Inside the slate wall: a
bunkhouse, a control building with a security locker, a warehouse of shelf aisles behind two
loading doors whose west bays are walled off as the armory, an open fuel dump, two mortar pits
in the east of the yard with their shells stacked inside the warehouse wall behind them, and
the power station whose exposed trunk feeds every turret, door and lamp in the yard. Just
outside lie the ruins of the old relay station.

Round it lies the estate. Twenty cells out on the access road a checkpoint holds the approach:
a canopy over the inspection lane between a guard booth and a generator booth, a turret nest
and a chicane. Off the estate road stand a lorry park and its dispatch office, the workers'
barracks and canteen, a scrapyard and a tank farm of six small round tanks in a concrete bund.
A substation in the north-west feeds them all over one trunk laid across open ground. The
drainage canal cuts across the south with a deep channel: the breach track crosses it on a
culvert, the loading wharf lines its north bank, and a footbridge and a sluice weir are the only
other ways over. Waste ground, scrub and slate spoil fill the rest.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, fence
from tools.maps.authored.wilds import Wilds, chance

SLATE, STEEL, WOOD, G, LIME = "BlocksSlate", "Steel", "WoodLog", "BlocksGranite", "BlocksLimestone"
CONCRETE, METAL, PLANK, STERILE = "Concrete", "MetalTile", "WoodPlankFloor", "SterileTile"
W, H = 120, 100
OX, OZ = 36, 30                                           # where the depot's own map sits in the large one
SEED = 7741
GATE = line(10, 23, 10, 25)
BREACH = [(23, 8), (24, 8)]
CANAL = [(0, 22), (22, 22), (32, 18), (119, 18)]
# The ground round the depot, for the country that must not touch it.
AROUND = [(1, 1, 118, OZ - 1), (1, OZ + 48, 118, 98), (1, OZ, OX - 1, OZ + 47), (OX + 55, OZ, 118, OZ + 47)]


def ruin(b, rect, missing, floor="Concrete"):
    """A roofless shell: the outline minus `missing`, every surviving wall damaged."""
    cells = [c for c in outline(rect) if c not in missing]
    for i, cell in enumerate(cells):
        b.wall([cell], SLATE, faction="neutral", hp_ratio=(0.35, 0.6, 0.8, 0.5)[i % 4])
    x0, z0, x1, z1 = rect
    b.fill((x0 + 1, z0 + 1, x1 - 1, z1 - 1), floor)


def core():
    """The depot and the ground just outside its walls, as a map of its own."""
    b = Builder("blackreach_depot", 55, 48)

    # ---- ground ------------------------------------------------------------
    b.fill((0, 23, 9, 25), "Gravel")                      # the west road
    b.fill((23, 0, 24, 7), "Gravel")                      # the track to the breach
    b.ground([c for c in ellipse(4, 12, 6.0, 5.0) if b.inside(c)], "Gravel")
    b.ground([c for c in ellipse(43, 3, 6.0, 3.5) if b.inside(c)], "Gravel")
    b.fill((11, 9, 47, 41), CONCRETE)                     # the yard

    # ---- perimeter: slate wall, west gate, south breach --------------------
    scarred = [(21, 8), (22, 8), (25, 8), (26, 8)]
    for i, cell in enumerate(scarred):
        b.wall([cell], SLATE, hp_ratio=(0.7, 0.35, 0.4, 0.75)[i])
    b.wall([c for c in outline((10, 8, 48, 42)) if c not in GATE and c not in BREACH], SLATE)
    b.chunks([(22, 6), (25, 7), (26, 9), (21, 9)], "ChunkSlate")

    # ---- power station (south-east corner) ---------------------------------
    b.room((37, 8, 48, 17), SLATE, CONCRETE, doors=[(37, 13)], door_stuff=STEEL)
    for x in (39, 42, 45):
        b.generator(x, 14, "ChemfuelPoweredGenerator")
    for x in (40, 42, 44):
        b.put("Battery", x, 11)
    b.items("Chemfuel", [(46, 10), (47, 10)])
    b.put("StandingLamp", 38, 16, power_on=True)
    b.put("StandingLamp", 47, 9, power_on=True)

    # ---- bunkhouse (south-west) --------------------------------------------
    b.room((12, 10, 19, 17), STEEL, PLANK, doors=[(19, 14)])
    for x in (13, 15, 17):
        b.put("Bed", x, 15, stuff=STEEL)
    for x in (13, 15):
        b.put("Bed", x, 11, stuff=STEEL)
    b.put("Dresser", 17, 11, stuff=STEEL)
    b.put("StandingLamp", 18, 16, power_on=True)

    # ---- control building and its security locker (north-west) -------------
    b.room((12, 32, 22, 40), STEEL, METAL, doors=[(17, 32)], door_stuff=STEEL)
    b.wall(line(17, 35, 17, 40), STEEL)
    b.wall(line(17, 35, 22, 35), STEEL)
    b.door(17, 37, STEEL)
    b.put("CommsConsole", 14, 38)
    b.put("DiningChair", 14, 37, stuff=STEEL)
    b.put("Table1x2c", 19, 33, stuff=STEEL, rot="east")
    b.put("DiningChair", 21, 33, stuff=STEEL, rot="west")
    b.put("Shelf", 13, 34, stuff=STEEL, rot="west")
    b.items("Gun_AssaultRifle", [(19, 39), (20, 39)])
    b.item("Gun_ChainShotgun", 21, 39)
    b.item("Gun_SniperRifle", 19, 36)
    b.items("Weapon_GrenadeFrag", [(20, 36), (21, 36)])
    b.items("Apparel_ArmorRecon", [(21, 37), (21, 38)])
    b.item("Apparel_SimpleHelmet", 20, 38, stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 19, 38)
    b.put("StandingLamp", 13, 33, power_on=True)
    b.put("StandingLamp", 18, 39, power_on=True)

    # ---- warehouse (north-east), its west bays walled off as the armory ----
    b.room((26, 27, 46, 40), STEEL, CONCRETE, doors=[(26, 34)], door_stuff=STEEL)
    b.door(31, 27, STEEL, "Autodoor")                     # the loading doors
    b.door(40, 27, STEEL, "Autodoor")
    for z in (30, 33, 36):
        for x in (28, 31, 34, 37, 40, 43):
            b.put("Shelf", x, z, stuff=STEEL)
    b.wall([(33, 33), (39, 33)], STEEL)                   # roof columns in the aisle gaps
    b.wall(line(33, 28, 33, 39), STEEL)                   # the armory's partition, on the line of the first column
    b.door(33, 34, STEEL)
    b.items("Steel", [(34, 39), (35, 39), (37, 39)])
    b.items("WoodLog", [(38, 39), (39, 39)])
    b.items("ComponentIndustrial", [(35, 38), (37, 38)])
    b.item("MedicineIndustrial", 38, 38)
    b.items("Shell_HighExplosive", [(40, 38), (41, 38)])
    b.items("Chemfuel", [(44, 38), (45, 38)])
    for x, z in ((32, 28), (32, 39), (41, 28), (41, 39)):
        b.put("StandingLamp", x, z, power_on=True)
    # ---- the armory: arms by the racks, apparel along the walls where the outfit stands go ----
    for name, x, z in (("Gun_AssaultRifle", 28, 29), ("Gun_AssaultRifle", 29, 29), ("Gun_LMG", 32, 29),
                       ("Gun_HeavySMG", 28, 31), ("Gun_PumpShotgun", 29, 31), ("Gun_BoltActionRifle", 32, 31),
                       ("Weapon_GrenadeFrag", 31, 32), ("Weapon_GrenadeMolotov", 32, 32)):
        b.item(name, x, z)
    b.item("MeleeWeapon_Knife", 28, 32, stuff=STEEL)
    b.item("MeleeWeapon_LongSword", 29, 32, stuff=STEEL)
    b.items("Apparel_ArmorRecon", [(27, 39), (28, 39), (29, 39)])
    b.items("Apparel_SimpleHelmet", [(31, 39), (27, 28), (28, 28)], stuff=STEEL)
    b.item("Apparel_SmokepopBelt", 29, 28)

    # ---- the yard ----------------------------------------------------------
    b.barricade([(12, 23), (12, 24), (15, 24), (15, 25)], STEEL)             # the gate chicane
    b.turret(14, 21)
    b.turret(14, 27)
    b.sandbags([(12, 21), (13, 22), (12, 27), (13, 26)])
    b.sandbags([(22, 12), (23, 12), (24, 12), (25, 12)])  # the line facing the breach
    b.turret(24, 15)
    b.turret(34, 22)
    b.sandbags([(33, 21), (33, 22), (33, 23)])
    b.sandbags([(27, 14), (28, 14), (29, 14), (30, 14), (27, 15), (27, 16), (27, 17), (28, 17), (29, 17), (30, 17)])
    b.items("Chemfuel", [(28, 15), (29, 15), (28, 16), (29, 16)])            # the fuel dump
    b.barricade([(20, 28), (21, 28), (20, 29), (42, 21), (43, 21), (24, 37), (24, 38)], STEEL)  # crates
    b.chunks([(46, 20), (47, 25), (12, 30)], "ChunkSlate")
    # lamps both sides of the gate, over the line at the breach, and in the yard
    for x, z in ((11, 21), (11, 27), (9, 22), (9, 26), (24, 14), (30, 18)):
        b.put("StandingLamp", x, z, power_on=True)

    # ---- outside: the old relay station and the scree ----------------------
    ruin(b, (3, 9, 8, 15), {(8, 11), (8, 12), (8, 13), (5, 15), (6, 15), (3, 9), (4, 9)})
    b.chunks([(5, 11), (7, 14), (9, 10), (2, 16), (6, 17)], "ChunkSlate")
    ruin(b, (40, 1, 46, 5), {(42, 5), (43, 5), (44, 5), (40, 3), (46, 1), (45, 1)})
    b.chunks([(42, 3), (47, 4), (39, 6), (44, 6)], "ChunkSlate")
    for cx, cz, rx, rz in ((5, 38, 2.6, 2.0), (51, 31, 1.6, 3.0), (13, 3, 2.2, 1.3), (52, 10, 1.5, 2.2)):
        b.rock(ellipse(cx, cz, rx, rz), "Slate", roof=None)
    b.sandbags([(6, 22), (7, 22), (6, 26), (7, 26)])      # an old checkpoint on the road
    b.trees([(1, 3), (8, 4), (1, 31), (4, 44), (12, 46), (24, 45), (37, 45), (50, 44), (52, 20), (51, 2),
             (32, 3), (17, 5), (2, 19), (53, 38)])
    b.chunks([(4, 28), (8, 33), (30, 5), (19, 2), (36, 4), (51, 16), (30, 44), (44, 44)], "ChunkSlate")

    # ---- wiring: one exposed trunk from the power station ------------------
    b.conduit((38, 13), (46, 13))                         # the generator bus
    b.conduit((38, 13), (36, 13), (36, 19), (16, 19))     # out of the door, west across the yard
    b.conduit((16, 19), (16, 34))                         # past the gate, into the control building
    b.conduit((36, 19), (36, 26))                         # to the loading doors
    b.conduit((36, 27), (36, 39), hidden=True)            # up the warehouse's middle aisle to its lamps
    b.conduit((16, 20), (9, 20), (9, 21))                 # under the wall to the lamps outside the gate

    b.zones(
        defender_cells=[(16, 23), (16, 25), (15, 21), (15, 27), (23, 13), (25, 13), (30, 21), (32, 24),
                        (31, 26), (40, 26), (17, 31), (35, 14)],
        attacker_edges=["west", "south"],
        colony_center=(29, 24))
    return b


def tank(b, cx, cz, side):
    """A round steel tank five cells across under its own roof, its hatch on the north (side 1) or south (side -1)."""
    disc = {(x, z) for x in range(cx - 2, cx + 3) for z in range(cz - 2, cz + 3) if (x - cx) ** 2 + (z - cz) ** 2 <= 6.25}
    shell = sorted(c for c in disc if any((c[0] + dx, c[1] + dz) not in disc for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1))))
    b.wall(shell, STEEL)
    b.ground(sorted(disc - set(shell)), METAL)
    b.roof(sorted(disc))
    b.door(cx, cz + 2 * side, STEEL)
    b.items("Chemfuel", [(cx - 1, cz - side), (cx, cz - side), (cx + 1, cz - side)])


def heap(b, cx, cz, seed):
    """A scrap heap: rubble, plate and parts round a centre, thinned by the seed."""
    for dx in (-1, 0, 1):
        for dz in (-1, 0, 1):
            roll = chance(seed, cx + dx, cz + dz)
            if roll < 0.35:
                b.chunks([(cx + dx, cz + dz)], "ChunkSlate")
            elif roll < 0.6:
                b.item("Steel", cx + dx, cz + dz)
            elif roll < 0.7:
                b.item("ComponentIndustrial", cx + dx, cz + dz)


def ground(b, wilds):
    # ---- the drainage canal: gravel banks, shallow margins, a deep cut down the middle ----
    b.ground(wilds.band(CANAL, 8.6), "Gravel")
    b.ground(wilds.band(CANAL, 5.6), "WaterShallow")
    b.ground(wilds.band(CANAL, 2.4), "WaterDeep")

    # ---- roads -------------------------------------------------------------
    b.fill((0, 53, 35, 55), "Gravel")                     # the access road, out to the edge
    b.fill((59, 0, 60, 29), "Gravel")                     # the track to the breach
    b.fill((30, 56, 32, 80), "Gravel")                    # the estate road: north off the access road,
    b.fill((22, 81, 97, 83), "Gravel")                    # along the north,
    b.fill((95, 23, 97, 80), "Gravel")                    # and down the east side to the wharf
    b.ground(ellipse(40, 42, 6.0, 5.0), "Gravel")         # the relay station's yard, carried past the depot's edge
    b.ground(wilds.band([(79, 31), (80, 26)], 3.0), "Gravel")                    # its old service road to the wharf
    b.ground(wilds.band([(27, 51), (21, 40), (15, 28)], 1.6), "Gravel")          # the path to the footbridge
    b.ground(wilds.band([(15, 16), (18, 8), (15, 0)], 1.6), "Gravel")            # and on beyond it
    for cx, cz, rx, rz in ((24, 34, 3.5, 2.5), (46, 9, 4, 2.5), (84, 8, 3.5, 2.2), (7, 58, 2.5, 3)):
        b.ground(wilds.blob(cx, cz, rx, rz, rough=0.35), "Gravel")              # tipped hardcore on the waste ground

    # ---- slate spoil heaps ---------------------------------------------------
    for cx, cz, rx, rz in ((8, 38, 4.5, 3.0), (6, 8, 3.2, 2.2), (38, 5, 3.5, 2.5), (90, 6, 3.0, 2.0), (112, 9, 4.0, 3.0)):
        b.rock(wilds.blob(cx, cz, rx, rz, rough=0.3), "Slate", roof=None)
    wilds.fill_pockets()


def checkpoint(b):
    """The checkpoint on the access road: a canopy over the inspection lane between a guard booth and a generator booth."""
    b.fill((15, 52, 27, 56), CONCRETE)                    # the inspection lane
    b.room((18, 57, 24, 61), STEEL, CONCRETE, doors=[(21, 57)], door_stuff=STEEL)
    b.room((18, 47, 24, 51), STEEL, CONCRETE, doors=[(21, 51)], door_stuff=STEEL)
    b.roof(rect_iter((17, 52, 25, 56)))                   # the canopy, held up by the booths
    b.clear([(18, 58)])
    b.barricade([(18, 58)], STEEL)                        # the guard booth's window on the road
    b.put("Bed", 19, 59, stuff=STEEL)
    b.put("ShelfSmall", 20, 60, stuff=STEEL)
    b.put("Table1x2c", 23, 59, stuff=STEEL)
    b.put("DiningChair", 22, 59, stuff=STEEL, rot="east")
    b.item("Gun_AssaultRifle", 21, 60)
    b.item("Apparel_ArmorRecon", 22, 60)
    b.item("Weapon_GrenadeFrag", 23, 58)
    b.generator(19, 48, "ChemfuelPoweredGenerator")
    b.put("Battery", 22, 48)
    b.items("Chemfuel", [(23, 48), (23, 49)])
    b.put("StandingLamp", 17, 52, power_on=True)
    b.put("StandingLamp", 22, 58, power_on=True)
    b.conduit((21, 49), (21, 58), hidden=True)            # across under the lane to the guard booth

    # ---- the turret nest, the boom, the blocks of the chicane, the sandbag screen ----
    b.sandbags([c for c in outline((12, 46, 16, 50)) if c != (16, 48)])
    b.turret(14, 48)
    b.put("StandingLamp", 15, 47, power_on=True)
    b.barricade([(16, 53), (16, 54)], STEEL)
    b.barricade([(12, 54), (12, 55), (9, 52), (9, 53)], G)
    b.sandbags(line(16, 57, 16, 61))


def lorry_park(b):
    """The lorry park off the estate road: a concrete apron of barricaded bays and the dispatch office."""
    b.fill((10, 64, 29, 77), CONCRETE)
    for x in (13, 17, 21, 25):
        b.barricade(line(x, 64, x, 67) + line(x, 74, x, 77), STEEL)
    for x, z in ((14, 64), (26, 64), (18, 75)):
        b.barricade(rect_iter((x, z, x + 1, z + 2)), STEEL)     # containers waiting for the gate
    b.barricade([*rect_iter((22, 64, 23, 65)), *rect_iter((26, 75, 27, 76))], WOOD)
    b.items("Steel", [(11, 65), (11, 66), (19, 64)])
    b.items("WoodLog", [(11, 75), (23, 76)])
    b.items("Chemfuel", [(28, 64), (28, 65)])

    b.room((9, 78, 15, 83), STEEL, PLANK, doors=[(12, 78)])
    b.put("Table1x2c", 14, 80, stuff=WOOD)
    b.put("DiningChair", 13, 80, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 10, 82, stuff=WOOD)
    b.put("StandingLamp", 10, 79, power_on=True)
    b.item("Gun_Revolver", 14, 82)


def barracks(b):
    """The workers' barracks, eight rooms back to back, and the canteen with its kitchen, along the north road."""
    b.room((38, 86, 58, 96), LIME, PLANK)
    b.wall(line(38, 91, 58, 91), LIME)
    for x in (43, 48, 53):
        b.wall(line(x, 86, x, 96), LIME)
    for x in (39, 44, 49, 54):
        b.door(x + 2, 86, WOOD)
        b.door(x + 2, 96, WOOD)
        b.put("Bed", x, 89, stuff=WOOD)
        b.put("Bed", x + 1, 89, stuff=WOOD)
        b.put("Dresser", x + 3, 90, stuff=WOOD, rot="east")
        b.put("Bed", x, 92, stuff=WOOD)
        b.put("Bed", x + 1, 92, stuff=WOOD)
        b.put("Dresser", x + 3, 93, stuff=WOOD, rot="east")
        b.put("StandingLamp", x, 87, power_on=True)
        b.put("StandingLamp", x + 3, 95, power_on=True)
    b.item("Gun_PumpShotgun", 50, 87)
    b.item("MeleeWeapon_Knife", 45, 95, stuff=STEEL)

    b.room((62, 86, 82, 96), LIME, PLANK, doors=[(69, 86), (82, 91)])
    b.wall(line(76, 86, 76, 96), LIME)
    b.door(76, 91, WOOD)
    b.fill((77, 87, 81, 95), STERILE)
    for x, z in ((65, 89), (65, 93), (70, 89), (70, 93)):
        b.put("Table2x2c", x, z, stuff=WOOD)
        b.put("DiningChair", x - 1, z, stuff=WOOD, rot="east")
        b.put("DiningChair", x + 2, z + 1, stuff=WOOD, rot="west")
        b.put("DiningChair", x, z - 1, stuff=WOOD)
        b.put("DiningChair", x + 1, z + 2, stuff=WOOD, rot="south")
    b.put("StandingLamp", 63, 87, power_on=True)
    b.put("StandingLamp", 75, 95, power_on=True)
    b.put("ElectricStove", 79, 95, power_on=True)
    b.put("TableButcher", 79, 87, stuff=WOOD)
    b.put("Shelf", 81, 89, stuff=WOOD, rot="east")
    b.put("ShelfSmall", 77, 95, stuff=WOOD)
    b.item("MeleeWeapon_Knife", 81, 93, stuff=STEEL)
    b.put("StandingLamp", 81, 95, power_on=True)


def substation(b):
    """The substation in the north-west: a fenced yard of transformers and the generator hall that feeds the estate."""
    b.fill((5, 87, 25, 97), "Gravel")
    b.room((14, 89, 25, 97), STEEL, CONCRETE, doors=[(19, 89)], door_stuff=STEEL)
    for x in (15, 18, 21):
        b.generator(x, 94, "ChemfuelPoweredGenerator")
    b.put("Battery", 24, 94)
    b.items("Chemfuel", [(15, 90), (16, 90), (24, 90), (24, 91)])
    b.put("CommsConsole", 22, 91)
    b.put("DiningChair", 22, 90, stuff=STEEL)
    b.put("StandingLamp", 16, 92, power_on=True)
    for x in (6, 8, 10):
        b.put("Battery", x, 88)                          # the transformer yard
        b.put("Battery", x, 91)
    fence(b, outline((4, 86, 26, 98)), gaps=[(22, 86), (23, 86), (19, 86)], stuff=STEEL)
    b.fill((22, 84, 23, 86), "Gravel")
    for x in (21, 24):
        b.put("StandingLamp", x, 85, power_on=True)       # both sides of the gate


def scrapyard(b):
    """The scrapyard off the east road: heaps and wrecks in a fenced yard, the weighbridge office, the scrap shop."""
    b.fill((101, 71, 117, 97), "Gravel")
    fence(b, outline((100, 70, 118, 98)), gaps=[(100, 75), (100, 76), (100, 92)], stuff=STEEL)
    b.fill((98, 75, 99, 76), "Gravel")
    b.room((102, 78, 107, 83), STEEL, PLANK, doors=[(104, 78)])
    b.put("Table1x2c", 106, 80, stuff=STEEL)
    b.put("DiningChair", 105, 80, stuff=STEEL, rot="east")
    b.put("ShelfSmall", 103, 82, stuff=STEEL)
    b.item("Gun_Autopistol", 106, 82)
    b.put("StandingLamp", 103, 79, power_on=True)
    for z in (74, 77):
        b.put("StandingLamp", 99, z, power_on=True)       # both sides of the gate
    b.room((108, 88, 117, 97), STEEL, CONCRETE, doors=[(108, 92)], door_stuff=STEEL)
    b.put("TableMachining", 112, 96, power_on=True)
    b.put("ElectricSmithy", 115, 96, power_on=True)
    b.put("Shelf", 109, 89, stuff=STEEL)
    b.items("Steel", [(111, 89), (112, 89), (113, 89)])
    b.items("ComponentIndustrial", [(116, 89), (116, 90)])
    b.put("StandingLamp", 110, 94, power_on=True)
    for cx, cz in ((104, 88), (104, 73), (110, 73), (115, 77), (113, 84), (104, 95)):
        heap(b, cx, cz, SEED + cx)
    for x, z in ((109, 78), (116, 82)):
        b.barricade(rect_iter((x, z, x + 1, z + 3)), STEEL)     # stripped lorry bodies


def tank_farm(b):
    """The tank farm off the east road: six round tanks and their pump house inside a concrete bund."""
    b.fill((101, 43, 117, 65), "Gravel")
    fence(b, outline((100, 42, 118, 66)), gaps=[(100, 53), (100, 54), (100, 55)], stuff=G)
    b.fill((98, 53, 99, 55), "Gravel")
    for x in (103, 109, 115):
        tank(b, x, 47, 1)
        tank(b, x, 61, -1)
    for z in (52, 56):
        b.put("StandingLamp", 99, z, power_on=True)       # both sides of the way in
    b.room((103, 52, 115, 56), STEEL, CONCRETE, doors=[(103, 54), (115, 54)], door_stuff=STEEL)
    b.items("Chemfuel", [(x, z) for x in (106, 108, 110, 112) for z in (53, 55)])
    b.put("StandingLamp", 109, 54, power_on=True)
    b.put("ShelfSmall", 114, 53, stuff=STEEL)


def wharf(b):
    """The loading wharf on the canal's north bank, the culvert, the footbridge and the sluice weir."""
    b.fill((61, 23, 97, 24), CONCRETE)                    # the quay
    b.fill((61, 25, 82, 29), "Gravel")                    # the loading yard behind it
    b.barricade([(x, 23) for x in range(63, 96, 5)], G)  # bollards
    for x, z in ((63, 26), (66, 26), (69, 27), (73, 26), (76, 27)):
        b.barricade(rect_iter((x, z, x + 1, z + 1)), STEEL if x % 2 else WOOD)
    b.items("Steel", [(80, 26), (81, 26), (80, 27)])
    b.items("WoodLog", [(71, 25), (72, 25)])
    b.room((84, 25, 94, 29), STEEL, CONCRETE, doors=[(84, 27)], door_stuff=STEEL)
    b.door(89, 25, STEEL, "Autodoor")                     # the loading door onto the quay
    for x in (86, 91):
        b.put("Shelf", x, 28, stuff=STEEL)
    b.items("ComponentIndustrial", [(92, 26), (93, 26)])
    b.items("Chemfuel", [(86, 26), (87, 26)])
    b.put("StandingLamp", 93, 28, power_on=True)

    # ---- the culvert: a concrete deck with parapets where the breach track crosses ----
    b.fill((57, 13, 62, 23), CONCRETE)
    b.barricade(line(57, 15, 57, 21) + line(62, 15, 62, 21), STEEL)

    # ---- the footbridge on the west reach, the sluice house and its weir in the east ----
    b.bridge(rect_iter((14, 17, 15, 27)))
    b.room((100, 23, 106, 28), G, CONCRETE, doors=[(103, 28)])
    b.put("ShelfSmall", 101, 24, stuff=STEEL)
    b.put("Table1x2c", 105, 24, stuff=WOOD)
    b.put("DiningChair", 104, 24, stuff=WOOD, rot="east")
    b.items("Steel", [(101, 27), (102, 27)])
    b.put("StandingLamp", 105, 27, power_on=True)
    b.fill((107, 13, 109, 23), CONCRETE)
    b.barricade(line(107, 15, 107, 21) + line(109, 15, 109, 21), STEEL)


def mortars(b):
    """Two mortar pits in the east of the yard, their shells in the warehouse bay behind them, wired off the trunk."""
    for (x, z), way_in, lamp in (((74, 51), (76, 50), (77, 49)), ((80, 54), (79, 53), (83, 53))):
        b.sandbags([c for c in outline((x - 1, z - 2, x + 2, z + 2)) if c != way_in])
        b.mortar(x, z)
        b.put("StandingLamp", *lamp, power_on=True)
    b.items("Shell_HighExplosive", [(73, 58), (74, 58), (75, 58), (79, 58), (80, 58), (81, 58)])
    b.conduit((72, 48), (83, 48), (83, 50))


def feed(b):
    """The substation's trunk: out of the gate, east along the north road, and down the east side to the wharf."""
    b.conduit((15, 93), (24, 93), hidden=True)            # the generator hall's bus
    b.conduit((6, 90), (13, 90), (13, 93), (14, 93))      # the transformer yard
    b.conduit((19, 93), (19, 89), hidden=True)
    b.conduit((19, 88), (19, 84), (98, 84), (98, 92), (107, 92))
    b.conduit((108, 92), (112, 92), hidden=True)          # the scrap shop
    b.conduit((19, 84), (12, 84))
    b.conduit((12, 83), (12, 81), hidden=True)            # the dispatch office
    b.conduit((38, 84), (38, 91), (57, 91), hidden=True)  # the barracks
    b.conduit((76, 84), (76, 95), hidden=True)            # the canteen
    b.conduit((98, 84), (98, 27), (95, 27))
    b.conduit((94, 27), (85, 27), hidden=True)            # the transit shed
    b.conduit((98, 54), (102, 54))
    b.conduit((103, 54), (108, 54), hidden=True)          # the pump house
    b.conduit((98, 29), (103, 29))
    b.conduit((103, 28), (103, 26), hidden=True)          # the sluice house


def country(b, wilds):
    land = Country(b, wilds, open=[(30, 24, 96, 83), (8, 44, 30, 63)])   # the depot and the checkpoint keep their fields of fire
    land.woods((1, 24, 34, 52), 0.08, 0.8)               # scrub on the waste ground
    land.woods((1, 1, 118, 12), 0.07, 0.8)                # scrub south of the canal
    land.woods((1, 62, 8, 98), 0.16, 0.8)                 # the shelter belt by the substation
    land.woods((99, 30, 118, 41), 0.12, 0.8)
    land.woods((1, 1, 118, 98), 0.012, 0.0)               # loose trees everywhere else
    land.stones((1, 1, 34, 52), 0.03, "ChunkSlate")      # rubble on the waste ground
    land.stones((1, 1, 118, 12), 0.03, "ChunkSlate")
    for rect in AROUND:
        land.stones(rect, 0.005, "ChunkSlate")


def build():
    depot = core()
    b = Builder("blackreach_depot", W, H)
    b.zones(
        defender_cells=[(x + OX, z + OZ) for x, z in depot.defender_cells] + [(19, 58), (13, 49)],
        attacker_edges=depot.attacker_edges,
        colony_center=(depot.colony_center[0] + OX, depot.colony_center[1] + OZ))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    b.stamp(depot, OX, OZ)
    mortars(b)
    checkpoint(b)
    lorry_park(b)
    barracks(b)
    substation(b)
    scrapyard(b)
    tank_farm(b)
    wharf(b)
    feed(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreePoplar", "Plant_TreeBirch"), "Mud", [
        ("PackedDirt", 6, [(1, 8), (25, 9), (45, 7), (59, 14)]),
        ("DryLakeBed", 13, [(80, 9), (96, 7), (110, 11)]),
        ("MarshyTerrain", 7, [(2, 44), (12, 37), (24, 38), (35, 30)]),
    ])
    return b
