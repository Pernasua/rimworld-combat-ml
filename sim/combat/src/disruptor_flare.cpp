// RimWorld.CompDisruptorFlare (combat/disruptor_flare.hpp).

#include "rwsim/combat/disruptor_flare.hpp"

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/glower.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::combat {

namespace {

// CompDisruptorFlare.BaseStunDuration and DestroyWarningTicks.
constexpr float kBaseStunDuration = 120.0f;
constexpr int kDestroyWarningTicks = 900;

const CompProperties_DisruptorFlare& props_of(const Thing& flare) {
  const auto* props = flare.def->comp_properties<CompProperties_DisruptorFlare>();
  if (props == nullptr) throw std::logic_error(describe(flare) + " has no CompDisruptorFlare");
  return *props;
}

float psychic_sensitivity(const World& world, const Pawn& pawn) {
  return world.stats->stat_value(pawn, world.pack().get<StatDef>("PsychicSensitivity"), true);
}

}  // namespace

void disruptor_flare_post_spawn_setup(World& world, Thing& flare) {
  const CompProperties_DisruptorFlare& props = props_of(flare);
  Map& map = *flare.map;
  // GlowRadius: Props.radius + 2.
  flare.glow_radius_override = props.radius + 2.0f;
  if (has_glower(flare) && glows(flare)) {
    map.glow_grid().deregister_glower(flare);
    map.glow_grid().register_glower(flare);
  }
  const HediffDef& flash = world.pack().get<HediffDef>("DisruptorFlash");
  const std::vector<Pawn*> pawns = map.map_pawns().all_pawns_spawned();
  for (Pawn* pawn : pawns) {
    if (!pawn->spawned || !pawn->position.in_hor_dist_of(flare.position, props.radius) ||
        !gen_sight::line_of_sight_to_thing(flare.position, *pawn, map)) {
      continue;
    }
    if (!health::has_hediff(*pawn, flash)) {
      // PsychicStun.
      const float sensitivity = psychic_sensitivity(world, *pawn);
      if (sensitivity > 0.0f) stun_for(*pawn, mathf::round_to_int(kBaseStunDuration * sensitivity));
    }
    static_cast<void>(health::add_hediff(world, *pawn, flash));
  }
}

void disruptor_flare_comp_tick(World& world, Thing& flare) {
  const CompProperties_DisruptorFlare& props = props_of(flare);
  // CompDestroyAfterDelay.DestructionTick: its spawn tick plus delayTicks.
  const auto* delay = flare.def->comp_properties<CompProperties_DestroyAfterDelay>();
  if (delay == nullptr || !flare.destroy_after_delay_spawn_tick.has_value()) {
    throw std::logic_error(describe(flare) + " has no CompDestroyAfterDelay for its CompDisruptorFlare");
  }
  const int destruction_tick = *flare.destroy_after_delay_spawn_tick + delay->delay_ticks;
  const int warn_tick = destruction_tick - kDestroyWarningTicks;
  if (world.tick() < warn_tick) return;
  const float warn_alpha = mathf::inverse_lerp(static_cast<float>(warn_tick), static_cast<float>(destruction_tick),
                                               static_cast<float>(world.tick()));
  ColorInt color = glow_color(flare);
  color.a = static_cast<std::uint8_t>(mathf::lerp(static_cast<float>(color.a), 0.0f, warn_alpha));
  flare.glow_radius_override = mathf::lerp(props.radius + 2.0f, 0.1f, warn_alpha);
  set_glow_color(flare, color);
}

}  // namespace rwsim::combat
