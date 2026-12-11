#include "rwsim/tools/replay_dump.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>
#include <string_view>
#include <type_traits>

#include "rwsim/core/json_fields.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/env/outcome.hpp"
#include "rwsim/scenario/scenario_spec.hpp"

namespace rwsim::tools {

namespace {

// The event type names in the ReplayEvent variant's order.
constexpr std::array<std::string_view, std::variant_size_v<env::ReplayEvent>> kEventTypes = {
    "pawn",   "spawn",   "despawn", "shot", "impact",  "explosion", "fire",   "damage", "door",
    "lord",   "decision", "turret", "death", "melee",  "beam",      "blast",  "fire_size", "ability",
    "shield", "gas",     "flight",  "effect", "effect_end"};

constexpr std::array<std::string_view, 4> kRotNames = {"north", "east", "south", "west"};

std::string format(const char* pattern, auto... values) {
  char text[256];
  std::snprintf(text, sizeof text, pattern, values...);
  return text;
}

std::string cell_text(Cell cell) { return format("(%d, %d)", cell.x, cell.z); }

std::string rot_text(int rot) {
  return rot >= 0 && rot < 4 ? std::string(kRotNames[static_cast<std::size_t>(rot)]) : std::to_string(rot);
}

std::string intent_text(const env::ReplayIntent& intent) {
  std::string out = intent.kind;
  if (intent.kind == "move") out += " " + cell_text(intent.cell);
  if (intent.kind == "attack") {
    out += intent.target != kNoThing ? " " + std::to_string(intent.target) : " " + cell_text(intent.cell);
    if (intent.melee) out += " in melee";
  }
  return out;
}

std::string target_text(const env::ReplayTarget& target) {
  if (target.thing != kNoThing) return std::to_string(target.thing);
  if (target.cell.is_valid()) return cell_text(target.cell);
  return "none";
}

std::string countdown_text(const env::ReplayCountdown& countdown) {
  return std::to_string(countdown.value) + (countdown.held ? " (held)" : "");
}

std::string thing_text(const env::ReplayThing& t) {
  std::string out = t.type + " " + std::to_string(t.id) + " " + t.def;
  if (!t.stuff.empty()) out += " (" + t.stuff + ")";
  out += " at " + cell_text(t.cell) + " facing " + rot_text(t.rot) + ", faction " + std::to_string(t.faction);
  if (t.max_hit_points >= 0) out += format(", hit points %d of %d", t.hit_points, t.max_hit_points);
  if (!t.kind.empty()) out += ", kind " + t.kind;
  if (!t.weapon.empty()) out += ", weapon " + t.weapon;
  if (t.embrasure && *t.embrasure) out += ", an embrasure";
  return out;
}

std::string pawn_text(const env::ReplayPawn& p) {
  std::string fields;
  const auto add = [&](const std::string& field) { fields += (fields.empty() ? "" : ", ") + field; };
  if (p.cell) add("cell " + cell_text(*p.cell));
  if (p.rot) add("facing " + rot_text(*p.rot));
  if (p.health) add(format("health %.3f", static_cast<double>(*p.health)));
  if (p.downed) add(*p.downed ? "downed" : "not downed");
  if (p.dead) add(*p.dead ? "dead" : "alive");
  if (p.stance) add("stance " + *p.stance);
  if (p.stance_ticks) add("stance ticks " + countdown_text(*p.stance_ticks));
  if (p.burst) add("burst " + std::to_string(*p.burst));
  if (p.aim) add("aim " + target_text(*p.aim));
  if (p.stun) add("stun " + countdown_text(*p.stun));
  if (p.stagger) add("stagger " + countdown_text(*p.stagger));
  if (p.stagger_factor) add(format("stagger factor %.2f", static_cast<double>(*p.stagger_factor)));
  if (p.job) add("job " + (p.job->empty() ? std::string("none") : *p.job));
  if (p.job_target) add("job target " + target_text(*p.job_target));
  if (p.destination) add("destination " + target_text(*p.destination));
  if (p.mental) add("mental state " + (p.mental->empty() ? std::string("none") : *p.mental));
  if (p.intent) add("intent " + intent_text(*p.intent));
  if (p.lord) add("lord " + std::to_string(*p.lord));
  if (p.invisible) add(*p.invisible ? "invisible" : "visible");
  if (p.suppression) add(format("suppression %.2f", static_cast<double>(*p.suppression)));
  if (p.suppressed) add(*p.suppressed ? "suppressed" : "not suppressed");
  if (p.hunkered) add(*p.hunkered ? "hunkering" : "not hunkering");
  if (p.crouching) add(*p.crouching ? "crouching" : "not crouching");
  if (p.crouch_walking) add(*p.crouch_walking ? "crouch walking" : "not crouch walking");
  if (p.reloading) add(*p.reloading ? "reloading" : "not reloading");
  if (p.reload) add("reload wait " + countdown_text(*p.reload));
  if (p.magazine) add("magazine " + std::to_string(*p.magazine));
  if (p.magazine_size) add("magazine size " + std::to_string(*p.magazine_size));
  if (p.aim_mode) add("aim mode " + (p.aim_mode->empty() ? std::string("none") : *p.aim_mode));
  if (p.fire_mode) add("fire mode " + (p.fire_mode->empty() ? std::string("none") : *p.fire_mode));
  return "pawn " + std::to_string(p.id) + (fields.empty() ? "" : ": " + fields);
}

std::string turret_text(const env::ReplayTurret& t) {
  std::string fields;
  const auto add = [&](const std::string& field) { fields += (fields.empty() ? "" : ", ") + field; };
  if (t.active) add(*t.active ? "active" : "inactive");
  if (t.powered) add(*t.powered ? "powered" : "unpowered");
  if (t.stunned) add(*t.stunned ? "stunned" : "not stunned");
  if (t.warmup) add("warmup " + countdown_text(*t.warmup));
  if (t.cooldown) add("cooldown " + countdown_text(*t.cooldown));
  if (t.target) add("target " + target_text(*t.target));
  if (t.battery) add("battery " + countdown_text(*t.battery));
  return "turret " + std::to_string(t.id) + (fields.empty() ? "" : ": " + fields);
}

std::string shield_text(const env::ReplayShield& s) {
  std::string fields;
  const auto add = [&](const std::string& field) { fields += (fields.empty() ? "" : ", ") + field; };
  if (s.radius) add(format("radius %.2f", static_cast<double>(*s.radius)));
  if (s.hit_points) add("hit points " + std::to_string(*s.hit_points));
  if (s.max_hit_points) add("max hit points " + std::to_string(*s.max_hit_points));
  if (s.active) add(*s.active ? "active" : "inactive");
  if (s.charging) add("charging " + countdown_text(*s.charging));
  if (s.disarmed) add("disarmed " + countdown_text(*s.disarmed));
  if (s.expires) add("expires " + countdown_text(*s.expires));
  return "shield " + std::to_string(s.id) + (fields.empty() ? "" : ": " + fields);
}

std::string cells_text(const std::vector<Cell>& cells) {
  std::string out;
  for (const Cell c : cells) out += (out.empty() ? "" : ", ") + cell_text(c);
  return out;
}

std::string candidate_text(const env::ReplayCandidate& c) {
  std::string generators;
  for (const std::string& g : c.generators) generators += (generators.empty() ? "" : ", ") + g;
  return "candidate " + cell_text(c.cell) + " by " + c.generator + " (" + generators + ")";
}

// Whether the event concerns one of the things: an id it names, or a shot,
// fire or projectile a selected thing made.
bool concerns(const env::ReplayEvent& event, const std::set<ThingId>& things, const std::set<ThingId>& made) {
  const auto has = [&](ThingId id) { return things.contains(id) || made.contains(id); };
  return std::visit(
      [&](const auto& e) -> bool {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, env::ReplayPawn> || std::is_same_v<T, env::ReplayDespawn> ||
                      std::is_same_v<T, env::ReplayImpact> || std::is_same_v<T, env::ReplayDoor> ||
                      std::is_same_v<T, env::ReplayTurret> || std::is_same_v<T, env::ReplayBlast> ||
                      std::is_same_v<T, env::ReplayFireSize> || std::is_same_v<T, env::ReplayShield>) {
          return has(e.id);
        } else if constexpr (std::is_same_v<T, env::ReplayFlight>) {
          return has(e.id) || has(e.pawn);
        } else if constexpr (std::is_same_v<T, env::ReplayEffect> || std::is_same_v<T, env::ReplayEffectEnd>) {
          return has(e.pawn);
        } else if constexpr (std::is_same_v<T, env::ReplayAbility>) {
          return has(e.caster) || has(e.target.thing);
        } else if constexpr (std::is_same_v<T, env::ReplayDeath>) {
          return has(e.id) || has(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayMelee>) {
          return has(e.attacker) || has(e.target);
        } else if constexpr (std::is_same_v<T, env::ReplayBeam>) {
          return has(e.caster) || has(e.target.thing);
        } else if constexpr (std::is_same_v<T, env::ReplaySpawn>) {
          return has(e.thing.id);
        } else if constexpr (std::is_same_v<T, env::ReplayShot>) {
          return has(e.id) || has(e.launcher) || has(e.target);
        } else if constexpr (std::is_same_v<T, env::ReplayExplosion>) {
          return has(e.id) || has(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayFire>) {
          return has(e.id) || has(e.attached) || has(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayDamage>) {
          return has(e.victim) || has(e.instigator) || has(e.wearer);
        } else if constexpr (std::is_same_v<T, env::ReplayDecision> || std::is_same_v<T, env::ReplayCommandError>) {
          return has(e.pawn);
        } else {
          return false;
        }
      },
      event);
}

// The projectiles, explosions and fires the selected things made, over the
// whole replay (a shot fired before the window can land inside it).
std::set<ThingId> made_by(const env::Replay& replay, const std::set<ThingId>& things) {
  std::set<ThingId> made;
  for (const env::ReplayFrame& frame : replay.frames) {
    for (const env::ReplayEvent& event : frame.events) {
      if (const auto* shot = std::get_if<env::ReplayShot>(&event); shot != nullptr && things.contains(shot->launcher)) {
        made.insert(shot->id);
      } else if (const auto* fire = std::get_if<env::ReplayFire>(&event);
                 fire != nullptr && (things.contains(fire->attached) || things.contains(fire->instigator))) {
        made.insert(fire->id);
      } else if (const auto* blast = std::get_if<env::ReplayExplosion>(&event);
                 blast != nullptr && things.contains(blast->instigator)) {
        made.insert(blast->id);
      }
    }
  }
  return made;
}

std::string counts_text(const std::vector<int>& counts, int defs_size, const std::vector<std::string>& defs,
                        std::string_view none) {
  std::vector<int> per(static_cast<std::size_t>(defs_size), 0);
  int unset = 0;
  for (const int index : counts) {
    if (index >= 0 && index < defs_size) {
      ++per[static_cast<std::size_t>(index)];
    } else {
      ++unset;
    }
  }
  std::string out;
  for (std::size_t i = 0; i < per.size(); ++i) {
    if (per[i] > 0) out += (out.empty() ? "" : ", ") + defs[i] + " " + std::to_string(per[i]);
  }
  if (unset > 0 && !none.empty()) out += (out.empty() ? "" : ", ") + std::string(none) + " " + std::to_string(unset);
  return out;
}

}  // namespace

std::string format_replay_event(const env::ReplayEvent& event) {
  return std::visit(
      [](const auto& e) -> std::string {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, env::ReplayPawn>) {
          return pawn_text(e);
        } else if constexpr (std::is_same_v<T, env::ReplaySpawn>) {
          return "spawn " + thing_text(e.thing);
        } else if constexpr (std::is_same_v<T, env::ReplayDespawn>) {
          return "despawn " + std::to_string(e.id);
        } else if constexpr (std::is_same_v<T, env::ReplayShot>) {
          std::string out = "shot " + std::to_string(e.id) + " " + e.def + (e.kind && *e.kind != "projectile" ? " (" + *e.kind + ")" : "") +
                            " by " + std::to_string(e.launcher);
          out += e.target != kNoThing ? " at " + std::to_string(e.target) : std::string(" at the ground");
          return out + format(" from (%.2f, %.2f) to (%.2f, %.2f), %d ticks to impact", static_cast<double>(e.origin_x),
                              static_cast<double>(e.origin_z), static_cast<double>(e.destination_x),
                              static_cast<double>(e.destination_z), e.ticks_to_impact);
        } else if constexpr (std::is_same_v<T, env::ReplayImpact>) {
          return "impact " + std::to_string(e.id) + " at " + cell_text(e.cell);
        } else if constexpr (std::is_same_v<T, env::ReplayExplosion>) {
          return "explosion " + std::to_string(e.id) + " " + e.damage +
                 format(" radius %.2f at ", static_cast<double>(e.radius)) + cell_text(e.cell) + " by " +
                 std::to_string(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayFire>) {
          return "fire " + std::to_string(e.id) + format(" size %.2f at ", static_cast<double>(e.size)) +
                 cell_text(e.cell) +
                 (e.attached != kNoThing ? " on " + std::to_string(e.attached) : std::string(" on the ground")) +
                 " by " + std::to_string(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayDamage>) {
          std::string out = "damage " + std::to_string(e.victim) + " " + e.damage +
                            format(" %.2f by ", static_cast<double>(e.amount)) + std::to_string(e.instigator);
          if (e.hit_points >= 0) out += ", hit points " + std::to_string(e.hit_points);
          if (e.wearer != kNoThing) out += ", worn by " + std::to_string(e.wearer);
          return out;
        } else if constexpr (std::is_same_v<T, env::ReplayTurret>) {
          return turret_text(e);
        } else if constexpr (std::is_same_v<T, env::ReplayDeath>) {
          return "death " + std::to_string(e.id) + " at " + cell_text(e.cell) + " facing " + rot_text(e.rot) +
                 (e.spawned ? ", on the map" : ", off the map") + " by " + std::to_string(e.instigator);
        } else if constexpr (std::is_same_v<T, env::ReplayMelee>) {
          return "melee " + std::to_string(e.attacker) + " on " + std::to_string(e.target) + ": " + e.result;
        } else if constexpr (std::is_same_v<T, env::ReplayBeam>) {
          return "beam by " + std::to_string(e.caster) + " at " + target_text(e.target) + " from " +
                 cell_text(e.source) + " hitting " + target_text(e.hit);
        } else if constexpr (std::is_same_v<T, env::ReplayBlast>) {
          return "blast " + std::to_string(e.id) + ": " + cells_text(e.cells);
        } else if constexpr (std::is_same_v<T, env::ReplayFireSize>) {
          return "fire " + std::to_string(e.id) + format(" size %.3f", static_cast<double>(e.size));
        } else if constexpr (std::is_same_v<T, env::ReplayDoor>) {
          return "door " + std::to_string(e.id) + (e.open ? " open" : " closed");
        } else if constexpr (std::is_same_v<T, env::ReplayLord>) {
          return "lord " + std::to_string(e.lord) + " toil " + e.toil +
                 (e.trigger.empty() ? std::string() : " by " + e.trigger);
        } else if constexpr (std::is_same_v<T, env::ReplayAbility>) {
          std::string out = "ability " + e.ability + " by " + std::to_string(e.caster) + " at " + target_text(e.target);
          if (e.destination.thing != kNoThing || e.destination.cell.is_valid()) {
            out += " to " + target_text(e.destination);
          }
          std::string effects;
          for (const std::string& effect : e.effects) effects += (effects.empty() ? "" : ", ") + effect;
          return out + " (" + (effects.empty() ? std::string("no effect family") : effects) + ")";
        } else if constexpr (std::is_same_v<T, env::ReplayShield>) {
          return shield_text(e);
        } else if constexpr (std::is_same_v<T, env::ReplayGas>) {
          std::string out = "gas " + e.gas + ":";
          for (std::size_t i = 0; i < e.cells.size(); ++i) {
            out += (i == 0 ? " " : ", ") + std::to_string(e.cells[i].first) + " " + std::to_string(e.cells[i].second);
          }
          return out;
        } else if constexpr (std::is_same_v<T, env::ReplayFlight>) {
          return "flight " + std::to_string(e.id) + " of " + std::to_string(e.pawn) +
                 format(" from (%.2f, %.2f) to ", static_cast<double>(e.origin_x), static_cast<double>(e.origin_z)) +
                 cell_text(e.cell) + format(", %d of %d ticks flown", e.flying, e.ticks);
        } else if constexpr (std::is_same_v<T, env::ReplayEffect>) {
          std::string out = "effect " + std::to_string(e.hediff) + " on " + std::to_string(e.pawn);
          if (e.def) out += " " + *e.def + " (" + e.family.value_or("") + ")";
          return out + ", ticks " + countdown_text(e.ticks);
        } else if constexpr (std::is_same_v<T, env::ReplayEffectEnd>) {
          return "effect " + std::to_string(e.hediff) + " on " + std::to_string(e.pawn) + " ended";
        } else if constexpr (std::is_same_v<T, env::ReplayCommandError>) {
          return "command error " + std::to_string(e.pawn) + " " + e.command + ": " + e.exception;
        } else {
          std::string out = "decision " + std::to_string(e.pawn) + (e.policy ? " policy" : " bot");
          if (e.action) {
            out += " action " + std::string(env::action_kind_name(e.action->kind));
            if (e.action->argument >= 0) out += " " + std::to_string(e.action->argument);
            if (e.action->target >= 0) out += " target " + std::to_string(e.action->target);
            if (e.action->destination >= 0) out += " destination " + std::to_string(e.action->destination);
          }
          if (e.candidate) out += ", " + candidate_text(*e.candidate);
          if (e.use) {
            // A field tend without medicine, a beat and a carry use no def.
            out += ", " + e.use->usable + (e.use->def.empty() ? "" : " " + e.use->def) + " at " +
                   target_text(e.use->target);
            if (e.use->destination.thing != kNoThing || e.use->destination.cell.is_valid()) {
              out += " to " + target_text(e.use->destination);
            }
          }
          return out + ": " + (e.intent ? "intent " + intent_text(*e.intent) : std::string("continue"));
        }
      },
      event);
}

void dump_replay(const env::Replay& replay, const ReplayDumpOptions& options, std::ostream& out) {
  const std::string name = replay.scenario.is_object() && replay.scenario.find("name") != nullptr
                               ? replay.scenario.at("name").as_string()
                               : std::string();
  out << env::kReplayFormat << ": " << name << ", seed " << replay.seed << "\n";
  // The vanilla pack's hash; a fight on overlay packs names them in its
  // scenario.
  const PackSet pack_set = read_pack_set(json_fields::Field(scenario::kScenarioFormat, "scenario", replay.scenario));
  out << "pack " << replay.pack_source_hash << " (game " << replay.game_version << ", assembly "
      << replay.assembly_version << ")" << (pack_set == PackSet{} ? "" : " with " + describe_pack_set(pack_set))
      << "\n";
  out << "run: update rate " << replay.update_rate_ticks << ", start tick " << replay.start_tick << ", timeout "
      << replay.timeout_ticks << " ticks, actions of observation schema " << replay.action_schema << "\n";
  const env::ReplayMap& map = replay.map;
  const std::string roofs =
      counts_text(map.roofs, static_cast<int>(map.roof_defs.size()), map.roof_defs, "");
  out << "map " << map.width << " x " << map.height << "; terrain "
      << counts_text(map.terrain, static_cast<int>(map.terrain_defs.size()), map.terrain_defs, "unknown")
      << "; roofs " << (roofs.empty() ? "none" : roofs) << "\n";
  for (std::size_t t = 0; t < replay.teams.size(); ++t) {
    const env::ReplayTeam& team = replay.teams[t];
    out << "team " << t << " " << team.name << " (faction " << team.faction << ", " << team.role << ", " << team.seat
        << "):";
    for (std::size_t p = 0; p < team.participants.size(); ++p) {
      const env::ReplayParticipant& participant = team.participants[p];
      out << (p == 0 ? " " : ", ") << "pawn " << participant.pawn << " " << participant.controller;
      if (participant.vip_value > 0.0f) out << " (VIP " << participant.vip_value << ")";
    }
    out << "\n";
  }
  std::vector<std::pair<std::string, int>> types;
  for (const env::ReplayThing& thing : replay.things) {
    auto found = std::ranges::find(types, thing.type, &std::pair<std::string, int>::first);
    if (found == types.end()) {
      types.emplace_back(thing.type, 1);
    } else {
      ++found->second;
    }
  }
  out << "things at the start: " << replay.things.size();
  for (std::size_t i = 0; i < types.size(); ++i) {
    out << (i == 0 ? " (" : ", ") << types[i].second << " " << types[i].first;
  }
  out << (types.empty() ? "" : ")") << "\n";
  const env::Outcome& outcome = replay.outcome;
  out << "outcome: " << env::episode_state_name(outcome.state) << ", " << env::end_reason_name(outcome.reason)
      << " at tick " << outcome.end_tick;
  for (std::size_t t = 0; t < outcome.teams.size(); ++t) {
    out << (t == 0 ? "; " : ", ") << "team " << t << " " << env::team_result_name(outcome.teams[t]);
  }
  out << "\nrewards: " << replay.rewards.size() << " events\n";
  out << "frames: " << replay.frames.size();
  if (!replay.frames.empty()) {
    out << " (ticks " << replay.frames.front().tick << " to " << replay.frames.back().tick << ")";
  }
  out << "\n";

  const std::set<ThingId> things(options.pawns.begin(), options.pawns.end());
  const std::set<ThingId> made = made_by(replay, things);
  for (const env::ReplayFrame& frame : replay.frames) {
    if (frame.tick < options.from || frame.tick > options.to) continue;
    std::vector<const env::ReplayEvent*> kept;
    for (const env::ReplayEvent& event : frame.events) {
      if (things.empty() || concerns(event, things, made)) kept.push_back(&event);
    }
    if (kept.empty()) continue;
    std::array<int, kEventTypes.size()> counts{};
    for (const env::ReplayEvent* event : kept) ++counts[event->index()];
    out << "tick " << frame.tick << ": " << kept.size() << (kept.size() == 1 ? " event (" : " events (");
    bool first = true;
    for (std::size_t i = 0; i < counts.size(); ++i) {
      if (counts[i] == 0) continue;
      out << (first ? "" : ", ") << counts[i] << " " << kEventTypes[i];
      first = false;
    }
    out << ")\n";
    if (options.summary_only) continue;
    for (const env::ReplayEvent* event : kept) out << "  " << format_replay_event(*event) << "\n";
  }
}

}  // namespace rwsim::tools
