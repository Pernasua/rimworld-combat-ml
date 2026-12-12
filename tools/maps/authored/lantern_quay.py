"""Lantern Quay. An island trading post with three working slips cut into a stepped quay.

The west road crosses a wide customs bridge. An east footbridge comes out behind the
warehouse, a third bridge leads to the north shore, and a sandbar can be waded from
the south. Inside, the market has open aisles and the workshops have back doors.
"""
from tools.maps.authored.builder import Builder, ellipse, line, outline, rect_iter
from tools.maps.authored.grounds import Country, field, stock_armory
from tools.maps.authored.wilds import Wilds

WOOD, STEEL = "WoodLog", "Steel"
SLATE, LIME = "BlocksSlate", "BlocksLimestone"
FLAG, PLANK = "FlagstoneSlate", "WoodPlankFloor"


def harbor(b, wilds):
    b.ground(wilds.band([(47, 84), (37, 74), (32, 60)], 12, wobble=2), "WaterShallow")
    b.ground(wilds.band([(47, 84), (37, 74), (32, 60)], 6, wobble=1), "WaterDeep")
    b.ground(wilds.band([(73, 23), (86, 14), (103, 11)], 9, wobble=2), "WaterShallow")
    b.ground(wilds.band([(73, 23), (86, 14), (103, 11)], 4, wobble=1), "WaterDeep")
    b.ground(ellipse(53, 42, 33, 34), "WaterShallow")
    b.ground(ellipse(53, 42, 30, 31), "WaterDeep")
    b.ground(wilds.band([(63, 9), (63, 14), (60, 19), (60, 25)], 3.3), "WaterShallow")

    # Granite retaining walls were reclaimed in stages, with wooden aprons around the masonry.
    for x0, z0, x1, z1 in ((32, 34, 73, 54), (37, 26, 69, 57), (41, 23, 64, 61), (44, 21, 61, 64)):
        b.fill((x0 - 1, z0 - 1, x1 + 1, z1 + 1), PLANK)
    for rect in ((33, 35, 72, 53), (38, 27, 68, 56), (42, 24, 63, 60), (45, 22, 60, 63)):
        b.fill(rect, FLAG)
    for rect in ((48, 20, 51, 32), (53, 53, 56, 65), (64, 43, 74, 46)):
        b.fill(rect, "WaterDeep")
    b.bridge(rect_iter((18, 46, 33, 48)))
    b.bridge(rect_iter((72, 34, 87, 35)))
    b.bridge(rect_iter((43, 60, 44, 77)))
    b.bridge(rect_iter((48, 26, 51, 27)))
    b.bridge(rect_iter((53, 58, 56, 58)))
    b.bridge(rect_iter((70, 43, 71, 46)))
    for x, z in ((35, 34), (34, 51), (51, 63), (57, 61), (70, 51), (68, 31), (45, 24), (53, 24)):
        b.barricade([(x, z), (x + 1, z)], WOOD)

    for path in ([(0, 44), (9, 47), (17, 47)], [(88, 35), (97, 38), (103, 38)],
                 [(54, 0), (63, 7), (63, 11)], [(44, 78), (54, 81), (76, 82)]):
        b.ground(wilds.bare(wilds.band(path, 2.5)), "PackedDirt")


def market(b):
    # The market roof rests on limestone piers, with two long open aisles between the counters.
    b.fill((38, 38, 60, 48), "FlagstoneLimestone")
    b.roof(rect_iter((39, 39, 59, 47)))
    for x in (39, 45, 52, 59):
        for z in (39, 47):
            b.wall([(x, z), (x + 1, z)], LIME)
        b.put("StandingLamp", x, 46)
    for x in (40, 47, 55):
        b.barricade(line(x, 44, x + 3, 44), WOOD)
        b.put("Shelf", x, 41, stuff=WOOD)
        b.item("Silver", x + 2, 41)
        b.item("Cloth", x + 3, 41)
    b.wall(line(35, 41, 35, 45), SLATE)
    b.wall(line(35, 48, 37, 48), SLATE)
    b.barricade(line(37, 44, 37, 46), STEEL)
    b.turret(36, 42)
    b.turret(63, 39)

    # An L-shaped group of workshops and a separate store beside the east slip.
    b.room((38, 50, 48, 56), SLATE, "Concrete", doors=[(41, 50), (48, 53)])
    b.put("TableStonecutter", 44, 55, stuff=STEEL)
    b.put("TableButcher", 40, 55, stuff=WOOD)
    b.put("StandingLamp", 46, 51)
    b.items("Steel", [(43, 51), (44, 51), (45, 51)])
    b.room((44, 56, 51, 62), WOOD, PLANK, doors=[(47, 56)])
    b.put("Bed", 49, 59, stuff=WOOD)
    b.put("Bed", 46, 59, stuff=WOOD)
    b.put("StandingLamp", 50, 57)
    b.room((58, 49, 68, 56), SLATE, "MetalTile", doors=[(62, 49), (58, 52)], door_stuff=STEEL)
    stock_armory(b, 60, 51)
    b.put("StandingLamp", 67, 53)

    # The quay sheds are staggered to break up the long walk from the eastern bridge.
    b.room((56, 28, 67, 36), LIME, PLANK, doors=[(56, 32), (61, 36), (67, 34)])
    for x in (58, 61, 64):
        for z in (30, 33):
            b.put("Shelf", x, z, stuff=STEEL)
    b.put("StandingLamp", 62, 32)
    b.items("ComponentIndustrial", [(59, 29), (60, 29)])
    b.items("WoodLog", [(65, 31), (66, 31)])
    b.barricade(line(69, 37, 71, 37), STEEL)
    b.room((38, 28, 46, 36), SLATE, "Concrete", doors=[(42, 36), (46, 31)])
    b.generator(39, 29, "ChemfuelPoweredGenerator")
    b.generator(39, 33, "ChemfuelPoweredGenerator")
    b.put("Battery", 44, 33)
    b.put("StandingLamp", 43, 30)
    for x, z in ((34, 47), (44, 26), (53, 26), (70, 35), (69, 42), (69, 47), (52, 58), (57, 58)):
        b.put("StandingLamp", x, z)
    # Two separate power runs cross the head of the slips. No cable needs to cross a wooden span.
    b.wire((39, 29), (39, 33), (44, 33), (44, 30), (42, 36), hidden=True)
    b.wire((42, 36), (36, 40), (36, 48), (43, 48), (47, 56), (51, 57))
    b.wire((42, 36), (52, 35), (53, 29), (58, 32), (67, 32), (69, 40))
    b.wire((43, 48), (55, 48), (67, 48), (65, 53), (59, 54))


def build():
    b = Builder("lantern_quay", 104, 85)
    b.zones([(35, 47), (40, 45), (43, 42), (45, 40), (46, 48), (50, 45), (53, 42), (54, 40),
             (57, 48), (60, 38), (65, 40), (68, 34), (53, 31), (44, 37), (47, 51), (57, 55)],
            ["west", "east", "south"], (53, 42))
    wilds = Wilds(b, 5403)
    harbor(b, wilds)
    market(b)

    # Scattered wharf ruins, bamboo groves and paddies leave three very different shores.
    for rect in ((8, 51, 15, 59), (6, 36, 13, 42), (89, 27, 98, 33)):
        b.fill(rect, "Concrete")
        b.wall(wilds.scatter(outline(rect), 0.68), SLATE, faction="neutral", hp_ratio=0.45)
    for x in (6, 14, 22):
        field(b, (x, 11, x + 5, 23), "Plant_Rice")
        b.fill((x - 1, 10, x - 1, 24), "WaterShallow")
    b.fill((5, 9, 27, 10), "WaterShallow")
    for x, z, rx, rz in ((11, 71, 6, 7), (81, 72, 7, 5), (94, 62, 4, 10), (87, 53, 6, 4)):
        b.rock(wilds.bare(wilds.blob(x, z, rx, rz)), "Slate", roof=None)
    country = Country(b, wilds)
    country.woods((1, 2, 36, 82), 0.12)
    country.woods((72, 44, 102, 82), 0.21)
    country.woods((73, 1, 102, 43), 0.05)
    country.stones((2, 2, 101, 82), 0.018, "ChunkSlate")
    wilds.fill_pockets("Slate")
    wilds.landscape(("Plant_TreePalm", "Plant_TreeBamboo"), "Riverbank", [
        ("MarshyTerrain", 6, [(3, 29), (19, 27), (28, 19), (37, 6)]),
        ("Sand", 9, [(74, 5), (95, 12), (99, 30)]),
        ("MossyTerrain", 11, [(67, 77), (85, 63), (99, 51)]),
    ])
    return b
