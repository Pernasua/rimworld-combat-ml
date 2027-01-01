#include "rwsim/scenario/scenario.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

#include "chaos_kits.hpp"
#include "pawn_gear.hpp"
#include "rwsim/ai/draft.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/ai/lord_jobs.hpp"
#include "rwsim/ai/mental_state.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/loadout.hpp"
#include "rwsim/scenario/lords.hpp"
#include "rwsim/scenario/pawn_generator.hpp"
#include "rwsim/scenario/pawn_group.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/gen_radial.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_grid.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

// The tries of a points squad whose Combat group comes out empty.
constexpr int kMaxGroupAttempts = 100;
// The first lord id is drawn below this (kLordIds): far more lords than a
// game makes, so the ids, and the values they seed, spread evenly.
constexpr int kLordIdSpan = 1 << 20;

// The faction's spawned emplacements a crew can man, in ListerThings order.
std::vector<const Building*> own_mannable_turrets(const World& world, const Faction& faction) {
  std::vector<const Building*> out;
  for (const Thing* thing : world.map().lister_things().things_in_group(ThingRequestGroup::BuildingArtificial)) {
    const Building* building = as_building(*thing);
    if (building != nullptr && building->mannable.has_value() && building->faction == faction.id) {
      out.push_back(building);
    }
  }
  return out;
}

// Where a siege crew pawn starts: the first cell of the radial pattern
// around the emplacement's interaction cell that is standable and holds no
// pawn.
Cell siege_crew_cell(const World& world, const Building& emplacement) {
  const Map& map = world.map();
  const Cell seat = interaction_cell(emplacement);
  for (const Cell offset : gen_radial::radial_pattern()) {
    const Cell cell = seat + offset;
    if (cell.in_bounds(map.size()) && gen_grid::standable(cell, map) &&
        map.thing_grid().thing_at(cell, ThingCategory::Pawn) == nullptr) {
      return cell;
    }
  }
  throw std::invalid_argument("no standable cell near " + describe(emplacement) + " for its crew");
}

std::optional<RaidStrategy> strategy_of(SquadLord lord) {
  if (lord == SquadLord::AssaultColony) return RaidStrategy::ImmediateAttack;
  if (lord == SquadLord::StageThenAttack) return RaidStrategy::StageThenAttack;
  return std::nullopt;
}

// One Faction per distinct FactionDef in team order, then the player's
// faction when no team is the player's (kPlayerFactionDef: the game always
// has Faction.OfPlayer, whose hostility decides a raid's lord job and its
// pawns' generation), and the relation of every pair; returns each team's
// faction.
std::vector<Faction*> make_factions(World& world, const ScenarioSpec& spec) {
  const DataPack& pack = world.pack();
  std::vector<const FactionDef*> defs;
  std::vector<std::optional<std::size_t>> team_def;
  for (const TeamSpec& team : spec.teams) {
    if (team.faction.empty()) {
      team_def.push_back(std::nullopt);
      continue;
    }
    const FactionDef* def = &pack.get<FactionDef>(team.faction);
    const auto found = std::ranges::find(defs, def);
    team_def.push_back(static_cast<std::size_t>(found - defs.begin()));
    if (found == defs.end()) defs.push_back(def);
  }
  const FactionDef* player = nullptr;
  for (const FactionDef* def : defs) {
    if (!def->is_player) continue;
    if (player != nullptr) {
      throw std::invalid_argument("a scenario has one player faction, not " + player->def_name + " and " +
                                  def->def_name);
    }
    player = def;
  }
  if (player == nullptr) {
    player = &pack.get<FactionDef>(kPlayerFactionDef);
    defs.push_back(player);
  }
  std::vector<Faction*> factions;
  for (const FactionDef* def : defs) factions.push_back(&world.make_faction(def, def->def_name));
  // A faction the spec makes hostile (TeamSpec::hostile) has left the
  // player's side: FactionRelationKind.Hostile with the player, as an Empire
  // whose goodwill the player lost raids.
  const auto players_side = [&](const FactionDef& def) {
    return def.is_player || (friendly_to_player(def, *player) && !made_hostile(spec, def));
  };
  for (std::size_t i = 0; i < factions.size(); ++i) {
    for (std::size_t j = i + 1; j < factions.size(); ++j) {
      if (players_side(*defs[i]) && players_side(*defs[j])) {
        set_relation(*factions[i], *factions[j], 100, FactionRelationKind::Ally);
      } else {
        set_relation(*factions[i], *factions[j], -100, FactionRelationKind::Hostile);
      }
    }
  }
  std::vector<Faction*> of_team;
  for (const std::optional<std::size_t> d : team_def) of_team.push_back(d.has_value() ? factions[*d] : nullptr);
  return of_team;
}

// The start cell nearest to the mean of the starts, the first on a tie;
// compared in integers as n times the offsets.
Cell squad_center(const std::vector<PawnInstance>& pawns) {
  std::int64_t sum_x = 0;
  std::int64_t sum_z = 0;
  for (const PawnInstance& pawn : pawns) {
    sum_x += pawn.start.cell.x;
    sum_z += pawn.start.cell.z;
  }
  const auto n = static_cast<std::int64_t>(pawns.size());
  Cell best = Cell::invalid();
  std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
  for (const PawnInstance& pawn : pawns) {
    const std::int64_t dx = pawn.start.cell.x * n - sum_x;
    const std::int64_t dz = pawn.start.cell.z * n - sum_z;
    const std::int64_t distance = dx * dx + dz * dz;
    if (distance < best_distance) {
      best_distance = distance;
      best = pawn.start.cell;
    }
  }
  return best;
}

void add_once(std::vector<Cell>& cells, Cell c) {
  if (c.is_valid() && std::ranges::find(cells, c) == cells.end()) cells.push_back(c);
}

// RimWorld.AggressiveAnimalIncidentUtility.CanArriveManhunter (excluding flying
// birds while the Flying path grid is deferred).
bool can_arrive_manhunter(const World& world, const PawnKindDef& kind) {
  const RaceProperties* race = kind.race_props();
  if (race == nullptr || !race->animal() || !kind.can_arrive_manhunter || race->roam_mtb_days.has_value() ||
      !(kind.combat_power > 0.0f)) {
    return false;
  }
  if (world.stats != nullptr && world.defs().max_flight_time != nullptr &&
      world.stats->stat_value_abstract(*kind.race, *world.defs().max_flight_time, nullptr) > 0.0f) {
    return false;
  }
  return true;
}

// RimWorld.AggressiveAnimalIncidentUtility.AnimalWeight.
float manhunter_animal_weight(const PawnKindDef& kind, float points) {
  points = mathf::max(points, 70.0f);
  if (kind.combat_power * 2.0f > points) return 0.0f;
  const int num = std::min(mathf::round_to_int(points / kind.combat_power), 100);
  return mathf::clamp01((100.0f - static_cast<float>(num)) / 90.0f);
}

// RimWorld.AggressiveAnimalIncidentUtility.TryGetAnimalFromList.
const PawnKindDef& pick_manhunter_kind(const World& world, float points, Rand& rand) {
  const DataPack& pack = world.pack();
  std::vector<const PawnKindDef*> animals;
  for (const PawnKindDef& kind : pack.defs<PawnKindDef>()) {
    if (can_arrive_manhunter(world, kind)) animals.push_back(&kind);
  }
  if (animals.empty()) throw std::invalid_argument("data pack has no manhunter-eligible animal PawnKindDef");
  double total_weight = 0.0;
  for (const PawnKindDef* kind : animals) total_weight += static_cast<double>(manhunter_animal_weight(*kind, points));
  if (total_weight > 0.0) {
    const double pick = static_cast<double>(rand.value()) * total_weight;
    double acc = 0.0;
    for (const PawnKindDef* kind : animals) {
      const float w = manhunter_animal_weight(*kind, points);
      if (!(w > 0.0f)) continue;
      acc += static_cast<double>(w);
      if (acc >= pick) return *kind;
    }
    for (auto it = animals.rbegin(); it != animals.rend(); ++it) {
      if (manhunter_animal_weight(**it, points) > 0.0f) return **it;
    }
  }
  const PawnKindDef* min_cp = animals.front();
  const PawnKindDef* max_cp = animals.front();
  for (const PawnKindDef* kind : animals) {
    if (kind->combat_power < min_cp->combat_power) min_cp = kind;
    if (kind->combat_power > max_cp->combat_power) max_cp = kind;
  }
  if (points > min_cp->combat_power * 2.0f) return *max_cp;
  return *min_cp;
}

// RimWorld.AggressiveAnimalIncidentUtility.GetAnimalsCount, optionally capped.
int manhunter_animals_count(const PawnKindDef& kind, float points, std::optional<int> max_count) {
  const int upper = max_count.value_or(100);
  return std::clamp(mathf::round_to_int(points / kind.combat_power), 2, upper);
}

std::vector<Pawn*> generate_squad(World& world, const ScenarioSpec& spec, const SquadSpec& squad,
                                  const Faction* faction, int squad_index, int& listed_index,
                                  std::optional<float> resolved_points = std::nullopt) {
  const DataPack& pack = world.pack();
  const std::optional<RaidStrategy> strategy = strategy_of(squad.lord);
  std::vector<Pawn*> pawns;
  const std::optional<float> effective_points =
      resolved_points.has_value() ? resolved_points
      : squad.points.has_value()  ? std::optional<float>(*squad.points * spec.options.threat_scale)
                                  : std::nullopt;
  if (squad.manhunter) {
    if (effective_points.has_value()) {
      const float points = *effective_points;
      Rand group_rand = world.rand(rng_purpose::kPawnGroup, ThingId{squad_index});
      const PawnKindDef& kind = squad.manhunter_kind.empty() ? pick_manhunter_kind(world, points, group_rand)
                                                             : pack.get<PawnKindDef>(squad.manhunter_kind);
      const int count = manhunter_animals_count(kind, points, squad.manhunter_max_count);
      for (int i = 0; i < count; ++i) {
        Rand pawn_rand = world.rand(rng_purpose::kPawnGen, ThingId{listed_index++});
        PawnGenerationRequest request;
        request.kind = &kind;
        request.faction = nullptr;
        request.context = PawnGenerationContext::NonPlayer;
        request.allow_dead = false;
        request.allow_downed = false;
        request.must_be_capable_of_violence = true;
        pawns.push_back(&generate_pawn(world, request, pawn_rand));
      }
      return pawns;
    }
    for (const PawnSpec& listed : squad.pawns) {
      Rand pawn_rand = world.rand(rng_purpose::kPawnGen, ThingId{listed_index++});
      PawnGenerationRequest request;
      request.kind = &pack.get<PawnKindDef>(listed.kind);
      request.faction = nullptr;
      request.context = PawnGenerationContext::NonPlayer;
      request.allow_dead = false;
      request.allow_downed = false;
      request.must_be_capable_of_violence = true;
      Pawn& pawn = generate_pawn(world, request, pawn_rand);
      apply_loadout(world, pawn, listed);
      pawns.push_back(&pawn);
    }
    return pawns;
  }
  if (effective_points.has_value()) {
    const PawnGroupMakerParms parms{&pack.get<PawnGroupKindDef>("Combat"), *effective_points, faction, strategy};
    Rand rand = world.rand(rng_purpose::kPawnGroup, ThingId{squad_index});
    for (int attempt = 0; pawns.empty(); ++attempt) {
      if (attempt == kMaxGroupAttempts) {
        throw std::invalid_argument(faction->def->def_name + ": no Combat group with pawns from " +
                                    std::to_string(parms.points) + " points in " +
                                    std::to_string(kMaxGroupAttempts) + " tries");
      }
      pawns = generate_pawn_group(world, parms, rand);
    }
    return pawns;
  }
  int slot = 0;
  for (const PawnSpec& listed : squad.pawns) {
    Rand rand = world.rand(rng_purpose::kPawnGen, ThingId{listed_index++});
    PawnGenerationRequest request =
        group_member_request(world, pack.get<PawnKindDef>(listed.kind), faction, strategy, nullptr);
    // Explicitly listing a creepjoiner asks for that form. Random pawn
    // groups still respect the game's separate request flag.
    request.is_creep_joiner = request.kind->class_name == "CreepJoinerFormKindDef";
    force_genes(pack, listed, request);
    Pawn& pawn = generate_pawn(world, request, rand);
    if (spec.chaos_kits.has_value()) {
      apply_chaos_training(world, pawn, slot++, pack.get<ThingDef>(listed.weapon).is_melee_weapon());
    }
    apply_loadout(world, pawn, listed);
    pawns.push_back(&pawn);
  }
  return pawns;
}

// A listed pawn's starting conditions (PawnSpec): each injury made on its
// part at its severity and added (Pawn_HealthTracker.AddHediff, which downs
// a pawn the injuries put in pain shock; no permanent-scar roll, a fresh
// wound), then a fire of the size attached (FireUtility.TryAttachFire, which
// stops the pawn's jobs), then the mood and mood offset of its life outside
// the fight. An injury the part's health would not survive is the
// scenario's error.
void apply_starting_conditions(World& world, const std::string& scenario, const PawnSpec& spec, Pawn& pawn) {
  for (const InjurySpec& injury : spec.injuries) {
    const BodyPartRecord* part = find_body_part(health::body(pawn), injury.part);
    if (!(injury.severity < health::part_max_health(pawn, *part))) {
      throw std::invalid_argument(scenario + ": " + describe(pawn) + "'s " + injury.part + " has " +
                                  std::to_string(health::part_max_health(pawn, *part)) +
                                  " health, which an injury of severity " + std::to_string(injury.severity) +
                                  " destroys");
    }
    HediffRecord made = health::make_hediff(world, pawn, world.pack().get<HediffDef>(injury.def), part);
    health::hediff_severity_set(world, pawn, made, injury.severity);
    health::add_hediff(world, pawn, std::move(made), part);
  }
  if (spec.fire_size > 0.0f) combat::try_attach_fire(world, pawn, spec.fire_size, nullptr);
  // The life outside the fight: the mood's level and the mood points of its
  // colony thoughts (the reader refused both for a pawn without a mood).
  if (spec.mood.has_value() || spec.mood_offset != 0.0f) {
    MoodNeed& mood = pawn.ai.needs.mood.value();
    if (spec.mood.has_value()) mood.cur_level = *spec.mood;
    mood.outside_mood_offset = spec.mood_offset;
  }
}

TeamRole role_of(const std::vector<Faction*>& factions, int defender, std::size_t team) {
  if (defender < 0) return TeamRole::Skirmisher;
  if (factions[team] == nullptr) return TeamRole::Attacker;
  return hostile_to(factions[team], factions[static_cast<std::size_t>(defender)]) ? TeamRole::Attacker
                                                                                    : TeamRole::Defender;
}

TeamSeat seat_of(const World& world, const Faction* faction) {
  if (faction == nullptr) return TeamSeat::Raider;
  const Faction* player = world.player_faction();
  if (player == nullptr) return TeamSeat::Raider;
  if (player->id == faction->id) return TeamSeat::Colonist;
  return hostile_to(faction, player) ? TeamSeat::Raider : TeamSeat::Ally;
}

}  // namespace

int ScenarioInstance::team_of(ThingId id) const {
  for (std::size_t t = 0; t < teams.size(); ++t) {
    for (const SquadInstance& squad : teams[t].squads) {
      for (const PawnInstance& pawn : squad.pawns) {
        if (pawn.pawn == id) return static_cast<int>(t);
      }
    }
  }
  return -1;
}

const PawnInstance* ScenarioInstance::pawn(ThingId id) const {
  for (const TeamInstance& team : teams) {
    for (const SquadInstance& squad : team.squads) {
      for (const PawnInstance& pawn : squad.pawns) {
        if (pawn.pawn == id) return &pawn;
      }
    }
  }
  return nullptr;
}

std::vector<ThingId> ScenarioInstance::pawns() const {
  std::vector<ThingId> out;
  for (const TeamInstance& team : teams) {
    for (const SquadInstance& squad : team.squads) {
      for (const PawnInstance& pawn : squad.pawns) out.push_back(pawn.pawn);
    }
  }
  return out;
}

std::vector<ThingId> ScenarioInstance::high_value_things() const {
  std::vector<ThingId> out;
  for (const TaggedThing& tagged : layout.tagged_things) {
    if (tagged.tag == "high_value") out.push_back(tagged.thing);
  }
  return out;
}

game::SimulationSettings settings_for(const ScenarioSpec& spec) {
  game::SimulationSettings settings;
  settings.update_rate_ticks = spec.options.update_rate_ticks;
  settings.difficulty = spec.options.difficulty;
  settings.simple_sidearms = spec.options.simple_sidearms;
  settings.run_and_gun = spec.options.run_and_gun;
  return settings;
}

ScenarioInstance build_scenario(game::Simulation& sim, const ScenarioSpec& source, const std::filesystem::path& data_dir,
                                const BeforeLords& before_lords) {
  World& world = sim.world();
  if (sim.started() || !world.factions().empty() || !world.things().empty()) {
    throw std::logic_error("build_scenario needs a fresh Simulation");
  }
  std::optional<ScenarioSpec> procedural;
  if (source.chaos_kits.has_value()) {
    procedural = source;
    populate_chaos_kits(world, *procedural);
  }
  const ScenarioSpec& spec = procedural.has_value() ? *procedural : source;
  const DataPack& pack = world.pack();
  ScenarioInstance instance;
  instance.name = spec.name;
  instance.seed = world.seed();
  instance.start_tick = world.tick();
  instance.timeout_ticks = spec.options.timeout_ticks;

  // Reinforcements and mech resurrection use the same generators as the initial squads.
  world.generate_reinforcement = [](World& w, const PawnKindDef& kind, FactionId side, SpawnAge age,
                                    Rand& rand) -> Pawn& {
    PawnGenerationRequest request;
    request.kind = &kind;
    request.faction = w.find_faction(side);
    if (age == SpawnAge::Newborn) {
      request.allowed_developmental_stages = DevelopmentalStage::Newborn;
    } else {
      request.fixed_biological_age = 0.0f;
    }
    return generate_pawn(w, request, rand);
  };
  world.replace_mech_weapon = detail::replace_mech_weapon;

  // 1. Factions and relations.
  const std::vector<Faction*> factions = make_factions(world, spec);

  // 2. The map.
  const int defender = defending_team(spec, pack);
  const int attacker = attacking_team(spec, pack);
  ArenaOwners owners;
  if (defender >= 0 && factions[static_cast<std::size_t>(defender)] != nullptr) {
    owners.defender = factions[static_cast<std::size_t>(defender)]->id;
  }
  if (attacker >= 0 && factions[static_cast<std::size_t>(attacker)] != nullptr) {
    owners.attacker = factions[static_cast<std::size_t>(attacker)]->id;
  }
  {
    Rand rand = world.rand(rng_purpose::kArena, ThingId{0});
    instance.layout = generate_arena(world, spec.map, owners, rand, data_dir);
  }
  const IntVec2 map_size = world.map().size();
  for (const TeamSpec& team : spec.teams) {
    for (const SquadSpec& squad : team.squads) {
      if (!squad.stage_cell.has_value()) continue;
      const Cell stage = instance.layout.transform_spec_cell(*squad.stage_cell);
      if (!stage.in_bounds(map_size)) {
        throw std::invalid_argument(spec.name + ": the stage cell (" + std::to_string(squad.stage_cell->x) + ", " +
                                    std::to_string(squad.stage_cell->z) + ") is off the map");
      }
    }
  }

  // 3. The pawns (fixed squads first; wealth-driven raid squads are generated
  // after non-edge colony defenders stand on the map so WealthWatcher sees
  // their buildings, items, pawns and implants).
  const bool has_wealth_squad = std::ranges::any_of(spec.teams, [](const TeamSpec& team) {
    return std::ranges::any_of(team.squads, [](const SquadSpec& squad) { return squad.points_from_wealth; });
  });
  std::vector<std::vector<std::vector<Pawn*>>> pawns(spec.teams.size());
  std::vector<std::vector<int>> squad_indices(spec.teams.size());
  SquadSizes sizes(spec.teams.size());
  int listed_index = 0;
  int squad_index = 0;
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    pawns[t].resize(spec.teams[t].squads.size());
    squad_indices[t].resize(spec.teams[t].squads.size());
    sizes[t].assign(spec.teams[t].squads.size(), 0);
    for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
      const SquadSpec& squad = spec.teams[t].squads[s];
      squad_indices[t][s] = squad_index++;
      if (squad.points_from_wealth) continue;
      std::vector<Pawn*>& members = pawns[t][s];
      members = generate_squad(world, spec, squad, factions[t], squad_indices[t][s], listed_index);
      // Pawn_PlayerSettings.hostilityResponse, which the scenario sets.
      for (Pawn* pawn : members) pawn->ai.hostility_response = squad.hostility_response;
      // A colony's gear as a saved colony holds it (loadout.hpp).
      if (factions[t] != nullptr && factions[t]->def->is_player) {
        for (Pawn* pawn : members) load_colony_gear(*pawn);
      }
      sizes[t][s] = static_cast<int>(members.size());
    }
  }
  const auto fill_instances = [&] {
    instance.teams.clear();
    for (std::size_t t = 0; t < spec.teams.size(); ++t) {
      TeamInstance& team = instance.teams.emplace_back();
      team.faction_def = spec.teams[t].faction;
      team.faction = factions[t] != nullptr ? factions[t]->id : kNoFaction;
      team.side = spec.teams[t].side;
      team.role = role_of(factions, defender, t);
      team.seat = seat_of(world, factions[t]);
      for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
        const SquadSpec& squad = spec.teams[t].squads[s];
        SquadInstance& out = team.squads.emplace_back();
        out.control = squad.control;
        out.lord = squad.lord;
        out.drafted = squad.drafted;
        out.hostility_response = squad.hostility_response;
        for (std::size_t p = 0; p < pawns[t][s].size(); ++p) {
          PawnInstance& pawn = out.pawns.emplace_back();
          pawn.pawn = pawns[t][s][p]->id;
          pawn.kind = pawns[t][s][p]->kind_def->def_name;
          pawn.vip_value = (squad.points.has_value() || squad.points_from_wealth) ? 0.0f : squad.pawns[p].vip_value;
        }
      }
    }
  };
  fill_instances();

  // 4. Side placement, spawned first: the raid's entry must reach the colony.
  {
    Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{0});
    const std::vector<TeamPlacement> placed = place_teams(world, spec, instance.layout, sizes, rand);
    for (std::size_t t = 0; t < spec.teams.size(); ++t) {
      if (spec.teams[t].side == TeamSide::Edge) continue;
      for (std::size_t s = 0; s < placed[t].squads.size(); ++s) {
        for (std::size_t p = 0; p < placed[t].squads[s].size(); ++p) {
          const PawnStart& start = placed[t].squads[s][p];
          instance.teams[t].squads[s].pawns[p].start = start;
          sim.spawn(*pawns[t][s][p], start.cell, start.rotation);
        }
      }
    }
  }

  // 4b. Wealth-driven raid squads (StorytellerUtility.DefaultThreatPointsNow):
  // evaluated once the colony buildings, items, pawns and implants are spawned.
  if (has_wealth_squad) {
    const float diff_scale = world.difficulty != nullptr ? world.difficulty->threat_scale : 1.0f;
    ThreatPointsParams base_params;
    base_params.threat_scale = diff_scale * spec.options.threat_scale;
    const ThreatPointsBreakdown base_breakdown = default_threat_points_now(world, base_params);
    instance.threat_points = base_breakdown;
    bool placed_non_edge_wealth = false;
    for (std::size_t t = 0; t < spec.teams.size(); ++t) {
      for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
        const SquadSpec& squad = spec.teams[t].squads[s];
        if (!squad.points_from_wealth) continue;
        ThreatPointsParams sq_params = base_params;
        if (squad.wealth_min_points.has_value()) sq_params.min_points = *squad.wealth_min_points;
        if (squad.wealth_max_points.has_value()) sq_params.max_points = *squad.wealth_max_points;
        const float pts = mathf::clamp((base_breakdown.wealth_points + base_breakdown.pawn_points) *
                                           sq_params.random_factor * sq_params.adaptation_factor *
                                           sq_params.threat_scale * sq_params.days_factor,
                                       sq_params.min_points, sq_params.max_points);
        instance.threat_points->total_points = pts;
        std::vector<Pawn*>& members = pawns[t][s];
        members = generate_squad(world, spec, squad, factions[t], squad_indices[t][s], listed_index, pts);
        for (Pawn* pawn : members) pawn->ai.hostility_response = squad.hostility_response;
        sizes[t][s] = static_cast<int>(members.size());
        SquadInstance& out = instance.teams[t].squads[s];
        for (Pawn* p_ptr : members) {
          PawnInstance& pi = out.pawns.emplace_back();
          pi.pawn = p_ptr->id;
          pi.kind = p_ptr->kind_def->def_name;
          pi.vip_value = 0.0f;
        }
        if (spec.teams[t].side != TeamSide::Edge) placed_non_edge_wealth = true;
      }
    }
    if (placed_non_edge_wealth) {
      Rand rand = world.rand(rng_purpose::kSidePlacement, ThingId{1});
      const std::vector<TeamPlacement> placed = place_teams(world, spec, instance.layout, sizes, rand);
      for (std::size_t t = 0; t < spec.teams.size(); ++t) {
        if (spec.teams[t].side == TeamSide::Edge) continue;
        for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
          if (!spec.teams[t].squads[s].points_from_wealth) continue;
          for (std::size_t p = 0; p < placed[t].squads[s].size(); ++p) {
            const PawnStart& start = placed[t].squads[s][p];
            instance.teams[t].squads[s].pawns[p].start = start;
            sim.spawn(*pawns[t][s][p], start.cell, start.rotation);
          }
        }
      }
    }
  }

  // 5. The raid's arrival, group by group. A siege's crews (its man_turrets
  // squads) start at the raid's own emplacements, which the map places, as
  // a siege that set its camp up already.
  const int raiders = raid_team(spec);
  std::vector<Pawn*> raid_pawns;
  std::vector<PawnInstance*> raid_instances;
  if (raiders >= 0) {
    const std::size_t r = static_cast<std::size_t>(raiders);
    std::vector<const Building*> emplacements;
    std::size_t crew_pawns = 0;
    for (std::size_t s = 0; s < pawns[r].size(); ++s) {
      const bool crew = spec.teams[r].squads[s].lord == SquadLord::ManTurrets;
      if (crew && emplacements.empty()) {
        emplacements = own_mannable_turrets(world, *factions[r]);
        if (emplacements.empty()) {
          throw std::invalid_argument(spec.name + ": a raid's man_turrets crew needs the raid's own emplacements");
        }
      }
      for (std::size_t p = 0; p < pawns[r][s].size(); ++p) {
        if (crew) {
          const Cell cell = siege_crew_cell(world, *emplacements[crew_pawns++ % emplacements.size()]);
          instance.teams[r].squads[s].pawns[p].start = {cell, Rot4::south()};
          sim.spawn(*pawns[r][s][p], cell, Rot4::south());
          continue;
        }
        raid_pawns.push_back(pawns[r][s][p]);
        raid_instances.push_back(&instance.teams[r].squads[s].pawns[p]);
      }
    }
    Rand rand = world.rand(rng_purpose::kRaidArrival, ThingId{0});
    instance.raid = arrive_raid(world, *spec.raid, instance.layout, static_cast<int>(raid_pawns.size()), rand);
    for (const RaidArrivalGroup& group : instance.raid->groups) {
      for (const int p : group.pawns) {
        const std::size_t i = static_cast<std::size_t>(p);
        raid_instances[i]->start = {instance.raid->cells[i], instance.raid->spawn_rotation};
        sim.spawn(*raid_pawns[i], instance.raid->cells[i], instance.raid->spawn_rotation);
      }
    }
  }

  // 6. Map.FinalizeInit and the first MapUpdate.
  sim.start();

  if (before_lords) before_lords(sim, instance);

  // 7. The lords (or Scaria + ManhunterPermanent for factionless manhunter packs),
  // their ids continuing the game's (kLordIds).
  sim.ai().next_lord_id = world.rand(rng_purpose::kLordIds, ThingId{0}).range(0, kLordIdSpan);
  Rand lord_rand = world.rand(rng_purpose::kRaidSeed, ThingId{0});
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    const TeamSpec& team_spec = spec.teams[t];
    TeamInstance& team = instance.teams[t];
    if (is_manhunter_team(team_spec)) {
      const HediffDef& scaria_def = pack.get<HediffDef>("Scaria");
      const MentalStateDef& manhunter_def = pack.get<MentalStateDef>("ManhunterPermanent");
      for (std::size_t s = 0; s < team_spec.squads.size(); ++s) {
        const std::optional<int> stay_ticks = team_spec.squads[s].manhunter_exit_ticks;
        for (Pawn* pawn : pawns[t][s]) {
          HediffRecord scaria = health::make_hediff(world, *pawn, scaria_def, nullptr);
          health::add_hediff(world, *pawn, std::move(scaria), nullptr);
          try_start_mental_state(world, sim.ai(), *pawn, manhunter_def,
                                 MentalStateStart{.forced = true, .force_wake = true});
          // RimWorld IncidentWorker_AggressiveAnimals: exitMapAfterTick = TicksGame + Rand.Range(60000, 120000).
          const int duration = stay_ticks.has_value()
                                   ? *stay_ticks
                                   : world.rand(rng_purpose::kRaidSeed, pawn->id).range(60000, 120000);
          pawn->ai.mind.exit_map_after_tick = world.tick() + duration;
        }
      }
      continue;
    }
    const Faction& faction = *factions[t];
    if (team_spec.side == TeamSide::Edge) {
      const SquadSpec& first = team_spec.squads[0];
      const std::optional<Cell> stage = first.stage_cell.has_value()
                                            ? std::optional<Cell>(instance.layout.transform_spec_cell(*first.stage_cell))
                                            : std::nullopt;
      make_raid_lords(world, sim.ai(), *strategy_of(first.lord), faction, raid_pawns, instance.raid->pawn_groups,
                      spec.raid->can_timeout_or_flee, stage, lord_rand);
      for (std::size_t s = 0; s < team_spec.squads.size(); ++s) {
        if (team_spec.squads[s].lord != SquadLord::ManTurrets) continue;
        make_lord(world, sim.ai(), faction, std::make_unique<LordJob_ManTurrets>(), pawns[t][s]);
      }
      continue;
    }
    for (std::size_t s = 0; s < team_spec.squads.size(); ++s) {
      const SquadSpec& squad = team_spec.squads[s];
      SquadInstance& out = team.squads[s];
      out.center = squad_center(out.pawns);
      const std::vector<Pawn*>& members = pawns[t][s];
      switch (squad.lord) {
        case SquadLord::None: break;
        case SquadLord::AssaultColony:
        case SquadLord::StageThenAttack: {
          const std::optional<Cell> stage =
              squad.stage_cell.has_value()
                  ? std::optional<Cell>(instance.layout.transform_spec_cell(*squad.stage_cell))
                  : std::nullopt;
          make_raid_lords(world, sim.ai(), *strategy_of(squad.lord), faction, members, {}, true, stage, lord_rand);
          break;
        }
        case SquadLord::DefendPoint:
          out.defend_point = team_spec.side == TeamSide::Defender && instance.layout.colony_center.is_valid()
                                 ? instance.layout.colony_center
                                 : out.center;
          make_defend_point_lord(world, sim.ai(), faction, *out.defend_point, members);
          break;
        case SquadLord::ExitMapBest: make_exit_map_best_lord(world, sim.ai(), faction, members); break;
        case SquadLord::ManTurrets:
          make_lord(world, sim.ai(), faction, std::make_unique<LordJob_ManTurrets>(), members);
          break;
      }
    }
  }
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
      SquadInstance& out = instance.teams[t].squads[s];
      if (!out.center.is_valid()) out.center = squad_center(out.pawns);
      for (std::size_t p = 0; p < out.pawns.size(); ++p) {
        const Lord* lord = lord_of(sim.ai(), *pawns[t][s][p]);
        out.pawns[p].lord = lord != nullptr ? lord->load_id : kNoLord;
        if (lord != nullptr && std::ranges::find(out.lords, lord->load_id) == out.lords.end()) {
          out.lords.push_back(lord->load_id);
        }
      }
      std::ranges::sort(out.lords);
    }
  }

  // 8. The drafts (the Drafted setter turns fire at will on).
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
      if (!spec.teams[t].squads[s].drafted) continue;
      for (Pawn* pawn : pawns[t][s]) set_drafted(world, sim.ai(), *pawn, true);
    }
  }

  // 9. The listed pawns' starting conditions: injuries (a pawn they down is
  // undrafted, as any downed pawn) and fires.
  for (std::size_t t = 0; t < spec.teams.size(); ++t) {
    for (std::size_t s = 0; s < spec.teams[t].squads.size(); ++s) {
      const SquadSpec& squad = spec.teams[t].squads[s];
      if (squad.points.has_value() || squad.points_from_wealth) continue;
      for (std::size_t p = 0; p < squad.pawns.size(); ++p) {
        apply_starting_conditions(world, spec.name, squad.pawns[p], *pawns[t][s][p]);
      }
    }
  }

  // The objectives.
  const Cell colony_center = instance.layout.colony_center;
  for (TeamInstance& team : instance.teams) {
    if (team.role == TeamRole::Attacker) {
      add_once(team.objectives, colony_center);
      continue;
    }
    for (const SquadInstance& squad : team.squads) {
      if (squad.defend_point.has_value()) {
        add_once(team.objectives, *squad.defend_point);
      } else if (team.role == TeamRole::Defender) {
        add_once(team.objectives, colony_center.is_valid() ? colony_center : squad.center);
      }
    }
  }
  return instance;
}

BuiltScenario make_simulation(std::shared_ptr<const DataPack> pack, const ScenarioSpec& spec, std::uint64_t seed,
                              const std::filesystem::path& data_dir, std::vector<ThinkTreeInsert> think_tree_inserts,
                              const BeforeLords& before_lords) {
  game::SimulationSettings settings = settings_for(spec);
  settings.think_tree_inserts = std::move(think_tree_inserts);
  BuiltScenario built;
  built.sim = std::make_unique<game::Simulation>(std::move(pack), seed, std::move(settings));
  built.instance = build_scenario(*built.sim, spec, data_dir, before_lords);
  return built;
}

}  // namespace rwsim::scenario
