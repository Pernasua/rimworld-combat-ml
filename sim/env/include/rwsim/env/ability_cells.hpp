#pragma once

// Ability cells (DESIGN.md "Actions": targets come from candidates generated
// for each action; a blast centre or a jump's landing need not be a good
// place to stand, and a jump may land where no walking path reaches): up to
// kMaxAbilityCells cells a Use ability may target, shown as tokens of the
// ability_cell family so the policy points at them. A pawn whose usables
// take no cell gets none, and only the generators its usables need run:
//   - self: the pawn's own cell (a pulse or smoke on the user, a shield
//     bubble around it);
//   - enemy: the cells of the standing enemy rows, nearest first (a blast or
//     a pulse on an enemy);
//   - beside_enemy: per standing enemy row, the free standable neighbour
//     nearest the pawn (a jump or a skip into melee);
//   - cluster: blast centres over the standing enemies within the largest
//     effect radius of the pawn's area usables, by enemies caught less twice
//     the allies (the pawn included) caught;
//   - fire_line: per threat (the kCandidateThreats nearest standing
//     enemies), the midpoint of its line to the pawn and the cell two cells
//     from the pawn toward it (smoke on the line costs every shot along it
//     0.7 of its aim; a raised wall in front of the pawn blocks it);
//   - beside_ally: per teammate, melee teammates first, then nearest, the
//     free standable neighbour nearest the nearest standing enemy (a skip
//     dropping an enemy next to a melee pawn, a bubble or buff on an ally);
//   - choke: along the walking path from the nearest standing enemy to the
//     pawn, doors and cells with at most four standable neighbours, with the
//     path cells on either side of each (a corridor's mouths), nearest the
//     enemy first (a wall that closes the way);
//   - flank: around the nearest threat, the pawn's offset from it turned by
//     45 and 90 degrees each way, snapped to the nearest free standable cell
//     (a deployed turret's crossfire);
//   - beyond_wall: free standable cells within the largest range of the
//     pawn's jump usables that it sees and walking reaches late or never,
//     best covered from the threats first (a jump over a wall or barricade);
//   - candidate: the Move candidate rows after the current cell (cover,
//     firing and peek cells for a jump, a deployment or a skip to safety;
//     schema v4's carry drops a downed teammate on one, the only cells it
//     asks for);
//   - weapon: the cells of the weapons lying on the map (items with
//     CompEquippable) that walking reaches, nearest the pawn first, ties in
//     ListerThings order (schema v4's pick-ups target them, the only cells
//     they ask for; its generators_v4 field shows the bit);
//   - mannable: the player's emplacements a crew can man (schema v10);
//   - gear: the cells of the apparel lying on the map and of the outfit
//     stands that hold something, whose walking reaches them (a stand's
//     interaction cell), upgrades first (GearDescription::upgrade), then
//     nearest the pawn, ties in ListerThings order with the apparel before
//     the stands (schema v12's wear and swap orders target them, the only
//     cells they ask for; its generator_gear field shows the bit).
// The rows take each generator's best cell in generator order, then each
// one's second, and so on; a cell several generators propose is one row
// with every generator's bit. Whether a usable may target a cell is the
// usable's own legality query (usable.hpp), never the generator's.

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "rwsim/env/candidates.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/env/targets.hpp"
#include "rwsim/env/usable.hpp"

namespace rwsim::env {

enum class AbilityCellGenerator : std::uint8_t {
  Self,
  Enemy,
  BesideEnemy,
  Cluster,
  FireLine,
  BesideAlly,
  Choke,
  Flank,
  BeyondWall,
  Candidate,
  Weapon,
  Mannable,
  Gear,
};
inline constexpr int kAbilityCellGenerators = 13;
// Schema v2's generators field holds the first ten; v4's generators_v4 the
// rest.
inline constexpr int kV2AbilityCellGenerators = 10;
std::string_view ability_cell_generator_name(AbilityCellGenerator generator);
constexpr std::uint16_t ability_cell_bit(AbilityCellGenerator generator) {
  return static_cast<std::uint16_t>(1u << static_cast<unsigned>(generator));
}

// What the pawn's usables ask of the cells: the generators to run, the
// largest effect radius of its area usables (cluster, and the counts each
// cell shows) and the largest range of its jump usables (beyond_wall).
struct AbilityCellNeeds {
  std::uint16_t generators = 0;
  float area_radius = 0.0f;
  float jump_range = 0.0f;
  bool turret_targets = false;
};

struct AbilityCell {
  Cell cell = Cell::invalid();
  AbilityCellGenerator generator = AbilityCellGenerator::Self;
  std::uint16_t generators = 0;
  // world's path_cost_flood from the pawn's cell; -1 where walking does not
  // reach it within kTravelFloodMaxCost.
  int travel_ticks = -1;
  bool standable = false;
  // A standing pawn other than the deciding one stands on it.
  bool occupied = false;
  // Mean over the threats of the cover their shots meet at the cell, 1 for a
  // threat with no line to it (as a candidate's); 0 without threats.
  float cover = 0.0f;
  // Standing enemy rows whose cell sees the cell (CellCanSeeCell).
  int enemy_los = 0;
  // Standing enemies, and standing teammates with the pawn, within
  // area_radius of the cell (on the cell itself when it is 0).
  int enemies_near = 0;
  int allies_near = 0;
  // To the nearest standing enemy row and the nearest teammate; -1 without.
  float nearest_enemy_distance = -1.0f;
  float nearest_teammate_distance = -1.0f;
  bool in_smoke = false;
  bool in_friendly_turret_arc = false;
  bool in_hostile_turret_arc = false;
  // The weapon lying on the cell (weapon_at), as schema v4's weapon fields
  // show it; not present without one.
  WeaponDescription weapon;
  bool friendly_mannable = false;
  bool mannable_is_mortar = false;
  bool mannable_is_manned_by_other = false;
  bool mannable_has_supply = false;
  bool mannable_in_range_of_enemy = false;
  // The gear on the cell (describe_gear), schema v12's; empty without the
  // gear orders.
  GearDescription gear;
};

// The generators each effect family and target mode asks for (usable.hpp's
// UsableMechanics), and what fills needs for one usable. A pick-up's
// (UsableMechanics::is_weapon_pickup, is_pickup_to_inventory) are the weapon
// generator's alone.
void add_ability_cell_needs(const UsableMechanics& mechanics, bool dual, AbilityCellNeeds& needs);

// Fills out with the pawn's ability cells for the needs (empty without
// generators, or for a pawn that cannot act).
void generate_ability_cells(const DecisionContext& ctx, const Targets& targets,
                            const std::vector<Candidate>& candidates, const AbilityCellNeeds& needs,
                            std::vector<AbilityCell>& out);

}  // namespace rwsim::env
