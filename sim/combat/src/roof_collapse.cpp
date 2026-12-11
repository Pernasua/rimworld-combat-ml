// Verse.RoofCollapserImmediate: a roof that falls in on one cell
// (combat/src/internal.hpp).

#include <stdexcept>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::combat::detail {

bool overhead_impact_blocked(World& world, Cell c, Rand& rand) {
  const Map& map = world.map();
  const RoofDef* roof = map.roof_grid().roof_at(c);
  if (roof == nullptr) return false;
  if (roof->is_thick_roof) return true;
  const Building* edifice = gen_grid::get_edifice(c, map);
  if (edifice == nullptr || edifice->def->fillage() != FillCategory::Full) drop_roof_in_cell(world, c, rand);
  return false;
}

void drop_roof_in_cell(World& world, Cell c, Rand& rand) {
  Map& map = world.map();
  const RoofDef* roof = map.roof_grid().roof_at(c);
  if (roof == nullptr) return;
  if (roof->is_thick_roof || roof->collapse_leaving_thing_def != nullptr) {
    throw std::logic_error("The collapse of " + roof->def_name +
                           " (RoofCollapserImmediate's crushing branch) is not ported");
  }
  // Phase one. RoofCollapserImmediate.ThinRoofCrushDamageRange.
  constexpr int kThinRoofCrushDamageMin = 15;
  constexpr int kThinRoofCrushDamageMax = 30;
  const DamageDef& crush = world.pack().get<DamageDef>("Crush");
  const std::vector<Thing*> things = map.thing_grid().things_list_at(c);
  for (auto it = things.rbegin(); it != things.rend(); ++it) {
    Thing& thing = **it;
    const ThingCategory category = thing.def->category;
    if (category != ThingCategory::Item && category != ThingCategory::Plant && category != ThingCategory::Building &&
        category != ThingCategory::Pawn) {
      continue;
    }
    float amount = static_cast<float>(rand.range_inclusive(kThinRoofCrushDamageMin, kThinRoofCrushDamageMax));
    if (thing.def->building.has_value()) amount *= thing.def->building->roof_collapse_damage_multiplier;
    DamageInfo dinfo;
    dinfo.def = &crush;
    dinfo.amount = static_cast<float>(rand.round_random(amount));
    dinfo.armor_penetration = 0.0f;
    dinfo.angle = -1.0f;
    dinfo.category = DamageSourceCategory::Collapse;
    dinfo.height = BodyPartHeight::Top;
    dinfo.depth = BodyPartDepth::Outside;
    static_cast<void>(take_damage(world, thing, dinfo));
  }
  // Phase two: Filth_RubbleBuilding or Filth_RubbleRock would be left here.
  map.roof_grid().set_roof(c, nullptr);
}

}  // namespace rwsim::combat::detail
