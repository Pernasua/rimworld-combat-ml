#include "rwsim/ai/job_drivers.hpp"

#include <algorithm>
#include <utility>

#include "rwsim/ai/ce_reload.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/forbiddable.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/refuelable.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {
namespace {

constexpr float kSupplyRadius = 40.0f;

// JobDriver_ManTurret.GunNeedsRefueling. The CE overlay removes the barrel comp.
bool needs_barrel(const World& world, const Building& mortar) {
  const auto* fuel = mortar.def->comp_properties<CompProperties_Refuelable>();
  return fuel != nullptr && fuel->fuel_is_mortar_barrel && !world.difficulty->classic_mortars && !has_fuel(mortar);
}

bool needs_shell(const Building& mortar) {
  return combat::turret_loads_shells(mortar) && mortar.turret->loaded_shell == nullptr;
}

Thing* find_supply(World& world, const Pawn& pawn, const Building& mortar, bool barrel) {
  const auto* fuel = barrel ? mortar.def->comp_properties<CompProperties_Refuelable>() : nullptr;
  const ThingDef& gun = *mortar.turret->gun->def;
  const auto& storage = gun.building;
  const ThingRequestGroup group = barrel ? ThingRequestGroup::Everything : ThingRequestGroup::Shell;
  Thing* best = nullptr;
  float nearest = kSupplyRadius * kSupplyRadius;
  // JobDriver_ManTurret searches within 40 cells of the turret.
  for (Thing* supply : pawn.map->lister_things().things_in_group(group)) {
    if (!supply->spawned || thing_is_forbidden(world, *supply, pawn) || combat::is_burning(*supply)) continue;
    const float distance = static_cast<float>(mortar.position.distance_to_squared(supply->position));
    if (distance >= nearest) continue;
    if (barrel) {
      if (!supply->def->ever_haulable() || fuel == nullptr || !fuel->fuel_filter ||
          !fuel->fuel_filter->allows(*supply->def)) continue;
    } else {
      if (!combat::mortar_accepts_shell(mortar, *supply->def)) continue;
      if (of_player(world, pawn)) {
        if (!storage || !storage->default_storage_settings ||
            !storage->default_storage_settings->filter.allows(*supply->def)) continue;
      } else {
        const DamageDef* damage = supply->def->projectile_when_loaded->projectile->damage_def;
        if (damage == nullptr || !damage->harms_health) continue;
      }
    }
    if (!pawn_can_reach(pawn, LocalTarget(supply), PathEndMode::OnCell, Danger::Deadly)) continue;
    nearest = distance;
    best = supply;
  }
  return best;
}

class JobGiver_ManTurrets final : public ThinkNode_JobGiver {
 public:
  float maximum_distance = -1.0f;
  bool near_lord = false;

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (!health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return std::nullopt;
    const Lord* lord = near_lord ? lord_of(ctx, pawn) : nullptr;
    const Cell root = lord != nullptr && lord->cur_lord_toil() != nullptr ? lord->cur_lord_toil()->flag_loc()
                                                                        : pawn.position;
    float nearest = maximum_distance > 0.0f ? maximum_distance * maximum_distance : 9999.0f * 9999.0f;
    Building* best = nullptr;
    for (Thing* thing : pawn.map->lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
      auto* mortar = as_building(*thing);
      if (mortar == nullptr || !can_crew_turret(world, pawn, *mortar)) continue;
      const float distance = static_cast<float>(root.distance_to_squared(mortar->position));
      if (distance >= nearest || !pawn_can_reach(pawn, LocalTarget(mortar), PathEndMode::InteractionCell,
                                                Danger::Deadly)) continue;
      if (!turret_has_supply(world, pawn, *mortar)) continue;
      nearest = distance;
      best = mortar;
    }
    if (best == nullptr) return std::nullopt;
    Job job = make_job(ctx, world.pack().get<JobDef>("ManTurret"), LocalTarget(best));
    job.expiry_interval = 2000;
    job.check_override_on_expire = true;
    return job;
  }
};

}  // namespace

bool can_crew_turret(const World& world, const Pawn& pawn, const Building& turret) {
  if (!pawn.spawned || pawn.dead() || pawn.downed() || !race_props(pawn).tool_user() ||
      !turret.spawned || turret.map != pawn.map || !turret.turret || !turret.mannable ||
      !turret.def->has_interaction_cell || turret.faction == kNoFaction || turret.faction != pawn.faction ||
      thing_is_forbidden(world, turret, pawn) || combat::is_burning(turret) ||
      !health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"))) return false;
  const auto& comp = *turret.def->comp_properties<CompProperties_Mannable>();
  const auto& layers = comp.planet_layer_whitelist;
  const std::string_view layer = pawn.map->vacuum() != nullptr ? "Orbit" : "Surface";
  if (work_tag_is_disabled(pawn, comp.man_work_type) ||
      (!layers.empty() && std::ranges::find(layers, layer) == layers.end())) return false;
  const Pawn* crew = manning_pawn(world, turret);
  if (crew != nullptr && crew != &pawn) return false;
  return std::ranges::none_of(pawn.map->map_pawns().all_pawns_spawned(), [&](const Pawn* other) {
    if (other == &pawn || other->downed() || !other->ai.cur_job) return false;
    const Job& job = *other->ai.cur_job;
    return job.def != nullptr && job.target_a.thing == &turret &&
           (job.def->def_name == "ManTurret" || job.def->def_name == "ReloadTurret");
  });
}

bool can_man_turret(const World& world, const Pawn& pawn, Building& turret) {
  return can_crew_turret(world, pawn, turret) &&
         pawn_can_reach(pawn, LocalTarget(&turret), PathEndMode::InteractionCell, Danger::Deadly);
}

bool turret_has_supply(World& world, Pawn& pawn, Building& turret) {
  if (const Thing* gun = combat::ce::turret_ammo_gun(turret)) {
    return combat::ce::can_be_fired_now(world, *gun) || combat::ce::turret_reloading(turret) ||
           ce_can_reload_turret(world, pawn, turret);
  }
  // A stack being carried is already committed to the active crew's job.
  const JobDef* crew_job = cur_job_def(pawn);
  if (pawn.carried != nullptr && crew_job != nullptr && crew_job->def_name == "ManTurret" &&
      pawn.ai.cur_job->target_a.thing == &turret) return true;
  return (!needs_barrel(world, turret) || find_supply(world, pawn, turret, true) != nullptr) &&
         (!needs_shell(turret) || find_supply(world, pawn, turret, false) != nullptr);
}

bool JobDriver_ManTurret::try_make_pre_toil_reservations(bool) {
  Thing* target = job().target_a.thing;
  Building* mortar = target != nullptr ? as_building(*target) : nullptr;
  return mortar != nullptr && can_man_turret(world_, pawn_, *mortar);
}

std::vector<std::unique_ptr<Toil>> JobDriver_ManTurret::make_new_toils() {
  auto& mortar = *as_building(*job().target_a.thing);
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  add_end_condition(fail_on_forbidden(*this, TargetIndex::A));
  add_fail_condition([this, &mortar] {
    return !can_crew_turret(world_, pawn_, mortar);
  });

  auto goto_turret = toils::goto_thing(*this, TargetIndex::A, PathEndMode::InteractionCell);
  const Toil* seat = goto_turret.get();
  auto get_shell = std::make_unique<Toil>("FindMortarShell");
  auto get_barrel = std::make_unique<Toil>("FindMortarBarrel");
  const Toil* shell_step = get_shell.get();
  const Toil* barrel_step = get_barrel.get();
  const auto find = [this, &mortar](bool barrel) {
    Thing* supply = find_supply(world_, pawn_, mortar, barrel);
    if (supply == nullptr) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    job().target_b = LocalTarget(supply);
    job().count = 1;
  };
  get_barrel->init_action = [this, &mortar, find, shell_step] {
    if (needs_barrel(world_, mortar)) find(true);
    else jump_to_toil(shell_step);
  };
  get_shell->init_action = [this, &mortar, find, seat] {
    if (needs_shell(mortar)) find(false);
    else jump_to_toil(seat);
  };

  std::vector<std::unique_ptr<Toil>> toils;
  const auto carry_to_mortar = [&] {
    toils.push_back(toils::goto_thing(*this, TargetIndex::B, PathEndMode::OnCell));
    toils.push_back(toils::start_carry_thing(*this, TargetIndex::B));
    toils.push_back(toils::goto_thing(*this, TargetIndex::A, PathEndMode::Touch));
  };

  toils.push_back(std::move(get_barrel));
  carry_to_mortar();
  auto wait = toils::wait(*this, 240);
  wait->add_end_condition(fail_on_cannot_touch(*this, TargetIndex::A, PathEndMode::Touch));
  wait->add_end_condition(fail_on_destroyed_or_null(*this, TargetIndex::B));
  toils.push_back(std::move(wait));
  toils.push_back(toils::do_action([this, &mortar] {
    if (pawn_.carried == nullptr) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    const auto& props = *mortar.def->comp_properties<CompProperties_Refuelable>();
    const float factor = props.factor_by_difficulty ? world_.difficulty->maintenance_cost_factor : 1.0f;
    *mortar.fuel = std::min(props.fuel_capacity, *mortar.fuel + props.fuel_multiplier / factor);
    destroy(world_, *pawn_.carried);
  }));
  toils.push_back(std::move(get_shell));
  carry_to_mortar();
  toils.push_back(toils::do_action([this, &mortar] {
    if (pawn_.carried == nullptr || !combat::load_mortar_shell(mortar, *pawn_.carried->def)) {
      end_job_with(JobCondition::Incompletable);
      return;
    }
    destroy(world_, *pawn_.carried);
  }));
  toils.push_back(std::move(goto_turret));
  auto man = std::make_unique<Toil>("ManTurret");
  man->default_complete_mode = ToilCompleteMode::Never;
  man->add_end_condition(fail_on_cannot_touch(*this, TargetIndex::A, PathEndMode::InteractionCell));
  man->tick_action = [this, &mortar, barrel_step, shell_step] {
    if (needs_barrel(world_, mortar)) jump_to_toil(barrel_step);
    else if (needs_shell(mortar)) jump_to_toil(shell_step);
    else man_for_a_tick(world_, mortar, pawn_);
  };
  toils.push_back(std::move(man));
  return toils;
}

template <bool NearLord>
std::unique_ptr<ThinkNode> make_mortar_job_giver(ThinkNodeFields& fields, ThinkTreeBuilder&) {
  auto node = std::make_unique<JobGiver_ManTurrets>();
  node->maximum_distance = fields.number("maxDistFromPoint", -1.0f);
  node->near_lord = NearLord;
  return node;
}

void add_mortar_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["JobGiver_ManTurretsNearPoint"] = &make_mortar_job_giver<true>;
  table["JobGiver_ManTurretsNearSelf"] = &make_mortar_job_giver<false>;
  table["JobGiver_ManTurretsNearPointCE"] = &make_mortar_job_giver<true>;
  table["JobGiver_ManTurretsNearSelfCE"] = &make_mortar_job_giver<false>;
}

}  // namespace rwsim
