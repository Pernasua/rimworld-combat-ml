"""Cinderpeak Works: a mine and foundry under a mountain, with a checkpoint, a camp and a pump house, 116 by 100.

The mountain fills the north of the map. The works stand in a cut in its face: three walls
and the rock behind them, a concrete haul road from the open south gate to the adit, the
foundry and the barracks west of the road, the generator hall and the offices east of it.
Behind the generator hall are the armory and, walled off from it, the fuel store. Two mortar
pits stand off the road, one by the adit mouth and one on the shoulder by the machine shop.
Two feeds cross the road in the open. The adit runs into a gallery with a pillared hall, a
powder magazine and a vault; an old drift leaves the gallery's east end and comes out on the
mountainside beyond the east wall. Twenty cells down the road a checkpoint holds the
approach. West of the works is the miners' camp with its potato patches; east of them a
pump house and a sandbagged post on the lake road.
"""
from tools.maps.authored.builder import Builder, line, outline, rect_iter
from tools.maps.authored.wilds import Wilds, noise

G, SLATE, STEEL, WOOD = "BlocksGranite", "BlocksSlate", "Steel", "WoodLog"
FLAG, PLANK, CONCRETE, STERILE, METAL = "FlagstoneGranite", "WoodPlankFloor", "Concrete", "SterileTile", "MetalTile"
W, H = 116, 100
SEED = 2718
FACE = 80


def face(x):
    """The row the mountain starts at: a straight cut behind the works, ragged elsewhere, higher by the east edge."""
    if 34 <= x <= 86:
        return FACE
    return FACE + min(10, max(0, x - 92)) + round(6 * noise(SEED, x, 0, 7)) - 3


def ground(b, wilds):
    # ---- water: the tailings lake and the stream out of it -----------------
    b.ground(wilds.band([(101, 36), (99, 24), (103, 11), (100, 0)], 2.6, wobble=0.5), "WaterShallow")
    b.ground(wilds.blob(101, 42, 8, 5.5, rough=0.3), "WaterShallow")
    b.ground(wilds.blob(101, 42, 5.5, 3.2, rough=0.25), "WaterDeep")

    # ---- roads ---------------------------------------------------------------
    b.fill((59, 0, 61, 47), "Gravel")                     # the haul road
    b.fill((85, 59, 115, 61), "Gravel")                   # the lake road
    b.ground(wilds.band([(35, 56), (30, 50), (24, 40), (20, 34)], 1.8), "Gravel")   # the path to the camp
    b.ground(wilds.blob(24, 76, 9, 4), "Gravel")          # scree under the face
    b.ground(wilds.blob(95, 77, 8, 4), "Gravel")
    b.ground(wilds.blob(50, 40, 7, 5), "Gravel")          # the slag fields by the road
    b.ground(wilds.blob(72, 38, 7, 4.5), "Gravel")

    # ---- the mountain, its west spur and the slag heaps -----------------------
    b.rock([(x, z) for x in range(W) for z in range(H) if z >= face(x)])
    b.rock(wilds.blob(6, 72, 8, 10) + wilds.blob(5, 55, 5, 7, rough=0.35))
    for cx, cz, rx, rz in ((47, 41, 2.6, 1.8), (53, 36, 1.8, 2.2), (70, 40, 2.4, 1.6), (76, 35, 2.0, 2.0),
                           (92, 70, 3.0, 2.2), (28, 62, 2.4, 2.0)):
        b.rock(wilds.blob(cx, cz, rx, rz, rough=0.25), "Slate", roof=None)
    wilds.fill_pockets()


def works(b):
    # ---- three walls; the mountain is the fourth -----------------------------
    gate = line(59, 48, 61, 48)
    b.wall([c for c in line(36, 48, 84, 48) if c not in gate], G)
    b.wall(line(36, 48, 36, 79), G)
    b.wall(line(84, 48, 84, 79), G)
    b.fill((37, 49, 83, 79), "Gravel")                    # the yard
    b.fill((58, 49, 62, 79), CONCRETE)                    # the haul road through it
    b.fill((58, 44, 62, 47), CONCRETE)
    b.door(36, 56, WOOD)                                  # the postern to the camp
    b.door(84, 60, STEEL, "Autodoor")                     # the lake gate

    # ---- barracks and mess (south-west) --------------------------------------
    b.room((38, 50, 55, 59), G, PLANK, doors=[(44, 59), (55, 54)])
    b.wall(line(48, 50, 48, 59), G)
    b.door(48, 55, WOOD)
    for x in (39, 41, 43, 45):
        b.put("Bed", x, 51, stuff=WOOD)
    for x in (39, 41, 46):
        b.put("Bed", x, 57, stuff=WOOD)
    b.put("Dresser", 46, 51, stuff=WOOD)
    b.items("Gun_BoltActionRifle", [(47, 53), (47, 54)])
    b.item("Gun_Autopistol", 47, 57)
    b.item("Apparel_ArmorRecon", 43, 58)
    for x, z in ((50, 51), (53, 56)):
        b.put("Table2x2c", x, z, stuff=WOOD)
    b.put("DiningChair", 49, 51, stuff=WOOD, rot="east")
    b.put("DiningChair", 52, 52, stuff=WOOD, rot="west")
    b.put("DiningChair", 52, 56, stuff=WOOD, rot="east")
    b.put("ElectricStove", 51, 58, power_on=True)
    b.put("ShelfSmall", 49, 58, stuff=WOOD)
    b.put("StandingLamp", 42, 58, power_on=True)
    b.put("StandingLamp", 54, 58, power_on=True)

    # ---- foundry and machine shop (north-west) -------------------------------
    b.room((38, 62, 55, 77), STEEL, CONCRETE, doors=[(55, 69), (43, 62)], door_stuff=STEEL)
    b.wall(line(47, 62, 47, 77), STEEL)
    b.door(47, 69, STEEL)
    b.put("ElectricSmithy", 41, 76, power_on=True)
    b.put("ElectricSmithy", 45, 76, power_on=True)
    b.put("TableStonecutter", 39, 73, stuff=STEEL, rot="east")
    b.put("TableStonecutter", 39, 65, stuff=STEEL, rot="east")
    b.items("Steel", [(41, 63), (42, 63), (44, 63)])
    b.chunks([(45, 72), (46, 73), (45, 65)], "ChunkSlate")
    b.put("StandingLamp", 43, 76, power_on=True)
    b.put("TableMachining", 54, 73, rot="west", power_on=True)
    b.put("TableMachining", 54, 65, rot="west", power_on=True)
    b.put("Shelf", 48, 76, stuff=STEEL)
    b.put("Shelf", 51, 76, stuff=STEEL)
    b.items("ComponentIndustrial", [(48, 63), (49, 63), (50, 63)])
    b.items("Steel", [(52, 63), (53, 63)])
    b.put("StandingLamp", 48, 74, power_on=True)
    b.put("StandingLamp", 46, 63, power_on=True)
    b.put("StandingLamp", 48, 64, power_on=True)
    b.items("Shell_HighExplosive", [(54, 63), (54, 67), (54, 68)])   # made at the bench, for the pit outside this wall

    # ---- infirmary and office (south-east) ------------------------------------
    b.room((65, 50, 82, 59), G, STERILE, doors=[(65, 54), (78, 59)])
    b.wall(line(74, 50, 74, 59), G)
    b.door(74, 55, WOOD)
    b.fill((75, 51, 81, 58), PLANK)
    for x in (67, 69, 72):
        b.put("HospitalBed", x, 51, stuff=STEEL)
    b.put("VitalsMonitor", 68, 51, power_on=True)
    b.items("MedicineIndustrial", [(66, 58), (67, 58), (68, 58)])
    b.item("MedicineHerbal", 73, 58)
    b.put("CommsConsole", 79, 51)
    b.put("SimpleResearchBench", 80, 57, stuff=WOOD)
    b.put("Table1x2c", 75, 57, stuff=WOOD)
    b.put("DiningChair", 76, 57, stuff=WOOD, rot="west")
    b.item("Gun_Revolver", 75, 51)
    b.item("Apparel_ArmorRecon", 76, 51)
    b.put("StandingLamp", 70, 51, power_on=True)
    b.put("StandingLamp", 77, 51, power_on=True)

    # ---- generator hall, armory and fuel store (north-east) -------------------
    b.room((65, 62, 82, 77), STEEL, CONCRETE, doors=[(65, 69)], door_stuff=STEEL)
    b.wall(line(75, 62, 75, 77), STEEL)
    b.door(75, 70, STEEL)                                 # the armory, off the generator hall
    b.wall(line(76, 67, 81, 67), STEEL)                   # and the fuel store south of it, walled off
    b.door(75, 65, STEEL)                                 # behind a door of its own
    for x, z in ((66, 73), (69, 73), (66, 65), (69, 65)):
        b.generator(x, z, "ChemfuelPoweredGenerator")
    for x, z in ((72, 73), (73, 73), (72, 65), (73, 65)):
        b.put("Battery", x, z)
    b.put("Shelf", 76, 76, stuff=STEEL)
    b.put("Shelf", 79, 76, stuff=STEEL)
    b.items("Chemfuel", [(76, 63), (77, 63), (78, 63), (80, 63), (81, 63), (81, 65), (81, 66), (76, 66)])
    b.items("Shell_HighExplosive", [(79, 74), (80, 74), (81, 74)])
    b.put("StandingLamp", 70, 63, power_on=True)
    b.put("StandingLamp", 70, 76, power_on=True)
    b.items("Shell_HighExplosive", [(66, 76), (67, 76), (68, 76)])   # for the pit by the adit, through the wall
    b.put("StandingLamp", 76, 64, power_on=True)          # the fuel store
    # The armory: weapons by its racks on the north wall, outfit stands along the east wall and in the corner.
    b.put("StandingLamp", 76, 73, power_on=True)
    b.items("Gun_AssaultRifle", [(76, 75), (77, 75)])
    b.item("Gun_HeavySMG", 78, 75)
    b.item("Gun_PumpShotgun", 79, 75)
    b.item("Gun_BoltActionRifle", 80, 75)
    b.item("Gun_LMG", 78, 76)
    b.item("MeleeWeapon_LongSword", 81, 75, stuff=STEEL)
    b.item("MeleeWeapon_Gladius", 78, 74, stuff=STEEL)
    b.items("Weapon_GrenadeFrag", [(76, 74), (77, 74)])
    b.items("Apparel_SimpleHelmet", [(80, 68), (81, 68), (81, 69)], stuff=STEEL)
    b.items("Apparel_ArmorRecon", [(81, 71), (81, 72), (81, 73)])
    b.item("Apparel_SmokepopBelt", 81, 76)

    # ---- the gate, the yard and the adit mouth ---------------------------------
    b.sandbags([(58, 52), (59, 52), (61, 52), (62, 52)])
    b.turret(57, 51)
    b.turret(63, 51)
    b.turret(57, 77)
    b.barricade([(57, 64), (57, 65), (63, 66), (63, 67), (59, 71), (60, 71), (63, 57), (57, 58), (79, 60)], STEEL)
    b.chunks([(57, 73), (57, 74), (57, 75), (63, 73), (64, 74), (63, 75), (64, 76)], "ChunkSlate")
    b.chunks([(37, 70), (37, 74), (83, 66), (83, 72)])

    # ---- two mortar pits off the haul road: by the adit mouth, and on the shoulder by the machine shop ----
    b.mortar(64, 78)
    b.sandbags([(63, 78), (63, 79), (66, 78), (66, 79)])
    b.items("Shell_HighExplosive", [(68, 79), (69, 79)])  # ready rounds at the pit; the rest are through the wall
    b.mortar(56, 66)
    b.sandbags([(56, 68), (57, 68), (58, 68), (58, 67), (58, 66)])

    # ---- lamps at the pits, both sides of the gate, the postern and the lake gate, and the crossroads ----
    for cell in ((67, 78), (56, 63), (56, 50), (63, 47), (38, 60), (35, 57), (80, 60), (85, 62), (64, 59)):
        b.put("StandingLamp", *cell, power_on=True)

    # ---- power -------------------------------------------------------------------
    b.conduit((66, 72), (73, 72), hidden=True)            # the generator hall's two buses and their link
    b.conduit((66, 67), (73, 67), hidden=True)
    b.conduit((71, 63), (71, 72), hidden=True)
    b.conduit((71, 69), (65, 69), hidden=True)            # west, out of the hall door
    b.conduit((64, 69), (56, 69))                         # across the haul road, in the open
    b.conduit((55, 69), (40, 69), hidden=True)            # through the machine shop into the foundry
    b.conduit((43, 69), (43, 74), hidden=True)
    b.conduit((56, 70), (56, 78), (59, 78), (59, 79))     # up the yard to the adit mouth
    b.conduit((71, 62), (71, 59), hidden=True)            # south, under the alley and into the infirmary
    b.conduit((71, 58), (71, 54), (66, 54), hidden=True)
    b.conduit((71, 55), (80, 55), hidden=True)            # the office
    b.conduit((71, 61), (83, 61))                         # along the alley to the lake gate
    b.conduit((65, 54), (55, 54))                         # across the haul road again, behind the gate
    b.conduit((54, 54), (50, 54), hidden=True)            # the mess
    b.conduit((49, 54), (48, 54), (48, 59), (38, 59), hidden=True)   # through the barracks walls to the postern
    b.conduit((64, 53), (64, 49))                         # down the gate shoulder, in the open
    b.conduit((64, 49), (64, 48), hidden=True)            # into the wall for the lamp outside the gate


def mine(b):
    def dig(rect, floor="Gravel"):
        b.carve(rect_iter(rect), floor)

    dig((59, 80, 61, 85))                                 # the adit
    dig((40, 86, 80, 88))                                 # the gallery
    dig((34, 85, 38, 89), CONCRETE)                       # the vault
    b.door(39, 87, STEEL)
    dig((47, 90, 57, 96))                                 # the pillared hall
    dig((51, 89, 53, 89))
    b.rock([(x, z) for x in (49, 52, 55) for z in (92, 94)])
    dig((65, 90, 69, 93), CONCRETE)                       # the powder magazine
    b.door(67, 89, WOOD)
    dig((72, 90, 77, 94))                                 # the miners' rest
    dig((74, 89, 75, 89))
    dig((81, 87, 89, 87))                                 # the old drift, out to the mountainside
    dig((89, 76, 89, 86))
    for cell in ((44, 89), (45, 89), (62, 89), (70, 85), (71, 85), (56, 85)):     # slate showing in the granite
        b.remove(cell)
        b.rock([cell], "Slate")

    b.conduit((59, 80), (59, 86))                         # the feed up the adit
    b.turret(60, 88)
    b.put("StandingLamp", 58, 88, power_on=True)
    b.put("StandingLamp", 62, 88, power_on=True)
    b.barricade([(45, 87), (46, 87), (70, 86), (71, 86), (52, 91), (53, 91)], STEEL)      # ore carts
    b.barricade([(64, 88), (78, 86), (50, 95), (54, 95)], WOOD)                           # timber props
    b.chunks([(42, 86), (48, 88), (66, 86), (76, 88), (48, 93), (56, 93), (85, 87), (89, 82)], "ChunkSlate")
    b.items("Steel", [(34, 89), (35, 89), (36, 89), (34, 88)])
    b.items("ComponentIndustrial", [(38, 85), (37, 85)])
    b.items("MedicineIndustrial", [(34, 85), (35, 85)])
    b.item("Gun_SniperRifle", 36, 85)
    b.item("Apparel_ShieldBelt", 34, 87)
    b.items("Shell_HighExplosive", [(65, 93), (66, 93), (68, 93), (69, 93)])
    b.items("Chemfuel", [(65, 91), (69, 91)])
    b.item("Weapon_GrenadeFrag", 69, 90)
    for x in (72, 74, 76):
        b.put("Bed", x, 93, stuff=WOOD)
    b.put("Table1x2c", 77, 90, stuff=WOOD)
    b.put("DiningChair", 76, 90, stuff=WOOD, rot="east")
    # The feed runs on along the gallery wall to lamps in the hall, the vault, the magazine and the miners' rest.
    b.conduit((58, 86), (43, 86))
    b.conduit((60, 86), (65, 86), (65, 88), (71, 88))
    for cell in ((47, 90), (38, 89), (65, 90), (72, 90)):
        b.put("StandingLamp", *cell, power_on=True)


def checkpoint(b):
    """The picket on the haul road: a guard hut east of it, a gun pit west of it, a bar across it."""
    b.room((64, 22, 70, 27), G, CONCRETE, doors=[(64, 25)], door_stuff=STEEL)
    b.put("Bed", 68, 25, stuff=WOOD)
    b.put("Bed", 69, 25, stuff=WOOD)
    b.put("Table1x2c", 66, 23, stuff=WOOD, rot="east")
    b.put("DiningChair", 68, 23, stuff=WOOD, rot="west")
    b.item("Gun_BoltActionRifle", 65, 26)
    b.item("Gun_PumpShotgun", 66, 26)
    b.item("MedicineHerbal", 69, 23)
    b.barricade([(59, 24), (60, 24), (60, 28), (61, 28)], STEEL)
    b.sandbags([c for c in outline((50, 22, 56, 27)) if c not in ((56, 24), (56, 25))])
    b.turret(53, 25)
    b.generator(51, 23)
    b.sandbags([(64, 20), (65, 20), (66, 20), (68, 20), (69, 20), (70, 20)])
    b.put("StandingLamp", 51, 26, power_on=True)
    b.put("StandingLamp", 65, 23, power_on=True)
    b.conduit((53, 24), (54, 24), (54, 25), (63, 25))     # the pit's generator lights the hut: over the road in the open


def camp(b):
    """The miners' camp: five cabins and a cookhouse round a green, two potato patches."""
    for (x, z), door in (((9, 36), (13, 38)), ((15, 40), (17, 40)), ((22, 40), (24, 40)), ((27, 33), (27, 34)),
                         ((9, 28), (13, 30))):
        b.room((x, z, x + 4, z + 4), WOOD, PLANK, doors=[door])
        b.put("Bed", x + 1, z + 2, stuff=WOOD)
    b.put("Dresser", 10, 37, stuff=WOOD)
    b.put("Dresser", 29, 36, stuff=WOOD)
    b.item("Gun_PumpShotgun", 18, 43)
    b.item("MeleeWeapon_Knife", 12, 29, stuff=STEEL)
    b.room((16, 22, 24, 28), WOOD, PLANK, doors=[(20, 28)])
    b.put("Table2x2c", 18, 24, stuff=WOOD)
    b.put("DiningChair", 17, 24, stuff=WOOD, rot="east")
    b.put("DiningChair", 20, 25, stuff=WOOD, rot="west")
    b.put("TableButcher", 22, 23, stuff=WOOD)
    b.put("ShelfSmall", 17, 27, stuff=WOOD)
    b.put("StandingLamp", 17, 23, power_on=True)
    b.generator(18, 20)                                   # behind the cookhouse
    b.chunks([(19, 35), (21, 34), (22, 32), (21, 30), (19, 30), (17, 32), (18, 34)])     # the fire ring
    b.items("WoodLog", [(14, 34), (14, 33)])
    for rect in ((28, 22, 35, 27), (4, 18, 11, 23)):
        b.fill(rect, "SoilRich")
        b.crops([(x, z) for x, z in rect_iter(rect) if (z - rect[1]) % 2 == 0])
    b.barricade([c for c in line(27, 20, 36, 20) if c[0] not in (31, 32)], WOOD)


def lake_post(b):
    """The pump house on the lake road and the sandbags across from it."""
    b.room((92, 52, 98, 57), STEEL, METAL, doors=[(95, 57)], door_stuff=STEEL)
    b.generator(93, 53, "ChemfuelPoweredGenerator")
    b.put("Battery", 97, 53)
    b.items("Chemfuel", [(96, 55), (97, 55)])
    b.item("Steel", 93, 56)
    b.sandbags([c for c in outline((93, 63, 99, 66)) if c not in ((96, 63),)])
    b.barricade([(100, 59), (100, 60), (104, 60), (104, 61)], STEEL)
    b.item("Gun_BoltActionRifle", 95, 64)
    b.put("StandingLamp", 97, 56, power_on=True)
    b.put("StandingLamp", 94, 65, power_on=True)
    b.conduit((95, 54), (95, 57), hidden=True)            # under the floor and the door
    b.conduit((95, 58), (95, 62))                         # over the lake road to the post


def country(b, wilds):
    def region(x0, z0, x1, z1, margin=2):
        cells = wilds.bare(rect_iter((x0, z0, x1, z1)), margin)
        return [(x, z) for x, z in cells if 0 < x < W - 1 and 0 < z < H - 1]

    cleared = set(rect_iter((30, 42, 90, 79)))            # the works keep their field of fire clear
    arrivals = set(rect_iter((50, 0, 70, 5))) | set(rect_iter((110, 52, 115, 72)))

    def wooded(cells, share, clump):
        b.trees(wilds.scatter([c for c in cells if c not in cleared and c not in arrivals], share, clump))

    wooded(region(1, 1, 44, 17), 0.2, 0.9)                # the woods below the camp
    wooded(region(78, 1, 114, 30), 0.14, 0.8)
    wooded(region(1, 18, 34, 60), 0.05, 0.6)
    wooded(region(1, 1, 114, 78), 0.01, 0.0)
    stones = [c for c in region(1, 1, 114, 84, margin=1) if c not in arrivals]
    b.chunks(wilds.scatter(stones, 0.008), "ChunkSlate")
    b.chunks(wilds.scatter(region(40, 30, 82, 46, margin=1), 0.05), "ChunkSlate")          # slag by the road
    b.chunks(wilds.scatter(region(10, 68, 100, 79, margin=1), 0.03))                       # fallen rock under the face


def build():
    b = Builder("cinderpeak_works", W, H)
    b.zones(
        defender_cells=[(58, 53), (62, 53), (60, 60), (60, 70), (58, 77), (62, 77), (50, 67), (70, 70), (77, 54),
                        (43, 54), (60, 87), (52, 93), (66, 24), (54, 26)],
        attacker_edges=["south", "east"],
        colony_center=(60, 62))
    wilds = Wilds(b, SEED)
    ground(b, wilds)
    works(b)
    mine(b)
    checkpoint(b)
    camp(b)
    lake_post(b)
    country(b, wilds)
    wilds.landscape(("Plant_TreeGrayPine", "Plant_TreePine"), "Mud", [
        ("VolcanicRock", 12, [(24, 42), (43, 37), (65, 39), (86, 46)]),
        ("VolcanicRock", 9, [(75, 3), (71, 17), (85, 29), (82, 38)]),
        ("PackedDirt", 4, [(60, 14), (41, 17), (34, 28), (17, 34)]),
    ])
    return b
