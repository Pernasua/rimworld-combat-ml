"""The country between the walk-in edges and the corner forts.

Roads go down after the water and before the rock. A road crossing deep water
gets a real bridge. A road through a ridge cuts a gap. The last stretch from
the road fork to the gates stays clear, as do the deployment strips.
"""
from tools.maps.authored.builder import ellipse, line, outline, rect_iter
from tools.maps.authored.wilds import Wilds

WATER = {"WaterDeep", "WaterShallow"}


class Country:
    def __init__(self, b, seed, soil="Soil"):
        self.b = b
        b.default_terrain = soil
        self.wilds = Wilds(b, seed)
        # Preserve the fort, including all gate wings, and the staging area of a siege.
        x, z = b.colony_center
        self.reserved = set(rect_iter((x - 23, z - 23, b.w - 1, b.h - 1)))
        if len(b.attacker_edges) == 1:
            self.reserved.update(rect_iter((b.w // 2 - 9, 6, b.w // 2 + 9, 19)))
        self.roads = set()

    def swath(self, points, width):
        return set(self.wilds.band(points, width, wobble=width * 0.21, grain=9)) - self.reserved

    def river(self, points, width, bank="Riverbank"):
        self.b.ground(self.swath(points, width + 5), bank)
        # Keep the two layers on the same course even where the value noise changes quickly.
        channel = set(self.wilds.band(points, width, wobble=0.7)) - self.reserved
        self.b.ground(channel, "WaterShallow")
        self.b.ground(self.swath(points, width - 3) & channel, "WaterDeep")

    def pools(self, shapes, bank="Riverbank", center="WaterDeep"):
        for x, z, rx, rz in shapes:
            rim = set(self.wilds.blob(x, z, rx + 3, rz + 3, rough=0.18)) - self.reserved
            pool = rim.intersection(self.wilds.blob(x, z, rx, rz, rough=0.15))
            self.b.ground(rim, bank)
            self.b.ground(pool, "WaterShallow" if center == "WaterDeep" else center)
            if center == "WaterDeep":
                self.b.ground(pool.intersection(self.wilds.blob(x, z, rx - 2, rz - 2)), center)

    def road(self, points, width=3, surface="PackedDirt"):
        trail = set(self.wilds.band(points, width)) - self.reserved
        wet = {c for c in trail if self.b.terrain.get(c) in WATER}
        self.b.bridge(wet)
        self.b.ground(trail - wet, surface)
        self.roads.update(trail)

    def ridge(self, points, width, rock="Granite"):
        scree = self.swath(points, width + 4) - self.roads
        scree = {c for c in scree if self.b.terrain.get(c) not in WATER and c not in self.b.occ}
        self.b.ground(scree, "Gravel")
        self.b.rock(sorted(scree & self.swath(points, width)), rock, roof=None)

    def ruins(self, x, z, stone="BlocksGranite"):
        """A ruined roadside stop with a colonnade, two broken rooms and a paved back yard."""
        for rect in ((x, z, x + 9, z + 7), (x + 9, z + 3, x + 15, z + 12)):
            cells = [c for c in rect_iter(rect) if c not in self.b.occ and c not in self.roads
                     and self.b.terrain.get(c) not in WATER and c not in self.reserved]
            self.b.ground(cells, "FlagstoneSlate")
            border = sorted(set(outline(rect)).intersection(cells))
            self.b.wall(self.wilds.scatter(border, 0.69), stone, faction="neutral", hp_ratio=0.48)
        self.b.wall([(i, z + 11) for i in range(x, x + 9, 3) if (i, z + 11) not in self.b.occ
                     and (i, z + 11) not in self.roads and self.b.terrain.get((i, z + 11)) not in WATER],
                    stone, faction="neutral", hp_ratio=0.6)

    def finish(self, groves, tree="Plant_TreePine", stone="ChunkGranite"):
        def clear(cell):
            x, z = cell
            return (6 < x < self.b.w - 7 and 6 < z < self.b.h - 7 and cell not in self.b.occ
                    and cell not in self.reserved and cell not in self.roads
                    and self.b.terrain.get(cell) not in WATER | {"LavaDeep", "Ice", "FlagstoneSlate"})

        for x, z, rx, rz in groves:
            cells = self.wilds.scatter(self.wilds.blob(x, z, rx, rz), 0.16, 0.9)
            self.b.each(tree, [c for c in cells if clear(c)], faction="neutral")
        scattered = self.wilds.scatter(rect_iter((7, 7, self.b.w - 8, self.b.h - 8)), 0.0035, 0.95)
        self.b.chunks([c for c in scattered if clear(c)], stone)
        self.wilds.fill_pockets()


def river_valley(b, gates):
    """The meandering Redwater, its old riverside mill and a ford below the big bend."""
    c = Country(b, 7101)
    river = [(105, 0), (103, 31), (79, 55), (76, 76), (105, 100), (110, 120), (91, 146),
             (89, 162), (112, 190), (113, 219)]
    c.river(river, 10)
    b.fill((97, 96, 109, 98), "WaterShallow")
    c.pools([(160, 70, 15, 9), (53, 163, 10, 16)])
    c.road([(0, 125), (48, 120), (95, 138), (128, 137), (166, 151), gates[0]], 4)
    c.road([(33, 0), (47, 33), (87, 46), (126, 51), (141, 101), (166, 151)])
    c.road([(0, 197), (61, 190), (122, 198), (164, 176), gates[0]], 2)
    c.ridge([(125, 105), (133, 125), (155, 137)], 5)
    c.ridge([(40, 54), (52, 76), (43, 94)], 8)
    c.ruins(110, 113)
    c.ruins(55, 40)
    c.finish([(24, 151, 21, 43), (53, 101, 13, 28), (127, 72, 20, 17), (148, 198, 20, 9),
              (196, 61, 13, 44), (52, 24, 22, 10)], "Plant_TreeMaple")


def glacier(b, gates):
    """Ice slows the walk across the tarn chain. The quarry road cuts three granite spurs."""
    c = Country(b, 7202, "Gravel")
    c.pools([(37, 165, 24, 16), (73, 141, 20, 12), (106, 110, 24, 17),
             (146, 73, 17, 22), (168, 34, 15, 11), (66, 209, 15, 9)], "Ice")
    c.road([(0, 82), (58, 84), (90, 72), (134, 109), (139, 135), (171, 145), (192, 177), gates[0]], 4)
    c.road([(82, 0), (91, 40), (90, 72)])
    c.road([(22, 224), (38, 194), (83, 179), (116, 158), (171, 145)], 2)
    for path in ([(17, 103), (41, 106), (92, 64)], [(58, 196), (110, 147), (142, 130)],
                 [(112, 205), (128, 180), (166, 169)], [(179, 147), (191, 118), (217, 99)]):
        c.ridge(path, 7, "Slate")
    c.ruins(109, 83, "BlocksSlate")
    c.ruins(157, 139, "BlocksSlate")
    c.finish([(33, 61, 21, 29), (69, 111, 13, 18), (93, 184, 20, 20), (174, 95, 12, 29),
              (153, 21, 32, 12), (218, 146, 11, 30)], stone="ChunkSlate")


def mesa(b, gates):
    """A sunken dry river splits round two mesas. The former channel is faster than the dunes."""
    c = Country(b, 7303, "Sand")
    for x, z in ((23, 80), (61, 41), (90, 103), (125, 19), (139, 89), (38, 151)):
        b.ground(c.swath([(x, z), (x + 16, z + 14), (x + 35, z + 18)], 7), "SoftSand")
    bed = [(0, 32), (52, 58), (94, 56), (109, 89), (102, 125), (135, 152), gates[0]]
    b.ground(c.swath(bed, 15), "DryLakeBed")
    c.pools([(67, 131, 12, 7), (173, 50, 9, 14)], "SoilRich")
    c.road(bed)
    c.road([(79, 0), (74, 54), (54, 98), (51, 135), (105, 165), (135, 152)])
    c.road([(0, 169), (48, 171), (105, 165)], 2)
    for path in ([(30, 110), (58, 91), (86, 87), (77, 103)], [(89, 29), (120, 37), (136, 69)],
                 [(121, 105), (143, 121), (171, 116)], [(70, 169), (92, 146), (114, 139)]):
        c.ridge(path, 9)
    c.ruins(60, 109, "BlocksSandstone")
    c.ruins(146, 41, "BlocksSandstone")
    c.finish([(71, 128, 21, 15), (173, 48, 15, 22)], "Plant_TreePalm")


def orchards(b, gates):
    """An orchard estate divided by irrigation canals. A paved fork leads to separate entries."""
    c = Country(b, 7404, "GrasslandSoil")
    c.river([(0, 153), (61, 159), (98, 154), (126, 133), (170, 133), (249, 148)], 9)
    c.river([(158, 0), (154, 43), (171, 84), (170, 133)], 7)
    for x, z in ((45, 62), (94, 66), (58, 183), (116, 191), (182, 64), (159, 158)):
        for dx in range(0, 32, 8):
            b.fill((x + dx, z, x + dx + 4, z + 26), "SoilRich")
            b.each("Plant_TreeMaple", [(x + dx + 2, j) for j in range(z + 1, z + 26, 4)], faction="neutral")
    c.road([(0, 100), (88, 100), (132, 103), (149, 135), (149, 202), gates[0]], 4, "FlagstoneLimestone")
    c.road([(85, 0), (88, 100), (87, 173), (103, 220), (163, 225), gates[1]], 3)
    c.road([(232, 0), (220, 83), (222, 166), (197, 194), gates[0]], 2)
    c.ridge([(27, 21), (55, 33), (81, 22)], 6)
    c.ruins(105, 113, "BlocksLimestone")
    c.ruins(184, 103, "BlocksLimestone")
    c.finish([(21, 171, 13, 48), (63, 139, 25, 13), (121, 29, 24, 15), (200, 24, 40, 12),
              (182, 127, 24, 14)], "Plant_TreeBirch")


def rail_yard(b, gates):
    """A disused freight terminal with parallel platforms, sidings and long gaps between sheds."""
    c = Country(b, 7455)
    b.ground(c.swath([(0, 61), (81, 92), (126, 80), (188, 95), (219, 72)], 14), "Mud")
    c.pools([(43, 167, 24, 14), (190, 42, 16, 10)])
    c.road([(0, 115), (147, 115), (176, 134), gates[0]], 5, "Concrete")
    c.road([(110, 16), (110, 115), (108, 156), (152, 166), gates[0]], 3)
    for z in (95, 103, 126, 134):
        b.fill((34, z, 162, z + 3), "Gravel")
        for row in (z, z + 3):
            b.ground(line(34, row, 162, row), "MetalTile")
        for x in (45, 79, 123, 141):
            b.barricade(line(x, z + 1, x + 8, z + 1), "Steel")
    for x, z in ((40, 77), (74, 78), (119, 142), (135, 77), (164, 102)):
        c.ruins(x, z, "BlocksSlate")
    c.ridge([(32, 42), (71, 54), (97, 51)], 6, "Slate")
    c.finish([(29, 25, 23, 13), (69, 65, 28, 12), (88, 179, 20, 29), (160, 52, 13, 22),
              (200, 121, 10, 27)], "Plant_TreePoplar", "ChunkSlate")


def delta(b, gates):
    """Three migrating channels and a forked causeway. The northern island has a second way off."""
    c = Country(b, 7505)
    for stream in ([(61, 249), (45, 207), (66, 153), (60, 111), (87, 74), (102, 0)],
                   [(143, 249), (153, 193), (113, 161), (98, 112), (87, 74)],
                   [(249, 72), (207, 92), (147, 78), (122, 52), (99, 44)]):
        c.river(stream, 11, "Sand")
    c.road([(0, 143), (69, 130), (131, 141), (169, 187), gates[0]], 4)
    c.road([(16, 0), (22, 52), (81, 99), (131, 141)], 2)
    c.road([(232, 0), (194, 54), (175, 121), (169, 187), (166, 225), gates[1]], 3)
    c.road([(0, 220), (71, 202), (112, 211), (166, 225)], 2)
    c.ridge([(31, 103), (54, 83), (62, 61)], 6, "Slate")
    c.ridge([(157, 154), (189, 140), (207, 145)], 8, "Slate")
    c.ruins(83, 172)
    c.ruins(161, 167)
    c.finish([(94, 209, 26, 18), (25, 166, 15, 44), (149, 103, 19, 36),
              (136, 41, 20, 18), (210, 118, 26, 13), (196, 30, 24, 17)], "Plant_TreeWillow", "ChunkSlate")


def pit(b, gates):
    """Walkable quarry terraces wrap around a flooded central pit. Broken rims make switchbacks."""
    c = Country(b, 7606, "Gravel")
    for radius in (82, 68, 54, 40):
        outside = set(ellipse(101, 111, radius, radius - 13))
        inside = set(ellipse(101, 111, radius - 4, radius - 17))
        b.ground(outside - inside, "PackedDirt")
        lip = set(ellipse(101, 111, radius + 2, radius - 11)) - outside
        b.rock(sorted((x, z) for x, z in lip if (x + z + radius) % 43 > 10 and abs(x - 105) > 5
                      and abs(z - 127) > 5), roof=None)
    c.pools([(101, 111, 32, 19), (184, 64, 8, 12)])
    c.road([(0, 127), (105, 127), (160, 127), (189, 161), gates[1]], 3)
    c.road([(105, 0), (105, 84), (139, 89), (149, 127), (159, 165), gates[0]], 3)
    c.ruins(40, 28)
    c.ruins(123, 172)
    c.finish([(29, 68, 20, 29), (66, 184, 34, 12), (156, 41, 15, 19),
              (195, 98, 12, 22)], "Plant_TreeGrayPine")


def caldera(b, gates):
    """Basalt islands in the old caldera with a cooled central causeway and two outer skirts."""
    c = Country(b, 7707, "VolcanicRock")
    for x, z, rx, rz in ((46, 84, 24, 16), (104, 143, 43, 26), (170, 64, 25, 37), (61, 194, 16, 23)):
        rim = c.wilds.blob(x, z, rx + 3, rz + 3, rough=0.28)
        b.ground(rim, "VolcanicRock_Smooth")
        b.ground(c.wilds.blob(x, z, rx, rz, rough=0.24), "LavaDeep")
    b.ground(c.swath([(27, 100), (52, 129), (95, 137), (143, 122), (180, 74)], 6), "LavaDeep")
    c.road([(120, 18), (103, 63), (115, 97), (103, 140), (124, 180), gates[0]], 4, "VolcanicRock_Smooth")
    c.road([(25, 0), (17, 76), (26, 141), (50, 167), (124, 180)], 3)
    c.road([(216, 0), (205, 94), (176, 131), (169, 183), gates[0]], 2)
    c.ridge([(75, 42), (82, 85), (66, 113)], 7, "Slate")
    c.ridge([(145, 145), (168, 161), (158, 202)], 6, "Slate")
    c.ruins(116, 74, "BlocksSlate")
    c.ruins(65, 163, "BlocksSlate")
    c.finish([(36, 49, 19, 17), (162, 119, 17, 13), (187, 176, 11, 22)], "Plant_TreeGrayPine", "ChunkSlate")


def salterns(b, gates):
    """Evaporation pans between two tidal creeks. Three raised lanes lead to the store."""
    c = Country(b, 7808, "DryLakeBed")
    c.river([(29, 249), (53, 194), (38, 122), (51, 70), (39, 0)], 12, "Mud")
    c.river([(249, 61), (191, 45), (127, 54), (84, 40), (43, 44)], 10, "Sand")
    for i in range(5):
        for j in range(4):
            x, z = 65 + 26 * i, 78 + 30 * j
            if (i, j) in ((0, 3), (2, 1), (3, 2)):
                c.ruins(x, z, "BlocksLimestone")
                continue
            b.fill((x, z, x + 19, z + 20), "WaterShallow")
            b.fill((x + 2, z + 2, x + 17, z + 18), "WaterDeep" if (i + j) % 3 else "Sand")
            b.barricade(line(x, z - 1, x + 5, z - 1), "WoodLog")
    c.road([(0, 103), (61, 103), (192, 103), (197, 157), gates[0]], 3, "FlagstoneLimestone")
    c.road([(115, 0), (114, 70), (114, 200), gates[1]], 3, "FlagstoneLimestone")
    c.road([(0, 232), (68, 220), (148, 234), gates[2]], 3, "FlagstoneLimestone")
    c.ridge([(73, 17), (109, 29), (147, 24)], 5)
    c.finish([(24, 162, 13, 27), (62, 57, 15, 13), (170, 54, 32, 15),
              (204, 103, 10, 30), (98, 218, 24, 10)], "Plant_TreePalm")
