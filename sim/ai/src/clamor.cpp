#include "rwsim/ai/clamor.hpp"

#include <vector>

#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

namespace {

// GenClamor.DoClamor's traversal limit.
constexpr int kClamorMaxRegions = 15;

// Thing.MapHeld: the map of the thing or of its outermost holder.
const Map* map_held(const Thing& thing) {
  if (thing.spawned) return thing.map;
  return thing.holder != nullptr ? map_held(*thing.holder) : nullptr;
}

}  // namespace

void do_clamor(World& world, Thing& source, Cell position, float radius, const ClamorDef& type) {
  const Map* map = map_held(source);
  if (map == nullptr) return;
  Region* root = region_at(position, *map);
  if (root == nullptr) return;
  const PawnCapacityDef& hearing = world.pack().get<PawnCapacityDef>("Hearing");
  breadth_first_traverse(
      *root, [](const Region&, const Region& to) { return to.door == nullptr || to.door->door->open; },
      [&](Region& region) {
        // The lister may change while a hearer reacts, as the game's list
        // would; the game indexes its live list.
        const std::vector<Thing*>& pawns = region.lister_things().things_in_group(ThingRequestGroup::Pawn);
        for (std::size_t i = 0; i < pawns.size(); ++i) {
          Pawn& pawn = *as_pawn(*pawns[i]);
          const float level = mathf::clamp01(health::capacity_level(world, pawn, hearing));
          if (level > 0.0f && pawn.position.in_hor_dist_of(position, radius * level) && world.listener != nullptr) {
            world.listener->clamor_heard(world, pawn, source, type);
          }
        }
        return false;
      },
      kClamorMaxRegions);
}

void do_clamor(World& world, Thing& source, float radius, const ClamorDef& type) {
  do_clamor(world, source, source.position, radius, type);
}

}  // namespace rwsim
