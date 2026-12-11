#include "rwsim/world/dormancy.hpp"

#include <climits>
#include <stdexcept>

#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

bool comp_can_be_dormant_awake(const World& world, const Thing& thing) {
  if (thing.def == nullptr) throw std::logic_error("CompCanBeDormant.Awake needs a ThingDef");
  const CompProperties_CanBeDormant* props = thing.def->comp_properties<CompProperties_CanBeDormant>();
  if (props == nullptr) return true;
  if (thing.dormant_woke_up_tick != INT_MIN && thing.dormant_woke_up_tick <= world.tick()) return true;
  const Pawn* pawn = as_pawn(thing);
  if (thing.spawned && props->job_dormancy && pawn != nullptr) {
    const Job* job = pawn->ai.cur_job.has_value() ? &*pawn->ai.cur_job : nullptr;
    if (job == nullptr || job->def == nullptr || job->def->def_name != "Wait_AsleepDormancy") return true;
  }
  return false;
}

bool comp_initiatable_initiated(const World& world, const Thing& thing) {
  if (thing.def == nullptr) throw std::logic_error("CompInitiatable.Initiated needs a ThingDef");
  const CompProperties_Initiatable* props = thing.def->comp_properties<CompProperties_Initiatable>();
  if (props == nullptr) return true;
  const int delay = thing.initiation_delay_ticks_override > 0 ? thing.initiation_delay_ticks_override
                                                             : props->initiation_delay_ticks;
  if (delay <= 0) return true;
  return thing.spawned_tick >= 0 && world.tick() >= thing.spawned_tick + delay;
}

void wake_up_dormant_thing(const World& world, Thing& thing) {
  if (thing.def == nullptr || thing.def->comp_properties<CompProperties_CanBeDormant>() == nullptr) {
    throw std::logic_error("CompCanBeDormant.WakeUp called on a thing without that comp");
  }
  thing.dormant_woke_up_tick = world.tick();
}

void put_dormant_thing_to_sleep(Thing& thing) {
  if (thing.def == nullptr || thing.def->comp_properties<CompProperties_CanBeDormant>() == nullptr) {
    throw std::logic_error("CompCanBeDormant.ToSleep called on a thing without that comp");
  }
  thing.dormant_woke_up_tick = INT_MIN;
}

}  // namespace rwsim
