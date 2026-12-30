// RimWorld.Pawn_AbilityTracker, Ability, Psycast, Verb_CastAbility and
// Verb_CastPsycast: the tracker's list, an ability's readiness and targeting,
// the legality query of the player's cast path, activation and the ability
// tick. The effect comps are ability_effects.cpp.

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "ability_internal.hpp"
#include "ce_internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/dotnet_sort.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/stat_source.hpp"

namespace rwsim::combat {
namespace {

// float.Epsilon, the smallest positive float.
constexpr float kFloatEpsilon = std::numeric_limits<float>::denorm_min();

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("abilities require World.stats");
  return *world.stats;
}

const VerbProperties& verb_props(const AbilityState& ability) { return ability.def->verb(); }

// Pawn.DevelopmentalStage.Baby().
bool is_baby(const Pawn& pawn) {
  const LifeStageDef* stage = cur_life_stage(pawn);
  return stage != nullptr && has_flag(stage->developmental_stage, DevelopmentalStage::Baby);
}

// Pawn.Deathresting: the Deathrest hediff (Biotech is active).
bool deathresting(const World& world, const Pawn& pawn) {
  return health::has_hediff(pawn, world.pack().get<HediffDef>("Deathrest"));
}

// The ability the job's verb belongs to, when the verb is a psycast's
// (job.verbToUse is Verb_CastPsycast).
const AbilityState* psycast_of_job(const Pawn& pawn, const Job& job) {
  if (job.verb_to_use.source != VerbSource::Ability) return nullptr;
  const AbilityState* ability = detail::ability_of_verb(pawn, job.verb_to_use);
  if (ability == nullptr || verb_props(*ability).verb_class != "Verb_CastPsycast") return nullptr;
  return ability;
}

// A queued job's Job, whose members the game reads; a queued null job's
// read raises its NullReferenceException outside observer queries.
const Job* queued_job(const World& world, const QueuedJob& queued, const char* reader) {
  if (queued.null_job()) {
    if (world.observer_reads()) return nullptr;
    throw GameNullReference(std::string(reader) + ", a queued null job");
  }
  return &queued.job;
}

// PsycastUtility.TotalEntropyFromQueuedPsycasts and
// TotalPsyfocusCostOfQueuedPsycasts: the current job's and the queue's.
float total_entropy_from_queued_psycasts(const World& world, const Pawn& pawn) {
  float total = 0.0f;
  if (pawn.ai.cur_job) {
    if (const AbilityState* psycast = psycast_of_job(pawn, *pawn.ai.cur_job)) total = psycast->def->entropy_gain();
  }
  for (const QueuedJob& queued : pawn.ai.job_queue) {
    const Job* job = queued_job(world, queued, "PsycastUtility.TotalEntropyFromQueuedPsycasts");
    if (job == nullptr) return std::numeric_limits<float>::infinity();
    if (const AbilityState* psycast = psycast_of_job(pawn, *job)) total += psycast->def->entropy_gain();
  }
  return total;
}

float total_psyfocus_cost_of_queued_psycasts(const World& world, const Pawn& pawn) {
  float total = 0.0f;
  if (pawn.ai.cur_job) {
    if (const AbilityState* psycast = psycast_of_job(pawn, *pawn.ai.cur_job)) {
      total = final_psyfocus_cost(*psycast, pawn.ai.cur_job->target_a);
    }
  }
  for (const QueuedJob& queued : pawn.ai.job_queue) {
    const Job* job = queued_job(world, queued, "PsycastUtility.TotalPsyfocusCostOfQueuedPsycasts");
    if (job == nullptr) return std::numeric_limits<float>::infinity();
    if (const AbilityState* psycast = psycast_of_job(pawn, *job)) {
      total += final_psyfocus_cost(*psycast, job->target_a);
    }
  }
  return total;
}

// GeneUtility.IsBloodfeeder: an active Bloodfeeder gene.
bool is_bloodfeeder(const World& world, const Pawn& pawn) {
  const GeneDef& bloodfeeder = world.pack().get<GeneDef>("Bloodfeeder");
  return std::ranges::any_of(pawn.genes,
                             [&](const GeneRecord& gene) { return gene.def == &bloodfeeder && gene_active(pawn, gene); });
}

[[noreturn]] void unmodelled_targeting(std::string_view member) {
  throw std::logic_error(std::string("TargetingParameters.") + std::string(member) +
                         " needs state the sim does not model (no suite ability sets it)");
}

// Verb.OutOfRange from the caster's cell.
bool out_of_range(World& world, const Pawn& pawn, const detail::VerbDefinition& definition, LocalTarget target) {
  const CellRect rect = target.has_thing() ? gen_adj::occupied_rect(*target.thing) : CellRect::single_cell(target.cell);
  const float distance_squared = rect.closest_dist_squared_to(pawn.position);
  const float range = detail::effective_range(world, pawn, definition);
  const float min_range = detail::effective_min_range(world, pawn, definition, target);
  return distance_squared > range * range || distance_squared < min_range * min_range;
}

// Psycast.CanApplyPsycastTo: an ability with a psychic comp needs a
// target pawn with psychic sensitivity, and not a mechanoid of the
// mechanoid faction when a comp is not applicable to mechs.
bool can_apply_psycast_to(const World& world, const AbilityState& ability, LocalTarget target) {
  bool any_psychic = false;
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    const auto* effect = comp->as<CompProperties_AbilityEffect>();
    if (effect != nullptr && effect->psychic) any_psychic = true;
  }
  if (!any_psychic) return true;
  const Pawn* pawn = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
  if (pawn == nullptr) return true;
  if (require_stats(world).stat_value(*pawn, world.pack().get<StatDef>("PsychicSensitivity"), true) < kFloatEpsilon) {
    return false;
  }
  const Faction* faction = world.find_faction(pawn->faction);
  if (faction != nullptr && faction->def != nullptr && faction->def->def_name == "Mechanoid") {
    for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
      const auto* effect = comp->as<CompProperties_AbilityEffect>();
      if (effect != nullptr && !effect->applicable_to_mechs) return false;
    }
  }
  return true;
}

// Verb_CastAbility.CanHitTarget: an ability without range hits anything;
// otherwise Verb.CanHitTarget.
bool ability_can_hit_target(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target) {
  return can_hit_target(world, pawn, ability_verb_ref(pawn, ability), target);
}

// Ability.ValidAOEAffectedTarget.
bool valid_aoe_affected_target(World& world, Pawn& pawn, const AbilityState& ability, Thing& thing) {
  if (!detail::can_target(world, verb_props(ability).target_params, LocalTarget(&thing))) return false;
  // Thing.Fogged: no cell is fogged in the sim.
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    detail::require_modelled_comp(*ability.def, *comp);
    if (!detail::effect_valid(world, pawn, ability, *comp, LocalTarget(&thing))) return false;
  }
  return true;
}

// GenRadial.RadialDistinctThingsAround (useCenter): each cell's things in
// list order, a thing bigger than one cell once.
std::vector<Thing*> radial_distinct_things_around(const Map& map, Cell center, float radius) {
  std::vector<Thing*> result;
  std::vector<const Thing*> big;
  const int count = gen_radial::num_cells_in_radius(radius);
  const auto& pattern = gen_radial::radial_pattern();
  for (int i = 0; i < count; ++i) {
    const Cell c = pattern[static_cast<std::size_t>(i)] + center;
    if (!c.in_bounds(map.size())) continue;
    for (Thing* thing : map.thing_grid().things_list_at(c)) {
      if (thing->def->size.x > 1 || thing->def->size.z > 1) {
        if (std::ranges::find(big, thing) != big.end()) continue;
        big.push_back(thing);
      }
      result.push_back(thing);
    }
  }
  return result;
}

// The ability of the pawn's primary's CompEquippableAbility
// (Pawn_EquipmentTracker.Primary.TryGetComp<CompEquippableAbility>()
// .AbilityForReading), or null.
const AbilityState* equipment_ability(const Pawn& pawn) {
  const Thing* weapon = primary(pawn);
  if (weapon == nullptr || !weapon->equippable_ability.has_value()) return nullptr;
  return &*weapon->equippable_ability;
}

AbilityState* equipment_ability(Pawn& pawn) {
  return const_cast<AbilityState*>(equipment_ability(static_cast<const Pawn&>(pawn)));
}

// Ability.WarmupTick: a warmup whose target the ability can no longer apply
// on is interrupted (Stance_Warmup.Interrupt), the verb reset and the
// pre-cast actions dropped; otherwise each pre-cast action whose
// ticksAwayFromCast reaches the warmup's ticks left runs, from the last to
// the first, and leaves the list.
void warmup_tick(World& world, Pawn& pawn, AbilityState& ability) {
  const VerbRef ref = ability_verb_ref(pawn, ability);
  const Stance& stance = pawn.combat.stance;
  const bool warming_up = stance.kind == StanceKind::Warmup && stance.verb == ref;
  if (!warming_up) return;
  if (ability.def->target_world_cell) throw std::logic_error("world-target abilities are outside a fight");
  if (!can_apply_on(world, pawn, ability, ability.verb.current_target) && ability.def->target_required) {
    // Stance_Warmup.Interrupt: Stance_Busy.Expire, Mobile while current.
    detail::set_stance(world, pawn, Stance{});
    detail::reset_verb(ability.verb);
    ability.pre_cast_actions.clear();
    return;
  }
  const int id = ability.id;
  const int ticks_left = stance.ticks_left;
  for (std::size_t i = ability.pre_cast_actions.size(); i-- > 0;) {
    AbilityState* self = find_ability(pawn, id);
    if (self == nullptr || i >= self->pre_cast_actions.size()) return;
    const AbilityPreCast action = self->pre_cast_actions[i];
    if (action.ticks_away_from_cast < ticks_left) continue;
    const AbilityCompProperties& comp = *self->def->comps[static_cast<std::size_t>(action.comp_index)];
    detail::effect_pre_cast(world, pawn, *self, comp, self->verb.current_target, self->verb.current_destination);
    self = find_ability(pawn, id);
    if (self != nullptr && i < self->pre_cast_actions.size()) {
      self->pre_cast_actions.erase(self->pre_cast_actions.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }
}

// Ability.CooldownTick.
void cooldown_tick(World& world, Pawn& pawn, AbilityState& ability) {
  if (!ability.in_cooldown || !can_cooldown(pawn, ability) || cooldown_ticks_remaining(world, ability) > 0) return;
  ability.in_cooldown = false;
  if (uses_charges(ability) && ability.def->cooldown_per_charge) {
    ability.charges = std::min(ability.charges + 1, ability.max_charges);
    if (ability.charges < ability.max_charges) {
      Rand rand = detail::open_stream(world, pawn, rng::kAbility);
      start_cooldown(world, ability, ability.def->cooldown_ticks_range.random_in_range(rand));
    }
  }
  // The letters and messages are presentation.
}

// Ability.PreActivate.
void pre_activate(World& world, Pawn& pawn, AbilityState& ability, Rand& rand) {
  if (uses_charges(ability)) --ability.charges;
  if (has_cooldown(ability)) {
    if (ability.def->group_def != nullptr) {
      const int ticks = ability.def->override_group_cooldown ? ability.def->cooldown_ticks_range.random_in_range(rand)
                                                             : ability.def->group_def->cooldown_ticks;
      // Notify_GroupStartedCooldown for every ability of the group; the
      // ideoligion's rituals are outside a fight.
      for (AbilityState* other : all_abilities_for_reading(pawn)) {
        if (other->def->group_def == ability.def->group_def) start_cooldown(world, *other, ticks);
      }
    } else if (uses_charges(ability)) {
      if (ability.def->cooldown_per_charge) {
        if (ability.charges < ability.max_charges && cooldown_ticks_remaining(world, ability) == 0) {
          start_cooldown(world, ability, ability.def->cooldown_ticks_range.random_in_range(rand));
        }
      } else if (ability.charges <= 0) {
        start_cooldown(world, ability, ability.def->cooldown_ticks_range.random_in_range(rand));
      }
    } else {
      start_cooldown(world, ability, ability.def->cooldown_ticks_range.random_in_range(rand));
    }
  }
  // Pawn_EquipmentTracker.Notify_AbilityUsed: the primary's own ability
  // tells its CompEquippableAbility (UsedOnce), which only a reloadable comp
  // with replenishAfterCooldown answers (no weapon of the game that reaches a
  // fight sets it). The battle log and the warmup motes are presentation.
  if (&ability == equipment_ability(pawn)) {
    const auto* reloadable = primary(pawn)->def->comp_properties<CompProperties_EquippableAbilityReloadable>();
    if (reloadable != nullptr && reloadable->replenish_after_cooldown && ability.charges == 0) {
      throw std::logic_error("CompEquippableAbilityReloadable.UsedOnce's replenish after cooldown is deferred");
    }
  }
}

}  // namespace

// ---- Verb integration --------------------------------------------------------

namespace detail {

// RimWorld.TargetingParameters.CanTarget(TargetInfo) without a validator,
// onlyTargetFactions or targetSpecificThing (runtime members no ability
// sets). A mech corpse can be targeted by the resurrection ability.
bool can_target(const World& world, const TargetingParameters& params, LocalTarget target) {
  if (target.thing == nullptr) return params.can_target_locations;
  const Thing& thing = *target.thing;
  const ThingDef& def = *thing.def;
  if (params.never_target_doors && def.is_door()) return false;
  if (params.only_target_damaged_things) unmodelled_targeting("onlyTargetDamagedThings");
  if (params.only_target_flammables && !flammable_now(world, thing)) return false;
  if (params.must_be_selectable) unmodelled_targeting("mustBeSelectable");
  if (params.only_target_colonists_or_prisoners && def.category != ThingCategory::Pawn) return false;
  if (params.only_target_colonists_or_prisoners_or_slaves && def.category != ThingCategory::Pawn) return false;
  if (params.only_target_doors && !def.is_door()) return false;
  if (thing.kind == ThingKind::Corpse) return params.can_target_corpses || params.only_target_corpses;
  if (params.only_target_corpses) return false;
  if (params.can_target_fires && def.def_name == "Fire") return true;
  if (params.can_target_pawns && def.category == ThingCategory::Pawn) {
    const Pawn& pawn = *as_pawn(thing);
    if (pawn.downed()) {
      if (params.never_target_incapacitated) return false;
    } else if (params.only_target_incapacitated_pawns) {
      return false;
    }
    const RaceProperties& race = race_props(pawn);
    if (non_humanlike_or_wild_man(pawn)) {
      if (pawn.faction != kNoFaction && race.is_mechanoid()) {
        if (!params.can_target_mechs) return false;
        if (params.only_repairable_mechs) unmodelled_targeting("onlyRepairableMechs");
      } else if (!params.can_target_animals) {
        return false;
      }
    }
    if (!non_humanlike_or_wild_man(pawn) && !params.can_target_humans) return false;
    if (!params.can_target_entities && race.is_anomaly_entity()) return false;
    if (!params.can_target_subhumans && is_subhuman(pawn)) return false;
    if (params.only_target_controlled_pawns && !is_colonist_player_controlled(world, pawn)) return false;
    if (params.only_target_colonists && (!is_colonist(world, pawn) || pawn.host_faction != kNoFaction)) return false;
    if (params.only_target_prisoners_of_colony && !is_prisoner_of_colony(world, pawn)) return false;
    if (params.only_target_colonists_or_prisoners && !is_colonist_player_controlled(world, pawn) &&
        !is_prisoner_of_colony(world, pawn)) {
      return false;
    }
    if (params.only_target_colonists_or_prisoners_or_slaves && !is_colonist_player_controlled(world, pawn) &&
        !is_prisoner_of_colony(world, pawn) && !is_slave_of_colony(world, pawn)) {
      return false;
    }
    if (params.only_target_colonists_or_prisoners_or_slaves_allow_minor_mental_breaks) {
      if (!is_prisoner_of_colony(world, pawn) && !is_slave_of_colony(world, pawn) &&
          (!is_colonist(world, pawn) || (pawn.host_faction != kNoFaction && !pawn.is_slave()))) {
        return false;
      }
      const MentalStateDef* state = pawn.mental_state_def();
      if (state != nullptr && state->is_aggro()) return false;
    }
    if (params.only_target_psychic_sensitive &&
        require_stats(world).stat_value(pawn, world.pack().get<StatDef>("PsychicSensitivity"), true) <= 0.0f) {
      return false;
    }
    if (params.never_target_hostile_faction && !is_prisoner_of_colony(world, pawn) && !is_slave_of_colony(world, pawn)) {
      // Pawn.HomeFaction: the faction for a free pawn.
      const Faction* home = world.find_faction(pawn.faction);
      if (home != nullptr && hostile_to(home, world.player_faction())) return false;
    }
    if (params.only_target_same_ideo) unmodelled_targeting("onlyTargetSameIdeo");
    if (!params.can_target_bloodfeeders && is_bloodfeeder(world, pawn)) return false;
    return true;
  }
  if (params.can_target_buildings && def.category == ThingCategory::Building) {
    if (params.map_object_targets_must_be_auto_attackable && !(def.building.has_value() && def.building->is_targetable)) {
      return false;
    }
    if (params.only_target_things_affecting_regions && !def.affects_regions()) return false;
    return true;
  }
  if (params.can_target_plants && def.category == ThingCategory::Plant) {
    if (params.only_target_anima_trees) unmodelled_targeting("onlyTargetAnimaTrees");
    return true;
  }
  if (params.can_target_items) {
    if (params.map_object_targets_must_be_auto_attackable && !def.is_auto_attackable_map_object) return false;
    if (params.thing_category == ThingCategory::None || params.thing_category == def.category) return true;
  }
  return false;
}


AbilityState* ability_of_verb(Pawn& pawn, VerbRef ref) {
  if (ref.source != VerbSource::Ability || ref.owner != pawn.id) return nullptr;
  return find_ability(pawn, ref.ability_id);
}

const AbilityState* ability_of_verb(const Pawn& pawn, VerbRef ref) {
  if (ref.source != VerbSource::Ability || ref.owner != pawn.id) return nullptr;
  return find_ability(pawn, ref.ability_id);
}

VerbDefinition ability_verb_definition(const Pawn& pawn, const AbilityState& ability) {
  VerbDefinition definition;
  definition.ref = ability_verb_ref(pawn, ability);
  definition.properties = &verb_props(ability);
  return definition;
}

bool supported_ability_verb_class(const VerbProperties& properties) {
  return properties.verb_class == "Verb_CastAbility" || properties.verb_class == "Verb_CastPsycast" ||
         properties.verb_class == "Verb_AbilityShoot" || properties.verb_class == "Verb_AbilityShootCE" ||
         properties.verb_class == "Verb_EntitySkip" ||
         is_jump_ability_verb(properties) || is_touch_ability_verb(properties);
}

bool is_jump_ability_verb(const VerbProperties& properties) {
  return properties.verb_class == "Verb_CastAbilityJump" || properties.verb_class == "Verb_CastAbilityConsumeLeap";
}

bool is_touch_ability_verb(const VerbProperties& properties) {
  return properties.verb_class == "Verb_CastAbilityTouch";
}

bool try_cast_shot_ability(World& world, Pawn& caster, const VerbDefinition& definition) {
  AbilityState* ability = ability_of_verb(caster, definition.ref);
  if (ability == nullptr) return false;
  // Verb_AbilityShoot.TryCastShot fires a normal projectile. It bypasses Ability.Activate
  // and only starts the cooldown after the shot succeeds.
  if (definition.properties->launches_projectile()) {
    const bool fired = definition.properties->is_ce_launch_verb()
                           ? ce::try_cast_shot(world, caster, definition)
                           : try_cast_shot_launch_projectile(world, caster, definition.ref);
    if (fired) {
      Rand rand = open_stream(world, caster, rng::kAbility);
      start_cooldown(world, *ability, ability->def->cooldown_ticks_range.random_in_range(rand));
    }
    return fired;
  }
  const LocalTarget target = ability->verb.current_target;
  const LocalTarget destination = ability->verb.current_destination;
  const bool jump = is_jump_ability_verb(verb_props(*ability));
  const bool activated = activate(world, caster, *ability, target, destination);
  if (!jump || !activated) return activated;
  // Verb_CastAbilityConsumeLeap overrides JumpFlyerDef and acts on its original target on landing.
  const bool consume = definition.properties->verb_class == "Verb_CastAbilityConsumeLeap";
  const auto& flyer = world.pack().get<ThingDef>(consume ? "PawnFlyer_ConsumeLeap" : "PawnFlyer");
  return do_jump(world, caster, target, nullptr, &flyer);
}

void ability_cast_starting_without_warmup(World& world, Pawn& caster, VerbRef ref) {
  if (AbilityState* ability = ability_of_verb(caster, ref)) ability->last_cast_tick = world.tick();
}

void ability_cast_started(World& world, Pawn& caster, VerbRef ref, LocalTarget target) {
  const AbilityState* ability = ability_of_verb(caster, ref);
  if (ability == nullptr || !ability->def->stun_target_while_casting) return;
  const float warmup = verb_props(*ability).warmup_time;
  if (!(warmup > 0.0f) || target.thing == nullptr) return;
  Pawn* target_pawn = as_pawn(*target.thing);
  if (target_pawn == nullptr || target_pawn == &caster) return;
  combat::stun_for(*target_pawn, ticks::seconds_to_ticks(warmup));
}

bool warmup_keeps_target_shield_displayed(const Pawn& caster, VerbRef ref) {
  const AbilityState* ability = ability_of_verb(caster, ref);
  return ability == nullptr || ability->def->hostile;
}

}  // namespace detail

// ---- Pawn_AbilityTracker -----------------------------------------------------

void gain_ability(Pawn& pawn, const AbilityDef& def) {
  if (get_ability(pawn, def) != nullptr) return;
  const VerbProperties& properties = def.verb();
  AbilityTrackerState& tracker = pawn.combat.abilities;
  // AbilityUtility.MakeAbility and Ability.Initialize.
  AbilityState ability;
  ability.id = tracker.next_ability_id++;
  ability.def = &def;
  for (const auto& comp : def.comps) {
    if (comp->comp == AbilityCompClass::ResurrectMech) ability.resurrection_charges = 30;
  }
  ability.verb.ref = VerbRef{pawn.id, VerbSource::Ability, 0, -1, ability.id};
  ability.verb.verb_props_index = 0;
  ability.verb.is_melee_attack = properties.is_melee_attack();
  if (properties.is_ce_launch_verb()) ability.verb.ce.emplace();
  if (def.charges > 0) {
    ability.max_charges = def.charges;
    ability.charges = def.charges;
  }
  tracker.abilities.push_back(std::move(ability));
}

void remove_ability(Pawn& pawn, const AbilityDef& def) {
  std::vector<AbilityState>& abilities = pawn.combat.abilities.abilities;
  const auto it = std::ranges::find_if(abilities, [&](const AbilityState& ability) { return ability.def == &def; });
  if (it != abilities.end()) abilities.erase(it);
}

AbilityState* get_ability(Pawn& pawn, const AbilityDef& def) {
  for (AbilityState& ability : pawn.combat.abilities.abilities) {
    if (ability.def == &def) return &ability;
  }
  return nullptr;
}

const AbilityState* get_ability(const Pawn& pawn, const AbilityDef& def) {
  for (const AbilityState& ability : pawn.combat.abilities.abilities) {
    if (ability.def == &def) return &ability;
  }
  return nullptr;
}

AbilityState* find_ability(Pawn& pawn, int ability_id) {
  return const_cast<AbilityState*>(find_ability(static_cast<const Pawn&>(pawn), ability_id));
}

const AbilityState* find_ability(const Pawn& pawn, int ability_id) {
  for (const AbilityState& ability : pawn.combat.abilities.abilities) {
    if (ability.id == ability_id) return &ability;
  }
  const AbilityState* equipped = equipment_ability(pawn);
  if (equipped != nullptr && equipped->id == ability_id) return equipped;
  return nullptr;
}

void notify_equipped(Pawn& pawn, Thing& equipment) {
  // Pawn_EquipmentTracker.Notify_EquipmentAdded: the weapon's verbs take the
  // pawn as their caster, which a Combat Extended weapon's
  // CompAmmoUser.Wielder reads.
  equipment.verb_caster = &pawn;
  if (!equipment.equippable_ability.has_value()) return;
  // CompEquippableAbility.Notify_Equipped: the ability's pawn and its verb's
  // caster become the holder (an Ability's id is global in the game and
  // numbered per pawn in the sim, so it takes the holder's next one).
  AbilityState& ability = *equipment.equippable_ability;
  ability.id = pawn.combat.abilities.next_ability_id++;
  ability.verb.ref = VerbRef{pawn.id, VerbSource::Ability, 0, -1, ability.id};
  ability.verb.verb_props_index = 0;
  ability.verb.is_melee_attack = ability.def->verb().is_melee_attack();
}

namespace {

// The sources of AllAbilitiesForReading the sim leaves out throw when they
// would give an ability, and the primary's CompEquippableAbility must have
// been given to the pawn; returns that ability, or null.
const AbilityState* checked_equipment_ability(const Pawn& pawn) {
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (!hediff.def->abilities.empty()) {
      throw std::logic_error("the abilities of hediff " + hediff.def->def_name + " (Hediff.AllAbilitiesForReading) are deferred");
    }
  }
  const AbilityState* equipped = equipment_ability(pawn);
  if (equipped != nullptr && equipped->id < 0) {
    throw std::logic_error(describe(*primary(pawn)) + " was equipped without notify_equipped (CompEquippable.Notify_Equipped)");
  }
  for (const Thing* apparel : pawn.apparel) {
    if (apparel->def->apparel.has_value() && !apparel->def->apparel->abilities.empty()) {
      throw std::logic_error("the abilities of apparel " + apparel->def->def_name +
                             " (Apparel.AllAbilitiesForReading) are deferred");
    }
  }
  return equipped;
}

// An ability whose AbilityTick changes nothing: its verb is not bursting, it
// is not cooling down, and it neither casts now (a warmup holds its verb, or
// its casting job runs) nor did on the last tick.
bool idle(const Pawn& pawn, const AbilityState& ability) {
  return ability.verb.state != VerbState::Bursting && !ability.in_cooldown && !ability.was_casting_on_prev_tick &&
         !casting(pawn, ability);
}

}  // namespace

std::vector<const AbilityState*> all_abilities_for_reading(const Pawn& pawn) {
  std::vector<const AbilityState*> result;
  result.reserve(pawn.combat.abilities.abilities.size());
  for (const AbilityState& ability : pawn.combat.abilities.abilities) result.push_back(&ability);
  // The primary's CompEquippableAbility.
  if (const AbilityState* equipped = checked_equipment_ability(pawn)) result.push_back(equipped);
  // Pawn_AbilityTracker.AllAbilitiesForReading applies this after collecting all sources.
  if (pawn.mutant != nullptr && !pawn.mutant->ability_whitelist.empty()) {
    const auto& allowed = pawn.mutant->ability_whitelist;
    std::erase_if(result, [&](const AbilityState* a) { return std::ranges::find(allowed, a->def) == allowed.end(); });
  }
  dotnet::sort(result, [](const AbilityState* a, const AbilityState* b) {
    const int category_a = a->def->category != nullptr ? a->def->category->display_order : 0;
    const int category_b = b->def->category != nullptr ? b->def->category->display_order : 0;
    if (category_a != category_b) return dotnet::compare_to(category_a, category_b);
    if (a->def->display_order != b->def->display_order) {
      return dotnet::compare_to(a->def->display_order, b->def->display_order);
    }
    return dotnet::compare_to(a->def->level, b->def->level);
  });
  return result;
}

std::vector<AbilityState*> all_abilities_for_reading(Pawn& pawn) {
  const std::vector<const AbilityState*> sorted = all_abilities_for_reading(static_cast<const Pawn&>(pawn));
  std::vector<AbilityState*> result;
  result.reserve(sorted.size());
  for (const AbilityState* ability : sorted) result.push_back(const_cast<AbilityState*>(ability));
  return result;
}

std::vector<AbilityState*> ai_castable_abilities(World& world, Pawn& pawn, LocalTarget target, bool offensive) {
  std::vector<AbilityState*> result;
  for (AbilityState* ability : all_abilities_for_reading(pawn)) {
    if (ability->def->ai_is_offensive != offensive) continue;
    if (ai_can_target_now(world, pawn, *ability, target) || ai_can_target_now(world, pawn, *ability, LocalTarget(&pawn))) {
      result.push_back(ability);
    }
  }
  return result;
}

void abilities_tick(World& world, Pawn& pawn) {
  // A tick in which every ability is idle changes nothing, so the list is
  // only sorted when one acts.
  const AbilityState* equipped = checked_equipment_ability(pawn);
  const auto is_idle = [&](const AbilityState& ability) { return idle(pawn, ability); };
  if (std::ranges::all_of(pawn.combat.abilities.abilities, is_idle) && (equipped == nullptr || is_idle(*equipped))) {
    return;
  }
  // AllAbilitiesForReading is read again for each index; a tick changes no
  // ability's place in it.
  const std::vector<const AbilityState*> abilities = all_abilities_for_reading(static_cast<const Pawn&>(pawn));
  for (const AbilityState* ability : abilities) {
    const int id = ability->id;
    // Ability.AbilityTick: VerbTracker.VerbsTick, which does nothing for a
    // verb that is not bursting.
    if (ability->verb.state == VerbState::Bursting) detail::verb_tick(world, pawn, ability_verb_ref(pawn, *ability));
    AbilityState* self = find_ability(pawn, id);
    if (self == nullptr) continue;
    // The fleck emissions, motes, effecters, casting effecters and sounds
    // are presentation. No vanilla AbilityComp overrides CompTick, and
    // CompAbilityEffect_FireBurst's CompTickInterval throws fuel flecks.
    warmup_tick(world, pawn, *self);
    cooldown_tick(world, pawn, *self);
    const bool now_casting = casting(pawn, *self);
    if (self->was_casting_on_prev_tick && !now_casting) self->last_cast_tick = world.tick();
    self->was_casting_on_prev_tick = now_casting;
  }
}

// ---- Ability -----------------------------------------------------------------

VerbRef ability_verb_ref(const Pawn& pawn, const AbilityState& ability) {
  return VerbRef{pawn.id, VerbSource::Ability, 0, -1, ability.id};
}

int cooldown_ticks_remaining(const World& world, const AbilityState& ability) {
  return ability.in_cooldown ? std::max(ability.cooldown_end_tick - world.tick(), 0) : 0;
}

bool has_cooldown(const AbilityState& ability) {
  const AbilityDef& def = *ability.def;
  if (!(def.cooldown_ticks_range == IntRange{0, 0}) || (def.group_def != nullptr && def.group_def->cooldown_ticks > 0)) {
    return true;
  }
  return def.has_externally_handled_cooldown;
}

bool on_cooldown(const AbilityState& ability) { return has_cooldown(ability) && ability.in_cooldown; }

bool uses_charges(const AbilityState& ability) { return ability.max_charges > 0; }

bool can_cooldown(const Pawn& pawn, const AbilityState& ability) {
  if (!has_cooldown(ability)) return false;
  if (ability.def->wait_for_job_end) return cur_job_def(pawn) != ability.def->job_def;
  return true;
}

bool casting(const Pawn& pawn, const AbilityState& ability) {
  const VerbRef ref = ability_verb_ref(pawn, ability);
  // Verb.WarmingUp: the warmup stance holds the verb.
  if (pawn.combat.stance.kind == StanceKind::Warmup && pawn.combat.stance.verb == ref) return true;
  // JobDriver_CastAbilityWorld is a world map cast, outside a fight. The
  // def's read goes through Pawn.CurJobDef, null for a cleared job.
  const JobDef* def = cur_job_def(pawn);
  return def != nullptr && def->ability_casting && pawn.ai.cur_job->ability == ability.id;
}

bool can_cast(const World& world, const Pawn& pawn, const AbilityState& ability) {
  // Ability.CanCast.
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    if (!detail::comp_can_cast(ability, *comp)) return false;
  }
  if (ability.in_cooldown) {
    if (!(ability.def->cooldown_per_charge && ability.charges > 0)) return false;
  } else if (uses_charges(ability)) {
    if (ability.charges <= 0) return false;
  }
  // The pocket map, vacuum and planet layer rules: the sim's maps are surface
  // maps with air.
  if (!ability.def->is_psycast()) return true;
  // Psycast.CanCast.
  const AbilityDef& def = *ability.def;
  if (def.entropy_gain() > kFloatEpsilon) {
    if (health::psylink_level(pawn) < def.level && def.level > 0) return false;
    return !health::would_overflow_entropy(world, pawn, def.entropy_gain());
  }
  return !(def.psyfocus_cost() > health::current_psyfocus(pawn) + health::kPsyfocusCostTolerance);
}

bool can_queue_cast(const World& world, const Pawn& pawn, const AbilityState& ability) {
  if (!can_cast(world, pawn, ability)) return false;
  // Pawn.jobs exists for every pawn the sim thinks for.
  const VerbRef ref = ability_verb_ref(pawn, ability);
  const auto same_for_queueing = [&](const Job& job) {
    if (job.verb_to_use == ref) return true;
    if (ability.def->group_def != nullptr && job.ability >= 0) {
      const AbilityState* other = find_ability(pawn, job.ability);
      return other != nullptr && other->def->group_def == ability.def->group_def;
    }
    return false;
  };
  int count = 0;
  const auto counts = [&](const Job& job) {
    if (!same_for_queueing(job)) return true;
    ++count;
    return uses_charges(ability) && count < ability.charges;
  };
  if (pawn.ai.cur_job && !counts(*pawn.ai.cur_job)) return false;
  for (const QueuedJob& queued : pawn.ai.job_queue) {
    const Job* job = queued_job(world, queued, "Ability.CanQueueCast");
    if (job == nullptr || !counts(*job)) return false;
  }
  return true;
}

bool can_apply_on(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target) {
  // Ability.CanApplyOn reads the effectComps field, which the game fills on
  // the first EffectComps read; every cast path of a suite ability reads
  // EffectComps before it (the targeter, AICanTargetNow's comps, the cast
  // job's start), so the sim always runs the comps.
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    detail::require_modelled_comp(*ability.def, *comp);
    if (!detail::effect_can_apply_on(world, pawn, ability, *comp, target, LocalTarget::invalid())) return false;
  }
  const VerbProperties& properties = verb_props(ability);
  if (!properties.targetable && properties.target_params.can_target_self) return target.thing == &pawn;
  return true;
}

bool can_target_with_ability(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target,
                             bool require_ready) {
  return detail::can_target(world, verb_props(ability).target_params, target) &&
         can_apply_on(world, pawn, ability, target) &&
         (!require_ready || ai_can_target_now(world, pawn, ability, target));
}

bool ai_can_target_now(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target) {
  if (!ability.def->ai_can_use || !can_cast(world, pawn, ability)) return false;
  if (!can_apply_on(world, pawn, ability, target)) return false;
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    if (!detail::effect_ai_can_target_now(world, pawn, ability, *comp, target)) return false;
  }
  return true;
}

LocalTarget ai_get_aoe_target(World& world, Pawn& pawn, const AbilityState& ability) {
  if (!ability.def->ai_search_aoe_for_targets) return LocalTarget::invalid();
  const float range = effective_range(world, pawn, ability);
  for (Thing* thing : radial_distinct_things_around(world.map(), pawn.position, range)) {
    if (!valid_aoe_affected_target(world, pawn, ability, *thing)) continue;
    bool all = true;
    for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
      if (!detail::effect_ai_can_target_now(world, pawn, ability, *comp, LocalTarget(thing))) {
        all = false;
        break;
      }
    }
    if (all) return LocalTarget(thing);
  }
  return LocalTarget::invalid();
}

std::vector<LocalTarget> affected_targets(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target) {
  std::vector<LocalTarget> result;
  if (ability.def->has_area_of_effect() && ability.def->can_use_aoe_to_get_targets) {
    for (Thing* thing : radial_distinct_things_around(world.map(), target.cell_of(), ability.def->effect_radius())) {
      if (valid_aoe_affected_target(world, pawn, ability, *thing)) result.emplace_back(thing);
    }
    return result;
  }
  result.push_back(target);
  return result;
}

float final_psyfocus_cost(const AbilityState& ability, LocalTarget target) {
  if (ability.def->any_comp_overrides_psyfocus_cost()) {
    throw std::logic_error("ability " + ability.def->def_name +
                           " has a comp that overrides its psyfocus cost (CompProperties_AbilityStopMentalState), "
                           "which the sim does not model");
  }
  return ability.def->psyfocus_cost();
}

float effective_range(World& world, const Pawn& pawn, const AbilityState& ability) {
  return detail::effective_range(world, pawn, detail::ability_verb_definition(pawn, ability));
}

int warmup_ticks(World& world, const Pawn& pawn, const AbilityState& ability) {
  const float warmup = detail::warmup_time(world, detail::ability_verb_definition(pawn, ability));
  if (!(warmup > 0.0f)) return 0;
  const float aiming_delay =
      require_stats(world).stat_value(pawn, stats::StatDefOf::of(world.pack()).aiming_delay_factor, true);
  return ticks::seconds_to_ticks(warmup * aiming_delay);
}

float effect_duration_seconds(const World& world, const Pawn& caster, const AbilityDef& def) {
  return require_stats(world).stat_value_ability(def, world.pack().get<StatDef>("Ability_Duration"), &caster);
}

void start_cooldown(const World& world, AbilityState& ability, int ticks) {
  ability.in_cooldown = true;
  ability.cooldown_end_tick = world.tick() + ticks;
  ability.cooldown_duration = ticks;
  if (!ability.def->cooldown_per_charge) ability.charges = ability.max_charges;
}

bool activate(World& world, Pawn& pawn, AbilityState& ability, LocalTarget target, LocalTarget destination) {
  const int id = ability.id;
  const AbilityDef& def = *ability.def;
  if (def.is_psycast()) {
    // Psycast.Activate: the neural heat, then the psyfocus; the psycast
    // flecks and sounds are presentation.
    if (def.entropy_gain() > kFloatEpsilon && !health::try_add_entropy(world, pawn, def.entropy_gain())) return false;
    const float cost = final_psyfocus_cost(ability, target);
    if (cost > kFloatEpsilon) health::offset_psyfocus_directly(pawn, -cost);
  }
  Rand rand = detail::open_stream(world, pawn, rng::kAbility);
  pre_activate(world, pawn, ability, rand);
  if (world.listener != nullptr) world.listener->ability_activated(world, pawn, def, target, destination);
  if (def.hostile && world.listener != nullptr) world.listener->ability_hostile_activated(world, pawn);
  if (def.comps.empty()) return true;
  for (const Poly<AbilityCompProperties>& comp : def.comps) detail::require_modelled_comp(def, *comp);
  AbilityState* self = find_ability(pawn, id);
  if (self == nullptr) return true;
  for (const LocalTarget& affected : affected_targets(world, pawn, *self, target)) {
    // Psycast.ApplyEffects: a target the psycast cannot reach shows the
    // immune mote instead.
    if (def.is_psycast() && !can_apply_psycast_to(world, *self, affected)) continue;
    for (const Poly<AbilityCompProperties>& comp : def.comps) {
      self = find_ability(pawn, id);
      if (self == nullptr) break;
      detail::effect_apply(world, pawn, *self, *comp, affected, destination, rand);
    }
    if (self == nullptr) break;
  }
  // PostApplied for resurrection creates the effect at the center of the cast.
  if (AbilityState* done = find_ability(pawn, id)) done->pre_cast_actions.clear();
  return true;
}

void ability_started_casting(Pawn& pawn, int ability_id) {
  AbilityState* ability = find_ability(pawn, ability_id);
  if (ability == nullptr) return;
  for (std::size_t i = 0; i < ability->def->comps.size(); ++i) {
    if (const std::optional<int> ticks = detail::effect_pre_cast_ticks(*ability->def->comps[i])) {
      ability->pre_cast_actions.push_back(AbilityPreCast{static_cast<int>(i), *ticks});
    }
  }
}

bool effects_ported(const AbilityDef& def) {
  if (def.verb_properties.has_value() && !detail::supported_ability_verb_class(*def.verb_properties)) return false;
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    if (!detail::effect_ported(*comp)) return false;
  }
  return true;
}

// ---- Targeting and legality ----------------------------------------------------

std::string_view cast_refusal_name(CastRefusal refusal) {
  switch (refusal) {
    case CastRefusal::None: return "none";
    case CastRefusal::CasterUnable: return "caster_unable";
    case CastRefusal::PsychicallyDeaf: return "psychically_deaf";
    case CastRefusal::PsylinkLevelTooLow: return "psylink_level_too_low";
    case CastRefusal::NotEnoughPsyfocus: return "not_enough_psyfocus";
    case CastRefusal::PsyfocusBandTooLow: return "psyfocus_band_too_low";
    case CastRefusal::NeuralHeatLimit: return "neural_heat_limit";
    case CastRefusal::OnCooldown: return "on_cooldown";
    case CastRefusal::NoCharges: return "no_charges";
    case CastRefusal::CompDisabled: return "comp_disabled";
    case CastRefusal::CannotCast: return "cannot_cast";
    case CastRefusal::Deathresting: return "deathresting";
    case CastRefusal::IncapableOfViolence: return "incapable_of_violence";
    case CastRefusal::AlreadyQueued: return "already_queued";
    case CastRefusal::InvalidTarget: return "invalid_target";
    case CastRefusal::OutOfRange: return "out_of_range";
    case CastRefusal::NoLineOfSight: return "no_line_of_sight";
    case CastRefusal::NotApplicable: return "not_applicable";
    case CastRefusal::CompInvalidTarget: return "comp_invalid_target";
    case CastRefusal::BossImmune: return "boss_immune";
    case CastRefusal::CannotApplyOn: return "cannot_apply_on";
    case CastRefusal::InvalidDestination: return "invalid_destination";
    case CastRefusal::InvalidJumpTarget: return "invalid_jump_target";
  }
  return "unknown";
}

bool jump_ability(const AbilityState& ability) { return detail::is_jump_ability_verb(verb_props(ability)); }

bool jump_target_valid(World& world, Pawn& pawn, const AbilityState& ability, Cell cell) {
  if (!jump_ability(ability)) throw std::logic_error(ability.def->def_name + " is not a jump ability");
  return ability_can_hit_target(world, pawn, ability, LocalTarget(cell)) && valid_jump_target(world, &pawn, cell);
}

bool needs_destination(const AbilityState& ability) {
  return detail::selected_destination_comp(*ability.def) != nullptr;
}

CastRefusal validate_target(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target) {
  if (detail::is_touch_ability_verb(verb_props(ability))) {
    // Verb_CastAbilityTouch.ValidateTarget replaces the base: IsApplicableTo
    // (true) and the effect comps' Valid, with no range and no reach test
    // (the casting job walks to the target).
    for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
      detail::require_modelled_comp(*ability.def, *comp);
      if (!detail::effect_valid(world, pawn, ability, *comp, target)) return CastRefusal::CompInvalidTarget;
    }
    return CastRefusal::None;
  }
  // Verb_CastAbility.ValidateTarget.
  const detail::VerbDefinition definition = detail::ability_verb_definition(pawn, ability);
  if (detail::effective_range(world, pawn, definition) > 0.0f) {
    if (!ability_can_hit_target(world, pawn, ability, target)) {
      return out_of_range(world, pawn, definition, target) ? CastRefusal::OutOfRange : CastRefusal::NoLineOfSight;
    }
  } else {
    // Pawn.CanReach(target, Touch, NormalMaxDanger) needs ai's reachability;
    // the one suite ability without a range casts through
    // Verb_CastAbilityTouch, which has no such test.
    throw std::logic_error("ability " + ability.def->def_name + " has no range: Verb_CastAbility.ValidateTarget's "
                           "reach test is deferred");
  }
  // Verb_CastPsycast.IsApplicableTo: an ability without area of effect needs
  // CanApplyPsycastTo.
  const bool psycast_verb = verb_props(ability).verb_class == "Verb_CastPsycast";
  if (psycast_verb && !ability.def->has_area_of_effect() && !can_apply_psycast_to(world, ability, target)) {
    return CastRefusal::NotApplicable;
  }
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    detail::require_modelled_comp(*ability.def, *comp);
    if (!detail::effect_valid(world, pawn, ability, *comp, target)) return CastRefusal::CompInvalidTarget;
  }
  if (!psycast_verb) return CastRefusal::None;
  // Verb_CastPsycast.ValidateTarget after the base.
  bool all_can_target_bosses = true;
  for (const Poly<AbilityCompProperties>& comp : ability.def->comps) {
    const auto* effect = comp->as<CompProperties_AbilityEffect>();
    if (effect != nullptr && !effect->can_target_bosses) all_can_target_bosses = false;
  }
  const Pawn* target_pawn = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
  if (!all_can_target_bosses && target_pawn != nullptr && kind_def_of(*target_pawn).is_boss) {
    return CastRefusal::BossImmune;
  }
  if (health::psychic_sensitivity(world, pawn) < kFloatEpsilon) return CastRefusal::PsychicallyDeaf;
  const AbilityDef& def = *ability.def;
  if (def.entropy_gain() > kFloatEpsilon) {
    const float queued_entropy = total_entropy_from_queued_psycasts(world, pawn);
    if (!std::isfinite(queued_entropy) ||
        health::would_overflow_entropy(world, pawn, def.entropy_gain() + queued_entropy)) {
      return CastRefusal::NeuralHeatLimit;
    }
  }
  const float cost = final_psyfocus_cost(ability, target);
  const float total = cost + total_psyfocus_cost_of_queued_psycasts(world, pawn);
  if (!std::isfinite(total) ||
      (cost > kFloatEpsilon && total > health::current_psyfocus(pawn) + health::kPsyfocusCostTolerance)) {
    return CastRefusal::NotEnoughPsyfocus;
  }
  return CastRefusal::None;
}

bool destination_valid(World& world, Pawn& pawn, const AbilityState& ability, LocalTarget target,
                       LocalTarget destination) {
  const CompProperties_EffectWithDest* dest = detail::selected_destination_comp(*ability.def);
  if (dest == nullptr) return true;
  return detail::destination_can_hit(world, pawn, *dest, target, destination);
}

CastRefusal cast_refusal(World& world, Pawn& pawn, int ability_id, LocalTarget target, LocalTarget destination) {
  // The player's path: Command_Ability.DisabledCheck (Psycast.GizmoDisabled,
  // which repeats Command_Psycast's checks), the targeter's pick and
  // ValidateTarget, OrderForceTarget, the destination for a dual-target
  // ability, then Ability.QueueCastingJob.
  const AbilityState* found = find_ability(pawn, ability_id);
  if (found == nullptr || pawn.dead() || pawn.downed() || !pawn.spawned) return CastRefusal::CasterUnable;
  const AbilityState& ability = *found;
  const AbilityDef& def = *ability.def;
  for (const Poly<AbilityCompProperties>& comp : def.comps) detail::require_modelled_comp(def, *comp);

  if (def.is_psycast()) {
    // Psycast.GizmoDisabled.
    if (health::psychic_sensitivity(world, pawn) < kFloatEpsilon) return CastRefusal::PsychicallyDeaf;
    const float queued_cost = total_psyfocus_cost_of_queued_psycasts(world, pawn);
    if (def.level > 0 && health::psylink_level(pawn) < def.level) return CastRefusal::PsylinkLevelTooLow;
    if (def.psyfocus_cost() + queued_cost > health::current_psyfocus(pawn) + health::kPsyfocusCostTolerance) {
      return CastRefusal::NotEnoughPsyfocus;
    }
    if (def.level > health::max_ability_level(pawn)) return CastRefusal::PsyfocusBandTooLow;
    if (def.entropy_gain() > kFloatEpsilon) {
      const float queued_entropy = total_entropy_from_queued_psycasts(world, pawn);
      if (!std::isfinite(queued_entropy) ||
          health::would_overflow_entropy(world, pawn, def.entropy_gain() + queued_entropy)) {
        return CastRefusal::NeuralHeatLimit;
      }
    }
  }
  // Ability.GizmoDisabled. The lord's AbilityAllowed binds only ritual lords;
  // the undrafted rule is the player's command bar, which a controller does
  // not use (it orders the cast as the Attack command orders a shot).
  if (can_cooldown(pawn, ability) && on_cooldown(ability) && (!def.cooldown_per_charge || ability.charges == 0)) {
    return CastRefusal::OnCooldown;
  }
  if (uses_charges(ability) && ability.charges <= 0) return CastRefusal::NoCharges;
  for (const Poly<AbilityCompProperties>& comp : def.comps) {
    if (detail::comp_gizmo_disabled(world, pawn, *comp)) return CastRefusal::CompDisabled;
  }
  if (ability.verb.state == VerbState::Bursting || !can_cast(world, pawn, ability)) return CastRefusal::CannotCast;
  if (is_baby(pawn)) return CastRefusal::CasterUnable;
  if (deathresting(world, pawn)) return CastRefusal::Deathresting;
  if (def.caster_must_be_capable_of_violence && work_tag_is_disabled(pawn, WorkTags::Violent)) {
    return CastRefusal::IncapableOfViolence;
  }
  if (!can_queue_cast(world, pawn, ability)) return CastRefusal::AlreadyQueued;

  // Command_Ability.ProcessInput: an ability that needs no target casts on
  // the caster.
  if (!def.target_required) target = LocalTarget(&pawn);
  if (def.target_world_cell) throw std::logic_error("world-target abilities are outside a fight");
  // Targeter.CurrentTargetUnderMouse: what the verb's parameters let the
  // player pick, never the caster unless it can target itself.
  if (!target.is_valid() || (target.thing != nullptr && !target.thing->spawned)) return CastRefusal::InvalidTarget;
  if (target.thing == &pawn && !verb_props(ability).target_params.can_target_self) return CastRefusal::InvalidTarget;
  // GenUI.TargetsAt: a psychologically invisible pawn is offered only to a
  // caster of its own faction (the cell under it stays targetable).
  if (const Pawn* target_pawn = target.thing != nullptr ? as_pawn(*target.thing) : nullptr;
      target_pawn != nullptr && invisible_untargetable_by(world, pawn, *target_pawn)) {
    return CastRefusal::InvalidTarget;
  }
  if (def.target_required && !detail::can_target(world, verb_props(ability).target_params, target)) {
    return CastRefusal::InvalidTarget;
  }
  if (def.target_required && detail::is_jump_ability_verb(verb_props(ability))) {
    // Verb_CastAbilityJump.ValidateTarget: CanHitTarget (JumpUtility.
    // CanHitTargetFrom: within range of the caster's cell and in its sight)
    // and JumpUtility.ValidJumpTarget; ReloadableUtility's queued-jobs check
    // passes without an EquipmentSource. Its OrderForceTarget is
    // JumpUtility.OrderJump, which takes the CastJump job without
    // QueueCastingJob's checks.
    if (!ability_can_hit_target(world, pawn, ability, target)) {
      const float range = effective_range(world, pawn, ability);
      return static_cast<float>(pawn.position.distance_to_squared(target.cell_of())) > range * range
                 ? CastRefusal::OutOfRange
                 : CastRefusal::NoLineOfSight;
    }
    if (!valid_jump_target(world, &pawn, target.cell_of())) return CastRefusal::InvalidJumpTarget;
    return CastRefusal::None;
  }
  if (def.target_required) {
    const CastRefusal invalid = validate_target(world, pawn, ability, target);
    if (invalid != CastRefusal::None) return invalid;
  }
  // Verb_CastPsycast.OrderForceTarget repeats IsApplicableTo, which
  // validate_target ran. Verb_CastAbility.OrderForceTarget: a Selected
  // destination is chosen next (Targeter with the WithDest comp, whose
  // ValidateTarget is CanHitTarget), then the WithDest comp queues the cast.
  LocalTarget cast_destination = LocalTarget::invalid();
  if (const CompProperties_EffectWithDest* dest = detail::selected_destination_comp(def)) {
    if (!destination.is_valid() || !detail::destination_can_hit(world, pawn, *dest, target, destination)) {
      return CastRefusal::InvalidDestination;
    }
    cast_destination = destination;
  }
  static_cast<void>(cast_destination);
  // Ability.QueueCastingJob.
  if (!can_queue_cast(world, pawn, ability)) return CastRefusal::AlreadyQueued;
  if (!can_apply_on(world, pawn, ability, target)) return CastRefusal::CannotApplyOn;
  return CastRefusal::None;
}

}  // namespace rwsim::combat
