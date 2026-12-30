#include "rwsim/world/world.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim {

World::World(std::shared_ptr<const DataPack> pack, std::uint64_t seed) : pack_(std::move(pack)), seed_(seed) {
  if (pack_ != nullptr) {
    ruleset_ = pack_->ruleset();
    defs_.max_hit_points = pack_->find<StatDef>("MaxHitPoints");
    defs_.door_open_speed = pack_->find<StatDef>("DoorOpenSpeed");
    defs_.max_flight_time = pack_->find<StatDef>("MaxFlightTime");
    defs_.move_speed = pack_->find<StatDef>("MoveSpeed");
    defs_.crawl_speed = pack_->find<StatDef>("CrawlSpeed");
  }
}

// The game generates a corpse definition per race after reading the XML
// (RimWorld.ThingDefGenerator_Corpses.GenerateCorpseDef).
const ThingDef& World::corpse_def(const ThingDef& race) {
  auto& def = corpse_defs_[&race];
  if (!def) {
    def = std::make_unique<ThingDef>();
    def->def_name = "Corpse_" + race.def_name;
    def->thing_class = "Corpse";
    def->ticker_type = TickerType::Rare;
    def->category = ThingCategory::Item;
    def->stack_limit = 1;
    if (pack_ != nullptr) {
      if (const StatDef* max_hp = defs_.max_hit_points) {
        float hp = max_hp->default_base_value;
        for (const StatModifier& mod : race.stat_bases) {
          if (mod.stat == max_hp) {
            hp = mod.value;
            break;
          }
        }
        def->stat_bases.push_back(StatModifier{max_hp, hp});
      }
      if (const StatDef* flammability = pack_->find<StatDef>("Flammability")) {
        float value = 0.7f;
        for (const StatModifier& mod : race.stat_bases) {
          if (mod.stat == flammability) {
            value = mod.value;
            break;
          }
        }
        def->stat_bases.push_back(StatModifier{flammability, value});
      }
    }
  }
  return *def;
}

World::~World() = default;

Map& World::create_map(IntVec2 size) {
  if (map_ != nullptr) throw std::logic_error("the World already has its map");
  if (pack_ == nullptr) throw std::logic_error("a map needs the data pack");
  map_ = std::make_unique<Map>(*this, size);
  return *map_;
}

Map& World::map() {
  if (map_ == nullptr) throw std::logic_error("the World has no map yet");
  return *map_;
}

const Map& World::map() const {
  if (map_ == nullptr) throw std::logic_error("the World has no map yet");
  return *map_;
}

void World::use_recorded_thing_ids(ThingId first_new_id) {
  if (!things_.empty() || first_new_id < 0 || recorded_things_) {
    throw std::invalid_argument("recorded thing ids require a fresh world and a nonnegative first new id");
  }
  recorded_things_.emplace();
  next_replay_thing_id_ = first_new_id;
}

void World::assign_recorded_thing_id(Thing& thing, ThingId recorded_id) {
  if (recorded_id == kNoThing) {
    if (next_replay_thing_id_ == std::numeric_limits<ThingId>::max()) {
      throw std::overflow_error("replay thing id space exhausted");
    }
    thing.id = next_replay_thing_id_++;
  } else {
    if (recorded_id < 0 || recorded_id >= next_replay_thing_id_) {
      throw std::invalid_argument("recorded thing id is outside the reserved range");
    }
    thing.id = recorded_id;
  }
  if (!recorded_things_->emplace(thing.id, &thing).second) throw std::invalid_argument("duplicate recorded thing id");
}

Thing* World::find(ThingId id) {
  return const_cast<Thing*>(std::as_const(*this).find(id));
}

const Thing* World::find(ThingId id) const {
  if (recorded_things_) {
    const auto found = recorded_things_->find(id);
    return found == recorded_things_->end() ? nullptr : found->second;
  }
  if (id < 0 || static_cast<std::size_t>(id) >= things_.size()) return nullptr;
  return things_[static_cast<std::size_t>(id)].get();
}

Faction& World::make_faction(const FactionDef* def, std::string name) {
  Faction& faction = factions_.emplace_back();
  faction.id = static_cast<FactionId>(factions_.size() - 1);
  faction.def = def;
  faction.name = std::move(name);
  return faction;
}

Faction* World::find_faction(FactionId id) {
  if (id < 0 || static_cast<std::size_t>(id) >= factions_.size()) return nullptr;
  return &factions_[static_cast<std::size_t>(id)];
}

const Faction* World::find_faction(FactionId id) const {
  if (id < 0 || static_cast<std::size_t>(id) >= factions_.size()) return nullptr;
  return &factions_[static_cast<std::size_t>(id)];
}

Faction* World::player_faction() {
  for (Faction& faction : factions_) {
    if (faction.def != nullptr && faction.def->is_player) return &faction;
  }
  return nullptr;
}

const Faction* World::player_faction() const {
  for (const Faction& faction : factions_) {
    if (faction.def != nullptr && faction.def->is_player) return &faction;
  }
  return nullptr;
}

void World::notify_damage_taken(const Thing& damagee, float amount) {
  // DamageWatcher.Notify_DamageTaken compares the damagee's faction with
  // Faction.OfPlayer; a fight without a player faction records nothing.
  const Faction* player = player_faction();
  if (player != nullptr && damagee.faction == player->id) damage_taken_ever_ += amount;
}

Rand World::rand(std::uint16_t purpose, ThingId entity, std::uint16_t sub) const {
  return Rand(seed_, RngStreamKey{static_cast<std::uint32_t>(tick_), static_cast<std::uint32_t>(entity), purpose, sub});
}

}  // namespace rwsim
