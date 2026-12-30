#include "rwsim/env/control_table.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/ai/think_tree.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace {

bool is_one_of(std::string_view name, std::initializer_list<std::string_view> names) {
  for (const std::string_view candidate : names) {
    if (name == candidate) return true;
  }
  return false;
}

}  // namespace

DutyControl duty_control(const World& world, const Pawn& pawn, const ControlEntry& entry) {
  DutyControl control;
  if (!entry.external()) return control;
  const ThinkTreeDef* tree = main_think_tree(pawn);
  if (tree == nullptr || (tree->def_name != "Humanlike" && tree->def_name != "Mechanoid")) return control;
  if (pawn.ai.lord == kNoLord) {
    const Faction* player = world.player_faction();
    if (player == nullptr || pawn.faction != player->id) return control;
    control.controlled = true;
    if (entry.leash_radius > 0.0f && entry.leash_anchor.is_valid()) {
      control.allowed_area = AllowedArea{entry.leash_anchor, entry.leash_radius};
    }
    return control;
  }
  const std::optional<Duty>& duty = pawn.ai.mind.duty;
  if (!duty.has_value() || duty->def == nullptr) return control;
  const std::string& name = duty->def->def_name;
  if (is_one_of(name, {"AssaultColony", "HuntEnemiesIndividual", "HuntDownColonists"}) ||
      (entry.supports_manning && name == "ManClosestTurret")) {
    control.controlled = true;
  } else if (is_one_of(name, {"Defend", "DefendBase", "Escort"})) {
    // Escort's focus is the escortee, whose cell moves with it.
    control.controlled = true;
    const Cell center = duty->focus.cell_of();
    if (center.is_valid() && duty->radius >= 0.0f) control.allowed_area = AllowedArea{center, duty->radius};
  }
  return control;
}

void ControlTable::clear() {
  entries_.clear();
  index_.clear();
}

ControlEntry& ControlTable::add(ControlEntry entry) {
  if (entry.pawn < 0) throw std::invalid_argument("a control table entry needs a pawn");
  const std::size_t id = static_cast<std::size_t>(entry.pawn);
  if (id >= index_.size()) index_.resize(id + 1, -1);
  if (index_[id] >= 0) throw std::invalid_argument("pawn " + std::to_string(entry.pawn) + " is in the table twice");
  index_[id] = static_cast<int>(entries_.size());
  entries_.push_back(std::move(entry));
  return entries_.back();
}

ControlEntry* ControlTable::find(ThingId pawn) {
  if (pawn < 0 || static_cast<std::size_t>(pawn) >= index_.size() || index_[static_cast<std::size_t>(pawn)] < 0) {
    return nullptr;
  }
  return &entries_[static_cast<std::size_t>(index_[static_cast<std::size_t>(pawn)])];
}

const ControlEntry* ControlTable::find(ThingId pawn) const { return const_cast<ControlTable*>(this)->find(pawn); }

bool ControlTable::externally_controlled(const World& world, const Pawn& pawn) const {
  // A player order, current or queued, always wins: the queued job node sits
  // below the insert, so a queued order would otherwise never start.
  return controlled_but_for_current_job(world, pawn) &&
         !(pawn.ai.cur_job.has_value() && pawn.ai.cur_job->player_forced);
}

bool ControlTable::controlled_but_for_current_job(const World& world, const Pawn& pawn) const {
  const ControlEntry* entry = find(pawn.id);
  if (entry == nullptr || !entry->external()) return false;
  if (!duty_control(world, pawn, *entry).controlled) return false;
  return std::ranges::none_of(pawn.ai.job_queue, [](const QueuedJob& queued) { return queued.job.player_forced; });
}

}  // namespace rwsim::env
