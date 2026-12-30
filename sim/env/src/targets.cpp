#include "rwsim/env/targets.hpp"

#include <algorithm>
#include <utility>

#include "env_internal.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_finder.hpp"
#include "rwsim/world/power_trader.hpp"
#include "rwsim/world/thing_class.hpp"

namespace rwsim::env {

Relation relation_of(const DecisionContext& ctx, const Thing& thing) {
  if (thing.faction != kNoFaction) {
    if (thing.faction == ctx.pawn->faction) return Relation::Friendly;
    for (const Pawn* mate : ctx.teammates) {
      if (mate->faction == thing.faction) return Relation::Friendly;
    }
  }
  return hostile_to(*ctx.world, *ctx.pawn, ctx.world->find_faction(thing.faction)) ? Relation::Hostile
                                                                                    : Relation::Neutral;
}

int Targets::structure_rows() const { return std::min(static_cast<int>(structures.size()), kMaxStructureTargets); }

namespace {

bool next_to_participant(const DecisionContext& ctx, const Building& building) {
  const auto next_to = [&](const Pawn& pawn) {
    return attack_target_available(*ctx.world, pawn) && pawn.position.adjacent_to_8way_or_inside(building.position);
  };
  if (next_to(*ctx.pawn)) return true;
  for (const Pawn* mate : ctx.teammates) {
    if (next_to(*mate)) return true;
  }
  for (const Pawn* enemy : ctx.enemies) {
    if (next_to(*enemy)) return true;
  }
  return false;
}

// Whether the map holds an edifice that first_blocking_building can name: an
// impassable one, a door or a fence (a pass-through edifice is named only
// before one of those).
bool any_blocking_edifice(const Map& map) { return map.lister_things().has_blocking_edifice(); }

std::vector<Building*> path_blockers(const DecisionContext& ctx) {
  std::vector<Building*> blockers;
  // Without a blocking edifice no path has a blocker, so the searches are
  // skipped. They change nothing but the reachability cache, whose entries
  // answer as a fresh search would on a map without doors (only a door's
  // FreePassage changes without clearing it).
  if (!ctx.can_act || !any_blocking_edifice(ctx.map())) return blockers;
  const TraverseParms bash_parms =
      TraverseParms::for_pawn(*ctx.world, *ctx.pawn, Danger::Deadly, TraverseMode::PassAllDestroyableThings);
  const auto add_blocker_to = [&](LocalTarget target) {
    const std::optional<PawnPath> path =
        find_path_now(ctx.map(), ctx.pawn->position, target, PathEndMode::OnCell, bash_parms);
    if (!path) return;
    Building* blocker = first_blocking_building(ctx.map(), *path, *ctx.pawn);
    if (blocker != nullptr && std::ranges::find(blockers, blocker) == blockers.end()) blockers.push_back(blocker);
  };
  for (const Cell objective : ctx.objective_cells()) {
    add_blocker_to(LocalTarget(objective));
  }
  if (!ctx.enemies.empty()) {
    const TraverseParms walk_parms =
        TraverseParms::for_pawn(*ctx.world, *ctx.pawn, Danger::Deadly, TraverseMode::ByPawn);
    for (const Pawn* enemy : ctx.enemies) {
      if (!attack_target_available(*ctx.world, *enemy)) continue;
      if (!ctx.map().reachability().can_reach(ctx.pawn->position, LocalTarget(enemy->position), PathEndMode::OnCell,
                                              walk_parms)) {
        add_blocker_to(LocalTarget(enemy->position));
        break;
      }
    }
  }
  return blockers;
}

struct BuildingDefFlags {
  bool untargetable_power = false;
  bool turret = false;
  bool wall = false;
  bool cover_candidate = false;
  bool power_comp = false;
  bool exposed_power = false;
  PowerRole role = PowerRole::None;
};

const BuildingDefFlags& building_def_flags(const World& world, const ThingDef& def) {
  struct BuildingDefFlagsTable {
    std::vector<BuildingDefFlags> entries;
    explicit BuildingDefFlagsTable(const DataPack& pack) {
      const auto& defs = pack.defs<ThingDef>();
      entries.resize(defs.size());
      for (const ThingDef& td : defs) {
        BuildingDefFlags f;
        f.untargetable_power = is_untargetable_power_infrastructure(td);
        f.turret = td.building.has_value() && td.building->is_turret();
        f.wall = td.passability == Traversability::Impassable && td.is_edifice() && !f.turret;
        f.cover_candidate = td.passability != Traversability::Impassable && td.fill_percent >= kCoverFillPercent;
        f.power_comp = has_power_trader(td) || has_comp_class(td, "CompPowerBattery");
        f.exposed_power = is_exposed_power_target(td);
        f.role = f.exposed_power ? power_role(td) : PowerRole::None;
        entries[td.index] = f;
      }
    }
  };
  return world.pack().derived<BuildingDefFlagsTable>().entries[def.index];
}

void collect_structures(const DecisionContext& ctx, std::vector<StructureInfo>& out) {
  out.clear();
  const World& world = *ctx.world;
  const Map& map = ctx.map();
  const std::vector<Building*> blockers = path_blockers(ctx);
  std::vector<std::pair<const PowerNet*, int>> defenses_by_net;

  const auto consider = [&](Thing* thing) {
    if (thing == nullptr || !thing->spawned || thing->destroyed || thing->def == nullptr || thing->map != &map) return;
    Building* building = as_building(*thing);
    if (building == nullptr) {
      // Spawned shootable explosive items on the ground (Chemfuel, mortar
      // shells, antigrain warheads) are exposed through the structure slots
      // with power_or_explosive = true so pawns can detonate them tactically.
      if (thing->def->category == ThingCategory::Item && thing->explosive.has_value() && thing->def->use_hit_points &&
          thing->def->destroyable) {
        StructureInfo info;
        info.thing = thing;
        info.power_or_explosive = true;
        info.relation = relation_of(ctx, *thing);
        info.flammable = combat::flammable_now(world, *thing);
        out.push_back(info);
      }
      return;
    }
    const ThingDef& def = *building->def;
    const BuildingDefFlags& flags = building_def_flags(world, def);
    if (flags.untargetable_power) return;
    StructureInfo info;
    info.thing = building;
    info.turret = flags.turret;
    info.door = building->door.has_value();
    info.wall = flags.wall;
    info.cover = flags.cover_candidate && next_to_participant(ctx, *building);
    info.power_or_explosive = flags.power_comp || building->explosive.has_value();
    info.high_value = std::ranges::find(ctx.episode->high_value_things, building->id) !=
                      ctx.episode->high_value_things.end();
    info.path_blocker = std::ranges::find(blockers, building) != blockers.end();
    const bool ordinary = info.turret || info.door || info.cover || info.power_or_explosive ||
                          info.high_value || info.path_blocker;
    if (!ordinary && !flags.exposed_power) return;
    info.relation = relation_of(ctx, *building);
    if (flags.exposed_power && info.relation == Relation::Hostile) {
      if (const PowerNet* net = map.power_grid().net_for(*building)) {
        auto found = std::ranges::find(defenses_by_net, net, &std::pair<const PowerNet*, int>::first);
        if (found == defenses_by_net.end()) {
          const int defenses = static_cast<int>(std::ranges::count_if(net->consumers(), [&](const Building* consumer) {
            return consumer->turret.has_value() && consumer->power_on.value_or(false) &&
                   relation_of(ctx, *consumer) == Relation::Hostile && detail::turret_can_fire(world, *consumer);
          }));
          defenses_by_net.emplace_back(net, defenses);
          info.powered_defenses = defenses;
        } else {
          info.powered_defenses = found->second;
        }
        if (info.powered_defenses > 0) {
          info.power_role = flags.role;
          info.power_or_explosive = true;
        }
      }
    }
    if (!ordinary && info.powered_defenses == 0) return;
    info.flammable = combat::flammable_now(world, *building);
    out.push_back(info);
  };

  for (Thing* thing : map.lister_things().combat_structure_candidates()) consider(thing);
  const auto already_added = [&](const Thing* thing) {
    return std::ranges::any_of(out, [&](const StructureInfo& info) { return info.thing == thing; });
  };
  for (Building* blocker : blockers) {
    if (blocker != nullptr && !already_added(blocker)) consider(blocker);
  }
  for (const ThingId id : ctx.episode->high_value_things) {
    Thing* thing = ctx.world->find(id);
    if (thing != nullptr && as_building(*thing) != nullptr && !already_added(thing)) consider(thing);
  }
  const Cell origin = ctx.pawn->position;
  const auto priority = [](const StructureInfo& info) {
    if (info.turret || info.path_blocker) return 0;
    if (info.powered_defenses > 0) return 1;
    if (info.door || (info.power_or_explosive && as_building(*info.thing) == nullptr)) return 2;
    return 3;
  };
  std::sort(out.begin(), out.end(), [&](const StructureInfo& a, const StructureInfo& b) {
    const int pa = priority(a);
    const int pb = priority(b);
    if (pa != pb) return pa < pb;
    const int da = a.thing->position.distance_to_squared(origin);
    const int db = b.thing->position.distance_to_squared(origin);
    return da != db ? da < db : a.thing->id < b.thing->id;
  });
}

void collect_cells(const DecisionContext& ctx, Targets& out) {
  out.cells.clear();
  out.cell_blast_radius = 0.0f;
  const VerbSlot& slot = ctx.verbs[kVerbSlotPrimary];
  if (!slot.present || !slot.can_target_locations) return;
  const ThingDef* projectile = slot.info.projectile;
  out.cell_blast_radius = projectile != nullptr && projectile->projectile ? projectile->projectile->explosion_radius : 0.0f;
  const auto append = [&](Cell cell) {
    if (std::ranges::any_of(out.cells, [&](const CellTarget& target) { return target.cell == cell; })) return;
    CellTarget target{cell};
    for (const Pawn* other : ctx.enemies) {
      if (attack_target_available(*ctx.world, *other) &&
          other->position.in_hor_dist_of(target.cell, out.cell_blast_radius)) {
        ++target.enemies_in_blast;
      }
    }
    if (ctx.pawn->position.in_hor_dist_of(target.cell, out.cell_blast_radius)) ++target.allies_in_blast;
    for (const Pawn* mate : ctx.teammates) {
      if (!mate->downed() && mate->position.in_hor_dist_of(target.cell, out.cell_blast_radius)) ++target.allies_in_blast;
    }
    out.cells.push_back(target);
  };
  for (const Pawn* enemy : ctx.enemies) {
    if (static_cast<int>(out.cells.size()) >= kMaxCellTargets) break;
    if (attack_target_available(*ctx.world, *enemy)) append(enemy->position);
  }
  if (out.cell_blast_radius <= 0.0f) return;
  for (int i = 0; i < out.structure_rows() && static_cast<int>(out.cells.size()) < kMaxCellTargets; ++i) {
    const StructureInfo& info = out.structures[static_cast<std::size_t>(i)];
    if (info.powered_defenses > 0) append(info.thing->position);
  }
}

}  // namespace

void collect_targets(const DecisionContext& ctx, Targets& out) {
  collect_structures(ctx, out.structures);
  collect_cells(ctx, out);
}

}  // namespace rwsim::env
