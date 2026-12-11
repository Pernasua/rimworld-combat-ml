#include "rwsim/world/pathing.hpp"

#include <stdexcept>
#include <string>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing.hpp"
#include "rwsim/world/traverse_parms.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {

Pathing::Pathing(const Map& map) : map_(&map) {
  for (const PathGridDef& def : map.world().pack().defs<PathGridDef>()) {
    if (def.flying) continue;
    if (def.worker_type != "PathGrid") {
      throw std::logic_error("the path grid " + def.def_name + " has the worker " + def.worker_type +
                             ", which the sim does not have");
    }
    contexts_.push_back(PathingContext{PathGrid(map, def)});
  }
  for (const PathingContext& context : contexts_) {
    if (context.path_grid.def().def_name == "Normal") normal_ = &context;
    if (context.path_grid.def().def_name == "FenceBlocked") fence_blocked_ = &context;
  }
  if (normal_ == nullptr || fence_blocked_ == nullptr) {
    throw std::logic_error("the pack lacks the Normal or the FenceBlocked path grid");
  }
}

const PathingContext& Pathing::get(const PathGridDef& def) const {
  if (def.flying) throw std::logic_error("the path grid " + def.def_name + " is for flying pawns, which is deferred");
  for (const PathingContext& context : contexts_) {
    if (&context.path_grid.def() == &def) return context;
  }
  throw std::out_of_range("no pathing context for the path grid " + def.def_name);
}

const PathingContext& Pathing::for_traverse_parms(const TraverseParms& parms) const {
  return parms.fence_blocked && !parms.can_bash_fences ? *fence_blocked_ : *normal_;
}

const PathingContext& Pathing::for_pawn(const Pawn* pawn) const {
  if (pawn == nullptr) return *normal_;
  const World& world = map_->world();
  if (world.stats == nullptr || world.defs().max_flight_time == nullptr) {
    throw std::logic_error("Pathing.For(Pawn) needs a StatSource and the MaxFlightTime stat");
  }
  if (world.stats->stat_value(*pawn, *world.defs().max_flight_time, true) > 0.0f) {
    throw std::logic_error(describe(*pawn) + " can fly, and the Flying path grid and flight are deferred");
  }
  const bool job_can_bash_fences = pawn->ai.cur_job.has_value() && pawn->ai.cur_job->can_bash_fences;
  return should_avoid_fences(*pawn) && !job_can_bash_fences ? *fence_blocked_ : *normal_;
}

void Pathing::recalculate_all_perceived_path_costs() {
  for (PathingContext& context : contexts_) context.path_grid.recalculate_all_perceived_path_costs();
}

void Pathing::recalculate_perceived_path_cost_under_thing(const Thing& thing) {
  if (thing.def->path_cost == 0 && thing.def->passability != Traversability::Impassable) return;
  for (const Cell c : gen_adj::occupied_rect(thing)) recalculate_perceived_path_cost_at(c);
}

void Pathing::recalculate_perceived_path_cost_at(Cell c) {
  bool have_notified = false;
  for (PathingContext& context : contexts_) context.path_grid.recalculate_perceived_path_cost_at(c, have_notified);
}

}  // namespace rwsim
