// Combat Extended's suppression (combat/ce_suppression.hpp):
// CombatExtended.CompSuppressable, ProjectileCE.ApplySuppression,
// SuppressionUtility's InterceptorZonesFor, GetPossibleBreaks and
// TryRequestHelp, and the DangerTracker.

#include "rwsim/combat/ce_suppression.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/gen_sight.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/things_tracker.hpp"

namespace rwsim::combat::ce {

SuppressionDefOf::SuppressionDefOf(const DataPack& pack)
    : run_for_cover(pack.get<JobDef>("RunForCover")),
      hunker_down(pack.get<JobDef>("HunkerDown")),
      man_turret(pack.get<JobDef>("ManTurret")),
      suppressability(pack.get<StatDef>("Suppressability")),
      average_sharp_armor(pack.get<StatDef>("AverageSharpArmor")),
      bloodlust(pack.get<TraitDef>("Bloodlust")),
      bravery(pack.get<TraitDef>("Bravery")),
      wander_own_room(pack.get<MentalStateDef>("Wander_OwnRoom")),
      panic_flee(pack.get<MentalStateDef>("PanicFlee")),
      shell_shock(pack.get<MentalStateDef>("ShellShock")),
      combat_frenzy(pack.get<MentalStateDef>("CombatFrenzy")) {}

const SuppressionDefOf& SuppressionDefOf::of(const DataPack& pack) { return pack.derived<SuppressionDefOf>(); }

namespace {

// CompSuppressable.SuppressionThreshold's factor of maxSuppression.
constexpr float kThresholdFactor = 0.125f;
// MentalBreaker.BreakThresholdMajor: MentalBreakThreshold * 4 / 7.
constexpr float kBreakThresholdMajorFactor = 0.5714286f;
// CompSuppressable's caches refresh once this many ticks passed.
constexpr int kCacheTicks = 30;
// CompSuppressable.TicksPerMote and the help request's interval
// (CompTickInterval's IsHashIntervalTick(120)).
constexpr int kTicksPerMote = 150;
constexpr int kHelpRequestInterval = 120;
// SuppressionUtility.TryRequestHelp's search radius (PawnsInRange 8).
constexpr float kHelpRequestRadius = 8.0f;
// AddSuppression's taunt chance.
constexpr float kTauntChance = 0.01f;
// ProjectileCE.ApplySuppression's armor factor: half the AverageSharpArmor.
constexpr float kArmorSuppressionFactor = 0.5f;
// DangerTracker.PROJECTILE_DANGER_FACTOR and its AdjCells and AdjWeights
// (WEIGHTS_COL on the diagonals, WEIGHTS_DIG on the cardinals), in the static
// constructor's order.
constexpr float kProjectileDangerFactor = 0.5f;
// DangerTracker.DANGER_TICKS_SMOKE_STEP.
constexpr int kDangerTicksSmokeStep = 150;
struct AdjCell {
  Cell offset;
  float weight;
};
constexpr std::array<AdjCell, 9> kAdjCells{{{{0, 0}, 1.0f},
                                            {{1, 1}, 0.5f},
                                            {{-1, 1}, 0.5f},
                                            {{1, -1}, 0.5f},
                                            {{-1, -1}, 0.5f},
                                            {{1, 0}, 0.8f},
                                            {{-1, 0}, 0.8f},
                                            {{0, 1}, 0.8f},
                                            {{0, -1}, 0.8f}}};

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's suppression requires World.stats");
  return *world.stats;
}

// MentalBreaker.BreakThresholdMajor through CompSuppressable's cache: read
// again on the first call, while TicksGame is 0, and once 30 ticks passed.
// The game's own stat cache (cacheStaleAfterTicks 5) is recomputed: no
// rule of a fight changes MentalBreakThreshold (its offsets are traits and
// the scaria infection, a disease).
// Whether BreakThresholdMajorCached refreshes its cache now, and the value it
// stores.
bool break_threshold_major_stale(const World& world, const CompSuppressableState& comp) {
  return comp.break_threshold_major_tick_check == 0 ||
         world.tick() > comp.break_threshold_major_tick_check + kCacheTicks;
}

float break_threshold_major(const World& world, const Pawn& pawn) {
  const StatDef& stat = stats::StatDefOf::of(world.pack()).mental_break_threshold;
  return require_stats(world).stat_value(pawn, stat, true) * kBreakThresholdMajorFactor;
}

float break_threshold_major_cached(const World& world, Pawn& pawn, CompSuppressableState& comp) {
  if (break_threshold_major_stale(world, comp)) {
    comp.break_threshold_major_cached = break_threshold_major(world, pawn);
    comp.break_threshold_major_tick_check = world.tick();
  }
  return comp.break_threshold_major_cached;
}

// CompSuppressable.CurrentMoodCached: the mood's level (pawn.needs?.mood?.CurLevel
// ?? 0.5, ai's mood need, which CompSuppressable reads as plain data), read
// again on the first call, while TicksGame is 0, and once 30 ticks passed.
bool current_mood_stale(const World& world, const CompSuppressableState& comp) {
  return comp.current_mood_tick_check == 0 || world.tick() > comp.current_mood_tick_check + kCacheTicks;
}

float current_mood(const Pawn& pawn) { return pawn.ai.needs.mood ? pawn.ai.needs.mood->cur_level : 0.5f; }

float current_mood_cached(const World& world, const Pawn& pawn, CompSuppressableState& comp) {
  if (current_mood_stale(world, comp)) {
    comp.current_mood_cached = current_mood(pawn);
    comp.current_mood_tick_check = world.tick();
  }
  return comp.current_mood_cached;
}

// CompSuppressable.SuppressionThreshold from the major break threshold and
// the mood.
float threshold_from(float hard_break_threshold, float mood) {
  return mathf::sqrt(mathf::max(0.0f, mood - hard_break_threshold)) * kMaxSuppression * kThresholdFactor;
}

// CompSuppressable.IsHunkering's test against the threshold: past ten
// times it, or within the hunker's least duration.
bool hunkering_test(const CompSuppressableState& comp, float threshold) {
  return comp.current_suppression > threshold * 10.0f ||
         (comp.ticks_hunkered > 0 && comp.ticks_hunkered < kHunkeringMinDuration);
}

// (Pawn_StanceTracker.curStance as Stance_Busy)?.verb?.IsMeleeAttack.
bool busy_with_melee_verb(const World& world, const Pawn& pawn) {
  const Stance& stance = pawn.combat.stance;
  if (!stance.busy() || !stance.verb.is_valid()) return false;
  if (const VerbInstance* instance = detail::find_verb_instance(pawn, stance.verb)) return instance->is_melee_attack;
  const std::optional<detail::VerbDefinition> definition = detail::resolve_verb(world, pawn, stance.verb);
  return definition.has_value() && definition->properties->is_melee_attack();
}

// TraitSet.HasTrait and DegreeOfTrait: the first unsuppressed trait of the def.
const TraitRecord* active_trait(const Pawn& pawn, const TraitDef& def) {
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.def == &def && !trait.suppressed) return &trait;
  }
  return nullptr;
}

int degree_of_trait(const Pawn& pawn, const TraitDef& def) {
  const TraitRecord* trait = active_trait(pawn, def);
  return trait != nullptr ? trait->degree : 0;
}

// SuppressionUtility.GetPossibleBreaks: a panic (Wander_OwnRoom for a
// colonist, PanicFlee for anyone else) and ShellShock unless the pawn is
// bloodlusted or fearless; CombatFrenzy unless it is incapable of violence or
// cowardly.
std::vector<const MentalStateDef*> possible_breaks(const World& world, const Pawn& pawn) {
  const SuppressionDefOf& defs = SuppressionDefOf::of(world.pack());
  std::vector<const MentalStateDef*> breaks;
  if (!(active_trait(pawn, defs.bloodlust) != nullptr || degree_of_trait(pawn, defs.bravery) > 1)) {
    breaks.push_back(is_colonist(world, pawn) ? &defs.wander_own_room : &defs.panic_flee);
    breaks.push_back(&defs.shell_shock);
  }
  if (!(work_tag_is_disabled(pawn, WorkTags::Violent) || degree_of_trait(pawn, defs.bravery) < 0)) {
    breaks.push_back(&defs.combat_frenzy);
  }
  return breaks;
}

// SuppressionUtility.TryRequestHelp: the first pawn within 8 cells
// (ThingsTracker.PawnsInRange) of the pawn's faction, not on a tactical job,
// carrying a smoke weapon (CompInventory.TryFindSmokeWeapon), suppressed no
// more than the pawn and in its line of sight is ordered to throw it at the
// pawn's cell: CE's OpportunisticAttack job (JobDriver_AttackOpportunistic,
// ai's), started through the listener.
void try_request_help(World& world, const Pawn& pawn) {
  // The game reads the map of the pawn (Thing.Map), null for one held in a
  // flyer or gone from the map earlier in the tick, and PawnsInRange raises a
  // NullReferenceException on it, which TickList.Tick catches (the
  // Simulation's tick).
  if (!pawn.spawned) {
    throw GameNullReference("SuppressionUtility.TryRequestHelp of " + describe(pawn) + ", whose Map is null");
  }
  const Map& map = world.map();
  const ThingsTracker* tracker = map.things_tracker();
  if (tracker == nullptr) throw std::logic_error("Combat Extended's suppression needs the map's ThingsTracker");
  const float cur_level = suppressable_state(pawn).current_suppression;
  for (Thing* thing : tracker->pawns_in_range_of(pawn.position, kHelpRequestRadius)) {
    Pawn* other = as_pawn(*thing);
    if (other == nullptr || other->faction != pawn.faction) continue;
    if (on_tactical_job(*other)) continue;
    // A pawn a controller drives answers no request: it is its controller's,
    // as the player's pawns are (CE asks none of them).
    if (world.listener != nullptr && world.listener->externally_driven(world, *other)) continue;
    // CompInventory is on every pawn the tracker holds under CE; a pawn
    // without it finds no grenade (the C#'s null-conditional).
    Thing* grenade = has_inventory(*other) ? try_find_smoke_weapon(world, *other) : nullptr;
    if (grenade == nullptr) continue;
    if (!other->combat.ce.suppressable.has_value() || other->combat.ce.suppressable->is_suppressed ||
        other->combat.ce.suppressable->current_suppression > cur_level) {
      continue;
    }
    if (!gen_sight::line_of_sight(pawn.position, other->position, map)) continue;
    if (world.listener != nullptr) {
      world.listener->ce_start_opportunistic_attack_job(world, *other, *grenade, LocalTarget(pawn.position));
    }
    return;
  }
}

// The tracker sized to the map (DangerTracker's constructor: a zeroed int per
// cell).
std::vector<int>& danger_array(World& world) {
  std::vector<int>& array = world.danger_tracker.danger_array;
  const auto cells = static_cast<std::size_t>(world.map().cell_indices().num_grid_cells());
  if (array.size() != cells) array.assign(cells, 0);
  return array;
}

// DangerTracker.IncreaseAt: Mathf.Clamp(value + amount, ticks + amount, ticks
// + DANGER_TICKS_MAX), its minimum winning when it passes the maximum.
void increase_at(World& world, Cell pos, int amount) {
  int& value = danger_array(world)[static_cast<std::size_t>(world.map().cell_indices().cell_to_index(pos))];
  const int ticks = world.tick();
  value = mathf::clamp(value + amount, ticks + amount, ticks + kDangerTicksMax);
}

// DangerTracker.SetAt: Mathf.Clamp(ticks + amount, value, ticks +
// DANGER_TICKS_MAX), its minimum winning when it passes the maximum.
void set_at(World& world, Cell pos, int amount) {
  int& value = danger_array(world)[static_cast<std::size_t>(world.map().cell_indices().cell_to_index(pos))];
  const int ticks = world.tick();
  value = mathf::clamp(ticks + amount, value, ticks + kDangerTicksMax);
}

}  // namespace

bool suppressable(const Pawn& pawn) { return pawn.combat.ce.suppressable.has_value(); }

CompSuppressableState& suppressable_state(Pawn& pawn) {
  if (!pawn.combat.ce.suppressable.has_value()) throw std::logic_error(describe(pawn) + " has no CompSuppressable");
  return *pawn.combat.ce.suppressable;
}

const CompSuppressableState& suppressable_state(const Pawn& pawn) {
  if (!pawn.combat.ce.suppressable.has_value()) throw std::logic_error(describe(pawn) + " has no CompSuppressable");
  return *pawn.combat.ce.suppressable;
}

float suppression_threshold(const World& world, Pawn& pawn) {
  CompSuppressableState& comp = suppressable_state(pawn);
  // BreakThresholdMajorCached, then CurrentMoodCached.
  const float hard_break_threshold = break_threshold_major_cached(world, pawn, comp);
  return threshold_from(hard_break_threshold, current_mood_cached(world, pawn, comp));
}

float observed_suppression_threshold(const World& world, const Pawn& pawn) {
  const CompSuppressableState& comp = suppressable_state(pawn);
  return threshold_from(break_threshold_major_stale(world, comp) ? break_threshold_major(world, pawn)
                                                                 : comp.break_threshold_major_cached,
                        current_mood_stale(world, comp) ? current_mood(pawn) : comp.current_mood_cached);
}

bool can_react_to_suppression(const World& world, const Pawn& pawn) {
  return !pawn.downed() && !pawn.in_mental_state() && !busy_with_melee_verb(world, pawn);
}

bool is_hunkering(const World& world, Pawn& pawn) {
  CompSuppressableState& comp = suppressable_state(pawn);
  if (hunkering_test(comp, suppression_threshold(world, pawn))) {
    if (comp.is_suppressed) return true;
    // Hunkering without suppression (a pawn that could not react lost its
    // suppression mid-hunker): CE logs an error and repairs it, zeroing the
    // suppression and the hunker and clearing a current HunkerDown job in
    // place (Job.Clear, ai's clear_current_job). Downing and every mental
    // state of the packs stop jobs and AddSuppression starts HunkerDown only
    // for a pawn that can react, so the way in is the melee stance of a
    // Wait_Combat pawn's auto-attack, which StartJob's CancelBusyStanceHard
    // sets off as HunkerDown starts (docs/ARCHITECTURE.md, Combat Extended
    // tactical AI).
    comp.current_suppression = 0.0f;
    comp.ticks_hunkered = 0;
    if (cur_job_def(pawn) == &SuppressionDefOf::of(world.pack()).hunker_down && world.listener != nullptr) {
      world.listener->ce_clear_current_job(pawn);
    }
  }
  return false;
}

bool observed_hunkering(const World& world, const Pawn& pawn) {
  // IsHunkering's answer without its repair, which answers false.
  const CompSuppressableState& comp = suppressable_state(pawn);
  return comp.is_suppressed && hunkering_test(comp, observed_suppression_threshold(world, pawn));
}

bool is_crouch_walking(const World& world, const Pawn& pawn) {
  return can_react_to_suppression(world, pawn) && suppressable_state(pawn).is_crouch_walking;
}

bool ignore_suppression(const World& world, const Pawn& pawn, Cell origin) {
  // BlockerRegistry.PawnUnsuppressableFromCallback: no compatibility module
  // registers one.
  for (const std::vector<Cell>& zone : interceptor_zones_for(world, pawn)) {
    if (std::ranges::find(zone, pawn.position) == zone.end()) continue;
    if (std::ranges::find(zone, origin) == zone.end()) return true;
  }
  return false;
}

void add_suppression(World& world, Pawn& pawn, float amount, Cell origin) {
  CompSuppressableState& comp = suppressable_state(pawn);
  // No suppression on a berserk, fleeing, downed or meleeing pawn.
  if (!can_react_to_suppression(world, pawn)) {
    comp.current_suppression = 0.0f;
    comp.is_suppressed = false;
    return;
  }
  const SuppressionDefOf& defs = SuppressionDefOf::of(world.pack());
  const float suppress_amount =
      amount * require_stats(world).stat_value(pawn, defs.suppressability, true) * kSuppressionMultiplier;
  comp.current_suppression += suppress_amount;
  // Settings.DebugShowSuppressionBuildup (off) only throws a text mote.
  comp.ticks_until_decay = kTicksForDecayStart;
  if (comp.current_suppression > kMaxSuppression) comp.current_suppression = kMaxSuppression;
  if (comp.suppressor_loc == origin) {
    comp.loc_suppression_amount += suppress_amount;
  } else if (comp.loc_suppression_amount < suppression_threshold(world, pawn) ||
             suppress_amount > suppression_threshold(world, pawn)) {
    comp.suppressor_loc = origin;
    comp.loc_suppression_amount = comp.current_suppression;
  }
  if (comp.current_suppression <= suppression_threshold(world, pawn)) return;
  comp.is_suppressed = true;
  if (cur_job_def(pawn) != &defs.run_for_cover) {
    // The reaction job (ai), else crouch walking; the lessons are tutorials.
    const bool started = world.listener != nullptr && world.listener->suppression_reaction(world, pawn);
    if (!started) comp.is_crouch_walking = true;
  }
  // The taunt (TauntThrower.TryThrowTaunt) is a mote; its chance is drawn.
  Rand rand = detail::open_stream(world, pawn, rng::kCeSuppression);
  static_cast<void>(rand.chance(kTauntChance));
}

void suppressable_tick_interval(World& world, Pawn& pawn, int delta) {
  CompSuppressableState& comp = suppressable_state(pawn);
  if (!comp.is_suppressed) {
    comp.ticks_hunkered = 0;
  } else if (is_hunkering(world, pawn)) {
    comp.ticks_hunkered += delta;
  }
  if (comp.ticks_hunkered > kMinTicksUntilMentalBreak) {
    Rand rand = detail::open_stream(world, pawn, rng::kCeSuppression);
    // A pawn always has a mind state.
    if (rand.chance(kChanceBreakPerTick) && !pawn.in_mental_state()) {
      const std::vector<const MentalStateDef*> breaks = possible_breaks(world, pawn);
      if (!breaks.empty()) {
        const MentalStateDef& state = *breaks[static_cast<std::size_t>(rand.range(0, static_cast<int>(breaks.size())))];
        if (world.listener != nullptr) world.listener->suppression_mental_break(world, pawn, state);
      }
    }
  }
  // The decay, once per tick after the timer ran out.
  if (comp.ticks_until_decay > 0) {
    comp.ticks_until_decay -= delta;
  } else if (comp.current_suppression > 0.0f || comp.is_suppressed) {
    const float decay = kSuppressionDecayRate * static_cast<float>(delta);
    comp.current_suppression -= mathf::min(decay, comp.current_suppression);
    comp.is_suppressed = comp.current_suppression > 0.0f ||
                         (comp.ticks_hunkered > 0 && comp.ticks_hunkered < kHunkeringMinDuration);
    if (!comp.is_suppressed) comp.is_crouch_walking = false;
    comp.loc_suppression_amount -= mathf::min(decay, comp.loc_suppression_amount);
  }
  // The hunker and suppressed icons are motes; IsHunkering still reads the
  // threshold, which may refresh its cache.
  if (gen::is_hash_interval_tick(world.tick(), pawn.id, kTicksPerMote, delta) &&
      can_react_to_suppression(world, pawn)) {
    static_cast<void>(is_hunkering(world, pawn));
  }
  // Faction.IsPlayerSafe: a faction that is the player's. A pawn a
  // controller drives counts as the player's (WorldListener::externally_driven).
  const Faction* player = world.player_faction();
  const bool player_safe = player != nullptr && pawn.faction == player->id;
  if (!player_safe && gen::is_hash_interval_tick(world.tick(), pawn.id, kHelpRequestInterval, delta) &&
      comp.is_suppressed && world.tick() - comp.last_help_request_at > kHelpRequestCooldown &&
      (world.listener == nullptr || !world.listener->externally_driven(world, pawn))) {
    comp.last_help_request_at = world.tick();
    try_request_help(world, pawn);
  }
}

void apply_suppression(World& world, Thing& projectile, Pawn& pawn, float suppression_multiplier) {
  const ProjectileCeState& state = *projectile.projectile_ce;
  const ProjectileProperties& props = *projectile.def->projectile;
  const ProjectilePropertiesCE& props_ce = *props.ce;
  if (props_ce.suppression_factor <= 0.0f || (!state.landed && props_ce.airborne_suppression_factor <= 0.0f)) return;
  // The pawn's own CompShield (no humanlike race has one), else for a
  // humanlike the first worn apparel's; it lets suppression through only
  // while it resets (CompShield.ShieldState: an apparel shield is Resetting
  // while ticksToReset is above 0).
  bool shielded = false;
  if (race_props(pawn).humanlike()) {
    for (const Thing* apparel : pawn.apparel) {
      if (apparel->def->comp_properties<CompProperties_Shield>() == nullptr) continue;
      const bool resetting = pawn.combat.shield.has_value() && pawn.combat.shield->apparel == apparel->id &&
                             pawn.combat.shield->ticks_to_reset > 0;
      shielded = !resetting;
      break;
    }
  }
  const FactionId launcher_faction = state.launcher != nullptr ? state.launcher->faction : kNoFaction;
  if (!suppressable(pawn) || pawn.faction == launcher_faction || shielded ||
      ignore_suppression(world, pawn, state.origin_iv3)) {
    return;
  }
  float amount = static_cast<float>(props.damage_amount_base) * suppression_multiplier;
  amount *= props_ce.suppression_factor;
  if (!state.landed) amount *= props_ce.airborne_suppression_factor;
  float explode_radius = props.explosion_radius;
  if (explode_radius == 0.0f) {
    if (const auto* explosive = projectile.def->comp_properties<CompProperties_ExplosiveCE>()) {
      explode_radius = explosive->explosive_radius;
      amount = explosive->damage_amount_base;
    }
  }
  if (explode_radius == 0.0f) {
    const float penetration = props_ce.armor_penetration_sharp;
    const SuppressionDefOf& defs = SuppressionDefOf::of(world.pack());
    const float armor_mod =
        penetration <= 0.0f
            ? 0.0f
            : 1.0f - mathf::clamp(require_stats(world).stat_value(pawn, defs.average_sharp_armor, true) *
                                      kArmorSuppressionFactor / penetration,
                                  0.0f, 1.0f);
    amount *= armor_mod;
  } else {
    // Larger at a distance than a linear fall-off: the share of the squared
    // reach (the blast's radius and SuppressionRadius) left.
    const Vector3 pawn_pos = draw_pos(world, pawn);
    const float d_x = state.exact_position.x - pawn_pos.x;
    const float d_z = state.exact_position.z - pawn_pos.z;
    const float total_radius = explode_radius + static_cast<float>(kSuppressionRadius);
    amount *= mathf::clamp01(1.0f - (d_x * d_x + d_z * d_z) / (total_radius * total_radius));
  }
  add_suppression(world, pawn, amount, state.origin_iv3);
}

std::vector<std::vector<Cell>> interceptor_zones_for(const World& world, const Pawn& pawn) {
  const Map& map = world.map();
  std::vector<std::vector<Cell>> zones;
  for (const Thing* interceptor : map.lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor)) {
    const CompProperties_ProjectileInterceptor& props = interceptor_props(*interceptor);
    if (!interceptor_active(world, *interceptor) ||
        !(props.intercept_non_hostile_projectiles || !hostile_to(world, *interceptor, pawn))) {
      continue;
    }
    std::vector<Cell>& zone = zones.emplace_back();
    for (const Cell cell : gen_radial::radial_cells_around(interceptor->position, props.radius, true)) {
      if (cell.in_bounds(map.size())) zone.push_back(cell);
    }
  }
  // BlockerRegistry.ShieldZonesCallback: no compatibility module adds a zone.
  return zones;
}

void notify_bullet_at(World& world, Cell pos, float danger_amount) {
  const Map& map = world.map();
  for (const AdjCell& adj : kAdjCells) {
    const Cell cell = pos + adj.offset;
    if (!cell.in_bounds(map.size())) continue;
    increase_at(world, cell, static_cast<int>(mathf::ceil(adj.weight * danger_amount * kProjectileDangerFactor)));
  }
  // Settings.DebugDisplayDangerBuildup (off) flashes the cells.
}

void notify_danger_radius_at(World& world, Cell pos, float radius, float danger_amount, bool reduce_over_distance) {
  const IntVec2 size = world.map().size();
  for (const Cell cell : gen_radial::radial_cells_around(pos, radius, true)) {
    // CE skips a cell off the map whose line of sight from pos fails, and
    // GenSight.LineOfSight fails for every end off the map.
    if (!cell.in_bounds(size)) continue;
    if (reduce_over_distance) {
      const float d_x = static_cast<float>(pos.x - cell.x);
      const float d_z = static_cast<float>(pos.z - cell.z);
      danger_amount *= mathf::clamp01(1.0f - (d_x * d_x + d_z * d_z) / (radius * radius) * 0.1f);
    }
    increase_at(world, cell, static_cast<int>(mathf::ceil(danger_amount)));
  }
}

void notify_smoke_at(World& world, Cell pos, float concentration) {
  const Map& map = world.map();
  for (const AdjCell& adj : kAdjCells) {
    const Cell cell = pos + adj.offset;
    if (!cell.in_bounds(map.size())) continue;
    set_at(world, cell, static_cast<int>(static_cast<float>(kDangerTicksSmokeStep) * adj.weight * concentration));
  }
}

float danger_at(const World& world, Cell pos) {
  const Map& map = world.map();
  if (!pos.in_bounds(map.size())) return 0.0f;
  const std::vector<int>& array = world.danger_tracker.danger_array;
  // A tracker not yet sized holds its constructor's zeros.
  const int value = array.empty() ? 0 : array[static_cast<std::size_t>(map.cell_indices().cell_to_index(pos))];
  return static_cast<float>(mathf::clamp(value - world.tick(), 0, kDangerTicksMax)) /
         static_cast<float>(kDangerTicksMax);
}

}  // namespace rwsim::combat::ce
