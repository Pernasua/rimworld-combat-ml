#include "rwsim/env/context.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "shared_work.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/fire_modes.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/pawn.hpp"

namespace rwsim::env {

int EpisodeView::team_of(ThingId pawn) const {
  for (std::size_t t = 0; t < teams.size(); ++t) {
    for (const Participant& participant : teams[t].participants) {
      if (participant.pawn == pawn) return static_cast<int>(t);
    }
  }
  return -1;
}

const Participant* EpisodeView::participant(ThingId pawn) const {
  for (const Team& team : teams) {
    for (const Participant& participant : team.participants) {
      if (participant.pawn == pawn) return &participant;
    }
  }
  return nullptr;
}

std::string_view team_role_name(TeamRole role) {
  switch (role) {
    case TeamRole::Attacker: return "attacker";
    case TeamRole::Defender: return "defender";
    case TeamRole::Skirmisher: return "skirmisher";
  }
  return "unknown";
}

std::string_view seat_name(Seat seat) {
  switch (seat) {
    case Seat::Raider: return "raider";
    case Seat::Ally: return "ally";
    case Seat::Colonist: return "colonist";
  }
  return "unknown";
}

std::string controller_name(const Participant& participant) {
  switch (participant.controller) {
    case ControllerKind::Vanilla: return "vanilla";
    case ControllerKind::Policy: return "policy";
    case ControllerKind::Bot: return "bot:" + participant.bot;
  }
  return "unknown";
}

int DecisionContext::travel_ticks(Cell c) const {
  if (travel.empty() || !c.in_bounds(map().size())) return -1;
  if (travel_map != nullptr && travel_map_size == map().size() && (travel_box.empty() || !travel_box.contains(c))) {
    return -1;
  }
  return travel[static_cast<std::size_t>(map().cell_indices().cell_to_index(c))];
}

const Map& DecisionContext::map() const { return world->map(); }

std::vector<Cell> DecisionContext::objective_cells() const {
  if (!team->objectives.empty()) return team->objectives;
  for (const Pawn* enemy : enemies) {
    if (attack_target_available(*world, *enemy)) return {enemy->position};
  }
  return {};
}

std::optional<VerbRef> primary_weapon_verb(const World& world, const Pawn& pawn) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr) return std::nullopt;
  const auto verbs = stats::all_verb_properties(world.pack(), weapon->def->verbs, weapon->def->tools);
  for (std::size_t i = 0; i < verbs.size(); ++i) {
    if (verbs[i].verb_props->is_primary) return VerbRef{weapon->id, VerbSource::Equipment, static_cast<int>(i), -1};
  }
  return std::nullopt;
}

std::optional<VerbRef> first_melee_verb(const World& world, const Pawn& pawn) {
  const auto find_in = [&](const ThingDef& def, ThingId owner, VerbSource source) -> std::optional<VerbRef> {
    const auto& tools = source == VerbSource::Native ? pawn_tools(pawn) : def.tools;
    const auto verbs = stats::all_verb_properties(world.pack(), def.verbs, tools);
    for (std::size_t i = 0; i < verbs.size(); ++i) {
      if (verbs[i].verb_props->is_melee_attack()) return VerbRef{owner, source, static_cast<int>(i), -1};
    }
    return std::nullopt;
  };
  if (std::optional<VerbRef> own = find_in(*pawn.def, pawn.id, VerbSource::Native)) return own;
  for (const Thing* equipment : pawn.equipment) {
    if (std::optional<VerbRef> held = find_in(*equipment->def, equipment->id, VerbSource::Equipment)) return held;
  }
  return std::nullopt;
}

namespace {

void fill_verb_slot(World& world, const Pawn& pawn, std::optional<VerbRef> ref, VerbSlot& slot) {
  slot = VerbSlot{};
  if (!ref) return;
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, *ref, LocalTarget::invalid());
  if (!info) return;
  slot.present = true;
  slot.ref = *ref;
  slot.melee = info->properties->is_melee_attack();
  slot.can_target_locations = info->properties->target_params.can_target_locations;
  slot.info = *info;
}

// Schema v3_ce's verb slots (CeVerbSlot): the aim modes the primary gun
// offers, then melee.
void fill_ce_verb_slots(const World& world, DecisionContext& ctx) {
  ctx.ce_verbs = {};
  const VerbSlot& primary = ctx.verbs[kVerbSlotPrimary];
  if (primary.present && primary.info.properties->is_ce_launch_verb()) {
    const Thing* gun = world.find(primary.ref.owner);
    const std::vector<AimMode> offered = gun->def->comp_properties<CompProperties_FireModes>() != nullptr
                                             ? available_aim_modes(*gun->def)
                                             : std::vector<AimMode>{AimMode::Snapshot};
    constexpr std::array<std::pair<int, AimMode>, 3> kModes{{{kCeVerbSlotAimedShot, AimMode::AimedShot},
                                                             {kCeVerbSlotSnapshot, AimMode::Snapshot},
                                                             {kCeVerbSlotSuppressFire, AimMode::SuppressFire}}};
    for (const auto& [slot, mode] : kModes) {
      if (std::ranges::find(offered, mode) == offered.end()) continue;
      ctx.ce_verbs[static_cast<std::size_t>(slot)] = CeVerbSlot{true, kVerbSlotPrimary, mode};
    }
  } else if (primary.present && primary.info.properties->ranged()) {
    // CE leaves some ranged attacks, including the Tesseron's beam, to
    // Verse. They have one fire action and no aim mode to set.
    ctx.ce_verbs[kCeVerbSlotSnapshot] = CeVerbSlot{true, kVerbSlotPrimary, std::nullopt};
  }
  if (ctx.verbs[kVerbSlotMelee].present) {
    ctx.ce_verbs[kCeVerbSlotMelee] = CeVerbSlot{true, kVerbSlotMelee, std::nullopt};
  }
}

}  // namespace

void build_decision_context(World& world, const EpisodeView& episode, Pawn& pawn, DecisionContext& ctx,
                            bool travel_flood, ObservationCache* cache) {
  const int team_index = episode.team_of(pawn.id);
  if (team_index < 0) throw std::invalid_argument(describe(pawn) + " takes no part in the episode");
  ctx.cache = cache;
  if (cache != nullptr) cache->work().sync(world);
  ctx.world = &world;
  ctx.episode = &episode;
  ctx.pawn = &pawn;
  ctx.team_index = team_index;
  ctx.team = &episode.teams[static_cast<std::size_t>(team_index)];
  ctx.self = episode.participant(pawn.id);
  ctx.can_act = pawn.spawned && !pawn.dead() && !pawn.downed();
  ctx.teammates.clear();
  ctx.teammate_participants.clear();
  ctx.enemies.clear();
  ctx.standing_enemies = 0;
  ctx.standing_teammates = 0;

  const Map& map = world.map();
  const auto map_cells =
      static_cast<std::size_t>(map.cell_indices().size_x()) * static_cast<std::size_t>(map.cell_indices().size_z());
  if (ctx.travel_map != &map || ctx.travel_map_size != map.size() ||
      (!ctx.travel.empty() && ctx.travel.size() != map_cells)) {
    ctx.travel.clear();
    ctx.travel_box = CellBox{};
    ctx.travel_map = &map;
    ctx.travel_map_size = map.size();
  }
  const Cell origin = pawn.position;
  const auto nearer = [origin](const Pawn* a, const Pawn* b) {
    const int da = a->position.distance_to_squared(origin);
    const int db = b->position.distance_to_squared(origin);
    return da != db ? da < db : a->id < b->id;
  };

  std::vector<std::pair<Pawn*, const Participant*>> mate_pairs;
  mate_pairs.reserve(ctx.team->participants.size());
  for (const Participant& participant : ctx.team->participants) {
    Thing* thing = world.find(participant.pawn);
    Pawn* mate = thing != nullptr ? as_pawn(*thing) : nullptr;
    if (mate == nullptr || !mate->spawned || mate->dead()) continue;
    if (!mate->downed()) ++ctx.standing_teammates;
    if (mate != &pawn) mate_pairs.emplace_back(mate, &participant);
  }
  const auto nearer_pair = [&](const std::pair<Pawn*, const Participant*>& a,
                               const std::pair<Pawn*, const Participant*>& b) { return nearer(a.first, b.first); };
  const std::size_t max_mates = static_cast<std::size_t>(kMaxTeammates);
  if (mate_pairs.size() > max_mates) {
    std::partial_sort(mate_pairs.begin(), mate_pairs.begin() + static_cast<std::ptrdiff_t>(max_mates), mate_pairs.end(),
                      nearer_pair);
    mate_pairs.resize(max_mates);
  } else {
    std::sort(mate_pairs.begin(), mate_pairs.end(), nearer_pair);
  }
  ctx.teammates.reserve(mate_pairs.size());
  ctx.teammate_participants.reserve(mate_pairs.size());
  for (const auto& [mate, part] : mate_pairs) {
    ctx.teammates.push_back(mate);
    ctx.teammate_participants.push_back(part);
  }

  if (pawn.spawned) {
    for (Pawn* other : map.map_pawns().all_pawns_spawned()) {
      if (other == &pawn || other->dead() || !hostile_to(world, pawn, *other)) continue;
      // An enemy's invisibility hides it from the pawn (and every attack on
      // it is illegal): no token, no candidate scored against it, no target.
      if (hidden_by_invisibility(world, pawn, *other)) continue;
      if (!other->downed()) ++ctx.standing_enemies;
      ctx.enemies.push_back(other);
    }
  }
  const auto enemy_less = [&](const Pawn* a, const Pawn* b) {
    const bool active = attack_target_available(world, *a);
    if (active != attack_target_available(world, *b)) return active;
    return nearer(a, b);
  };
  const auto attention = static_cast<std::size_t>(std::clamp(ctx.tier().max_enemies, 0, kMaxEnemies));
  if (ctx.enemies.size() > attention) {
    std::partial_sort(ctx.enemies.begin(), ctx.enemies.begin() + static_cast<std::ptrdiff_t>(attention),
                      ctx.enemies.end(), enemy_less);
    ctx.enemies.resize(attention);
  } else {
    std::sort(ctx.enemies.begin(), ctx.enemies.end(), enemy_less);
  }

  std::optional<VerbRef> primary_ref = primary_weapon_verb(world, pawn);
  fill_verb_slot(world, pawn, primary_ref, ctx.verbs[kVerbSlotPrimary]);
  if (ctx.verbs[kVerbSlotPrimary].present && ctx.verbs[kVerbSlotPrimary].melee) ctx.verbs[kVerbSlotPrimary] = VerbSlot{};
  fill_verb_slot(world, pawn, kind_def_of(pawn).can_melee_attack ? first_melee_verb(world, pawn) : std::nullopt,
                 ctx.verbs[kVerbSlotMelee]);
  ctx.combat_extended = world.ruleset() == Ruleset::CombatExtended;
  if (ctx.combat_extended) fill_ce_verb_slots(world, ctx);
  ctx.usables = UsableSet::Base;

  if (ctx.can_act && travel_flood) {
    const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::ByPawn, false);
    path_cost_flood_boxed(map, origin, parms, kTravelFloodMaxCost, ctx.travel, ctx.travel_box);
  } else if (!ctx.travel_box.empty() && !ctx.travel.empty()) {
    const CellIndices& indices = map.cell_indices();
    const int sx = indices.size_x();
    const int sz = indices.size_z();
    const int x0 = std::max(0, ctx.travel_box.min_x);
    const int x1 = std::min(sx - 1, ctx.travel_box.max_x);
    const int z0 = std::max(0, ctx.travel_box.min_z);
    const int z1 = std::min(sz - 1, ctx.travel_box.max_z);
    for (int z = z0; z <= z1; ++z) {
      std::fill_n(ctx.travel.data() + z * sx + x0, static_cast<std::size_t>(x1 - x0 + 1), -1);
    }
    ctx.travel_box = CellBox{};
  }
}

}  // namespace rwsim::env
