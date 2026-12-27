#include "mech_jobs.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "rwsim/ai/abilities.hpp"
#include "rwsim/ai/cast_position.hpp"
#include "rwsim/ai/job_tracker.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/pawn_util.hpp"
#include "rwsim/ai/toils.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/mech_support.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/map_pawns.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"
#include "think_internal.hpp"

namespace rwsim {
namespace {

class JobGiver_AIReleaseMechs final : public ThinkNode_JobGiver {
 public:
  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    if (combat::ready_reinforcements(world, pawn) == 0) return std::nullopt;
    return make_job(ctx, job_def(world, "ReleaseMechs"));
  }
};

// JobGiver_AIResurrectTarget.ReservedCorpsesForResurrection. Another
// apocriton can already be moving to its casting position for this corpse.
bool reserved(const Map& map, const Pawn& caster, const Thing& corpse, const AbilityDef& ability) {
  for (const Pawn* other : map.map_pawns().all_pawns_spawned()) {
    const auto& job = other->ai.cur_job;
    if (other == &caster || other->faction != caster.faction || !job || job->target_a.thing != &corpse) continue;
    const auto* cast = combat::find_ability(*other, job->ability);
    if (cast && cast->def == &ability) return true;
  }
  return false;
}

class JobGiver_AIResurrectTarget final : public ThinkNode_JobGiver {
 public:
  explicit JobGiver_AIResurrectTarget(ThinkNodeFields& fields)
      : def_(fields.def<AbilityDef>("abilityDef")), expiry_(fields.integer("expiryInterval", 500)),
        regions_(fields.integer("maxRegions", 50)) {
    if (!def_) throw std::invalid_argument("JobGiver_AIResurrectTarget needs an abilityDef");
  }

  std::optional<Job> try_give_job(World& world, AiContext& ctx, Pawn& pawn) const override {
    const AbilityState* ability = combat::get_ability(pawn, *def_);
    if (!ability || !pawn.spawned || !combat::can_cast(world, pawn, *ability)) return std::nullopt;
    const auto& corpses = world.map().lister_things().things_in_group(ThingRequestGroup::Corpse);
    std::vector<Thing*> choices(corpses.begin(), corpses.end());
    std::stable_sort(choices.begin(), choices.end(), [&](const Thing* a, const Thing* b) {
      return a->position.distance_to_squared(pawn.position) < b->position.distance_to_squared(pawn.position);
    });
    for (Thing* corpse : choices) {
      if (!combat::can_apply_on(world, pawn, *ability, corpse) || reserved(world.map(), pawn, *corpse, *def_)) continue;
      CastPositionRequest request;
      request.caster = &pawn;
      request.target = corpse;
      request.verb = combat::ability_verb_ref(pawn, *ability);
      request.max_range_from_target = combat::effective_range(world, pawn, *ability);
      request.max_regions = regions_;
      Cell dest;
      if (!try_find_cast_position(world, ctx, std::move(request), dest)) continue;
      Job job = ability_job(world, ctx, pawn, *ability, corpse, dest);
      job.expiry_interval = expiry_;
      return job;
    }
    return std::nullopt;
  }

 private:
  const AbilityDef* def_;
  int expiry_;
  int regions_;
};

}  // namespace

void add_mech_job_giver_factories(std::map<std::string, ThinkNodeFactory, std::less<>>& table) {
  table["JobGiver_AIReleaseMechs"] = [](ThinkNodeFields&, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return std::make_unique<JobGiver_AIReleaseMechs>();
  };
  table["JobGiver_AIResurrectTarget"] = [](ThinkNodeFields& f, ThinkTreeBuilder&) -> std::unique_ptr<ThinkNode> {
    return std::make_unique<JobGiver_AIResurrectTarget>(f);
  };
}

std::vector<std::unique_ptr<Toil>> JobDriver_ReleaseMechs::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  auto release = std::make_unique<Toil>("ReleaseMechs");
  release->default_complete_mode = ToilCompleteMode::Instant;
  release->init_action = [this] {
    Lord* lord = lord_of(ctx_, pawn_);
    for (Pawn* child : combat::release_mechs(world_, pawn_, pawn_rand(world_, pawn_))) {
      if (lord) lord->add_pawn(world_, ctx_, *child);
    }
  };
  toils.push_back(std::move(release));
  return toils;
}

std::vector<std::unique_ptr<Toil>> JobDriver_CastAbilityGoTo::make_new_toils() {
  std::vector<std::unique_ptr<Toil>> toils;
  add_end_condition(fail_on_despawned_or_null(*this, TargetIndex::A));
  toils.push_back(toils::goto_cell(*this, TargetIndex::B, PathEndMode::OnCell));
  toils.push_back(toils::cast_verb(*this, TargetIndex::A, TargetIndex::B, false));
  return toils;
}

}  // namespace rwsim
