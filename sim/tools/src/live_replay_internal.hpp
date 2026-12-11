#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "rwsim/core/json.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/episode.hpp"
#include "rwsim/game/simulation.hpp"

namespace rwsim::tools::live_replay {

inline const Json* member(const Json& object, std::string_view key) {
  const Json* value = object.find(key);
  return value != nullptr && !value->is_null() ? value : nullptr;
}

inline std::string_view text(const Json& object, std::string_view key, std::string_view fallback = {}) {
  const Json* value = member(object, key);
  return value == nullptr ? fallback : value->as_string();
}

inline int integer(const Json& object, std::string_view key, int fallback) {
  const Json* value = member(object, key);
  return value == nullptr ? fallback : value->as_int();
}

inline float number(const Json& object, std::string_view key, float fallback) {
  const Json* value = member(object, key);
  return value == nullptr ? fallback : value->as_float();
}

inline bool flag(const Json& object, std::string_view key, bool fallback) {
  const Json* value = member(object, key);
  return value == nullptr ? fallback : value->as_bool();
}

inline const JsonArray& list(const Json& object, std::string_view key) {
  static const JsonArray empty;
  const Json* value = member(object, key);
  return value == nullptr ? empty : value->as_array();
}

struct ReplayState {
  ReplayState(const Json& archive, std::shared_ptr<const DataPack> pack);

  // Outlives sim so spawned placeholder corpses always keep a valid ThingDef*.
  ThingDef corpse_def;
  game::Simulation sim;
  World& world;
  env::EpisodeView episode;
  std::map<int, Thing*> things;
  std::map<ThingId, int> live_ids;
  std::map<int, FactionId> factions;
  Json issues = Json::array();

  void issue(std::string_view field, std::string_view reason, std::optional<int> pawn_id = {});
  Thing* find(int id) const;
  void bind(int live_id, Thing& thing);
  LocalTarget target(const Json& record, std::string_view prefix) const;
  bool unresolved_target(const Json& record, std::string_view prefix) const;
  bool start_job_record(Pawn& pawn, const Json& record, bool initial);
  void apply(const Json& command);
  void apply_decision(const Json& command, bool starts_job);
  Json sample(int tick, bool initial);
  void update_visual_facing();
  void sync_hediffs(Pawn& pawn, const Json& record);

 private:
  std::map<ThingId, Rot4> visual_facing_;

  void restore_factions(const Json& map, const JsonArray& pawns);
  void restore_map(const Json& map);
  void apply_map_conditions(const Json& record);
  void restore_pawn(const Json& record);
  void restore_activity(const Json& record);
  Thing* restore_item(const Json& record);
  void restore_hediffs(Pawn& pawn, const Json& record);
  void restore_ability(Pawn& pawn, const Json& record);
  void restore_ce(Pawn& pawn, const Json& record);
  VerbRef verb_ref(Pawn& pawn, const Json& record);
};

}  // namespace rwsim::tools::live_replay
