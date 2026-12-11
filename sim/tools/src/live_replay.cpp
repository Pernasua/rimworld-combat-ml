#include "rwsim/tools/live_replay.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <functional>
#include <map>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "live_replay_internal.hpp"
#include "live_replay_lock.hpp"
#include "rwsim/core/hashing.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/env/observation.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::tools {
namespace {

using namespace live_replay;

class ReplayEvents final : public WorldListener {
 public:
  explicit ReplayEvents(ReplayState& state, const Json& archive) : state_(state) {
    for (const Json& sample : archive.at("observations").as_array()) {
      for (const Json& shield : list(sample, "shields")) {
        const int id = integer(shield, "id", -1);
        if (id < 0) continue;
        const std::string def(text(shield, "def"));
        const Cell pos{integer(shield, "x", -1), integer(shield, "z", -1)};
        if (def.empty() || pos.x < 0) continue;
        if (std::ranges::none_of(recorded_shields_, [&](const RecordedShield& s) { return s.id == id; })) {
          recorded_shields_.push_back({id, def, pos, false});
        }
      }
    }
  }

  std::optional<int> stochastic_tick;
  std::optional<int> input_tick;
  Json ability_casts = Json::array();
  std::vector<ThingId> launched_projectiles;
  std::function<void(Pawn&)> after_path_arrival;

  void pather_arrived(World&, Pawn& pawn) override {
    if (after_path_arrival) after_path_arrival(pawn);
  }

  void thing_spawned(World& world, Thing& thing) override {
    if (thing.kind == ThingKind::Projectile || thing.kind == ThingKind::Explosion || thing.projectile_ce) {
      mark_stochastic(world);
    }
    if (thing.kind == ThingKind::Projectile || thing.projectile_ce) {
      launched_projectiles.push_back(thing.id);
    }
    if (thing.interceptor.has_value() && !state_.live_ids.contains(thing.id)) {
      for (RecordedShield& s : recorded_shields_) {
        if (!s.bound && s.pos == thing.position && thing.def != nullptr && s.def == thing.def->def_name) {
          s.bound = true;
          state_.bind(s.id, thing);
          break;
        }
      }
    }
  }
  void damage_applied(World& world, Thing&, const DamageInfo&, float damage) override {
    if (damage > 0) mark_stochastic(world);
  }
  void melee_blow(World& world, Pawn&, Thing&, MeleeBlowResult) override { mark_stochastic(world); }
  void beam_shot(World& world, Thing&, const LocalTarget&, Cell, Cell) override { mark_stochastic(world); }

  void pawn_post_death(World& world, Pawn& pawn, const DamageInfo*, bool was_spawned) override {
    if (!was_spawned || !pawn.def->race.has_value() || !pawn.def->race->has_corpse) return;
    const Cell cell = pawn.position_held();
    if (!cell.in_bounds(world.map().size())) return;
    Thing& corpse = make_thing(world, &state_.corpse_def);
    spawn(world, corpse, cell, Rot4::north());
  }

  void ability_activated(World& world, Pawn& caster, const AbilityDef& def, const LocalTarget& target,
                         const LocalTarget& destination) override {
    const auto actor = state_.live_ids.find(caster.id);
    if (actor == state_.live_ids.end()) return;
    Json cast = Json::object();
    cast.set("tick", input_tick.value_or(world.tick()));
    cast.set("pawnId", actor->second);
    cast.set("ability", def.def_name);
    add_target(cast, "target", target);
    add_target(cast, "destination", destination);
    ability_casts.push_back(std::move(cast));
  }

 private:
  void mark_stochastic(const World& world) {
    if (!stochastic_tick) stochastic_tick = input_tick.value_or(world.tick());
  }

  void add_target(Json& row, std::string_view prefix, const LocalTarget& target) const {
    if (target.has_thing()) {
      const auto id = state_.live_ids.find(target.thing->id);
      if (id != state_.live_ids.end()) row.set(std::string(prefix) + "Id", id->second);
    }
    if (target.is_valid()) {
      row.set(std::string(prefix) + "X", target.cell_of().x);
      row.set(std::string(prefix) + "Z", target.cell_of().z);
    }
  }

  struct RecordedShield {
    int id = -1;
    std::string def;
    Cell pos;
    bool bound = false;
  };

  ReplayState& state_;
  std::vector<RecordedShield> recorded_shields_;
};

std::string base64_encode(const std::uint8_t* data, std::size_t len) {
  static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((len + 2) / 3) * 4);
  for (std::size_t i = 0; i < len; i += 3) {
    const std::uint32_t b0 = data[i];
    const std::uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0u;
    const std::uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0u;
    const std::uint32_t n = (b0 << 16) | (b1 << 8) | b2;
    out.push_back(kAlphabet[(n >> 18) & 63u]);
    out.push_back(kAlphabet[(n >> 12) & 63u]);
    out.push_back(i + 1 < len ? kAlphabet[(n >> 6) & 63u] : '=');
    out.push_back(i + 2 < len ? kAlphabet[n & 63u] : '=');
  }
  return out;
}

std::vector<std::uint8_t> base64_decode(std::string_view input) {
  auto val = [](unsigned char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  std::vector<std::uint8_t> out;
  out.reserve((input.size() / 4) * 3);
  int acc = 0;
  int bits = 0;
  for (unsigned char c : input) {
    if (c == '=') break;
    const int v = val(c);
    if (v < 0) continue;
    acc = (acc << 6) | v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<std::uint8_t>((acc >> bits) & 0xFF));
    }
  }
  return out;
}

std::string sha256_floats(std::span<const float> values) {
  Sha256 sha;
  for (float v : values) {
    const auto bits = std::bit_cast<std::uint32_t>(v);
    const std::array bytes = {static_cast<std::uint8_t>(bits), static_cast<std::uint8_t>(bits >> 8),
                              static_cast<std::uint8_t>(bits >> 16), static_cast<std::uint8_t>(bits >> 24)};
    sha.update(bytes.data(), bytes.size());
  }
  return to_hex(sha.finish());
}

std::string sha256_bytes(std::span<const std::uint8_t> bytes) {
  Sha256 sha;
  sha.update(bytes.data(), bytes.size());
  return to_hex(sha.finish());
}

class ReplayObservation {
 public:
  explicit ReplayObservation(const env::ObservationSchema& schema, std::ostream* dump_out = nullptr)
      : schema_(schema), fingerprint_(sha256_hex(env::schema_json(schema_).dump())), features_(schema_.feature_size),
        token_mask_(schema_.token_mask_size), action_mask_(schema_.action_mask_size), dump_out_(dump_out) {}

  Json measure(ReplayState& state, const Json& command) {
    const int id = command.at("pawnId").as_int();
    Thing* thing = state.find(id);
    Pawn* pawn = thing == nullptr ? nullptr : as_pawn(*thing);
    if (pawn == nullptr || !pawn->spawned || pawn->dead()) {
      state.issue("observationChecksum", "recorded decision pawn cannot observe the replay world", id);
      return nullptr;
    }
    env::EpisodeView episode = state.episode;
    const int index = episode.team_of(pawn->id);
    if (index < 0) {
      state.issue("observationChecksum", "decision pawn has no reconstructed team", id);
      return nullptr;
    }
    auto& team = episode.teams.at(static_cast<std::size_t>(index));
    auto participant = std::ranges::find(team.participants, pawn->id, &env::Participant::pawn);
    participant->controller = env::ControllerKind::Policy;
    if (const Json* tier = member(command, "tier")) {
      env::TierSettings settings = team.tier;
      settings.max_enemies = integer(*tier, "maxEnemies", settings.max_enemies);
      settings.max_candidates = integer(*tier, "maxCandidates", settings.max_candidates);
      settings.see_intents = flag(*tier, "seeIntents", settings.see_intents);
      settings.see_plans = flag(*tier, "seePlans", settings.see_plans);
      settings.reaction_ticks = integer(*tier, "reactionTicks", settings.reaction_ticks);
      settings.min_switch_ticks = integer(*tier, "minSwitchTicks", settings.min_switch_ticks);
      settings.decision_floor_ticks = integer(*tier, "decisionFloorTicks", settings.decision_floor_ticks);
      settings.execution_noise = number(*tier, "executionNoise", settings.execution_noise);
      participant->tactical_tier = settings;
    }
    const PawnIntent original_intent = pawn->ai.intent;
    if (const Json* intent = member(command, "intent")) {
      const auto kind = text(*intent, "kind");
      participant->intent_tick = integer(*intent, "changedTick", -1);
      if (kind == "Idle") pawn->ai.intent = {IntentKind::Idle, {}, {}};
      if (kind == "Move") pawn->ai.intent = {IntentKind::Move, state.target(*intent, "target"), {}};
      if (kind == "Attack") {
        VerbRef verb{};
        const auto slot = text(*intent, "verbSlot");
        if (slot == "melee") {
          if (const auto m = env::first_melee_verb(state.world, *pawn)) verb = *m;
        } else if (slot == "primary") {
          if (const auto p = env::primary_weapon_verb(state.world, *pawn)) verb = *p;
        }
        pawn->ai.intent = {IntentKind::Attack, state.target(*intent, "target"), verb};
      }
      if (kind == "Native" || kind == "None") pawn->ai.intent = {};
    }
    if (const Json* context = member(command, "context")) {
      const auto role = text(*context, "teamRole");
      if (role == "Attacker") team.role = env::TeamRole::Attacker;
      if (role == "Defender") team.role = env::TeamRole::Defender;
      if (role == "Skirmisher") team.role = env::TeamRole::Skirmisher;
      const auto seat = text(*context, "seat");
      if (seat == "raider") team.seat = env::Seat::Raider;
      if (seat == "ally") team.seat = env::Seat::Ally;
      if (seat == "colonist") team.seat = env::Seat::Colonist;
      episode.start_tick = state.world.tick() - integer(*context, "fightElapsedTicks", 0);
      episode.timeout_ticks = integer(*context, "horizon", 0);
      team.give_up_progress = number(*context, "raidGiveUpProgress", 0.0f);
      team.colony_damage_progress = number(*context, "raidColonyDamageProgress", 0.0f);
      if (const Json* objectives = member(*context, "objectives")) {
        team.objectives.clear();
        for (const Json& obj : objectives->as_array()) {
          team.objectives.push_back(Cell{obj.at("x").as_int(), obj.at("z").as_int()});
        }
      } else if (const LocalTarget objective = state.target(*context, "objective"); objective.is_valid()) {
        team.objectives = {objective.cell_of()};
      }
      if (const Json* dials = member(*context, "dials")) {
        team.value_of_lives = number(*dials, "valueOfLives", 0.0f);
        team.base_protection_weight = number(*dials, "baseProtectionWeight", 0.0f);
        team.spite_weight = number(*dials, "spiteWeight", 0.0f);
      }
    }
    std::vector<Cell> recorded_random;
    std::optional<std::span<const Cell>> random_override;
    if (const Json* random_cells = member(command, "randomCandidates")) {
      for (const Json& c : random_cells->as_array()) {
        recorded_random.push_back(Cell{c.at("x").as_int(), c.at("z").as_int()});
      }
      random_override = std::span<const Cell>(recorded_random);
    }
    try {
      builder_.build(state.world, episode, *pawn, {features_, token_mask_, action_mask_}, nullptr, &schema_,
                     random_override);
    } catch (const std::logic_error& error) {
      pawn->ai.intent = original_intent;
      state.issue("observationChecksum", error.what(), id);
      return nullptr;
    }
    pawn->ai.intent = original_intent;
    Sha256 sha;
    for (float feature : features_) {
      const auto bits = std::bit_cast<std::uint32_t>(feature);
      const std::array bytes = {static_cast<std::uint8_t>(bits), static_cast<std::uint8_t>(bits >> 8),
                                static_cast<std::uint8_t>(bits >> 16), static_cast<std::uint8_t>(bits >> 24)};
      sha.update(bytes.data(), bytes.size());
    }
    sha.update(token_mask_.data(), token_mask_.size());
    sha.update(action_mask_.data(), action_mask_.size());
    const std::string hex_digest = to_hex(sha.finish());

    Json family_checksums = Json::object();
    for (const auto& family : schema_.families) {
      const std::size_t count = static_cast<std::size_t>(family.max_rows) * static_cast<std::size_t>(family.width);
      family_checksums.set(family.name,
                           sha256_floats(std::span<const float>(features_.data() + family.feature_offset, count)));
    }
    family_checksums.set("token_mask", sha256_bytes(token_mask_));
    family_checksums.set("action_mask", sha256_bytes(action_mask_));

    if (dump_out_ != nullptr) {
      Json dump = Json::object();
      dump.set("tick", state.world.tick());
      dump.set("pawnId", id);
      dump.set("sequence", command.at("sequence"));
      dump.set("observationSchema", schema_.name);
      dump.set("simChecksum", hex_digest);
      if (const Json* lc = member(command, "observationChecksum")) dump.set("liveChecksum", *lc);
      if (const Json* act = member(command, "action")) dump.set("liveAction", *act);
      std::vector<std::uint8_t> feature_bytes(features_.size() * 4);
      for (std::size_t i = 0; i < features_.size(); ++i) {
        const auto bits = std::bit_cast<std::uint32_t>(features_[i]);
        feature_bytes[i * 4] = static_cast<std::uint8_t>(bits);
        feature_bytes[i * 4 + 1] = static_cast<std::uint8_t>(bits >> 8);
        feature_bytes[i * 4 + 2] = static_cast<std::uint8_t>(bits >> 16);
        feature_bytes[i * 4 + 3] = static_cast<std::uint8_t>(bits >> 24);
      }
      dump.set("featuresB64", base64_encode(feature_bytes.data(), feature_bytes.size()));
      dump.set("tokenMaskB64", base64_encode(token_mask_.data(), token_mask_.size()));
      dump.set("actionMaskB64", base64_encode(action_mask_.data(), action_mask_.size()));
      (*dump_out_) << dump.dump() << '\n';
    }

    Json row = Json::object();
    row.set("pawnId", id);
    row.set("sequence", command.at("sequence"));
    row.set("observationSchema", schema_.name);
    row.set("observationFingerprint", fingerprint_);
    row.set("observationChecksum", hex_digest);
    row.set("familyChecksums", std::move(family_checksums));

    if (const Json* sparse = member(command, "sparseFeaturesB64"); sparse != nullptr && sparse->is_string()) {
      const auto decoded = base64_decode(sparse->as_string());
      if (decoded.size() % 6 == 0) {
        std::vector<float> live_features(features_.size(), 0.0f);
        for (std::size_t off = 0; off + 6 <= decoded.size(); off += 6) {
          const std::size_t idx =
              static_cast<std::size_t>(decoded[off]) | (static_cast<std::size_t>(decoded[off + 1]) << 8);
          const std::uint32_t bits = static_cast<std::uint32_t>(decoded[off + 2]) |
                                     (static_cast<std::uint32_t>(decoded[off + 3]) << 8) |
                                     (static_cast<std::uint32_t>(decoded[off + 4]) << 16) |
                                     (static_cast<std::uint32_t>(decoded[off + 5]) << 24);
          if (idx < live_features.size()) live_features[idx] = std::bit_cast<float>(bits);
        }
        float max_diff = 0.0f;
        int over_tol = 0;
        std::size_t worst_idx = 0;
        for (std::size_t i = 0; i < features_.size(); ++i) {
          const float d = std::abs(live_features[i] - features_[i]);
          if (d > max_diff) {
            max_diff = d;
            worst_idx = i;
          }
          if (d > 1e-5f) ++over_tol;
        }
        row.set("observationMaxAbsDiff", max_diff);
        row.set("observationOverTolCount", over_tol);
        if (over_tol > 0) {
          Json worst = Json::object();
          worst.set("index", static_cast<int>(worst_idx));
          worst.set("live", live_features[worst_idx]);
          worst.set("sim", features_[worst_idx]);
          worst.set("diff", max_diff);
          for (const auto& family : schema_.families) {
            const int end = family.feature_offset + family.max_rows * family.width;
            if (static_cast<int>(worst_idx) >= family.feature_offset && static_cast<int>(worst_idx) < end) {
              const int rel = static_cast<int>(worst_idx) - family.feature_offset;
              const int frow = rel / family.width;
              const int col = rel % family.width;
              worst.set("family", family.name);
              worst.set("row", frow);
              for (const auto& fld : family.fields) {
                if (col >= fld.offset && col < fld.offset + fld.width) {
                  worst.set("field", fld.name);
                  break;
                }
              }
              break;
            }
          }
          row.set("observationWorstDiff", std::move(worst));
        }
      }
    }
    return row;
  }

 private:
  const env::ObservationSchema& schema_;
  const std::string fingerprint_;
  env::ObservationBuilder builder_;
  std::vector<float> features_;
  std::vector<std::uint8_t> token_mask_;
  std::vector<std::uint8_t> action_mask_;
  std::ostream* dump_out_ = nullptr;
};

struct TickCommands {
  std::vector<const Json*> between_ticks;
  std::vector<const Json*> after_pawns;
  std::map<int, std::vector<const Json*>> pawn_tick;
};

bool is_job_started_at_arrival(const Json& command, const Pawn& pawn) {
  // Verse.AI.Pawn_PathFollower.PatherArrived ends Goto and can immediately start
  // a stationary follow-up job (Wait_Combat, AttackStatic, etc.) before
  // StanceTrackerTick and JobTrackerTick run on the same tick. Exclude Goto so
  // the new path does not advance an extra step within the arrival tick.
  return text(command, "kind") == "job" && text(command, "phase") == "started" &&
         text(command, "job") != "Goto" && !flag(command, "pathMoving", true) &&
         !flag(command, "pathPending", true) && integer(command, "pawnX", -1) == pawn.position.x &&
         integer(command, "pawnZ", -1) == pawn.position.z &&
         integer(command, "nextX", -1) == pawn.position.x && integer(command, "nextZ", -1) == pawn.position.z;
}

bool is_evidence(std::string_view kind) {
  return kind == "projectile" || kind == "projectileImpact" || kind == "damage" || kind == "buildingDamage" ||
         kind == "heal" || kind == "explosion" || kind == "abilityCast" || kind == "verbCast" || kind == "turretLock";
}

}  // namespace

void replay_live_fight(const Json& archive, std::shared_ptr<const DataPack> pack, std::ostream& out,
                       const LiveReplayOptions& options) {
  const Json& header = archive.at("header");
  if (text(header, "format") != "sca-live-combat" || integer(header, "version", 0) != 1) {
    throw std::invalid_argument("unsupported SCA live combat archive format");
  }
  if (text(header, "ruleset") != ruleset_name(pack->ruleset())) {
    throw std::invalid_argument("archive ruleset does not match supplied def pack");
  }
  const std::string_view version = text(header, "rimWorldVersion");
  const std::string_view pack_version = pack->game_version();
  if (version.empty() || (version != pack_version && version != pack_version.substr(0, pack_version.find(' ')))) {
    throw std::invalid_argument("archive RimWorld version " + std::string(version) +
                                " does not match pack " + std::string(pack_version));
  }
  // Older captures use their ruleset's v4 layout. A captured schema name
  // selects the exact registered layout, including the power extensions.
  const env::ObservationSchema& default_schema =
      pack->ruleset() == Ruleset::CombatExtended ? env::ObservationSchema::v4_ce() : env::ObservationSchema::v4();
  const auto* schema = env::ObservationSchema::named(text(header, "observationSchema", default_schema.name));
  const bool schema_supported = schema != nullptr && schema->ruleset == pack->ruleset();
  const int initial_tick = archive.at("initial").at("tick").as_int();
  const int last_tick = archive.at("outcome").at("tick").as_int();
  if (initial_tick < 0 || last_tick < initial_tick) throw std::invalid_argument("invalid replay tick range");
  std::set<int> sampled{initial_tick, last_tick};
  for (const Json& sample : archive.at("observations").as_array()) {
    const int tick = sample.at("tick").as_int();
    if (tick < initial_tick || tick > last_tick) throw std::invalid_argument("observation outside replay ticks");
    sampled.insert(tick);
  }

  std::set<int> policy_pawns;
  std::set<int> accepted_decisions;
  std::set<int> decisions_with_jobs;
  std::vector<const Json*> commands;
  for (const Json& command : archive.at("commands").as_array()) {
    const auto kind = text(command, "kind");
    if (kind == "observation" || text(command, "phase") == "decision") {
      if (const Json* id = member(command, "pawnId")) policy_pawns.insert(id->as_int());
    }
    if (kind == "decisionResult") {
      if (command.at("accepted").as_bool()) accepted_decisions.insert(command.at("decisionSequence").as_int());
    } else if (!is_evidence(kind)) {
      if (kind == "job") {
        if (const Json* sequence = member(command, "decisionSequence")) decisions_with_jobs.insert(sequence->as_int());
      }
      commands.push_back(&command);
    }
  }
  std::ranges::stable_sort(commands, {}, [](const Json* command) { return command->at("sequence").as_int(); });
  std::map<int, TickCommands> by_tick;
  for (const Json* command : commands) {
    const int tick = command->at("tick").as_int();
    if (tick < initial_tick) throw std::invalid_argument("command before initial tick");
    // The game can queue input between its final sampled tick and teardown.
    if (tick > last_tick) continue;
    const std::string_view kind = text(*command, "kind");
    const std::string_view timing = text(*command, "timing",
        kind == "job" && text(*command, "source") == "player" ? "between_ticks" : "after_pawns");
    if ((kind == "mapConditions" || kind == "updateRate" || kind == "buildingPower") && timing != "between_ticks") {
      throw std::invalid_argument(std::string(kind) + " must be an input between ticks");
    }
    TickCommands& timeline = by_tick[tick];
    if (kind == "observation" || kind == "join") sampled.insert(tick);
    if (timing == "between_ticks") {
      timeline.between_ticks.push_back(command);
    } else if (timing == "pawn_tick") {
      timeline.pawn_tick[command->at("pawnId").as_int()].push_back(command);
    } else if (timing == "after_pawns") {
      timeline.after_pawns.push_back(command);
    } else {
      throw std::invalid_argument("unknown command timing " + std::string(timing));
    }
  }

  ReplayState state(archive, std::move(pack));
  for (auto& team : state.episode.teams) {
    for (auto& participant : team.participants) {
      if (policy_pawns.contains(state.live_ids.at(participant.pawn))) {
        participant.controller = env::ControllerKind::Policy;
      }
    }
  }
  ReplayEvents events(state, archive);
  state.sim.set_tap(&events);
  std::optional<LiveReplayLock> replay_lock;
  if (options.lock_stochastic) {
    replay_lock.emplace(state, archive);
    state.world.replay_lock = &*replay_lock;
  }
  std::ofstream dump_file;
  if (!options.dump_decisions_path.empty()) {
    dump_file.open(options.dump_decisions_path, std::ios::binary | std::ios::trunc);
    if (!dump_file) {
      throw std::runtime_error("cannot open decisions dump file " + options.dump_decisions_path.string());
    }
  }
  ReplayObservation observation(schema_supported ? *schema : default_schema, dump_file.is_open() ? &dump_file : nullptr);
  Json decisions = Json::array();
  const auto apply = [&](const std::vector<const Json*>& group) {
    for (const Json* command : group) {
      if (text(*command, "kind") == "observation") {
        if (schema_supported) {
          Json decision = observation.measure(state, *command);
          if (!decision.is_null()) decisions.push_back(std::move(decision));
        } else {
          state.issue("observationChecksum", "archive observation schema is unavailable for this ruleset",
                      command->at("pawnId").as_int());
        }
      } else if (text(*command, "phase") == "decision") {
        const int sequence = command->at("sequence").as_int();
        if (accepted_decisions.contains(sequence)) {
          state.apply_decision(*command, decisions_with_jobs.contains(sequence));
        }
      } else {
        state.apply(*command);
      }
    }
  };
  auto note_incoming_fire = [&]() {
    for (const ThingId id : events.launched_projectiles) {
      const Thing* thing = state.world.find(id);
      if (thing == nullptr) continue;
      const Thing* target = nullptr;
      const Thing* launcher = nullptr;
      Cell origin = Cell::invalid();
      if (const Projectile* projectile = as_projectile(*thing)) {
        target = projectile->projectile.intended_target.thing;
        launcher = projectile->projectile.launcher;
        origin = projectile->projectile.origin.to_cell();
      } else if (thing->projectile_ce.has_value()) {
        target = thing->projectile_ce->intended_target.thing;
        launcher = thing->projectile_ce->launcher;
        origin = thing->projectile_ce->origin_iv3;
      } else {
        continue;
      }
      if (target == nullptr || launcher == nullptr || !hostile_to(state.world, *launcher, *target)) continue;
      for (auto& team : state.episode.teams) {
        for (auto& participant : team.participants) {
          if (participant.pawn == target->id) {
            participant.incoming_fire_tick = state.world.tick();
            participant.incoming_fire_from = origin;
          }
        }
      }
    }
    events.launched_projectiles.clear();
  };

  auto clear_uncontrollable_intents = [&]() {
    for (auto& team : state.episode.teams) {
      for (auto& participant : team.participants) {
        Thing* thing = state.world.find(participant.pawn);
        Pawn* pawn = thing != nullptr ? as_pawn(*thing) : nullptr;
        const bool uncontrollable = pawn == nullptr || pawn->destroyed || !pawn->spawned || pawn->dead() ||
                                    pawn->downed() || (team.seat == env::Seat::Colonist && !pawn->drafted);
        if (uncontrollable) {
          participant.controller = env::ControllerKind::Vanilla;
          participant.intent_tick = -1;
          if (pawn != nullptr && pawn->ai.intent.kind != IntentKind::Native) {
            pawn->ai.intent = {};
          }
        }
      }
    }
  };

  auto write_sample = [&](Json sample) {
    sample.set("decisions", std::move(decisions));
    sample.set("abilityCasts", std::move(events.ability_casts));
    if (replay_lock.has_value()) {
      sample.set("shotChecks", replay_lock->take_shot_checks());
    }
    decisions = Json::array();
    events.ability_casts = Json::array();
    out << sample.dump() << '\n';
  };

  Json initial_sample = state.sample(initial_tick, true);
  if (auto initial = by_tick.find(initial_tick); initial != by_tick.end()) {
    const auto& frame = initial->second;
    apply(frame.between_ticks);
    for (const auto& [id, rows] : frame.pawn_tick) apply(rows);
    apply(frame.after_pawns);
  }
  write_sample(std::move(initial_sample));
  while (state.world.tick() < last_tick) {
    const int tick = state.world.tick() + 1;
    if (const auto it = by_tick.find(tick); it != by_tick.end()) {
      auto& frame = it->second;
      // Between-tick input runs before the next PathFinderTick, as a UI order does.
      events.input_tick = tick;
      apply(frame.between_ticks);
      events.input_tick.reset();
      events.after_path_arrival = [&](Pawn& pawn) {
        if (pawn.ai.cur_job) return;
        const auto id = state.live_ids.find(pawn.id);
        if (id == state.live_ids.end()) return;
        const auto found = frame.pawn_tick.find(id->second);
        if (found == frame.pawn_tick.end()) return;
        auto& pending = found->second;
        const Json* command = pending.front();
        if (!is_job_started_at_arrival(*command, pawn)) return;
        pending.erase(pending.begin());
        if (pending.empty()) frame.pawn_tick.erase(found);
        state.apply(*command);
      };
      game::TickInputs inputs;
      inputs.after_pawn = [&](Pawn& pawn) {
        note_incoming_fire();
        const auto id = state.live_ids.find(pawn.id);
        if (id == state.live_ids.end()) return;
        if (auto rows = frame.pawn_tick.extract(id->second); !rows.empty()) apply(rows.mapped());
      };
      inputs.map_components = [&] {
        note_incoming_fire();
        if (replay_lock.has_value()) replay_lock->apply_unconsumed_building_damage(state.world, tick);
        clear_uncontrollable_intents();
        for (const auto& [id, rows] : frame.pawn_tick) {
          state.issue("commands", "recorded pawn did not tick at the expected time", id);
        }
        apply(frame.after_pawns);
      };
      state.sim.tick(&inputs);
      note_incoming_fire();
      if (replay_lock.has_value()) replay_lock->apply_unconsumed_building_damage(state.world, tick);
      clear_uncontrollable_intents();
      events.after_path_arrival = {};
    } else {
      state.sim.tick();
      note_incoming_fire();
      if (replay_lock.has_value()) replay_lock->apply_unconsumed_building_damage(state.world, tick);
      clear_uncontrollable_intents();
    }
    if (sampled.contains(tick)) write_sample(state.sample(tick, false));
    state.update_visual_facing();
  }

  state.world.replay_lock = nullptr;
  Json coverage = Json::object();
  coverage.set("type", "coverage");
  coverage.set("issues", std::move(state.issues));
  if (replay_lock.has_value()) coverage.set("stochasticLocked", true);
  if (events.stochastic_tick) coverage.set("stochasticFromTick", *events.stochastic_tick);
  out << coverage.dump() << '\n';
}

}  // namespace rwsim::tools
