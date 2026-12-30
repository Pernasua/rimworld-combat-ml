#include "rwsim/scenario/arena.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <deque>
#include <stdexcept>
#include <utility>

#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/outfit_stand.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

// The first column of a half's field, past the side zone and a free column.
constexpr int kFieldMinX = kSideZoneDepth + 1;
// A room slot holds a room of at least 5 x 5 and one free row and column.
constexpr int kMinRoomSide = 5;
constexpr int kMaxRoomSide = 10;
constexpr int kRoomSlotMin = kMinRoomSide + 1;

// The defs the generators build with, looked up once by name.
struct ArenaDefs {
  ArenaDefs(const DataPack& pack, const MapSpec& map)
      : wall(pack.get<ThingDef>("Wall")),
        door(pack.get<ThingDef>("Door")),
        sandbags(pack.get<ThingDef>("Sandbags")),
        barricade(pack.get<ThingDef>("Barricade")),
        chunk(pack.get<ThingDef>("ChunkGranite")),
        tree(pack.get<ThingDef>("Plant_TreeOak")),
        turret(pack.get<ThingDef>("Turret_MiniTurret")),
        generator(pack.get<ThingDef>("ChemfuelPoweredGenerator")),
        battery(pack.get<ThingDef>("Battery")),
        conduit(pack.get<ThingDef>("HiddenConduit")),
        granite(pack.get<ThingDef>("BlocksGranite")),
        steel(pack.get<ThingDef>("Steel")),
        wood(pack.get<ThingDef>("WoodLog")),
        cloth(pack.get<ThingDef>("Cloth")),
        roof(pack.get<RoofDef>("RoofConstructed")),
        embrasure_def(map.embrasure.empty() ? nullptr : &pack.get<ThingDef>(map.embrasure)) {}

  PlannedThing make(const ThingDef& def, const ThingDef* stuff, MapOwner owner) const {
    PlannedThing thing;
    thing.def = &def;
    thing.stuff = stuff;
    thing.owner = owner;
    return thing;
  }
  PlannedThing granite_wall() const { return make(wall, &granite, MapOwner::Defender); }
  PlannedThing wood_wall() const { return make(wall, &wood, MapOwner::Defender); }
  PlannedThing steel_door() const { return make(door, &steel, MapOwner::Defender); }
  PlannedThing wood_door() const { return make(door, &wood, MapOwner::Defender); }
  PlannedThing sandbag() const { return make(sandbags, &cloth, MapOwner::Defender); }
  PlannedThing stone_barricade() const { return make(barricade, &granite, MapOwner::Defender); }
  // The spec's embrasure, of granite blocks when made from stuff.
  PlannedThing embrasure() const {
    return make(*embrasure_def, embrasure_def->made_from_stuff() ? &granite : nullptr, MapOwner::Defender);
  }
  PlannedThing granite_chunk() const { return make(chunk, nullptr, MapOwner::Neutral); }
  PlannedThing oak() const { return make(tree, nullptr, MapOwner::Neutral); }
  // A colony's turret stands ready: powered, a full barrel (CompRefuelable)
  // or, for a gun with CompAmmoUser (Combat Extended), a full magazine.
  PlannedThing mini_turret() const {
    PlannedThing thing = make(turret, &steel, MapOwner::Defender);
    thing.power_on = true;
    if (turret.comp_properties<CompProperties_Refuelable>() != nullptr) thing.fuel_ratio = 1.0f;
    if (turret_gun_uses_ammo(turret)) thing.ammo_ratio = 1.0f;
    return thing;
  }
  PlannedThing power_generator() const {
    PlannedThing thing = make(generator, nullptr, MapOwner::Defender);
    thing.power_on = true;
    if (generator.comp_properties<CompProperties_Refuelable>() != nullptr) thing.fuel_ratio = 1.0f;
    thing.value_tag = "high_value";
    return thing;
  }
  PlannedThing power_battery() const {
    PlannedThing thing = make(battery, nullptr, MapOwner::Defender);
    thing.value_tag = "high_value";
    return thing;
  }
  PlannedThing power_conduit() const { return make(conduit, nullptr, MapOwner::Defender); }

  const ThingDef& wall;
  const ThingDef& door;
  const ThingDef& sandbags;
  const ThingDef& barricade;
  const ThingDef& chunk;
  const ThingDef& tree;
  const ThingDef& turret;
  const ThingDef& generator;
  const ThingDef& battery;
  const ThingDef& conduit;
  const ThingDef& granite;
  const ThingDef& steel;
  const ThingDef& wood;
  const ThingDef& cloth;
  const RoofDef& roof;
  // MapSpec::embrasure, null without one.
  const ThingDef* embrasure_def;
};

// A plan under construction with the cells its things occupy.
class PlanBuilder {
 public:
  explicit PlanBuilder(MapPlan& plan)
      : plan_(&plan), occupied_(static_cast<std::size_t>(plan.size.x) * static_cast<std::size_t>(plan.size.z), false) {}

  IntVec2 size() const { return plan_->size; }
  bool free(Cell c) const { return c.in_bounds(size()) && !occupied_[index(c)]; }

  // Places the thing facing north, the way every generator builds.
  void put(PlannedThing thing, Cell c) {
    thing.position = c;
    const CellRect rect = occupied_rect(thing);
    for (const Cell cell : rect.cells()) {
      if (!free(cell)) {
        throw std::logic_error("arena generator defect: " + thing.def->def_name + " at " + to_string(c) +
                               " overlaps or leaves the map at " + to_string(cell));
      }
    }
    for (const Cell cell : rect.cells()) occupied_[index(cell)] = true;
    plan_->things.push_back(std::move(thing));
  }
  void set_terrain(Cell c, const TerrainDef* def) { plan_->terrain.at(index(c)) = def; }
  void set_roof(Cell c, const RoofDef* def) { plan_->roofs.at(index(c)) = def; }
  const TerrainDef* terrain_at(Cell c) const { return plan_->terrain_at(c); }

 private:
  std::size_t index(Cell c) const { return static_cast<std::size_t>(plan_->index_of(c)); }

  MapPlan* plan_;
  std::vector<bool> occupied_;
};

// A view of the plan for one generator pass: the whole map, the west half,
// the east half seen through the mirror (so its x runs from the east edge
// inward), or the west half with every write repeated on its reflection.
enum class CanvasMode : std::uint8_t { Full, West, East, Mirrored };

class Canvas {
 public:
  Canvas(PlanBuilder& builder, CanvasMode mode) : builder_(&builder), mode_(mode) {}

  int width() const { return mode_ == CanvasMode::Full ? builder_->size().x : (builder_->size().x + 1) / 2; }
  int height() const { return builder_->size().z; }
  bool contains(Cell c) const { return c.x >= 0 && c.z >= 0 && c.x < width() && c.z < height(); }

  // Every cell of the piece and every map cell around each of its images is free.
  bool clear(const std::vector<Cell>& piece) const {
    for (const Cell c : piece) {
      if (!contains(c)) return false;
      for (const Cell image : images(c)) {
        for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
          const Cell around = image + offset;
          if (around.in_bounds(builder_->size()) && !builder_->free(around)) return false;
        }
      }
    }
    return true;
  }
  void put(const PlannedThing& proto, Cell c) {
    if (mode_ != CanvasMode::Full && proto.def->size != IntVec2(1, 1)) {
      throw std::logic_error("arena generator defect: a mirrored half places only single-cell things");
    }
    for (const Cell image : images(c)) builder_->put(proto, image);
  }
  void set_terrain(Cell c, const TerrainDef* def) {
    for (const Cell image : images(c)) builder_->set_terrain(image, def);
  }
  void set_roof(Cell c, const RoofDef* def) {
    for (const Cell image : images(c)) builder_->set_roof(image, def);
  }
  const TerrainDef* terrain_at(Cell c) const { return builder_->terrain_at(images(c)[0]); }

 private:
  Cell reflect(Cell c) const { return {builder_->size().x - 1 - c.x, c.z}; }
  std::vector<Cell> images(Cell c) const {
    switch (mode_) {
      case CanvasMode::East: return {reflect(c)};
      case CanvasMode::Mirrored:
        if (reflect(c) != c) return {c, reflect(c)};
        return {c};
      default: return {c};
    }
  }

  PlanBuilder* builder_;
  CanvasMode mode_;
};

// Runs a half pass for the west half and, without mirror, again for the east half.
template <class Fn>
void each_half(PlanBuilder& builder, bool mirror, Fn&& pass) {
  if (mirror) {
    Canvas canvas(builder, CanvasMode::Mirrored);
    pass(canvas);
    return;
  }
  Canvas west(builder, CanvasMode::West);
  pass(west);
  Canvas east(builder, CanvasMode::East);
  pass(east);
}

// Terrain patches: discs of radius 2 to 4 at random centres until the patch
// covers its share of the canvas.
void lay_terrain(Canvas& canvas, const DataPack& pack, const TerrainSpec& terrain, Rand& rand) {
  for (const TerrainPatch& patch : terrain.patches) {
    const TerrainDef* def = &pack.get<TerrainDef>(patch.def);
    const int target = mathf::round_to_int(patch.share * static_cast<float>(canvas.width() * canvas.height()));
    int covered = 0;
    for (int attempt = 0; covered < target && attempt < 400; ++attempt) {
      const Cell center(rand.range(0, canvas.width()), rand.range(0, canvas.height()));
      const int radius = rand.range(2, 5);
      for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
          const Cell c = center + Cell(dx, dz);
          if (dx * dx + dz * dz > radius * radius || !canvas.contains(c) || canvas.terrain_at(c) == def) continue;
          canvas.set_terrain(c, def);
          ++covered;
        }
      }
    }
  }
}

// The field of a half: past the side zone, short of the middle, one cell in
// from the north and south edges.
CellRect half_field(const Canvas& canvas) {
  return CellRect::from_limits(kFieldMinX, 1, canvas.width() - 2, canvas.height() - 2);
}

// Scattered cover: granite chunks, sandbag lines of one to three cells and
// granite wall segments of two or three, each with a free ring, until the
// pieces cover the density's share of the field.
void place_cover(Canvas& canvas, const ArenaDefs& defs, float density, CellRect field, Rand& rand) {
  const int target = mathf::round_to_int(density * static_cast<float>(field.area()));
  int covered = 0;
  for (int attempt = 0; covered < target && attempt < target * 8 + 32; ++attempt) {
    const int kind = rand.range(0, 3);
    const bool horizontal = rand.boolean();
    const int length = kind == 0 ? 1 : (kind == 1 ? rand.range(1, 4) : rand.range(2, 4));
    const Cell anchor(rand.range(field.min_x, field.max_x + 1), rand.range(field.min_z, field.max_z + 1));
    std::vector<Cell> piece;
    for (int i = 0; i < length; ++i) piece.push_back(anchor + (horizontal ? Cell(i, 0) : Cell(0, i)));
    if (!std::ranges::all_of(piece, [&](Cell c) { return field.contains(c); }) || !canvas.clear(piece)) continue;
    const PlannedThing proto =
        kind == 0 ? defs.granite_chunk() : (kind == 1 ? defs.sandbag() : defs.granite_wall());
    for (const Cell c : piece) canvas.put(proto, c);
    covered += length;
  }
}

// The rows of a defended line's firing slits: two and three rows to each side
// of a door, inside the map and not a door row.
bool slit_row(int z, const std::vector<int>& door_rows) {
  if (std::ranges::find(door_rows, z) != door_rows.end()) return false;
  return std::ranges::any_of(door_rows, [z](int door) {
    const int offset = std::abs(z - door);
    return offset == 2 || offset == 3;
  });
}

void generate_walls_and_doors(PlanBuilder& builder, MapPlan& plan, const ArenaDefs& defs, const MapSpec& map,
                              Rand& rand) {
  // The last pass lays out the east half (directly, or through the mirror).
  int east_wall_x = 0;
  std::vector<int> east_door_rows;
  each_half(builder, map.mirror, [&](Canvas& canvas) {
    const int height = canvas.height();
    const int wall_x = rand.range(kFieldMinX + 1, canvas.width() - 3);
    const int segment = height / map.door_count;
    std::vector<int> door_rows;
    for (int k = 0; k < map.door_count; ++k) door_rows.push_back(k * segment + rand.range(1, segment - 1));
    for (int z = 0; z < height; ++z) {
      const bool door = std::ranges::find(door_rows, z) != door_rows.end();
      const PlannedThing proto = door                                     ? defs.steel_door()
                                 : map.defended && slit_row(z, door_rows) ? defs.sandbag()
                                                                          : defs.granite_wall();
      canvas.put(proto, Cell(wall_x, z));
    }
    place_cover(canvas, defs, map.cover_density, half_field(canvas), rand);
    east_wall_x = builder.size().x - 1 - wall_x;
    east_door_rows = door_rows;
  });
  if (!map.defended) return;
  // The east line is the colony's: its defenders stand right behind its
  // slits, which no cover piece touches (each keeps a free ring), and the
  // raid comes from the east edge.
  std::vector<Cell> defender_cells;
  for (int z = 0; z < builder.size().z; ++z) {
    if (slit_row(z, east_door_rows)) defender_cells.push_back(Cell(east_wall_x - 1, z));
  }
  CellRect line = CellRect::single_cell(defender_cells.front());
  for (const Cell c : defender_cells) line = line.encapsulate(c);
  plan.zones.defender_cells = std::move(defender_cells);
  plan.zones.colony_center = line.center_cell();
  plan.zones.attacker_edges = std::vector<Rot4>{Rot4::east()};
}

struct RoomSlots {
  int min_x = 0;
  int min_z = 0;
  int width = 0;
  int height = 0;
  int columns = 1;
};

// The rooms generator's field split into a grid of slots, one room each: one
// or two columns, as many rows as the count needs. The field runs from two
// columns past the side zone to three short of the middle, and two rows in
// from the north and south edges.
RoomSlots room_slots(int size, int count) {
  const int half = (size + 1) / 2;
  const int field_min_x = kFieldMinX + 1;
  const int field_width = half - 3 - field_min_x + 1;
  const int field_height = size - 4;
  RoomSlots slots;
  slots.min_x = field_min_x;
  slots.min_z = 2;
  slots.columns = field_width >= 2 * kRoomSlotMin ? 2 : 1;
  const int rows = (count + slots.columns - 1) / slots.columns;
  slots.width = field_width / slots.columns;
  slots.height = field_height / rows;
  return slots;
}

void generate_rooms(PlanBuilder& builder, const ArenaDefs& defs, const MapSpec& map, Rand& rand) {
  const RoomSlots slots = room_slots(map.size, map.room_count);
  if (slots.width < kRoomSlotMin || slots.height < kRoomSlotMin) {
    throw std::invalid_argument(std::to_string(map.room_count) + " rooms do not fit a half at size " +
                                std::to_string(map.size));
  }
  each_half(builder, map.mirror, [&](Canvas& canvas) {
    for (int k = 0; k < map.room_count; ++k) {
      const int slot_x = slots.min_x + (k % slots.columns) * slots.width;
      const int slot_z = slots.min_z + (k / slots.columns) * slots.height;
      const int w = rand.range(kMinRoomSide, std::min(slots.width - 1, kMaxRoomSide) + 1);
      const int h = rand.range(kMinRoomSide, std::min(slots.height - 1, kMaxRoomSide) + 1);
      const CellRect room(slot_x + rand.range(0, slots.width - w), slot_z + rand.range(0, slots.height - h), w, h);
      // door_count distinct sides (north, east, south, west), each with a door
      // away from the corners.
      std::array<int, 4> sides{0, 1, 2, 3};
      std::vector<Cell> doors;
      for (int d = 0; d < map.door_count; ++d) {
        std::swap(sides[static_cast<std::size_t>(d)], sides[static_cast<std::size_t>(rand.range(d, 4))]);
        switch (sides[static_cast<std::size_t>(d)]) {
          case 0: doors.emplace_back(rand.range(room.min_x + 1, room.max_x), room.max_z); break;
          case 1: doors.emplace_back(room.max_x, rand.range(room.min_z + 1, room.max_z)); break;
          case 2: doors.emplace_back(rand.range(room.min_x + 1, room.max_x), room.min_z); break;
          default: doors.emplace_back(room.min_x, rand.range(room.min_z + 1, room.max_z)); break;
        }
      }
      for (const Cell c : room.edge_cells()) {
        const bool door = std::ranges::find(doors, c) != doors.end();
        canvas.put(door ? defs.steel_door() : defs.granite_wall(), c);
      }
      for (const Cell c : room.contracted_by(1).cells()) canvas.set_roof(c, &defs.roof);
    }
  });
}

void generate_chokepoint(PlanBuilder& builder, const ArenaDefs& defs, const MapSpec& map, Rand& rand) {
  const int size = map.size;
  const int gap = rand.range(size / 4, 3 * size / 4);
  // The middle column of an odd size, or the two middle columns of an even one.
  for (int x = (size - 1) / 2; x <= size / 2; ++x) {
    for (int z = 0; z < size; ++z) {
      if (z < gap - 1 || z > gap + 1) builder.put(defs.granite_wall(), Cell(x, z));
    }
  }
  each_half(builder, map.mirror, [&](Canvas& canvas) {
    const int x = canvas.width() - 5;
    for (const int z : {gap - 3, gap + 3}) {
      canvas.put(defs.sandbag(), Cell(x, z));
      canvas.put(defs.sandbag(), Cell(x + 1, z));
    }
    place_cover(canvas, defs, map.cover_density, CellRect::from_limits(kFieldMinX, 1, canvas.width() - 3, size - 2),
                rand);
  });
}

void generate_trees(PlanBuilder& builder, const ArenaDefs& defs, const MapSpec& map, Rand& rand) {
  each_half(builder, map.mirror, [&](Canvas& canvas) {
    for (int z = 0; z < canvas.height(); ++z) {
      for (int x = kFieldMinX; x <= canvas.width() - 2; ++x) {
        if (rand.chance(map.tree_density)) canvas.put(defs.oak(), Cell(x, z));
      }
    }
  });
}

void generate_killbox(PlanBuilder& builder, MapPlan& plan, const ArenaDefs& defs, const MapSpec& map, Rand& rand) {
  const int size = map.size;
  const int base_width = std::clamp((size * 45 + 50) / 100, 18, 40);
  const int base_height = std::clamp((size * 55 + 50) / 100, 20, 50);
  const int x1 = size - 1 - kSideZoneDepth;
  const int x0 = x1 - base_width + 1;
  const int z0 = (size - base_height) / 2;
  const int z1 = z0 + base_height - 1;
  const int funnel_length = std::clamp(size / 6, 5, 14);
  const int mouth = x0 - funnel_length;
  const int entrance = z0 + base_height / 2 + rand.range(-(base_height / 8), base_height / 8 + 1);
  const int killzone = std::clamp(base_width / 4, 4, 10);
  const int firing_x = x0 + killzone + 1;
  const int back_door = z0 + 2 + rand.range(0, base_height / 4);
  const int weak_x = firing_x + 1 + rand.range(0, 3);
  const CellRect base = CellRect::from_limits(x0, z0, x1, z1);
  const CellRect store = CellRect::from_limits(x1 - 4, z1 - 4, x1 - 1, z1 - 1);
  const Cell store_door(store.min_x, store.min_z + 2);

  // The perimeter, with the funnel's entrance gap, the back door and the
  // wooden flank section.
  for (const Cell c : base.edge_cells()) {
    if (c == Cell(x0, entrance)) continue;
    if (c == Cell(x1, back_door)) {
      builder.put(defs.wood_door(), c);
    } else if (c.z == z1 && c.x >= weak_x && c.x < weak_x + 5) {
      builder.put(defs.wood_wall(), c);
      plan.features.breach_points.push_back(c);
    } else {
      builder.put(defs.granite_wall(), c);
    }
  }
  plan.features.breach_points.emplace_back(x1, back_door);
  // The funnel corridor, one cell wide, walled on both sides.
  for (int x = mouth; x < x0; ++x) {
    builder.put(defs.granite_wall(), Cell(x, entrance - 1));
    builder.put(defs.granite_wall(), Cell(x, entrance + 1));
    plan.features.funnel.emplace_back(x, entrance);
  }
  plan.features.funnel.emplace_back(x0, entrance);
  plan.features.chokes.emplace_back(x0, entrance);
  // The firing line: sandbags facing the entrance, barricades toward the
  // corners, or embrasures there when the spec names one.
  const PlannedThing flank = defs.embrasure_def != nullptr ? defs.embrasure() : defs.stone_barricade();
  for (int z = z0 + 1; z < z1; ++z) {
    const bool middle = std::abs(z - entrance) <= base_height / 4;
    builder.put(middle ? defs.sandbag() : flank, Cell(firing_x, z));
  }
  const int turrets = map.turrets.value_or(default_turret_count(ArenaGenerator::Killbox, size));
  std::vector<Cell> turret_cells;
  for (int i = 0; i < turrets; ++i) {
    turret_cells.emplace_back(firing_x + 2, z0 + 1 + (i + 1) * (base_height - 2) / (turrets + 1));
    builder.put(defs.mini_turret(), turret_cells.back());
  }
  std::vector<Cell> defender_cells;
  for (int z = z0 + 1; z < z1; ++z) {
    for (int x = firing_x + 1; x <= firing_x + 3; ++x) {
      if (std::ranges::find(turret_cells, Cell(x, z)) == turret_cells.end()) defender_cells.emplace_back(x, z);
    }
    plan.features.firing_line.emplace_back(firing_x + 1, z);
  }
  plan.zones.defender_cells = std::move(defender_cells);
  plan.zones.colony_center = base.center_cell();
  // The core: a chemfuel generator, two batteries and a wooden storeroom
  // under a roof.
  builder.put(defs.power_generator(), Cell(x1 - 3, entrance));
  builder.put(defs.power_battery(), Cell(x1 - 5, entrance));
  builder.put(defs.power_battery(), Cell(x1 - 6, entrance));
  for (const Cell c : store.edge_cells()) builder.put(c == store_door ? defs.wood_door() : defs.wood_wall(), c);
  for (const Cell c : CellRect::from_limits(firing_x + 5, z0 + 1, x1 - 1, z1 - 1).cells()) {
    builder.set_roof(c, &defs.roof);
  }
  if (!turret_cells.empty()) {
    // Run a hidden line from the core through the space behind the firing
    // line. The generator and the two batteries transmit through their own cells.
    const int feed_x = firing_x + 3;
    for (int x = feed_x; x < x1 - 3; ++x) {
      const Cell cell(x, entrance);
      if (builder.free(cell)) builder.put(defs.power_conduit(), cell);
    }
    const int first_z = std::min(entrance, turret_cells.front().z);
    const int last_z = std::max(entrance, turret_cells.back().z);
    for (int z = first_z; z <= last_z; ++z) {
      if (z != entrance) builder.put(defs.power_conduit(), Cell(feed_x, z));
    }
  }
}

// A door open and held open, as a colonist leaves a door it walked through
// (Building_Door.holdOpenInt): it stays open and gives free passage.
PlannedThing held_open(PlannedThing door) {
  door.open = true;
  door.hold_open = true;
  return door;
}

// The two squads have already landed inside the base. Each wing has two
// connected rooms, with offset openings to the other wing.
void generate_center_drop(PlanBuilder& builder, const ArenaDefs& defs, int size) {
  const int west_wall = (size - 1) / 2;
  const int east_wall = size / 2;
  const int middle_z = size / 2;
  const CellRect base(west_wall - 8, middle_z - 7, east_wall - west_wall + 17, 15);
  for (const Cell cell : base.cells()) {
    const bool exterior = cell.x == base.min_x || cell.x == base.max_x ||
                          cell.z == base.min_z || cell.z == base.max_z;
    const bool center_wall = cell.x >= west_wall && cell.x <= east_wall;
    if (exterior || center_wall || cell.z == middle_z) {
      const bool door = center_wall ? std::abs(cell.z - middle_z) == 3
                      : exterior ? cell.x == west_wall - 4 || cell.x == east_wall + 4
                                 : cell.x == west_wall - 5 || cell.x == east_wall + 5;
      builder.put(door ? held_open(defs.steel_door()) : defs.granite_wall(), cell);
    }
    if (!exterior) builder.set_roof(cell, &defs.roof);
  }
}

void generate_bunker_breach(PlanBuilder& builder, MapPlan& plan, const ArenaDefs& defs, const MapSpec& map,
                            Rand& rand) {
  const int size = map.size;
  const int width = std::clamp(size / 2, 20, 40);
  const int height = std::clamp((size * 45 + 50) / 100, 18, 36);
  const int x0 = (size - width) / 2;
  const int z0 = (size - height) / 2;
  const CellRect compound(x0, z0, width, height);
  const int columns = width >= 30 ? 3 : 2;
  std::vector<int> xs{compound.min_x};
  for (int k = 1; k < columns; ++k) xs.push_back(compound.min_x + k * (width - 1) / columns);
  xs.push_back(compound.max_x);
  const std::vector<int> zs{compound.min_z, compound.min_z + (height - 1) / 2, compound.max_z};
  const auto room = [&](int i, int j) {
    return CellRect::from_limits(xs[i] + 1, zs[j] + 1, xs[i + 1] - 1, zs[j + 1] - 1);
  };

  // Doors at the room corners: between rooms side by side on the first or
  // last row of the room, between rooms one above the other on its first or
  // last column; the exterior doors at the west room's south corner and the
  // east room's north corner.
  std::vector<Cell> interior_doors;
  for (int j = 0; j < 2; ++j) {
    for (int i = 0; i + 1 < columns; ++i) {
      const CellRect r = room(i, j);
      interior_doors.emplace_back(xs[static_cast<std::size_t>(i + 1)], rand.boolean() ? r.min_z : r.max_z);
    }
  }
  for (int i = 0; i < columns; ++i) {
    const CellRect r = room(i, 0);
    interior_doors.emplace_back(rand.boolean() ? r.min_x : r.max_x, zs[1]);
  }
  const std::vector<Cell> exterior_doors{Cell(compound.min_x, room(0, 0).min_z),
                                         Cell(compound.max_x, room(columns - 1, 1).max_z)};
  // With an embrasure: two in the middle of each exterior wall of each room,
  // each with the room cell inside it, where a defender stands.
  std::vector<Cell> embrasures;
  std::vector<Cell> behind_embrasures;
  const auto add_embrasures = [&](Cell first, Cell step, Cell inward) {
    for (const Cell c : {first, first + step}) {
      if (std::ranges::find(exterior_doors, c) != exterior_doors.end()) continue;
      embrasures.push_back(c);
      behind_embrasures.push_back(c + inward);
    }
  };
  if (defs.embrasure_def != nullptr) {
    for (int j = 0; j < 2; ++j) {
      for (int i = 0; i < columns; ++i) {
        const CellRect r = room(i, j);
        const int mid_x = r.min_x + (r.width() - 1) / 2;
        const int mid_z = r.min_z + (r.height() - 1) / 2;
        if (i == 0) add_embrasures(Cell(compound.min_x, mid_z), Cell(0, 1), Cell(1, 0));
        if (i == columns - 1) add_embrasures(Cell(compound.max_x, mid_z), Cell(0, 1), Cell(-1, 0));
        if (j == 0) add_embrasures(Cell(mid_x, compound.min_z), Cell(1, 0), Cell(0, 1));
        if (j == 1) add_embrasures(Cell(mid_x, compound.max_z), Cell(1, 0), Cell(0, -1));
      }
    }
  }
  // The walls: the perimeter, then the inner walls.
  std::vector<Cell> walls = compound.edge_cells();
  for (std::size_t k = 1; k + 1 < xs.size(); ++k) {
    for (int z = compound.min_z + 1; z < compound.max_z; ++z) walls.emplace_back(xs[k], z);
  }
  for (int x = compound.min_x + 1; x < compound.max_x; ++x) {
    if (std::ranges::find(xs, x) == xs.end()) walls.emplace_back(x, zs[1]);
  }
  for (const Cell c : walls) {
    if (std::ranges::find(exterior_doors, c) != exterior_doors.end()) {
      builder.put(held_open(defs.steel_door()), c);
    } else if (std::ranges::find(interior_doors, c) != interior_doors.end()) {
      builder.put(held_open(defs.wood_door()), c);
    } else if (std::ranges::find(embrasures, c) != embrasures.end()) {
      builder.put(defs.embrasure(), c);
    } else {
      builder.put(defs.granite_wall(), c);
    }
  }
  // Inside each room: a two-cell sandbag line off its centre, a roof, and
  // the room's cells for the defenders (with embrasures, the cells inside
  // them).
  std::vector<Cell> defender_cells;
  for (int j = 0; j < 2; ++j) {
    for (int i = 0; i < columns; ++i) {
      const CellRect r = room(i, j);
      const Cell center = r.center_cell() + Cell(rand.range(-1, 1), rand.range(-1, 2));
      builder.put(defs.sandbag(), center);
      builder.put(defs.sandbag(), center + Cell(1, 0));
      for (const Cell c : r.cells()) {
        builder.set_roof(c, &defs.roof);
        if (embrasures.empty() && builder.free(c)) defender_cells.push_back(c);
      }
    }
  }
  for (const Cell c : behind_embrasures) {
    if (builder.free(c)) defender_cells.push_back(c);
  }
  std::ranges::sort(defender_cells, [](Cell a, Cell b) { return a < b; });
  plan.zones.defender_cells = std::move(defender_cells);
  plan.zones.colony_center = compound.center_cell();
  // Outside: the generator and batteries north of the compound, turrets off
  // its corners (two unless the spec asks otherwise).
  const int power_x = compound.min_x + width / 2;
  builder.put(defs.power_generator(), Cell(power_x, compound.max_z + 3));
  builder.put(defs.power_battery(), Cell(power_x - 2, compound.max_z + 3));
  builder.put(defs.power_battery(), Cell(power_x + 3, compound.max_z + 3));
  const std::array<Cell, 4> turret_cells{
      Cell(compound.min_x - 2, compound.max_z + 2), Cell(compound.max_x + 2, compound.min_z - 2),
      Cell(compound.max_x + 2, compound.max_z + 2), Cell(compound.min_x - 2, compound.min_z - 2)};
  const int turrets = map.turrets.value_or(default_turret_count(ArenaGenerator::BunkerBreach, size));
  for (int i = 0; i < turrets; ++i) builder.put(defs.mini_turret(), turret_cells[static_cast<std::size_t>(i)]);
  if (turrets > 0) {
    // Connect the northern supply to the turret emplacements along the
    // outside of the bunker. A leg serves each occupied southern corner.
    const int west_feed = compound.min_x - 3;
    const int east_feed = compound.max_x + 3;
    const int trunk_z = compound.max_z + 3;
    const int last_x = turrets > 1 ? east_feed : power_x + 3;
    for (int x = west_feed; x <= last_x; ++x) {
      const Cell cell(x, trunk_z);
      if (builder.free(cell)) builder.put(defs.power_conduit(), cell);
    }
    for (int z = compound.min_z + 2; z < trunk_z; ++z) {
      if (turrets > 1) builder.put(defs.power_conduit(), Cell(east_feed, z));
      if (turrets > 3) builder.put(defs.power_conduit(), Cell(west_feed, z));
    }
  }
  plan.features.chokes = interior_doors;
  plan.features.chokes.insert(plan.features.chokes.end(), exterior_doors.begin(), exterior_doors.end());
  plan.features.breach_points = exterior_doors;
}

// A Combat Extended turret's magazine as a save holds it: CompAmmoUser's
// selected round loaded (ResetAmmoCount), RoundToInt(ratio * MagSize) rounds.
void load_turret_magazine(World& world, Building& turret, float ratio) {
  Thing& gun = *combat::ce::turret_ammo_gun(turret);
  combat::ce::reset_ammo_count(world, gun);
  combat::ce::set_cur_mag_count(world, gun,
                                mathf::round_to_int(static_cast<float>(combat::ce::mag_size(world, gun)) * ratio));
}

// The cells the attacker edges reach through PassDoors: a cardinal flood
// from every standable cell on those edges. A diagonal step the path finder
// allows has both side cells passable, so cardinal steps reach the same cells.
std::vector<bool> reached_from_edges(const Map& map, const std::vector<Rot4>& edges) {
  const IntVec2 size = map.size();
  const CellIndices& indices = map.cell_indices();
  const TraverseParms parms = TraverseParms::for_mode(TraverseMode::PassDoors);
  std::vector<bool> reached(static_cast<std::size_t>(indices.num_grid_cells()), false);
  std::deque<Cell> open;
  for (const Cell c : CellRect::whole_map(size).cells()) {
    const bool on_edge = std::ranges::any_of(edges, [&](Rot4 edge) { return on_map_edge(c, size, edge); });
    if (on_edge && gen_grid::standable(c, map)) {
      reached[static_cast<std::size_t>(indices.cell_to_index(c))] = true;
      open.push_back(c);
    }
  }
  while (!open.empty()) {
    const Cell c = open.front();
    open.pop_front();
    for (const Cell offset : gen_adj::kCardinalDirections) {
      const Cell next = c + offset;
      if (!next.in_bounds(size)) continue;
      const std::size_t index = static_cast<std::size_t>(indices.cell_to_index(next));
      if (reached[index] || !can_traverse_cell(map, next, parms)) continue;
      reached[index] = true;
      open.push_back(next);
    }
  }
  return reached;
}

}  // namespace

int max_room_count(int size) {
  // One room per slot: a single row of slots is the whole field's height.
  const RoomSlots single_row = room_slots(size, 1);
  return single_row.columns * (single_row.height / kRoomSlotMin);
}

int default_turret_count(ArenaGenerator generator, int size) {
  switch (generator) {
    case ArenaGenerator::Killbox: return std::clamp(size / 20, 2, 5);
    case ArenaGenerator::BunkerBreach: return 2;
    default: return 0;
  }
}

int max_turret_count(ArenaGenerator generator) {
  switch (generator) {
    case ArenaGenerator::Killbox: return 5;
    case ArenaGenerator::BunkerBreach: return 4;
    default: return 0;
  }
}

MapPlan generate_arena_plan(const DataPack& pack, const MapSpec& map, Rand& rand) {
  if (!map.generator.has_value()) throw std::invalid_argument("generate_arena_plan needs a generator");
  const ArenaGenerator generator = *map.generator;
  MapPlan plan = make_empty_plan(IntVec2(map.size, map.size), pack.get<TerrainDef>(map.terrain.base));
  plan.name = std::string(generator_name(generator)) + "_" + std::to_string(map.size);
  plan.source = "rwsim procedural arena";
  const ArenaDefs defs(pack, map);
  PlanBuilder builder(plan);
  if (is_raid_generator(generator)) {
    Canvas full(builder, CanvasMode::Full);
    lay_terrain(full, pack, map.terrain, rand);
  } else {
    each_half(builder, map.mirror, [&](Canvas& canvas) { lay_terrain(canvas, pack, map.terrain, rand); });
    // A skirmish has no defended base, whoever owns its walls.
    plan.zones.defender_cells = std::vector<Cell>{};
  }
  switch (generator) {
    case ArenaGenerator::Open: break;
    case ArenaGenerator::ScatteredCover:
      each_half(builder, map.mirror,
                [&](Canvas& canvas) { place_cover(canvas, defs, map.cover_density, half_field(canvas), rand); });
      break;
    case ArenaGenerator::WallsAndDoors: generate_walls_and_doors(builder, plan, defs, map, rand); break;
    case ArenaGenerator::Rooms: generate_rooms(builder, defs, map, rand); break;
    case ArenaGenerator::CenterDrop: generate_center_drop(builder, defs, map.size); break;
    case ArenaGenerator::Chokepoint: generate_chokepoint(builder, defs, map, rand); break;
    case ArenaGenerator::Trees: generate_trees(builder, defs, map, rand); break;
    case ArenaGenerator::Killbox: generate_killbox(builder, plan, defs, map, rand); break;
    case ArenaGenerator::BunkerBreach: generate_bunker_breach(builder, plan, defs, map, rand); break;
  }
  validate_map_plan(plan);
  return plan;
}

ArenaLayout materialize_map(World& world, const MapPlan& plan, const ArenaOwners& owners) {
  validate_map_plan(plan);
  validate_outfit_stands(plan, world.pack());
  Map& map = world.create_map(plan.size);
  if (plan.in_vacuum) map.enable_vacuum();
  for (int z = 0; z < plan.size.z; ++z) {
    for (int x = 0; x < plan.size.x; ++x) {
      const Cell c(x, z);
      TerrainGrid& grid = map.terrain_grid();
      const TerrainDef* top = plan.terrain_at(c);
      const TerrainDef* foundation = plan.foundation_at(c);
      if (plan.default_terrain->exposes_to_vacuum && (foundation != nullptr || top->is_foundation || top->layerable)) {
        grid.set_terrain(c, plan.default_terrain);
      }
      if (top->is_foundation) {
        grid.set_foundation(c, top);
      } else if (foundation != nullptr) {
        // A non-layerable terrain entry is the ground beneath the foundation.
        if (!top->layerable) grid.set_terrain(c, top);
        grid.set_foundation(c, foundation);
        if (top->layerable) grid.set_terrain(c, top);
      } else if (top != grid.terrain_at(c)) {
        grid.set_terrain(c, top);
      }
      if (plan.roof_at(c) != nullptr) map.roof_grid().set_roof(c, plan.roof_at(c));
    }
  }
  ArenaLayout layout;
  layout.size = plan.size;
  std::vector<const Building*> explicit_off;
  for (const PlannedThing& planned : plan.things) {
    Thing& thing = make_thing(world, planned.def, planned.stuff);
    switch (planned.owner) {
      case MapOwner::Defender: thing.faction = owners.defender; break;
      case MapOwner::Attacker: thing.faction = owners.attacker; break;
      case MapOwner::Neutral: thing.faction = kNoFaction; break;
    }
    if (planned.hp_ratio.has_value()) {
      // Thing.MaxHitPoints rounds the stat.
      const int max_hit_points =
          mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
      thing.hit_points = std::max(1, mathf::round_to_int(static_cast<float>(max_hit_points) * *planned.hp_ratio));
    }
    std::optional<float> ammo_ratio = planned.ammo_ratio;
    if (Building* building = as_building(thing)) {
      if (planned.power_on.has_value()) {
        building->power_on = *planned.power_on;
        if (!*planned.power_on) explicit_off.push_back(building);
      }
      if (planned.fuel_ratio.has_value()) {
        const auto* fuel = planned.def->comp_properties<CompProperties_Refuelable>();
        if (fuel != nullptr) {
          building->fuel = fuel->fuel_capacity * *planned.fuel_ratio;
        } else if (!ammo_ratio.has_value()) {
          // A shared Vanilla map can fill the same turret's magazine under the CE overlay.
          ammo_ratio = planned.fuel_ratio;
        }
      }
      if (planned.hold_open.has_value()) building->door->hold_open = *planned.hold_open;
      if (planned.open.value_or(false)) {
        // Building_Door.ExposeData on load: an open door is fully open.
        building->door->open = true;
        building->door->ticks_since_open = ticks_to_open_now(world, *building);
      }
    }
    spawn(world, thing, planned.position, planned.rotation);
    if (Building* stand = as_building(thing); stand != nullptr && stand->outfit_stand.has_value()) {
      stand->outfit_stand->allowed_categories = planned.storage_allow;
      for (const PlannedContent& content : planned.contents) {
        stand_add(*stand, make_thing(world, content.def, content.stuff));
      }
    }
    // After the spawn, whose Building_TurretGunCE.SpawnSetup fills a
    // non-player turret's magazine: the saved count replaces it.
    if (ammo_ratio.has_value()) load_turret_magazine(world, *as_building(thing), *ammo_ratio);
    layout.things.push_back(thing.id);
    if (!planned.value_tag.empty()) layout.tagged_things.push_back({thing.id, planned.value_tag});
  }
  map.power_grid().energize_connected(explicit_off);

  for (const Cell c : CellRect::whole_map(plan.size).cells()) {
    if (!gen_grid::standable(c, map)) continue;
    if (c.x < kSideZoneDepth) layout.west_zone.push_back(c);
    if (c.x >= plan.size.x - kSideZoneDepth) layout.east_zone.push_back(c);
  }
  layout.attacker_edges = plan.zones.attacker_edges.value_or(
      std::vector<Rot4>{Rot4::north(), Rot4::east(), Rot4::south(), Rot4::west()});
  const std::vector<bool> reached = reached_from_edges(map, layout.attacker_edges);
  const auto is_reached = [&](Cell c) { return reached[static_cast<std::size_t>(plan.index_of(c))]; };
  CellRect defender_rect = CellRect::empty();
  for (const PlannedThing& planned : plan.things) {
    if (planned.owner != MapOwner::Defender || planned.def->category != ThingCategory::Building) continue;
    const CellRect rect = occupied_rect(planned);
    defender_rect = defender_rect.is_empty() ? rect : defender_rect.encapsulate(rect);
  }
  if (plan.zones.defender_cells.has_value()) {
    for (const Cell c : *plan.zones.defender_cells) {
      if (!gen_grid::standable(c, map) || !is_reached(c)) {
        throw std::invalid_argument(std::string(kMapFormat) + " map \"" + plan.name + "\": the defender cell " +
                                    to_string(c) + " is not standable or not reachable from the attacker edges");
      }
    }
    layout.defender_zone = *plan.zones.defender_cells;
    std::ranges::sort(layout.defender_zone, [](Cell a, Cell b) { return a < b; });
  } else if (!defender_rect.is_empty()) {
    for (const Cell c : defender_rect.cells()) {
      if (gen_grid::standable(c, map) && is_reached(c)) layout.defender_zone.push_back(c);
    }
  }
  if (plan.zones.colony_center.has_value()) {
    layout.colony_center = *plan.zones.colony_center;
  } else if (!defender_rect.is_empty()) {
    layout.colony_center = defender_rect.center_cell();
  }
  layout.features = plan.features;
  return layout;
}

ArenaLayout generate_arena(World& world, const MapSpec& map, const ArenaOwners& owners, Rand& rand,
                           const std::filesystem::path& data_dir) {
  if (map.generator.has_value()) {
    ArenaLayout layout = materialize_map(world, generate_arena_plan(world.pack(), map, rand), owners);
    layout.untransformed_size = layout.size;
    layout.mirrored = map.mirror;
    if (*map.generator == ArenaGenerator::CenterDrop) {
      layout.west_zone.clear();
      layout.east_zone.clear();
      const int west_wall = (map.size - 1) / 2;
      for (int dz = -4; dz <= -1; ++dz) {
        for (int dx = 2; dx <= 5; ++dx) {
          const Cell west(west_wall - dx, map.size / 2 + dz);
          layout.west_zone.push_back(west);
          layout.east_zone.emplace_back(map.size - 1 - west.x, west.z);
        }
      }
    }
    return layout;
  }
  const MapPlan plan = load_map_file(resolve_map_path(map.map_file, data_dir), world.pack());
  ArenaLayout layout = materialize_map(world, transform_map_plan(plan, map.dihedral_transform), owners);
  layout.untransformed_size = plan.size;
  layout.dihedral_transform = map.dihedral_transform;
  return layout;
}

}  // namespace rwsim::scenario
