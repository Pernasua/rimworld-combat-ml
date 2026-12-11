#include "live_replay_internal.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "rwsim/ai/needs.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::tools::live_replay {
namespace {

game::SimulationSettings settings(const Json& header) {
  game::SimulationSettings result;
  result.difficulty = std::string(text(header, "difficulty", "Rough"));
  result.update_rate_ticks = integer(header, "updateRate", 1);
  result.simulate_power_nets = false;
  return result;
}

std::uint64_t replay_seed(const Json& header) {
  const Json* seed = member(header, "simSeed");
  return seed == nullptr ? 0 : static_cast<std::uint64_t>(seed->as_int64());
}

template <class Def>
const Def* optional_def(const DataPack& pack, const Json& record, std::string_view field) {
  const std::string_view name = text(record, field);
  return name.empty() ? nullptr : pack.find<Def>(name);
}

int last_recorded_id(const Json& value) {
  int latest = -1;
  if (value.is_object()) {
    latest = integer(value, "id", -1);
    for (const JsonMember& member : value.as_object()) latest = std::max(latest, last_recorded_id(member.value));
  } else if (value.is_array()) {
    for (const Json& row : value.as_array()) latest = std::max(latest, last_recorded_id(row));
  }
  return latest;
}

Cell position(const Json& record) {
  return {record.at("x").as_int(), record.at("z").as_int()};
}

template <NamedEnum T>
T enum_field(const Json& record, std::string_view field, T fallback) {
  const Json* value = member(record, field);
  if (value == nullptr) return fallback;
  T result{};
  const std::string name = value->is_int() ? std::to_string(value->as_int()) : value->as_string();
  if (!parse_enum(name, result)) throw std::invalid_argument("invalid " + std::string(field) + " " + name);
  return result;
}

ThingDef make_replay_corpse_def() {
  ThingDef def;
  def.def_name = "Corpse_ReplayPlaceholder";
  def.thing_class = "Corpse";
  def.category = ThingCategory::Item;
  def.path_cost = 14;  // RimWorld ThingDefGenerator_Corpses.GenerateCorpseDef.
  def.passability = Traversability::Standable;
  def.stack_limit = 1;
  def.use_hit_points = false;
  return def;
}

}  // namespace

ReplayState::ReplayState(const Json& archive, std::shared_ptr<const DataPack> pack)
    : corpse_def(make_replay_corpse_def()),
      sim(std::move(pack), replay_seed(archive.at("header")), settings(archive.at("header"))),
      world(sim.world()) {
  const Json& initial = archive.at("initial");
  const Json& map = initial.at("map");
  const Json& effects = initial.find("effects") == nullptr ? initial : initial.at("effects");
  const auto& pawns = initial.at("pawns").as_array();
  const int tick = initial.at("tick").as_int();
  if (tick < 0) throw std::invalid_argument("initial.tick cannot be negative");
  const int latest_id = std::max(last_recorded_id(initial), last_recorded_id(archive.at("commands")));
  if (latest_id >= std::numeric_limits<ThingId>::max() - 1) throw std::invalid_argument("replay ids exceed range");
  world.use_recorded_thing_ids(latest_id + 1);
  world.set_tick(tick);
  world.allow_shared_destination_reservations = true;
  episode.start_tick = integer(archive.at("header"), "fightStartTick", tick);
  sim.ai().replay_recorded_jobs = true;

  restore_factions(map, pawns);
  restore_map(map);
  if (const Json* identity = member(archive.at("header"), "map")) apply_map_conditions(*identity);
  for (const Json& record : pawns) restore_pawn(record);
  for (const Json& record : list(effects, "fires")) {
    const Cell cell = position(record);
    if (const Json* parent = member(record, "parentId")) {
      if (Thing* thing = find(parent->as_int())) {
        combat::try_attach_fire(world, *thing, record.at("size").as_float(), nullptr);
      } else {
        issue("fires", "initial fire is attached to an unrecorded thing");
      }
    } else if (!combat::try_start_fire_in(world, cell, record.at("size").as_float(), nullptr)) {
      issue("fires", "initial fire cell cannot burn in this ruleset");
    }
  }
  for (const Json& record : list(effects, "smoke")) {
    const Json* density = member(record, "density");
    if (density != nullptr) {
      world.map().gas_grid().add_gas(position(record), GasType::BlindSmoke, density->as_int(), false);
    }
    if (member(record, "ceDensity") != nullptr) issue("smoke", "initial CE smoke lifetime was not restored");
  }
  if (!list(effects, "projectiles").empty()) {
    issue("*", "projectiles were already in flight when capture started");
  }

  sim.start();
  for (const Json& record : pawns) restore_activity(record);
}

void ReplayState::issue(std::string_view field, std::string_view reason, std::optional<int> pawn_id) {
  for (const Json& prior : issues.as_array()) {
    if (text(prior, "field") == field && text(prior, "reason") == reason &&
        integer(prior, "pawnId", -1) == pawn_id.value_or(-1)) return;
  }
  Json row = Json::object();
  row.set("field", field);
  row.set("reason", reason);
  row.set("fromTick", world.tick());
  if (pawn_id) row.set("pawnId", *pawn_id);
  issues.push_back(std::move(row));
}

void ReplayState::bind(int live_id, Thing& thing) {
  if (live_id < 0 || !things.emplace(live_id, &thing).second) {
    throw std::invalid_argument("invalid or duplicate live thing id " + std::to_string(live_id));
  }
  live_ids.emplace(thing.id, live_id);
}

Thing* ReplayState::find(int id) const {
  auto it = things.find(id);
  return it == things.end() ? nullptr : it->second;
}

void ReplayState::restore_factions(const Json& map, const JsonArray& pawns) {
  std::map<int, int> sides;
  const auto add = [&](const Json& record, std::string_view key, std::string_view def_key) {
    const int id = integer(record, key, -1);
    if (id < 0 || factions.contains(id)) return;
    const FactionDef* def = optional_def<FactionDef>(world.pack(), record, def_key);
    if (def == nullptr) {
      issue("*", "unavailable faction def " + std::string(text(record, def_key)));
      return;
    }
    factions.emplace(id, world.make_faction(def, def->def_name).id);
    sides.emplace(id, integer(record, "side", -1));
  };
  for (const Json& faction : list(map, "factions")) add(faction, "id", "def");
  for (const Json& pawn : pawns) add(pawn, "factionId", "faction");
  for (const Json& building : list(map, "buildings")) add(building, "factionId", "faction");

  for (auto a = factions.begin(); a != factions.end(); ++a) {
    for (auto b = std::next(a); b != factions.end(); ++b) {
      const int a_side = sides.at(a->first);
      const int b_side = sides.at(b->first);
      const bool hostile = a_side >= 0 && b_side >= 0 && a_side != b_side;
      set_relation(*world.find_faction(a->second), *world.find_faction(b->second), hostile ? -100 : 0,
                   hostile ? FactionRelationKind::Hostile : FactionRelationKind::Neutral);
    }
  }
  for (const Json& record : list(map, "factions")) {
    const auto a = factions.find(record.at("id").as_int());
    if (a == factions.end()) continue;
    for (const Json& hostile : list(record, "hostileTo")) {
      const auto b = factions.find(hostile.as_int());
      if (b != factions.end() && a != b) {
        set_relation(*world.find_faction(a->second), *world.find_faction(b->second), -100,
                     FactionRelationKind::Hostile);
      }
    }
  }
  for (const Json& relation : list(map, "factionRelations")) {
    const auto a = factions.find(relation.at("a").as_int());
    const auto b = factions.find(relation.at("b").as_int());
    if (a == factions.end() || b == factions.end() || a == b) continue;
    const auto kind = enum_field(relation, "kind", flag(relation, "hostile", false)
                                                     ? FactionRelationKind::Hostile : FactionRelationKind::Neutral);
    set_relation(*world.find_faction(a->second), *world.find_faction(b->second),
                 integer(relation, "goodwill", kind == FactionRelationKind::Hostile ? -100 : 0), kind);
  }

  for (const auto& [live_id, faction_id] : factions) {
    const auto& faction = *world.find_faction(faction_id);
    env::Team team;
    team.name = faction.def->def_name;
    team.seat = is_player(faction) ? env::Seat::Colonist : env::Seat::Raider;
    if (const Faction* player = world.player_faction(); player != nullptr && !is_player(faction) &&
        !hostile_to(&faction, player)) team.seat = env::Seat::Ally;
    team.tier = env::TierSettings::unshackled();
    episode.teams.push_back(std::move(team));
  }
  if (episode.teams.empty()) episode.teams.emplace_back();
}

Thing* ReplayState::restore_item(const Json& record) {
  const DataPack& pack = world.pack();
  const ThingDef* def = optional_def<ThingDef>(pack, record, "def");
  if (def == nullptr) return nullptr;
  const ThingDef* stuff = optional_def<ThingDef>(pack, record, "stuff");
  if (!text(record, "stuff").empty() && stuff == nullptr) return nullptr;
  const int id = integer(record, "id", -1);
  Thing& thing = make_thing(world, def, stuff, id);
  thing.hit_points = integer(record, "hp", thing.hit_points);
  thing.stack_count = integer(record, "count", thing.stack_count);
  thing.forbidden = flag(record, "forbidden", thing.forbidden);
  if (member(record, "quality") != nullptr) thing.quality = enum_field(record, "quality", QualityCategory::Normal);
  if (thing.apparel_charges) {
    thing.apparel_charges->remaining_charges = integer(record, "charges", thing.apparel_charges->remaining_charges);
  }
  if (id >= 0) bind(id, thing);
  return &thing;
}

void ReplayState::apply_map_conditions(const Json& record) {
  auto& conditions = world.map().conditions;
  conditions.sky_glow = number(record, "skyGlow", conditions.sky_glow);
  conditions.move_speed_multiplier = number(record, "weatherMoveSpeedMultiplier", conditions.move_speed_multiplier);
  conditions.weather_accuracy_multiplier =
      number(record, "weatherAccuracyMultiplier", conditions.weather_accuracy_multiplier);
}

void ReplayState::restore_map(const Json& record) {
  const int width = record.at("width").as_int();
  const int height = record.at("height").as_int();
  const auto& cells = record.at("cells").as_array();
  if (width <= 0 || height <= 0 || static_cast<std::int64_t>(width) * height > std::numeric_limits<int>::max() ||
      static_cast<std::size_t>(width) * height != cells.size()) {
    throw std::invalid_argument("initial.map bounds and terrain/roof grid disagree");
  }
  Map& map = world.create_map({width, height});
  const bool orbital = flag(record, "inVacuum", false);
  if (orbital) map.enable_vacuum();
  map.conditions.sky_glow = number(record, "skyGlow", map.conditions.sky_glow);
  map.conditions.move_speed_multiplier =
      number(record, "moveSpeedMultiplier", map.conditions.move_speed_multiplier);
  map.conditions.weather_accuracy_multiplier =
      number(record, "weatherAccuracyMultiplier", map.conditions.weather_accuracy_multiplier);
  map.conditions.wind_speed = number(record, "windSpeed", map.conditions.wind_speed);
  const DataPack& pack = world.pack();
  for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
    const Json& row = cells[static_cast<std::size_t>(i)];
    const Cell cell{i % width, i / width};
    if (number(row, "snowDepth", 0.0f) > 0.0f) issue("position", "snow movement costs are unmodeled");
    const TerrainDef* terrain = optional_def<TerrainDef>(pack, row, "terrain");
    if (terrain == nullptr) {
      issue("*", "unavailable initial terrain " + std::string(text(row, "terrain")));
    } else {
      auto& grid = map.terrain_grid();
      const auto* foundation = optional_def<TerrainDef>(pack, row, "foundation");
      if (orbital && (terrain->is_foundation || foundation != nullptr || terrain->layerable)) {
        grid.set_terrain(cell, &pack.get<TerrainDef>("Space"));
      }
      if (terrain->is_foundation) {
        grid.set_foundation(cell, terrain);
      } else {
        if (foundation != nullptr) grid.set_foundation(cell, foundation);
        grid.set_terrain(cell, terrain);
      }
    }
    if (!text(row, "roof").empty()) {
      const RoofDef* roof = optional_def<RoofDef>(pack, row, "roof");
      if (roof == nullptr) issue("*", "unavailable roof " + std::string(text(row, "roof")));
      else map.roof_grid().set_roof(cell, roof);
    }
  }
  for (const std::string_view group : {"buildings", "things"}) {
    for (const Json& row : list(record, group)) {
      Thing* thing = restore_item(row);
      if (thing == nullptr) {
        issue("*", "unavailable initial map thing " + std::string(text(row, "def")));
        continue;
      }
      if (auto faction = factions.find(integer(row, "factionId", -1)); faction != factions.end()) {
        thing->faction = faction->second;
      }
      if (Building* building = as_building(*thing)) {
        if (building->door) {
          auto& door = *building->door;
          door.open = flag(row, "open", false);
          door.hold_open = flag(row, "holdOpen", false);
          door.ticks_until_close = integer(row, "ticksUntilClose", door.ticks_until_close);
          door.ticks_since_open = integer(row, "ticksSinceOpen", door.ticks_since_open);
          door.last_friendly_touch_tick = integer(row, "lastFriendlyTouchTick", door.last_friendly_touch_tick);
        }
        if (const Json* power = member(row, "powerOn"); power != nullptr && building->power_on) {
          building->power_on = power->as_bool();
        }
        if (const Json* fuel = member(row, "fuel"); fuel != nullptr && building->fuel) {
          building->fuel = fuel->as_float();
        }
      }
      sim.spawn(*thing, position(row), Rot4(integer(row, "rotation", 0)));
    }
  }
  for (const Json& row : list(record, "groundItems")) {
    if (Thing* item = restore_item(row.at("item"))) {
      sim.spawn(*item, position(row));
    } else {
      issue("observationChecksum", "unavailable ground item " + std::string(text(row.at("item"), "def")));
    }
  }
}

void ReplayState::restore_hediffs(Pawn& pawn, const Json& record) {
  const int live_id = live_ids.at(pawn.id);
  const BodyDef* body = race_props(pawn).body;
  for (const Json& row : list(record, "hediffs")) {
    const HediffDef* def = optional_def<HediffDef>(world.pack(), row, "def");
    const int part_index = integer(row, "partIndex", -1);
    if (def == nullptr || part_index < -1 ||
        (part_index >= 0 && (body == nullptr || static_cast<std::size_t>(part_index) >= body->all_parts.size()))) {
      issue("*", "unavailable hediff or body part for " + std::string(text(row, "def")), live_id);
      continue;
    }
    const BodyPartRecord* part = part_index < 0 ? nullptr : body->all_parts[static_cast<std::size_t>(part_index)];
    HediffRecord hediff = health::make_hediff(world, pawn, *def, part);
    hediff.severity = row.at("severity").as_float();
    hediff.age_ticks = integer(row, "ageTicks", hediff.age_ticks);
    hediff.tick_added = integer(row, "tickAdded", hediff.tick_added);
    if (health::is_injury(hediff) && member(row, "permanent") == nullptr) {
      issue("hp", "initial injury permanence was not recorded", live_id);
      issue("pain", "initial injury permanence was not recorded", live_id);
      issue("position", "initial injury permanence can affect movement", live_id);
      issue("observationChecksum", "initial injury permanence was not recorded", live_id);
    }
    hediff.is_permanent = flag(row, "permanent", hediff.is_permanent);
    hediff.permanent_damage_threshold =
        number(row, "permanentDamageThreshold", hediff.permanent_damage_threshold);
    if (const Json* category = member(row, "painCategory")) {
      if (category->is_int()) {
        const int value = category->as_int();
        if (value != 0 && value != 1 && value != 3 && value != 6) {
          throw std::invalid_argument("invalid initial injury pain category");
        }
        hediff.pain_category = static_cast<PainCategory>(value);
      } else {
        const auto value = category->as_string();
        if (value == "Painless") hediff.pain_category = PainCategory::Painless;
        else if (value == "LowPain") hediff.pain_category = PainCategory::LowPain;
        else if (value == "MediumPain") hediff.pain_category = PainCategory::MediumPain;
        else if (value == "HighPain") hediff.pain_category = PainCategory::HighPain;
        else throw std::invalid_argument("invalid initial injury pain category " + value);
      }
    }
    hediff.causes_no_pain = flag(row, "causesNoPain", hediff.causes_no_pain);
    hediff.is_fresh = flag(row, "fresh", hediff.is_fresh);
    hediff.tend_ticks_left = integer(row, "tendTicks", hediff.tend_ticks_left);
    hediff.tend_quality = number(row, "tendQuality", hediff.tend_quality);
    hediff.total_tend_quality = number(row, "totalTendQuality", hediff.total_tend_quality);
    hediff.ticks_to_disappear = integer(row, "ticksToDisappear", hediff.ticks_to_disappear);
    hediff.level = integer(row, "level", hediff.level);
    // These hediffs have already gone through PostAdd in the live game. Running
    // it again can grant a different psylink ability and merge separate wounds.
    pawn.health.hediffs.push_back(std::move(hediff));
  }
}

void ReplayState::sync_hediffs(Pawn& pawn, const Json& record) {
  pawn.health.hediffs.clear();
  restore_hediffs(pawn, record);
  pawn.health.cached_pain = -1.0f;
  pawn.health.cached_bleed_rate = -1.0f;
  pawn.health.cached_has_head.reset();
  pawn.health.cached_any_hediff_prevents_crawling.reset();
  pawn.health.cached_has_regeneration.reset();
  pawn.health.cached_damage_factors.clear();
  pawn.health.capacity_cache.clear();
  pawn.health.summary_health_dirty = true;
}

void ReplayState::restore_ability(Pawn& pawn, const Json& row) {
  const std::string_view name = row.is_string() ? std::string_view(row.as_string()) : text(row, "def");
  const AbilityDef* def = world.pack().find<AbilityDef>(name);
  if (def == nullptr) {
    issue("observationChecksum", "unavailable ability " + std::string(name), live_ids.at(pawn.id));
    return;
  }
  Thing* weapon = primary(pawn);
  AbilityState* ability = nullptr;
  if (weapon != nullptr && weapon->equippable_ability && weapon->equippable_ability->def == def) {
    ability = &*weapon->equippable_ability;
  } else {
    combat::gain_ability(pawn, *def);
    ability = combat::get_ability(pawn, *def);
  }
  ability->charges = integer(row, "charges", ability->charges);
  ability->last_cast_tick = integer(row, "lastCastTick", ability->last_cast_tick);
  const int cooldown = integer(row, "cooldownTicksRemaining", 0);
  if (cooldown > 0) {
    ability->in_cooldown = true;
    ability->cooldown_duration = integer(row, "cooldownDuration", cooldown);
    ability->cooldown_end_tick = world.tick() + cooldown;
  }
}

void ReplayState::restore_ce(Pawn& pawn, const Json& record) {
  const Json* ce = member(record, "ce");
  if (ce == nullptr || world.ruleset() != Ruleset::CombatExtended) return;
  if (auto& suppression = pawn.combat.ce.suppressable) {
    suppression->current_suppression = number(*ce, "suppression", suppression->current_suppression);
    suppression->is_suppressed = flag(*ce, "suppressed", suppression->is_suppressed);
    suppression->ticks_until_decay = integer(*ce, "ticksUntilDecay", suppression->ticks_until_decay);
    suppression->ticks_hunkered = integer(*ce, "ticksHunkered", suppression->ticks_hunkered);
    suppression->is_crouch_walking = flag(*ce, "crouchWalking", suppression->is_crouch_walking);
  }
  if (Thing* weapon = primary(pawn); weapon != nullptr) {
    if (weapon->fire_modes) {
      weapon->fire_modes->current_aim_mode = enum_field(*ce, "aimMode", weapon->fire_modes->current_aim_mode);
    }
  }
  if (Thing* weapon = primary(pawn); weapon != nullptr && weapon->ammo_user) {
    auto& ammo = *weapon->ammo_user;
    ammo.cur_mag_count = integer(*ce, "magazine", ammo.cur_mag_count);
    if (ce->find("ammo") != nullptr) ammo.current_ammo = optional_def<ThingDef>(world.pack(), *ce, "ammo");
    if (ce->find("selectedAmmo") != nullptr) {
      ammo.selected_ammo = optional_def<ThingDef>(world.pack(), *ce, "selectedAmmo");
    } else {
      ammo.selected_ammo = ammo.current_ammo;
    }
  }
  combat::ce::update_inventory(world, pawn);
}

void ReplayState::restore_pawn(const Json& record) {
  const DataPack& pack = world.pack();
  const int live_id = record.at("id").as_int();
  const ThingDef* race = optional_def<ThingDef>(pack, record, "def");
  const PawnKindDef* kind = optional_def<PawnKindDef>(pack, record, "kind");
  if (race == nullptr || kind == nullptr) {
    issue("*", "unavailable race or pawn kind " + std::string(text(record, "def")) + "/" +
                   std::string(text(record, "kind")), live_id);
    return;
  }
  Pawn* made = as_pawn(make_thing(world, race, nullptr, live_id));
  if (made == nullptr) throw std::invalid_argument("initial pawn def is not a Pawn");
  Pawn& pawn = *made;
  bind(live_id, pawn);
  pawn.kind_def = kind;
  if (const Json* rate = member(record, "updateRate")) pawn.recorded_update_rate = rate->as_int();
  pawn.tick_delta = integer(record, "tickDelta", pawn.tick_delta);
  if (pawn.tick_delta < 0) throw std::invalid_argument("recorded pawn tickDelta must be nonnegative");
  const auto faction = factions.find(integer(record, "factionId", -1));
  pawn.faction = faction == factions.end() ? kNoFaction : faction->second;
  pawn.gender = enum_field(record, "gender", Gender::None);
  if (const Json* age = member(record, "ageBiologicalTicks")) {
    pawn.age_biological_ticks = age->as_int64();
  } else {
    pawn.age_biological_ticks = 30 * 3600000;
  }
  pawn.growth = number(record, "growth", pawn.growth);
  pawn.childhood = optional_def<BackstoryDef>(pack, record, "childhood");
  pawn.adulthood = optional_def<BackstoryDef>(pack, record, "adulthood");
  pawn.xenotype = optional_def<XenotypeDef>(pack, record, "xenotype");
  pawn.join_tick = integer(record, "joinTick", pawn.join_tick);
  pawn.drafted = flag(record, "drafted", false);
  pawn.fire_at_will = flag(record, "fireAtWill", true);
  if (const Json* self_tend = member(record, "selfTend")) {
    pawn.ai.self_tend = self_tend->as_bool();
  } else {
    // RimWorld raiders have null playerSettings, so DraftedOrders.FieldTendLegal
    // does not apply the selfTend gate to non-player pawns.
    const Faction* player = world.player_faction();
    pawn.ai.self_tend = player == nullptr || pawn.faction != player->id;
  }
  pawn.ai.last_non_waiting_tick = world.tick();
  pawn.health.psychic_entropy.current_entropy = number(record, "entropy", pawn.health.psychic_entropy.current_entropy);
  pawn.health.psychic_entropy.current_psyfocus =
      number(record, "psyfocus", pawn.health.psychic_entropy.current_psyfocus);
  if (flag(record, "dead", false)) pawn.health.state = PawnHealthState::Dead;
  else if (flag(record, "downed", false)) pawn.health.state = PawnHealthState::Down;

  for (const Json& row : list(record, "skills")) {
    const auto* def = optional_def<SkillDef>(pack, row, "def");
    if (def == nullptr) issue("observationChecksum", "unknown skill " + std::string(text(row, "def")), live_id);
    else pawn.skills.push_back({def, row.at("level").as_int(), enum_field(row, "passion", Passion::None),
                                number(row, "xp", 0.0f)});
  }
  for (const Json& row : list(record, "traits")) {
    const auto* def = optional_def<TraitDef>(pack, row, "def");
    if (def == nullptr) issue("*", "unavailable trait " + std::string(text(row, "def")), live_id);
    else pawn.traits.push_back({def, integer(row, "degree", 0), flag(row, "suppressed", false)});
  }
  for (const Json& row : list(record, "genes")) {
    const auto* def = optional_def<GeneDef>(pack, row, "def");
    if (def == nullptr) issue("*", "unavailable gene " + std::string(text(row, "def")), live_id);
    else pawn.genes.push_back({def, flag(row, "xenogene", false), flag(row, "overridden", !flag(row, "active", true)),
                               number(row, "resourceCur", 0.0f), number(row, "resourceMax", 0.0f),
                               number(row, "resourceTarget", 0.5f)});
  }
  restore_hediffs(pawn, record);
  add_or_remove_needs_as_appropriate(world, pawn);
  set_initial_need_levels(pawn);

  for (const std::string_view group : {"equipment", "apparel", "inventory"}) {
    for (const Json& row : list(record, group)) {
      Thing* item = restore_item(row);
      if (item == nullptr) {
        issue("*", "unavailable gear " + std::string(text(row, "def")), live_id);
        continue;
      }
      item->holder = &pawn;
      if (group == "equipment") {
        pawn.equipment.push_back(item);
        combat::notify_equipped(pawn, *item);
      } else if (group == "apparel") {
        pawn.apparel.push_back(item);
        combat::notify_apparel_added(pawn, *item);
      } else {
        pawn.inventory.push_back(item);
      }
    }
  }
  for (const Json& row : list(record, "abilities")) restore_ability(pawn, row);
  restore_ce(pawn, record);
  const Cell cell = position(record);
  const Rot4 facing(integer(record, "facing", 0));
  if (pawn.dead() || !flag(record, "spawned", true)) {
    pawn.position = cell;
    pawn.rotation = facing;
  } else {
    sim.spawn(pawn, cell, facing);
    if (pawn.position != cell) issue("position", "initial pawn cell is unwalkable in the loaded pack", live_id);
  }

  const int team_index = faction == factions.end()
                             ? 0
                             : static_cast<int>(std::distance(factions.begin(), faction));
  env::Participant participant;
  participant.pawn = pawn.id;
  participant.controller = flag(record, "brainControlled", false) ? env::ControllerKind::Policy
                                                                  : env::ControllerKind::Vanilla;
  participant.vip_value = number(record, "vipValue", 0.0f);
  episode.teams.at(static_cast<std::size_t>(team_index)).participants.push_back(std::move(participant));
}

}  // namespace rwsim::tools::live_replay
