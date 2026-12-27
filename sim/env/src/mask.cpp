#include "rwsim/env/mask.hpp"

#include <algorithm>
#include <bitset>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/thing_utility.hpp"

namespace rwsim::env {

std::string_view action_kind_name(ActionKind kind) {
  switch (kind) {
    case ActionKind::Continue: return "continue";
    case ActionKind::Idle: return "idle";
    case ActionKind::Move: return "move";
    case ActionKind::Attack: return "attack";
    case ActionKind::UseAbility: return "use_ability";
  }
  return "unknown";
}

namespace {

bool stunned(const Pawn& pawn) { return pawn.combat.stunner.stunned(); }

// A cell the travel flood reached touches the thing: one of its cells or a
// cardinal neighbour of one. The flood steps only where the path finder
// steps, so such a thing is reachable to touch; the rest asks Reachability.
bool flood_touches(const DecisionContext& ctx, const Thing& thing) {
  for (const Cell c : gen_adj::occupied_rect(thing)) {
    for (const Cell offset : gen_adj::kCardinalDirectionsAndInside) {
      if (ctx.travel_ticks(c + offset) >= 0) return true;
    }
  }
  return false;
}

// The env's own rules of an Attack's target, beside the game's legality of
// the attack (mask.hpp): a pawn that may act and is not stunned, a valid
// target other than itself that is a standing threat or a destroyable
// structure that is not friendly, and for melee a thing inside the allowed
// area.
bool attack_target_allowed(const DecisionContext& ctx, LocalTarget target, bool melee) {
  if (!ctx.can_act || stunned(*ctx.pawn) || !target.is_valid()) return false;
  if (Thing* thing = target.thing) {
    if (!thing->spawned || thing->destroyed || thing == ctx.pawn) return false;
    if (const Pawn* victim = as_pawn(*thing)) {
      if (threat_disabled(*ctx.world, *victim, ctx.pawn)) return false;
    } else {
      if (!thing->def->destroyable || !thing->def->use_hit_points) return false;
      if (is_untargetable_power_infrastructure(*thing->def)) return false;
      // Projectile.CanHit skips things covered by a full-fill edifice at or
      // above their altitude (such as a PowerConduit under a Wall).
      if (!melee && thing_covered(*thing, ctx.map())) return false;
      if (relation_of(ctx, *thing) == Relation::Friendly) return false;
    }
  } else if (melee) {
    return false;
  }
  if (melee) {
    const std::optional<AllowedArea>& area = ctx.self->allowed_area;
    if (area && !area->contains(target.cell_of())) return false;
  }
  return true;
}

// The Combat Extended way to attack of a v3_ce verb slot (limits.hpp).
combat::ce::AttackMode attack_mode_of_slot(int ce_verb_slot) {
  switch (ce_verb_slot) {
    case kCeVerbSlotAimedShot: return combat::ce::AttackMode::AimedShot;
    case kCeVerbSlotSnapshot: return combat::ce::AttackMode::Snapshot;
    case kCeVerbSlotSuppressFire: return combat::ce::AttackMode::SuppressFire;
    default: return combat::ce::AttackMode::Melee;
  }
}

// ProjectileCE only collides with pawns or things with non-zero fillage, so a
// non-explosive ranged shot cannot damage a FillCategory::None structure such
// as PowerConduit; explosives and fragmentation shells still damage the cell.
bool ce_ranged_can_damage_zero_fill(const DecisionContext& ctx, const CeVerbSlot& slot) {
  const VerbSlot& base = ctx.verbs[static_cast<std::size_t>(slot.verb)];
  const ThingDef* projectile = base.info.projectile;
  if (projectile == nullptr) return false;
  if (projectile->projectile && projectile->projectile->explosion_radius > 0.0f) return true;
  return projectile->comp_properties<CompProperties_ExplosiveCE>() != nullptr ||
         projectile->comp_properties<CompProperties_Fragments>() != nullptr;
}

}  // namespace

bool attack_legal(const DecisionContext& ctx, LocalTarget target, int verb_slot) {
  if (verb_slot < 0 || verb_slot >= kMaxVerbSlots) return false;
  const VerbSlot& slot = ctx.verbs[static_cast<std::size_t>(verb_slot)];
  if (!slot.present || !attack_target_allowed(ctx, target, slot.melee)) return false;
  World& world = *ctx.world;
  Pawn& pawn = *ctx.pawn;
  // Pawn.TryStartAttack: a pawn incapable of violence starts no attack.
  if (work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
  if (target.thing == nullptr && !slot.can_target_locations) return false;
  if (slot.melee) {
    if (flood_touches(ctx, *target.thing)) return true;
    const TraverseParms parms = TraverseParms::for_pawn(world, pawn, Danger::Deadly, TraverseMode::ByPawn, false);
    return ctx.map().reachability().can_reach(pawn.position, target, PathEndMode::Touch, parms);
  }
  return combat::verb_available(world, pawn, slot.ref) &&
         combat::can_hit_target_from(world, pawn, slot.ref, pawn.position, target);
}

bool ce_attack_legal(const DecisionContext& ctx, LocalTarget target, int ce_verb_slot) {
  if (!ctx.combat_extended || ce_verb_slot < 0 || ce_verb_slot >= kCeVerbSlots) return false;
  const CeVerbSlot& slot = ctx.ce_verbs[static_cast<std::size_t>(ce_verb_slot)];
  // A slot the pawn lacks has no verb for the Attack to use.
  const bool melee = slot.verb == kVerbSlotMelee;
  if (!slot.present || !attack_target_allowed(ctx, target, melee)) return false;
  if (!melee && target.thing != nullptr && as_pawn(*target.thing) == nullptr &&
      target.thing->def->fillage() == FillCategory::None && !ce_ranged_can_damage_zero_fill(ctx, slot)) {
    return false;
  }
  if (!melee && !slot.aim_mode) return attack_legal(ctx, target, slot.verb);
  return combat::ce::attack_mode_legal(*ctx.world, *ctx.pawn, attack_mode_of_slot(ce_verb_slot), target);
}

LocalTarget ability_target(const DecisionContext& ctx, const std::vector<AbilityCell>& cells, int slot) {
  if (slot == kAbilityTargetSelf) return LocalTarget(ctx.pawn);
  if (slot >= kAbilityTargetTeammateBase && slot < kAbilityTargetEnemyBase) {
    const std::size_t row = static_cast<std::size_t>(slot - kAbilityTargetTeammateBase);
    return row < ctx.teammates.size() ? LocalTarget(ctx.teammates[row]) : LocalTarget::invalid();
  }
  if (slot >= kAbilityTargetEnemyBase && slot < kAbilityTargetCellBase) {
    const std::size_t row = static_cast<std::size_t>(slot - kAbilityTargetEnemyBase);
    return row < ctx.enemies.size() ? LocalTarget(ctx.enemies[row]) : LocalTarget::invalid();
  }
  if (slot >= kAbilityTargetCellBase && slot < kAbilityTargets) {
    const std::size_t row = static_cast<std::size_t>(slot - kAbilityTargetCellBase);
    return row < cells.size() ? LocalTarget(cells[row].cell) : LocalTarget::invalid();
  }
  return LocalTarget::invalid();
}

namespace {

using CellSet = std::bitset<kMaxAbilityCells>;

// A usable's legal uses at the decision: its first targets and, for a
// dual-target one, the destinations allowed with them (mask.hpp).
struct LegalUses {
  std::array<bool, kAbilityTargets> targets{};
  CellSet destinations;
  bool any = false;
};

// The first-target slots, [first, last), a row's query is asked about. A
// usable without a target acts on its user: the query takes any target as
// the pawn itself, so only the self slot stands for it. The drafted orders
// of schemas v4 and v4_ce are offered on the pawn's own team: the field tend
// on the pawn and its teammate rows, beating a fire and carrying on its
// teammate rows (a player may also tend or carry off a downed enemy; the
// env leaves the enemy rows out); the pick-ups on the ability cell rows, a
// weapon's cell. Every other usable is asked of every slot.
std::pair<int, int> first_target_slots(const AbilityRow& row) {
  switch (row.usable.kind) {
    case UsableKind::FieldTend: return {kAbilityTargetSelf, kAbilityTargetEnemyBase};
    case UsableKind::BeatFire:
    case UsableKind::Carry: return {kAbilityTargetTeammateBase, kAbilityTargetEnemyBase};
    case UsableKind::Pickup:
    case UsableKind::ManTurret:
    case UsableKind::WearApparel:
    case UsableKind::UseOutfitStand:
    case UsableKind::PickupToInventory: return {kAbilityTargetCellBase, kAbilityTargets};
    case UsableKind::TargetTurret: return {kAbilityTargetEnemyBase, kAbilityTargets};
    default: return {0, row.mechanics.target_mode == TargetMode::Self ? 1 : kAbilityTargets};
  }
}

LegalUses legal_uses(const DecisionContext& ctx, const AbilityRow& row, const std::vector<AbilityCell>& cells) {
  World& world = *ctx.world;
  Pawn& pawn = *ctx.pawn;
  LegalUses out;
  if (!row.mechanics.ready) return out;
  const auto [first, last] = first_target_slots(row);
  if (!row.dual) {
    for (int slot = first; slot < last; ++slot) {
      const LocalTarget target = ability_target(ctx, cells, slot);
      if (!target.is_valid()) continue;
      if (row.usable.kind == UsableKind::ManTurret) {
        const auto& area = ctx.self->allowed_area;
        const Building* turret = mannable_at(pawn, target.cell);
        if (turret == nullptr || (area && !area->contains(interaction_cell(*turret)))) continue;
      }
      if (!usable_legal(world, pawn, row.usable, target)) continue;
      out.targets[static_cast<std::size_t>(slot)] = true;
      out.any = true;
    }
    return out;
  }
  // The destinations each first target allows.
  std::array<CellSet, kAbilityTargets> allowed{};
  for (int slot = first; slot < last; ++slot) {
    const LocalTarget target = ability_target(ctx, cells, slot);
    if (!target.is_valid() || !usable_target_legal(world, pawn, row.usable, target)) continue;
    for (std::size_t c = 0; c < cells.size(); ++c) {
      if (usable_legal(world, pawn, row.usable, target, LocalTarget(cells[c].cell))) allowed[slot].set(c);
    }
  }
  // The destination set held whole by the most first targets times its
  // size, the earlier slot on ties.
  std::size_t best_score = 0;
  int best = -1;
  for (int slot = 0; slot < kAbilityTargets; ++slot) {
    const CellSet& set = allowed[static_cast<std::size_t>(slot)];
    if (set.none()) continue;
    std::size_t holders = 0;
    for (const CellSet& other : allowed) holders += (other & set) == set ? 1 : 0;
    const std::size_t score = holders * set.count();
    if (score > best_score) {
      best_score = score;
      best = slot;
    }
  }
  if (best < 0) return out;
  out.destinations = allowed[static_cast<std::size_t>(best)];
  for (int slot = 0; slot < kAbilityTargets; ++slot) {
    const CellSet& set = allowed[static_cast<std::size_t>(slot)];
    out.targets[static_cast<std::size_t>(slot)] = (set & out.destinations) == out.destinations;
  }
  out.any = true;
  return out;
}

}  // namespace

void build_ability_rows(const DecisionContext& ctx, const Targets& targets, const std::vector<Candidate>& candidates,
                        AbilityRows& rows, std::vector<AbilityCell>& cells, ActionMask& mask) {
  rows.rows.clear();
  rows.area_radius = 0.0f;
  cells.clear();
  mask.ability.fill(0);
  mask.ability_target1.fill(0);
  mask.ability_target2.fill(0);
  if (!ctx.can_act) return;
  World& world = *ctx.world;
  Pawn& pawn = *ctx.pawn;
  std::vector<Usable> usables;
  usable_things(world, pawn, usables, ctx.usables);
  if (ctx.usables == UsableSet::V4) {
    drafted_order_usables(pawn, ctx.teammates, usables);
    weapon_order_usables(world, pawn, usables);
  }
  if (ctx.mount) {
    const Usable target_order{.kind = UsableKind::TargetTurret};
    if (usable_ready(world, pawn, target_order)) usables.push_back(target_order);
    usables.push_back(Usable{.kind = UsableKind::ManTurret});
  }
  if (ctx.gear) gear_order_usables(world, pawn, usables);
  if (usables.empty()) return;

  std::vector<AbilityRow> all;
  AbilityCellNeeds needs;
  for (const Usable& usable : usables) {
    AbilityRow row;
    row.usable = usable;
    row.mechanics = usable_mechanics(world, pawn, usable);
    row.dual = usable_needs_destination(pawn, usable);
    const TargetMode mode = row.mechanics.target_mode;
    if (mode == TargetMode::Cell || mode == TargetMode::DualPawnToCell) {
      add_ability_cell_needs(row.mechanics, row.dual, needs);
    }
    all.push_back(row);
  }
  rows.area_radius = needs.area_radius;
  generate_ability_cells(ctx, targets, candidates, needs, cells);

  // A stunned pawn starts nothing: its rows show, its uses stay masked.
  const bool can_use = !stunned(pawn);
  std::vector<LegalUses> legal;
  legal.reserve(all.size());
  for (AbilityRow& row : all) {
    legal.push_back(can_use ? legal_uses(ctx, row, cells) : LegalUses{});
    // A field tend's treatment depends on its patient (a stabilize under
    // Combat Extended waits a tenth of a tend): the row shows its first
    // allowed patient's, in slot order.
    if (row.usable.kind != UsableKind::FieldTend || !legal.back().any) continue;
    const auto first = std::ranges::find(legal.back().targets, true);
    const int slot = static_cast<int>(first - legal.back().targets.begin());
    row.mechanics.warmup_ticks =
        usable_warmup_at(world, pawn, row.usable, row.mechanics, ability_target(ctx, cells, slot));
  }
  std::vector<std::size_t> order(all.size());
  for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
  const auto tier = [&](std::size_t i) {
    const UsableMechanics& m = all[i].mechanics;
    if (legal[i].any &&
        (m.is_man_turret || m.is_target_turret || m.is_wear_apparel || m.is_use_outfit_stand)) {
      return -1;
    }
    return legal[i].any ? 0 : all[i].mechanics.ready ? 1 : 2;
  };
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return tier(a) < tier(b); });
  if (order.size() > static_cast<std::size_t>(kMaxAbilities)) order.resize(kMaxAbilities);

  bool any = false;
  for (std::size_t r = 0; r < order.size(); ++r) {
    const std::size_t i = order[r];
    rows.rows.push_back(all[i]);
    const LegalUses& uses = legal[i];
    if (!uses.any) continue;
    any = true;
    mask.ability[r] = 1;
    for (int slot = 0; slot < kAbilityTargets; ++slot) {
      mask.ability_target1[r * kAbilityTargets + static_cast<std::size_t>(slot)] =
          uses.targets[static_cast<std::size_t>(slot)] ? 1 : 0;
    }
    for (std::size_t c = 0; c < static_cast<std::size_t>(kMaxAbilityCells); ++c) {
      mask.ability_target2[r * kMaxAbilityCells + c] = uses.destinations.test(c) ? 1 : 0;
    }
  }
  mask.kinds[static_cast<std::size_t>(ActionKind::UseAbility)] = any ? 1 : 0;
}

void build_action_mask(const DecisionContext& ctx, const std::vector<Candidate>& candidates, const Targets& targets,
                       ActionMask& mask) {
  mask = ActionMask{};
  mask.verb_slots = ctx.verb_slots();
  mask.kinds[static_cast<std::size_t>(ActionKind::Continue)] = 1;
  if (!ctx.can_act) return;
  mask.kinds[static_cast<std::size_t>(ActionKind::Idle)] = 1;
  if (stunned(*ctx.pawn)) return;

  const std::optional<AllowedArea>& area = ctx.self->allowed_area;
  bool any_move = false;
  for (std::size_t row = 0; row < candidates.size() && row < static_cast<std::size_t>(kMaxCandidates); ++row) {
    const bool legal = row == 0 || !area || area->contains(candidates[row].cell);
    mask.move[row] = legal ? 1 : 0;
    any_move = any_move || legal;
  }
  mask.kinds[static_cast<std::size_t>(ActionKind::Move)] = any_move ? 1 : 0;

  bool any_attack = false;
  mask.verb_slots = ctx.verb_slots();
  const auto set = [&](int target_slot, LocalTarget target) {
    for (int verb = 0; verb < mask.verb_slots; ++verb) {
      const bool legal = ctx.combat_extended ? ce_attack_legal(ctx, target, verb) : attack_legal(ctx, target, verb);
      mask.attack[static_cast<std::size_t>(attack_option(target_slot, verb, mask.verb_slots))] = legal ? 1 : 0;
      any_attack = any_attack || legal;
    }
  };
  for (std::size_t row = 0; row < ctx.enemies.size(); ++row) set(static_cast<int>(row), LocalTarget(ctx.enemies[row]));
  for (int row = 0; row < targets.structure_rows(); ++row) {
    set(kStructureSlotBase + row, LocalTarget(targets.structures[static_cast<std::size_t>(row)].thing));
  }
  for (std::size_t row = 0; row < targets.cells.size(); ++row) {
    set(kCellSlotBase + static_cast<int>(row), LocalTarget(targets.cells[row].cell));
  }
  mask.kinds[static_cast<std::size_t>(ActionKind::Attack)] = any_attack ? 1 : 0;
}

ResolvedAction resolve_action(const DecisionContext& ctx, const std::vector<Candidate>& candidates,
                              const Targets& targets, const AbilityRows& abilities,
                              const std::vector<AbilityCell>& cells, const ActionMask& mask, Action action) {
  const std::size_t kind = static_cast<std::size_t>(action.kind);
  if (kind >= mask.kinds.size() || mask.kinds[kind] == 0) {
    throw std::invalid_argument("action kind " + std::to_string(kind) + " is masked");
  }
  ResolvedAction resolved;
  resolved.kind = action.kind;
  if (action.kind != ActionKind::UseAbility && (action.target != -1 || action.destination != -1)) {
    throw std::invalid_argument("only a Use ability takes a target and a destination");
  }
  if (action.kind == ActionKind::UseAbility) {
    const int row = action.argument;
    if (row < 0 || row >= kMaxAbilities || mask.ability[static_cast<std::size_t>(row)] == 0) {
      throw std::invalid_argument("ability row " + std::to_string(row) + " is masked");
    }
    const std::size_t r = static_cast<std::size_t>(row);
    if (action.target < 0 || action.target >= kAbilityTargets ||
        mask.ability_target1[r * kAbilityTargets + static_cast<std::size_t>(action.target)] == 0) {
      throw std::invalid_argument("ability target " + std::to_string(action.target) + " is masked");
    }
    const AbilityRow& ability = abilities.rows[r];
    resolved.usable = ability.usable;
    resolved.target = ability_target(ctx, cells, action.target);
    if (ability.dual) {
      if (action.destination < 0 || action.destination >= kMaxAbilityCells ||
          mask.ability_target2[r * kMaxAbilityCells + static_cast<std::size_t>(action.destination)] == 0) {
        throw std::invalid_argument("ability destination " + std::to_string(action.destination) + " is masked");
      }
      resolved.destination = LocalTarget(cells[static_cast<std::size_t>(action.destination)].cell);
    } else if (action.destination != -1) {
      throw std::invalid_argument("ability row " + std::to_string(row) + " takes no destination");
    }
    return resolved;
  }
  if (action.kind == ActionKind::Move) {
    if (action.argument < 0 || action.argument >= kMaxCandidates ||
        mask.move[static_cast<std::size_t>(action.argument)] == 0) {
      throw std::invalid_argument("move candidate " + std::to_string(action.argument) + " is masked");
    }
    resolved.cell = candidates[static_cast<std::size_t>(action.argument)].cell;
  } else if (action.kind == ActionKind::Attack) {
    if (action.argument < 0 || action.argument >= mask.attack_options() ||
        mask.attack[static_cast<std::size_t>(action.argument)] == 0) {
      throw std::invalid_argument("attack option " + std::to_string(action.argument) + " is masked");
    }
    const int target_slot = action.argument / mask.verb_slots;
    const int verb_slot = action.argument % mask.verb_slots;
    if (target_slot < kStructureSlotBase) {
      resolved.target = LocalTarget(ctx.enemies[static_cast<std::size_t>(target_slot)]);
    } else if (target_slot < kCellSlotBase) {
      resolved.target = LocalTarget(targets.structures[static_cast<std::size_t>(target_slot - kStructureSlotBase)].thing);
    } else {
      resolved.target = LocalTarget(targets.cells[static_cast<std::size_t>(target_slot - kCellSlotBase)].cell);
    }
    if (ctx.combat_extended) {
      const CeVerbSlot& slot = ctx.ce_verbs[static_cast<std::size_t>(verb_slot)];
      resolved.verb = ctx.verbs[static_cast<std::size_t>(slot.verb)].ref;
      resolved.aim_mode = slot.aim_mode;
    } else {
      resolved.verb = ctx.verbs[static_cast<std::size_t>(verb_slot)].ref;
    }
  }
  return resolved;
}

}  // namespace rwsim::env
