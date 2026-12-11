#include "rwsim/env/replay.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <type_traits>

#include "ce_features.hpp"
#include "env_internal.hpp"
#include "format_fields.hpp"
#include "rwsim/ai/ai_context.hpp"
#include "rwsim/ai/lord.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/pawn_flyer.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/candidates.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/destroy_after_delay.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::env {

namespace {

using format_fields::Field;
using format_fields::named;

// The format a document is in: rwsim-replay-2, -3 or -4.
enum class Version : std::uint8_t { V2 = 2, V3 = 3, V4 = 4 };

// The gases in GasType order (its values are the shifts of their bytes in a
// packed cell), named as the C# enum names them.
constexpr std::array<GasType, 4> kGases = {GasType::BlindSmoke, GasType::ToxGas, GasType::RotStink,
                                           GasType::DeadlifeDust};

std::string_view gas_name(GasType gas) {
  for (const EnumEntry& entry : enum_entries(gas)) {
    if (entry.value == static_cast<std::int64_t>(gas)) return entry.name;
  }
  return "unknown";
}

int gas_density(std::uint32_t packed, GasType gas) {
  return static_cast<int>((packed >> static_cast<unsigned>(gas)) & 0xFFu);
}

std::string_view thing_type_name(ThingKind kind) {
  switch (kind) {
    case ThingKind::Item: return "item";
    case ThingKind::Pawn: return "pawn";
    case ThingKind::Building: return "building";
    case ThingKind::Projectile: return "projectile";
    case ThingKind::Fire: return "fire";
    case ThingKind::Corpse: return "corpse";
    case ThingKind::Plant: return "plant";
    case ThingKind::Explosion: return "explosion";
  }
  return "unknown";
}

std::string_view stance_name(StanceKind kind) {
  switch (kind) {
    case StanceKind::Mobile: return "mobile";
    case StanceKind::Warmup: return "warmup";
    case StanceKind::Cooldown: return "cooldown";
  }
  return "unknown";
}

ThingId id_of(const Thing* thing) { return thing != nullptr ? thing->id : kNoThing; }

// Combat Extended's aim and fire modes (CombatExtended.AimMode, FireMode) as
// the replay names them, and what a ProjectileCE's shot is.
constexpr std::array<std::string_view, 3> kAimModes = {"aimed_shot", "snapshot", "suppress_fire"};
constexpr std::array<std::string_view, 3> kFireModes = {"auto_fire", "burst_fire", "single_fire"};
constexpr std::array<std::string_view, 3> kShotKinds = {"projectile", "pellet", "fragment"};

std::string_view aim_mode_name(AimMode mode) {
  switch (mode) {
    case AimMode::AimedShot: return kAimModes[0];
    case AimMode::Snapshot: return kAimModes[1];
    case AimMode::SuppressFire: return kAimModes[2];
  }
  return "unknown";
}

std::string_view fire_mode_name(FireMode mode) {
  switch (mode) {
    case FireMode::AutoFire: return kFireModes[0];
    case FireMode::BurstFire: return kFireModes[1];
    case FireMode::SingleFire: return kFireModes[2];
  }
  return "unknown";
}

// A name of the list, or the empty string where the list allows it.
std::string name_from(const Field& f, std::span<const std::string_view> names, bool empty_allowed) {
  const std::string name = f.string();
  if ((empty_allowed && name.empty()) || std::ranges::find(names, name) != names.end()) return name;
  std::string expected;
  for (const std::string_view n : names) expected += (expected.empty() ? "" : ", ") + std::string(n);
  f.fail("expected " + expected + (empty_allowed ? " or \"\"" : ""));
}

std::string_view melee_result_name(MeleeBlowResult result) {
  switch (result) {
    case MeleeBlowResult::Hit: return "hit";
    case MeleeBlowResult::Miss: return "miss";
    case MeleeBlowResult::Dodge: return "dodge";
  }
  return "unknown";
}

ReplayTarget target_record(const LocalTarget& target) {
  if (target.thing != nullptr) return {target.thing->id, Cell::invalid()};
  if (target.cell.is_valid()) return {kNoThing, target.cell};
  return {};
}

// The pawn wearing the apparel (Apparel.Wearer: its holder's worn apparel
// holds it), kNoThing for anything else.
ThingId wearer_of(const Thing& thing) {
  const Pawn* holder = thing.holder != nullptr ? as_pawn(*thing.holder) : nullptr;
  if (holder == nullptr || std::ranges::find(holder->apparel, &thing) == holder->apparel.end()) return kNoThing;
  return holder->id;
}

int max_hit_points(const World& world, const Thing& thing) {
  // Thing.MaxHitPoints: the MaxHitPoints stat rounded.
  return mathf::round_to_int(world.stats->stat_value(thing, *world.defs().max_hit_points, true));
}

ReplayThing thing_record(const World& world, const Thing& thing) {
  ReplayThing record;
  record.id = thing.id;
  record.type = thing_type_name(thing.kind);
  record.def = thing.def->def_name;
  record.stuff = thing.stuff != nullptr ? thing.stuff->def_name : std::string();
  record.cell = thing.position;
  record.rot = thing.rotation.as_int();
  record.faction = thing.faction;
  if (const Pawn* pawn = as_pawn(thing)) {
    record.kind = pawn->kind_def != nullptr ? pawn->kind_def->def_name : std::string();
    const Thing* weapon = primary(*pawn);
    record.weapon = weapon != nullptr ? weapon->def->def_name : std::string();
  } else if (thing.hit_points >= 0) {
    record.hit_points = thing.hit_points;
    record.max_hit_points = max_hit_points(world, thing);
  }
  if (world.ruleset() == Ruleset::CombatExtended && thing.kind == ThingKind::Building) {
    record.embrasure = detail::is_embrasure(*thing.def);
  }
  return record;
}

ReplayIntent intent_record(const Pawn& pawn, const PawnIntent& intent) {
  ReplayIntent record;
  record.kind = intent_kind_name(intent.kind);
  if (intent.kind == IntentKind::Move) record.cell = intent.target.cell;
  if (intent.kind == IntentKind::ManTurret) record.target = intent.target.thing->id;
  if (intent.kind == IntentKind::Attack) {
    if (intent.target.has_thing()) {
      record.target = intent.target.thing->id;
    } else {
      record.cell = intent.target.cell;
    }
    record.melee = combat::verb_is_melee(pawn, intent.verb);
  }
  return record;
}

// Run-length pairs (count, value) over the values in cell index order.
Json runs_json(const std::vector<int>& values) {
  Json runs = Json::array();
  for (std::size_t i = 0; i < values.size();) {
    std::size_t j = i;
    while (j < values.size() && values[j] == values[i]) ++j;
    runs.push_back(static_cast<int>(j - i));
    runs.push_back(values[i]);
    i = j;
  }
  return runs;
}

std::vector<int> runs_from(const Field& field, std::size_t cells, int palette) {
  std::vector<int> values;
  const std::size_t size = field.size();
  if (size % 2 != 0) field.fail("expected (count, value) pairs");
  for (std::size_t i = 0; i < size; i += 2) {
    const int count = field[i].integer();
    const int value = field[i + 1].integer();
    if (count <= 0) field[i].fail("a run counts at least one cell");
    if (value < -1 || value >= palette) field[i + 1].fail("not an index of the palette");
    values.insert(values.end(), static_cast<std::size_t>(count), value);
  }
  if (values.size() != cells) field.fail("covers " + std::to_string(values.size()) + " cells, expected " +
                                         std::to_string(cells));
  return values;
}

Json strings_json(const std::vector<std::string>& strings) {
  Json out = Json::array();
  for (const std::string& s : strings) out.push_back(s);
  return out;
}

std::vector<std::string> strings_from(const Field& field) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < field.size(); ++i) out.push_back(field[i].string());
  return out;
}

Json thing_json(const ReplayThing& t) {
  Json out = Json::object();
  out.set("id", t.id);
  out.set("type", t.type);
  out.set("def", t.def);
  out.set("stuff", t.stuff);
  out.set("x", t.cell.x);
  out.set("z", t.cell.z);
  out.set("rot", t.rot);
  out.set("faction", t.faction);
  out.set("hit_points", t.hit_points);
  out.set("max_hit_points", t.max_hit_points);
  out.set("kind", t.kind);
  out.set("weapon", t.weapon);
  if (t.embrasure) out.set("embrasure", *t.embrasure);
  return out;
}

// A fight of the vanilla ruleset records none of Combat Extended's state.
void require_ce(const Field& f, bool ce) {
  if (!ce) f.fail("a fight of the vanilla ruleset records no Combat Extended state");
}

ReplayThing thing_from(const Field& f, bool ce) {
  f.expect_object({"id", "type", "def", "stuff", "x", "z", "rot", "faction", "hit_points", "max_hit_points", "kind",
                   "weapon", "embrasure"});
  ReplayThing t;
  t.id = f.at("id").integer();
  t.type = f.at("type").string();
  t.def = f.at("def").string();
  t.stuff = f.at("stuff").string();
  t.cell = {f.at("x").integer(), f.at("z").integer()};
  t.rot = f.at("rot").integer();
  if (t.rot < 0 || t.rot > 3) f.at("rot").fail("expected 0 to 3");
  t.faction = f.at("faction").integer();
  t.hit_points = f.at("hit_points").integer();
  t.max_hit_points = f.at("max_hit_points").integer();
  t.kind = f.at("kind").string();
  t.weapon = f.at("weapon").string();
  if (f.has("embrasure")) {
    require_ce(f.at("embrasure"), ce);
    if (t.type != "building") f.at("embrasure").fail("only a building is an embrasure");
    t.embrasure = f.at("embrasure").boolean();
  }
  return t;
}

Json cell_json(Cell cell) {
  Json out = Json::array();
  out.push_back(cell.x);
  out.push_back(cell.z);
  return out;
}

Json target_json(const ReplayTarget& target) {
  if (target.thing != kNoThing) return Json(target.thing);
  if (target.cell.is_valid()) return cell_json(target.cell);
  return Json(-1);
}

ReplayTarget target_from(const Field& f) {
  if (f.json().is_array()) {
    if (f.size() != 2) f.fail("expected a thing id, [x, z] or -1");
    return {kNoThing, {f[0].integer(), f[1].integer()}};
  }
  const int id = f.integer();
  if (id < -1) f.fail("expected a thing id, [x, z] or -1");
  return id >= 0 ? ReplayTarget{id, Cell::invalid()} : ReplayTarget{};
}

Json countdown_json(const ReplayCountdown& countdown) {
  if (!countdown.held) return Json(countdown.value);
  Json out = Json::object();
  out.set("held", countdown.value);
  return out;
}

ReplayCountdown countdown_from(const Field& f) {
  ReplayCountdown countdown;
  if (f.json().is_object()) {
    f.expect_object({"held"});
    countdown.value = f.at("held").integer();
    countdown.held = true;
  } else {
    countdown.value = f.integer();
  }
  if (countdown.value < 0) f.fail("a counter is at least 0");
  return countdown;
}

Json cells_json(const std::vector<Cell>& cells) {
  Json out = Json::array();
  for (const Cell c : cells) {
    out.push_back(c.x);
    out.push_back(c.z);
  }
  return out;
}

std::vector<Cell> cells_from(const Field& f) {
  const std::size_t size = f.size();
  if (size == 0 || size % 2 != 0) f.fail("expected x, z pairs");
  std::vector<Cell> cells;
  for (std::size_t i = 0; i < size; i += 2) cells.push_back({f[i].integer(), f[i + 1].integer()});
  return cells;
}

std::string generator_from(const Field& f) {
  return std::string(generator_name(named(f, kCandidateGenerators, &generator_name, "candidate generator")));
}

Json candidate_json(const ReplayCandidate& c) {
  Json out = Json::object();
  out.set("x", c.cell.x);
  out.set("z", c.cell.z);
  out.set("generator", c.generator);
  out.set("generators", strings_json(c.generators));
  return out;
}

ReplayCandidate candidate_from(const Field& f) {
  f.expect_object({"x", "z", "generator", "generators"});
  ReplayCandidate c;
  c.cell = {f.at("x").integer(), f.at("z").integer()};
  c.generator = generator_from(f.at("generator"));
  const Field generators = f.at("generators");
  for (std::size_t i = 0; i < generators.size(); ++i) c.generators.push_back(generator_from(generators[i]));
  if (std::ranges::find(c.generators, c.generator) == c.generators.end()) {
    f.at("generators").fail("lacks the row's generator \"" + c.generator + "\"");
  }
  return c;
}

Json intent_json(const ReplayIntent& intent) {
  Json out = Json::object();
  out.set("kind", intent.kind);
  if (intent.cell.is_valid()) {
    out.set("x", intent.cell.x);
    out.set("z", intent.cell.z);
  }
  if (intent.target != kNoThing) out.set("target", intent.target);
  if (intent.kind == "attack") out.set("melee", intent.melee);
  return out;
}

ReplayIntent intent_from(const Field& f) {
  f.expect_object({"kind", "x", "z", "target", "melee"});
  ReplayIntent intent;
  intent.kind = f.at("kind").string();
  if (intent.kind != "native" && intent.kind != "idle" && intent.kind != "move" && intent.kind != "attack" &&
      intent.kind != "man_turret") {
    f.at("kind").fail("expected native, idle, move, attack or man_turret");
  }
  if (f.has("x") != f.has("z")) f.fail("give both x and z");
  if (f.has("x")) intent.cell = {f.at("x").integer(), f.at("z").integer()};
  if (f.has("target")) intent.target = f.at("target").integer();
  if (intent.kind == "attack") intent.melee = f.at("melee").boolean();
  if (intent.kind != "attack" && f.has("melee")) f.at("melee").fail("only an attack has a verb");
  return intent;
}

Json action_json(const Action& action) {
  Json out = Json::object();
  out.set("kind", action_kind_name(action.kind));
  out.set("argument", action.argument);
  out.set("target", action.target);
  out.set("destination", action.destination);
  return out;
}

// rwsim-replay-2 wrote an action's kind and argument only.
Action action_from(const Field& f, Version version) {
  const bool v2 = version == Version::V2;
  if (v2) {
    f.expect_object({"kind", "argument"});
  } else {
    f.expect_object({"kind", "argument", "target", "destination"});
  }
  Action action;
  action.kind = named(f.at("kind"), kActionKinds, &action_kind_name, "action kind");
  action.argument = f.at("argument").integer();
  if (!v2) {
    action.target = f.at("target").integer();
    action.destination = f.at("destination").integer();
  }
  return action;
}

Json effects_json(const std::vector<std::string>& effects) {
  Json out = Json::array();
  for (const std::string& effect : effects) out.push_back(effect);
  return out;
}

// The effect families of a replay of the action schema: v4's three only in a
// fight of schema v4 or v4_ce (action schema 4 or 5).
std::vector<std::string> effects_from(const Field& f, int action_schema) {
  const int families = action_schema >= 4 ? kEffectFamilies : kV2EffectFamilies;
  std::vector<std::string> out;
  for (std::size_t i = 0; i < f.size(); ++i) {
    const std::string name = f[i].string();
    bool known = false;
    for (int k = 0; k < families; ++k) known = known || name == effect_family_name(static_cast<EffectFamily>(k));
    if (!known) f[i].fail("not an effect family");
    out.push_back(name);
  }
  return out;
}

struct EventWriter {
  Json operator()(const ReplayPawn& e) const {
    Json out = Json::object();
    out.set("type", "pawn");
    out.set("id", e.id);
    if (e.cell) {
      out.set("x", e.cell->x);
      out.set("z", e.cell->z);
    }
    if (e.rot) out.set("rot", *e.rot);
    if (e.health) out.set("health", *e.health);
    if (e.downed) out.set("downed", *e.downed);
    if (e.dead) out.set("dead", *e.dead);
    if (e.stance) out.set("stance", *e.stance);
    if (e.stance_ticks) out.set("stance_ticks", countdown_json(*e.stance_ticks));
    if (e.burst) out.set("burst", *e.burst);
    if (e.aim) out.set("aim", target_json(*e.aim));
    if (e.stun) out.set("stun", countdown_json(*e.stun));
    if (e.stagger) out.set("stagger", countdown_json(*e.stagger));
    if (e.stagger_factor) out.set("stagger_factor", *e.stagger_factor);
    if (e.job) out.set("job", *e.job);
    if (e.job_target) out.set("job_target", target_json(*e.job_target));
    if (e.destination) out.set("destination", target_json(*e.destination));
    if (e.mental) out.set("mental", *e.mental);
    if (e.intent) out.set("intent", intent_json(*e.intent));
    if (e.lord) out.set("lord", *e.lord);
    if (e.invisible) out.set("invisible", *e.invisible);
    if (e.suppression) out.set("suppression", *e.suppression);
    if (e.suppressed) out.set("suppressed", *e.suppressed);
    if (e.hunkered) out.set("hunkered", *e.hunkered);
    if (e.crouching) out.set("crouching", *e.crouching);
    if (e.crouch_walking) out.set("crouch_walking", *e.crouch_walking);
    if (e.reloading) out.set("reloading", *e.reloading);
    if (e.reload) out.set("reload", countdown_json(*e.reload));
    if (e.magazine) out.set("magazine", *e.magazine);
    if (e.magazine_size) out.set("magazine_size", *e.magazine_size);
    if (e.aim_mode) out.set("aim_mode", *e.aim_mode);
    if (e.fire_mode) out.set("fire_mode", *e.fire_mode);
    return out;
  }
  Json operator()(const ReplayTurret& e) const {
    Json out = Json::object();
    out.set("type", "turret");
    out.set("id", e.id);
    if (e.active) out.set("active", *e.active);
    if (e.powered) out.set("powered", *e.powered);
    if (e.stunned) out.set("stunned", *e.stunned);
    if (e.warmup) out.set("warmup", countdown_json(*e.warmup));
    if (e.cooldown) out.set("cooldown", countdown_json(*e.cooldown));
    if (e.target) out.set("target", target_json(*e.target));
    if (e.battery) out.set("battery", countdown_json(*e.battery));
    return out;
  }
  Json operator()(const ReplayShield& e) const {
    Json out = Json::object();
    out.set("type", "shield");
    out.set("id", e.id);
    if (e.radius) out.set("radius", *e.radius);
    if (e.hit_points) out.set("hit_points", *e.hit_points);
    if (e.max_hit_points) out.set("max_hit_points", *e.max_hit_points);
    if (e.active) out.set("active", *e.active);
    if (e.charging) out.set("charging", countdown_json(*e.charging));
    if (e.disarmed) out.set("disarmed", countdown_json(*e.disarmed));
    if (e.expires) out.set("expires", countdown_json(*e.expires));
    return out;
  }
  Json operator()(const ReplayGas& e) const {
    Json out = Json::object();
    out.set("type", "gas");
    out.set("gas", e.gas);
    Json cells = Json::array();
    for (const auto& [index, density] : e.cells) {
      cells.push_back(index);
      cells.push_back(density);
    }
    out.set("cells", std::move(cells));
    return out;
  }
  Json operator()(const ReplayFlight& e) const {
    Json out = Json::object();
    out.set("type", "flight");
    out.set("id", e.id);
    out.set("pawn", e.pawn);
    out.set("origin_x", e.origin_x);
    out.set("origin_z", e.origin_z);
    out.set("x", e.cell.x);
    out.set("z", e.cell.z);
    out.set("ticks", e.ticks);
    out.set("flying", e.flying);
    return out;
  }
  Json operator()(const ReplayEffect& e) const {
    Json out = Json::object();
    out.set("type", "effect");
    out.set("pawn", e.pawn);
    out.set("hediff", e.hediff);
    if (e.def) out.set("def", *e.def);
    if (e.family) out.set("family", *e.family);
    out.set("ticks", countdown_json(e.ticks));
    return out;
  }
  Json operator()(const ReplayEffectEnd& e) const {
    Json out = Json::object();
    out.set("type", "effect_end");
    out.set("pawn", e.pawn);
    out.set("hediff", e.hediff);
    return out;
  }
  Json operator()(const ReplaySpawn& e) const {
    Json out = Json::object();
    out.set("type", "spawn");
    out.set("thing", thing_json(e.thing));
    return out;
  }
  Json operator()(const ReplayDespawn& e) const {
    Json out = Json::object();
    out.set("type", "despawn");
    out.set("id", e.id);
    return out;
  }
  Json operator()(const ReplayShot& e) const {
    Json out = Json::object();
    out.set("type", "shot");
    out.set("id", e.id);
    out.set("def", e.def);
    out.set("launcher", e.launcher);
    out.set("origin_x", e.origin_x);
    out.set("origin_z", e.origin_z);
    out.set("destination_x", e.destination_x);
    out.set("destination_z", e.destination_z);
    out.set("target", e.target);
    out.set("ticks_to_impact", e.ticks_to_impact);
    if (e.kind) out.set("kind", *e.kind);
    return out;
  }
  Json operator()(const ReplayImpact& e) const {
    Json out = Json::object();
    out.set("type", "impact");
    out.set("id", e.id);
    out.set("x", e.cell.x);
    out.set("z", e.cell.z);
    return out;
  }
  Json operator()(const ReplayExplosion& e) const {
    Json out = Json::object();
    out.set("type", "explosion");
    out.set("id", e.id);
    out.set("x", e.cell.x);
    out.set("z", e.cell.z);
    out.set("radius", e.radius);
    out.set("damage", e.damage);
    out.set("instigator", e.instigator);
    return out;
  }
  Json operator()(const ReplayFire& e) const {
    Json out = Json::object();
    out.set("type", "fire");
    out.set("id", e.id);
    out.set("x", e.cell.x);
    out.set("z", e.cell.z);
    out.set("size", e.size);
    out.set("attached", e.attached);
    out.set("instigator", e.instigator);
    return out;
  }
  Json operator()(const ReplayDamage& e) const {
    Json out = Json::object();
    out.set("type", "damage");
    out.set("victim", e.victim);
    out.set("damage", e.damage);
    out.set("amount", e.amount);
    out.set("instigator", e.instigator);
    out.set("hit_points", e.hit_points);
    out.set("wearer", e.wearer);
    return out;
  }
  Json operator()(const ReplayMelee& e) const {
    Json out = Json::object();
    out.set("type", "melee");
    out.set("attacker", e.attacker);
    out.set("target", e.target);
    out.set("result", e.result);
    return out;
  }
  Json operator()(const ReplayBeam& e) const {
    Json out = Json::object();
    out.set("type", "beam");
    out.set("caster", e.caster);
    out.set("target", target_json(e.target));
    out.set("x", e.source.x);
    out.set("z", e.source.z);
    out.set("hit", target_json(e.hit));
    return out;
  }
  Json operator()(const ReplayAbility& e) const {
    Json out = Json::object();
    out.set("type", "ability");
    out.set("caster", e.caster);
    out.set("ability", e.ability);
    out.set("effects", effects_json(e.effects));
    out.set("target", target_json(e.target));
    out.set("destination", target_json(e.destination));
    return out;
  }
  Json operator()(const ReplayBlast& e) const {
    Json out = Json::object();
    out.set("type", "blast");
    out.set("id", e.id);
    out.set("cells", cells_json(e.cells));
    return out;
  }
  Json operator()(const ReplayFireSize& e) const {
    Json out = Json::object();
    out.set("type", "fire_size");
    out.set("id", e.id);
    out.set("size", e.size);
    return out;
  }
  Json operator()(const ReplayDeath& e) const {
    Json out = Json::object();
    out.set("type", "death");
    out.set("id", e.id);
    out.set("x", e.cell.x);
    out.set("z", e.cell.z);
    out.set("rot", e.rot);
    out.set("spawned", e.spawned);
    out.set("instigator", e.instigator);
    return out;
  }
  Json operator()(const ReplayDoor& e) const {
    Json out = Json::object();
    out.set("type", "door");
    out.set("id", e.id);
    out.set("open", e.open);
    return out;
  }
  Json operator()(const ReplayLord& e) const {
    Json out = Json::object();
    out.set("type", "lord");
    out.set("lord", e.lord);
    out.set("toil", e.toil);
    out.set("trigger", e.trigger);
    return out;
  }
  Json operator()(const ReplayDecision& e) const {
    Json out = Json::object();
    out.set("type", "decision");
    out.set("pawn", e.pawn);
    out.set("policy", e.policy);
    out.set("action", e.action ? action_json(*e.action) : Json());
    if (e.candidate) out.set("candidate", candidate_json(*e.candidate));
    if (e.use) {
      Json use = Json::object();
      use.set("usable", e.use->usable);
      use.set("def", e.use->def);
      use.set("effects", effects_json(e.use->effects));
      use.set("target", target_json(e.use->target));
      use.set("destination", target_json(e.use->destination));
      out.set("use", std::move(use));
    }
    out.set("intent", e.intent ? intent_json(*e.intent) : Json());
    return out;
  }
  Json operator()(const ReplayCommandError& e) const {
    Json out = Json::object();
    out.set("type", "command_error");
    out.set("pawn", e.pawn);
    out.set("command", e.command);
    out.set("exception", e.exception);
    return out;
  }
};

// The full suite's state is rwsim-replay-4's: an earlier format refuses it.
void require_v4(const Field& f, Version version, std::string_view what) {
  if (version != Version::V4) {
    f.fail("rwsim-replay-" + std::to_string(static_cast<int>(version)) + " records no " + std::string(what));
  }
}

ReplayEvent event_from(const Field& f, Version version, bool ce, int action_schema) {
  const std::string type = f.at("type").string();
  if (type == "pawn") {
    f.expect_object({"type", "id", "x", "z", "rot", "health", "downed", "dead", "stance", "stance_ticks", "burst", "aim",
                     "stun", "stagger", "stagger_factor", "job", "job_target", "destination", "mental", "intent",
                     "lord", "invisible", "suppression", "suppressed", "hunkered", "crouching", "crouch_walking",
                     "reloading", "reload", "magazine", "magazine_size", "aim_mode", "fire_mode"});
    ReplayPawn e;
    e.id = f.at("id").integer();
    if (f.has("x") != f.has("z")) f.fail("give both x and z");
    if (f.has("x")) e.cell = Cell{f.at("x").integer(), f.at("z").integer()};
    if (f.has("rot")) e.rot = f.at("rot").integer();
    if (f.has("health")) e.health = f.at("health").number();
    if (f.has("downed")) e.downed = f.at("downed").boolean();
    if (f.has("dead")) e.dead = f.at("dead").boolean();
    if (f.has("stance")) {
      e.stance = f.at("stance").string();
      if (*e.stance != "mobile" && *e.stance != "warmup" && *e.stance != "cooldown") {
        f.at("stance").fail("expected mobile, warmup or cooldown");
      }
    }
    if (f.has("stance_ticks")) e.stance_ticks = countdown_from(f.at("stance_ticks"));
    if (f.has("burst")) {
      e.burst = f.at("burst").integer();
      if (*e.burst < 0) f.at("burst").fail("expected at least 0");
    }
    if (f.has("aim")) e.aim = target_from(f.at("aim"));
    if (f.has("stun")) e.stun = countdown_from(f.at("stun"));
    if (f.has("stagger")) e.stagger = countdown_from(f.at("stagger"));
    if (f.has("stagger_factor")) e.stagger_factor = f.at("stagger_factor").number();
    if (f.has("job")) e.job = f.at("job").string();
    if (f.has("job_target")) e.job_target = target_from(f.at("job_target"));
    if (f.has("destination")) e.destination = target_from(f.at("destination"));
    if (f.has("mental")) e.mental = f.at("mental").string();
    if (f.has("intent")) e.intent = intent_from(f.at("intent"));
    if (f.has("lord")) e.lord = f.at("lord").integer();
    if (f.has("invisible")) {
      require_v4(f.at("invisible"), version, "invisibility");
      e.invisible = f.at("invisible").boolean();
    }
    for (const char* key : {"suppression", "suppressed", "hunkered", "crouching", "crouch_walking", "reloading",
                            "reload", "magazine", "magazine_size", "aim_mode", "fire_mode"}) {
      if (!f.has(key)) continue;
      require_v4(f.at(key), version, "Combat Extended state");
      require_ce(f.at(key), ce);
    }
    if (f.has("suppression")) {
      e.suppression = f.at("suppression").number();
      if (!(*e.suppression >= 0.0f)) f.at("suppression").fail("expected at least 0");
    }
    if (f.has("suppressed")) e.suppressed = f.at("suppressed").boolean();
    if (f.has("hunkered")) e.hunkered = f.at("hunkered").boolean();
    if (f.has("crouching")) e.crouching = f.at("crouching").boolean();
    if (f.has("crouch_walking")) e.crouch_walking = f.at("crouch_walking").boolean();
    if (f.has("reloading")) e.reloading = f.at("reloading").boolean();
    if (f.has("reload")) e.reload = countdown_from(f.at("reload"));
    if (f.has("magazine")) {
      e.magazine = f.at("magazine").integer();
      if (*e.magazine < -1) f.at("magazine").fail("expected -1 or more");
    }
    if (f.has("magazine_size")) {
      e.magazine_size = f.at("magazine_size").integer();
      if (*e.magazine_size < 0) f.at("magazine_size").fail("expected at least 0");
    }
    if (f.has("aim_mode")) e.aim_mode = name_from(f.at("aim_mode"), kAimModes, true);
    if (f.has("fire_mode")) e.fire_mode = name_from(f.at("fire_mode"), kFireModes, true);
    return e;
  }
  if (type == "turret") {
    f.expect_object({"type", "id", "active", "powered", "stunned", "warmup", "cooldown", "target", "battery"});
    ReplayTurret e;
    e.id = f.at("id").integer();
    if (f.has("active")) e.active = f.at("active").boolean();
    if (f.has("powered")) e.powered = f.at("powered").boolean();
    if (f.has("stunned")) e.stunned = f.at("stunned").boolean();
    if (f.has("warmup")) e.warmup = countdown_from(f.at("warmup"));
    if (f.has("cooldown")) e.cooldown = countdown_from(f.at("cooldown"));
    if (f.has("target")) e.target = target_from(f.at("target"));
    if (f.has("battery")) {
      require_v4(f.at("battery"), version, "battery");
      e.battery = countdown_from(f.at("battery"));
    }
    return e;
  }
  if (type == "shield") {
    require_v4(f.at("type"), version, "shield");
    f.expect_object({"type", "id", "radius", "hit_points", "max_hit_points", "active", "charging", "disarmed",
                     "expires"});
    ReplayShield e;
    e.id = f.at("id").integer();
    if (f.has("radius")) {
      e.radius = f.at("radius").number();
      if (!(*e.radius > 0.0f)) f.at("radius").fail("expected a positive radius");
    }
    if (f.has("hit_points")) {
      e.hit_points = f.at("hit_points").integer();
      if (*e.hit_points < -1) f.at("hit_points").fail("expected -1 or more");
    }
    if (f.has("max_hit_points")) {
      e.max_hit_points = f.at("max_hit_points").integer();
      if (*e.max_hit_points < -1) f.at("max_hit_points").fail("expected -1 or more");
    }
    if (f.has("active")) e.active = f.at("active").boolean();
    if (f.has("charging")) e.charging = countdown_from(f.at("charging"));
    if (f.has("disarmed")) e.disarmed = countdown_from(f.at("disarmed"));
    if (f.has("expires")) e.expires = countdown_from(f.at("expires"));
    return e;
  }
  if (type == "gas") {
    require_v4(f.at("type"), version, "gas");
    f.expect_object({"type", "gas", "cells"});
    ReplayGas e;
    const Field gas = f.at("gas");
    e.gas = gas.string();
    if (std::ranges::none_of(kGases, [&](GasType g) { return gas_name(g) == e.gas; })) gas.fail("not a GasType");
    const Field cells = f.at("cells");
    if (cells.size() == 0 || cells.size() % 2 != 0) cells.fail("expected index, density pairs");
    for (std::size_t i = 0; i < cells.size(); i += 2) {
      const int index = cells[i].integer();
      const int density = cells[i + 1].integer();
      if (index < 0 || (!e.cells.empty() && index <= e.cells.back().first)) cells[i].fail("expected ascending cell indices");
      if (density < 0 || density > GasGrid::kMaxGasPerCell) cells[i + 1].fail("expected a density of 0 to 255");
      e.cells.emplace_back(index, density);
    }
    return e;
  }
  if (type == "flight") {
    require_v4(f.at("type"), version, "flight");
    f.expect_object({"type", "id", "pawn", "origin_x", "origin_z", "x", "z", "ticks", "flying"});
    ReplayFlight e;
    e.id = f.at("id").integer();
    e.pawn = f.at("pawn").integer();
    e.origin_x = f.at("origin_x").number();
    e.origin_z = f.at("origin_z").number();
    e.cell = {f.at("x").integer(), f.at("z").integer()};
    e.ticks = f.at("ticks").integer();
    if (e.ticks <= 0) f.at("ticks").fail("a flight lasts at least one tick");
    e.flying = f.at("flying").integer();
    if (e.flying < 0) f.at("flying").fail("expected at least 0");
    return e;
  }
  if (type == "effect") {
    require_v4(f.at("type"), version, "effect");
    f.expect_object({"type", "pawn", "hediff", "def", "family", "ticks"});
    ReplayEffect e;
    e.pawn = f.at("pawn").integer();
    e.hediff = f.at("hediff").integer();
    if (f.has("def") != f.has("family")) f.fail("give both def and family");
    if (f.has("def")) {
      e.def = f.at("def").string();
      e.family = f.at("family").string();
      if (*e.family != effect_family_name(EffectFamily::Buff) && *e.family != effect_family_name(EffectFamily::Debuff) &&
          *e.family != effect_family_name(EffectFamily::Invisibility)) {
        f.at("family").fail("expected buff, debuff or invisibility");
      }
    }
    e.ticks = countdown_from(f.at("ticks"));
    return e;
  }
  if (type == "effect_end") {
    require_v4(f.at("type"), version, "effect");
    f.expect_object({"type", "pawn", "hediff"});
    return ReplayEffectEnd{f.at("pawn").integer(), f.at("hediff").integer()};
  }
  if (type == "death") {
    f.expect_object({"type", "id", "x", "z", "rot", "spawned", "instigator"});
    ReplayDeath e;
    e.id = f.at("id").integer();
    e.cell = {f.at("x").integer(), f.at("z").integer()};
    e.rot = f.at("rot").integer();
    if (e.rot < 0 || e.rot > 3) f.at("rot").fail("expected 0 to 3");
    e.spawned = f.at("spawned").boolean();
    e.instigator = f.at("instigator").integer();
    return e;
  }
  if (type == "melee") {
    f.expect_object({"type", "attacker", "target", "result"});
    ReplayMelee e;
    e.attacker = f.at("attacker").integer();
    e.target = f.at("target").integer();
    e.result = f.at("result").string();
    if (e.result != "hit" && e.result != "miss" && e.result != "dodge") f.at("result").fail("expected hit, miss or dodge");
    return e;
  }
  if (type == "beam") {
    f.expect_object({"type", "caster", "target", "x", "z", "hit"});
    ReplayBeam e;
    e.caster = f.at("caster").integer();
    e.target = target_from(f.at("target"));
    e.source = {f.at("x").integer(), f.at("z").integer()};
    e.hit = target_from(f.at("hit"));
    if (e.hit.thing != kNoThing) f.at("hit").fail("expected a cell [x, z] or -1");
    return e;
  }
  if (type == "ability") {
    if (version == Version::V2) f.at("type").fail("rwsim-replay-2 records no ability use");
    f.expect_object({"type", "caster", "ability", "effects", "target", "destination"});
    ReplayAbility e;
    e.caster = f.at("caster").integer();
    e.ability = f.at("ability").string();
    e.effects = effects_from(f.at("effects"), action_schema);
    e.target = target_from(f.at("target"));
    e.destination = target_from(f.at("destination"));
    return e;
  }
  if (type == "blast") {
    f.expect_object({"type", "id", "cells"});
    return ReplayBlast{f.at("id").integer(), cells_from(f.at("cells"))};
  }
  if (type == "fire_size") {
    f.expect_object({"type", "id", "size"});
    return ReplayFireSize{f.at("id").integer(), f.at("size").number()};
  }
  if (type == "spawn") {
    f.expect_object({"type", "thing"});
    return ReplaySpawn{thing_from(f.at("thing"), ce)};
  }
  if (type == "despawn") {
    f.expect_object({"type", "id"});
    return ReplayDespawn{f.at("id").integer()};
  }
  if (type == "shot") {
    f.expect_object({"type", "id", "def", "launcher", "origin_x", "origin_z", "destination_x", "destination_z",
                     "target", "ticks_to_impact", "kind"});
    ReplayShot e;
    e.id = f.at("id").integer();
    e.def = f.at("def").string();
    e.launcher = f.at("launcher").integer();
    e.origin_x = f.at("origin_x").number();
    e.origin_z = f.at("origin_z").number();
    e.destination_x = f.at("destination_x").number();
    e.destination_z = f.at("destination_z").number();
    e.target = f.at("target").integer();
    e.ticks_to_impact = f.at("ticks_to_impact").integer();
    if (f.has("kind")) {
      require_ce(f.at("kind"), ce);
      e.kind = name_from(f.at("kind"), kShotKinds, false);
    }
    return e;
  }
  if (type == "impact") {
    f.expect_object({"type", "id", "x", "z"});
    return ReplayImpact{f.at("id").integer(), {f.at("x").integer(), f.at("z").integer()}};
  }
  if (type == "explosion") {
    f.expect_object({"type", "id", "x", "z", "radius", "damage", "instigator"});
    ReplayExplosion e;
    e.id = f.at("id").integer();
    e.cell = {f.at("x").integer(), f.at("z").integer()};
    e.radius = f.at("radius").number();
    e.damage = f.at("damage").string();
    e.instigator = f.at("instigator").integer();
    return e;
  }
  if (type == "fire") {
    f.expect_object({"type", "id", "x", "z", "size", "attached", "instigator"});
    ReplayFire e;
    e.id = f.at("id").integer();
    e.cell = {f.at("x").integer(), f.at("z").integer()};
    e.size = f.at("size").number();
    e.attached = f.at("attached").integer();
    e.instigator = f.at("instigator").integer();
    return e;
  }
  if (type == "damage") {
    f.expect_object({"type", "victim", "damage", "amount", "instigator", "hit_points", "wearer"});
    ReplayDamage e;
    e.victim = f.at("victim").integer();
    e.damage = f.at("damage").string();
    e.amount = f.at("amount").number();
    e.instigator = f.at("instigator").integer();
    e.hit_points = f.at("hit_points").integer();
    e.wearer = f.at("wearer").integer();
    return e;
  }
  if (type == "door") {
    f.expect_object({"type", "id", "open"});
    return ReplayDoor{f.at("id").integer(), f.at("open").boolean()};
  }
  if (type == "lord") {
    f.expect_object({"type", "lord", "toil", "trigger"});
    return ReplayLord{f.at("lord").integer(), f.at("toil").string(), f.at("trigger").string()};
  }
  if (type == "command_error") {
    require_v4(f, version, "command error");
    f.expect_object({"type", "pawn", "command", "exception"});
    ReplayCommandError e;
    e.pawn = f.at("pawn").integer();
    e.command = f.at("command").string();
    bool known = false;
    for (const IntentKind kind : {IntentKind::Idle, IntentKind::Move, IntentKind::Attack}) {
      known = known || e.command == intent_kind_name(kind);
    }
    for (const UsableKind kind : {UsableKind::Ability, UsableKind::Pack, UsableKind::Drug, UsableKind::Reload,
                                  UsableKind::SwitchAmmo}) {
      known = known || e.command == usable_kind_name(kind);
    }
    for (const UsableKind kind : {UsableKind::FieldTend, UsableKind::BeatFire, UsableKind::Carry,
                                  UsableKind::SwitchWeapon, UsableKind::Pickup, UsableKind::PickupToInventory}) {
      known = known || (action_schema >= 4 && e.command == usable_kind_name(kind));
    }
    if (action_schema >= 10 && (e.command == "man_turret" || e.command == "target_turret")) known = true;
    if (action_schema >= 12 && (e.command == "wear_apparel" || e.command == "use_outfit_stand")) known = true;
    if (!known) {
      f.at("command").fail("expected idle, move, attack or a usable's kind a decision's use names");
    }
    e.exception = f.at("exception").string();
    return e;
  }
  if (type == "decision") {
    f.expect_object({"type", "pawn", "policy", "action", "candidate", "use", "intent"});
    ReplayDecision e;
    e.pawn = f.at("pawn").integer();
    e.policy = f.at("policy").boolean();
    if (!f.at("action").json().is_null()) e.action = action_from(f.at("action"), version);
    if (f.has("candidate")) {
      e.candidate = candidate_from(f.at("candidate"));
      if (!e.action || e.action->kind != ActionKind::Move) f.at("candidate").fail("only a Move picks a candidate row");
    }
    if (f.has("use")) {
      const Field use = f.at("use");
      // A policy's use is its Use ability; a bot's decision gives no action.
      if (e.policy ? !e.action || e.action->kind != ActionKind::UseAbility : e.action.has_value()) {
        use.fail("only a Use ability orders a use");
      }
      use.expect_object({"usable", "def", "effects", "target", "destination"});
      ReplayUse u;
      u.usable = use.at("usable").string();
      bool known = false;
      for (const UsableKind kind : {UsableKind::Ability, UsableKind::Pack, UsableKind::Drug, UsableKind::Reload,
                                    UsableKind::SwitchAmmo}) {
        known = known || u.usable == usable_kind_name(kind);
      }
      // The drafted and weapon orders of schemas v4 and v4_ce (action schema
      // 4 or 5).
      for (const UsableKind kind : {UsableKind::FieldTend, UsableKind::BeatFire, UsableKind::Carry,
                                    UsableKind::SwitchWeapon, UsableKind::Pickup, UsableKind::PickupToInventory}) {
        known = known || (action_schema >= 4 && u.usable == usable_kind_name(kind));
      }
      if (action_schema >= 10 && (u.usable == "man_turret" || u.usable == "target_turret")) known = true;
      if (action_schema >= 12 && (u.usable == "wear_apparel" || u.usable == "use_outfit_stand")) known = true;
      if (!known) {
        use.at("usable").fail(
            "expected ability, pack or drug (under Combat Extended also reload or switch_ammo; in a fight of action "
            "schema 4 or later also field_tend, beat_fire, carry, switch_weapon, pickup or pickup_inventory; from 10 "
            "man_turret or target_turret; from 12 wear_apparel or use_outfit_stand)");
      }
      u.def = use.at("def").string();
      u.effects = effects_from(use.at("effects"), action_schema);
      u.target = target_from(use.at("target"));
      u.destination = target_from(use.at("destination"));
      e.use = std::move(u);
    }
    if (!f.at("intent").json().is_null()) e.intent = intent_from(f.at("intent"));
    return e;
  }
  f.at("type").fail("unknown event type \"" + type + "\"");
}

// Combat Extended's state of a participant (ReplayPawn's CE members), read
// as the observation reads it (detail::ce_pawn_features: no cache refreshed,
// nothing drawn).
void ce_pawn_state(const World& world, const Pawn& pawn, ReplayPawn& state) {
  const detail::CePawnFeatures ce = detail::ce_pawn_features(world, pawn);
  const bool comp = combat::ce::suppressable(pawn);
  state.suppression = ce.suppression;
  state.suppressed = comp && combat::ce::suppressable_state(pawn).is_suppressed;
  state.hunkered = ce.hunkered;
  state.crouching = ce.crouching;
  state.crouch_walking = comp && combat::ce::is_crouch_walking(world, pawn);
  state.reloading = ce.reloading;
  state.reload = ReplayCountdown{ce.reload_ticks_left, false};
  const Thing* gun = primary(pawn);
  const bool magazine = gun != nullptr && combat::ce::has_ammo_user(*gun) && combat::ce::has_magazine(world, *gun);
  state.magazine = magazine ? combat::ce::cur_mag_count(*gun) : -1;
  state.magazine_size = magazine ? combat::ce::mag_size(world, *gun) : 0;
  const bool modes = gun != nullptr && gun->fire_modes.has_value();
  state.aim_mode = modes ? std::string(aim_mode_name(gun->fire_modes->current_aim_mode)) : std::string();
  state.fire_mode = modes ? std::string(fire_mode_name(gun->fire_modes->current_fire_mode)) : std::string();
}

// What a ProjectileCE's shot is: a fragment, CompFragments.FragRoutine's
// launch giving the fragment itself as its equipment; a pellet, its round's
// ProjectilePropertiesCE.pelletCount above 1; else a projectile.
std::string_view ce_shot_kind(const Thing& projectile) {
  if (projectile.projectile_ce->equipment == &projectile) return kShotKinds[2];
  const ProjectilePropertiesCE* ce = projectile.def->projectile ? projectile.def->projectile->ce.get() : nullptr;
  return ce != nullptr && ce->pellet_count > 1 ? kShotKinds[1] : kShotKinds[0];
}

// The fields of now that differ from last, which takes them; the counters
// are the caller's (observe).
ReplayPawn diff(ReplayPawn& last, const ReplayPawn& now) {
  ReplayPawn change;
  change.id = now.id;
  const auto take = [](auto& previous, const auto& current, auto& out) {
    if (previous != current) {
      out = current;
      previous = current;
    }
  };
  take(last.cell, now.cell, change.cell);
  take(last.rot, now.rot, change.rot);
  take(last.health, now.health, change.health);
  take(last.downed, now.downed, change.downed);
  take(last.dead, now.dead, change.dead);
  take(last.stance, now.stance, change.stance);
  take(last.burst, now.burst, change.burst);
  take(last.aim, now.aim, change.aim);
  take(last.stagger_factor, now.stagger_factor, change.stagger_factor);
  take(last.job, now.job, change.job);
  take(last.job_target, now.job_target, change.job_target);
  take(last.destination, now.destination, change.destination);
  take(last.mental, now.mental, change.mental);
  take(last.intent, now.intent, change.intent);
  take(last.lord, now.lord, change.lord);
  take(last.invisible, now.invisible, change.invisible);
  take(last.suppression, now.suppression, change.suppression);
  take(last.suppressed, now.suppressed, change.suppressed);
  take(last.hunkered, now.hunkered, change.hunkered);
  take(last.crouching, now.crouching, change.crouching);
  take(last.crouch_walking, now.crouch_walking, change.crouch_walking);
  take(last.reloading, now.reloading, change.reloading);
  take(last.magazine, now.magazine, change.magazine);
  take(last.magazine_size, now.magazine_size, change.magazine_size);
  take(last.aim_mode, now.aim_mode, change.aim_mode);
  take(last.fire_mode, now.fire_mode, change.fire_mode);
  return change;
}

bool changed(const ReplayPawn& c) {
  return c.cell || c.rot || c.health || c.downed || c.dead || c.stance || c.stance_ticks || c.burst || c.aim ||
         c.stun || c.stagger || c.stagger_factor || c.job || c.job_target || c.destination || c.mental || c.intent ||
         c.lord || c.invisible || c.suppression || c.suppressed || c.hunkered || c.crouching || c.crouch_walking ||
         c.reloading || c.reload || c.magazine || c.magazine_size || c.aim_mode || c.fire_mode;
}

ReplayTurret diff(ReplayTurret& last, const ReplayTurret& now) {
  ReplayTurret change;
  change.id = now.id;
  const auto take = [](auto& previous, const auto& current, auto& out) {
    if (previous != current) {
      out = current;
      previous = current;
    }
  };
  take(last.active, now.active, change.active);
  take(last.powered, now.powered, change.powered);
  take(last.stunned, now.stunned, change.stunned);
  take(last.target, now.target, change.target);
  return change;
}

bool changed(const ReplayTurret& c) {
  return c.active || c.powered || c.stunned || c.warmup || c.cooldown || c.target || c.battery;
}

ReplayShield diff(ReplayShield& last, const ReplayShield& now) {
  ReplayShield change;
  change.id = now.id;
  const auto take = [](auto& previous, const auto& current, auto& out) {
    if (previous != current) {
      out = current;
      previous = current;
    }
  };
  take(last.radius, now.radius, change.radius);
  take(last.hit_points, now.hit_points, change.hit_points);
  take(last.max_hit_points, now.max_hit_points, change.max_hit_points);
  take(last.active, now.active, change.active);
  return change;
}

bool changed(const ReplayShield& c) {
  return c.radius || c.hit_points || c.max_hit_points || c.active || c.charging || c.disarmed || c.expires;
}

ReplayShield shield_state(const World& world, const Thing& thing) {
  ReplayShield state;
  state.id = thing.id;
  state.radius = combat::interceptor_props(thing).radius;
  state.hit_points = thing.interceptor->current_hit_points;
  state.max_hit_points = combat::interceptor_hit_points_max(thing);
  state.active = combat::interceptor_active(world, thing);
  state.charging = ReplayCountdown{combat::interceptor_charging_ticks_left(world, thing), false};
  state.disarmed = ReplayCountdown{thing.interceptor->stunner.stun_ticks_left, false};
  // CompDestroyAfterDelay destroys its thing on the tick its ticks left reach
  // 0, so a standing thing never shows fewer.
  if (thing.destroy_after_delay_spawn_tick.has_value()) {
    state.expires = ReplayCountdown{std::max(0, destroy_after_delay_ticks_left(world, thing)), false};
  }
  return state;
}

ReplayFlight flight_record(const Thing& flyer) {
  const PawnFlyerState& state = *flyer.pawn_flyer;
  ReplayFlight record;
  record.id = flyer.id;
  record.pawn = id_of(state.flying_thing);
  record.origin_x = state.start_vec.x;
  record.origin_z = state.start_vec.z;
  record.cell = state.dest_cell;
  record.ticks = state.ticks_flight_time;
  record.flying = state.ticks_flying;
  return record;
}

// The effect family of a timed hediff, as usable.hpp names GiveHediff's.
std::string effect_family_of(const HediffRecord& hediff) {
  if (invisibility_props(hediff) != nullptr) return std::string(effect_family_name(EffectFamily::Invisibility));
  return std::string(effect_family_name(hediff.def->is_bad ? EffectFamily::Debuff : EffectFamily::Buff));
}

}  // namespace

std::string_view intent_kind_name(IntentKind kind) {
  switch (kind) {
    case IntentKind::Native: return "native";
    case IntentKind::Idle: return "idle";
    case IntentKind::Move: return "move";
    case IntentKind::Attack: return "attack";
    case IntentKind::ManTurret: return "man_turret";
  }
  return "unknown";
}

Json replay_to_json(const Replay& replay) {
  Json out = Json::object();
  out.set("format", kReplayFormat);
  Json pack = Json::object();
  pack.set("source_hash", replay.pack_source_hash);
  pack.set("game_version", replay.game_version);
  pack.set("assembly_version", replay.assembly_version);
  out.set("pack", std::move(pack));
  out.set("seed", replay.seed);
  out.set("scenario", replay.scenario);
  out.set("update_rate_ticks", replay.update_rate_ticks);
  out.set("start_tick", replay.start_tick);
  out.set("timeout_ticks", replay.timeout_ticks);
  out.set("action_schema", replay.action_schema);

  Json map = Json::object();
  map.set("width", replay.map.width);
  map.set("height", replay.map.height);
  map.set("terrain_defs", strings_json(replay.map.terrain_defs));
  map.set("terrain", runs_json(replay.map.terrain));
  map.set("roof_defs", strings_json(replay.map.roof_defs));
  map.set("roofs", runs_json(replay.map.roofs));
  out.set("map", std::move(map));

  Json teams = Json::array();
  for (const ReplayTeam& team : replay.teams) {
    Json entry = Json::object();
    entry.set("name", team.name);
    entry.set("faction", team.faction);
    entry.set("role", team.role);
    entry.set("seat", team.seat);
    Json participants = Json::array();
    for (const ReplayParticipant& p : team.participants) {
      Json participant = Json::object();
      participant.set("pawn", p.pawn);
      participant.set("controller", p.controller);
      participant.set("vip_value", p.vip_value);
      participants.push_back(std::move(participant));
    }
    entry.set("participants", std::move(participants));
    teams.push_back(std::move(entry));
  }
  out.set("teams", std::move(teams));

  Json things = Json::array();
  for (const ReplayThing& thing : replay.things) things.push_back(thing_json(thing));
  out.set("things", std::move(things));

  Json frames = Json::array();
  for (const ReplayFrame& frame : replay.frames) {
    Json entry = Json::object();
    entry.set("tick", frame.tick);
    Json events = Json::array();
    for (const ReplayEvent& event : frame.events) events.push_back(std::visit(EventWriter{}, event));
    entry.set("events", std::move(events));
    frames.push_back(std::move(entry));
  }
  out.set("frames", std::move(frames));

  Json rewards = Json::array();
  for (const RewardEvent& e : replay.rewards) rewards.push_back(format_fields::reward_event_to_json(e));
  out.set("rewards", std::move(rewards));
  out.set("outcome", format_fields::outcome_to_json(replay.outcome));
  return out;
}

Replay replay_from_json(const Json& json) {
  const Field root(kReplayFormat, "", json);
  if (!json.is_object()) root.fail("expected an object");
  // The format name first, so a replay of the earlier format says so.
  const std::string format = root.at("format").string();
  if (format == kReplayFormatV1) {
    root.at("format").fail("rwsim-replay-1 is the earlier format, which lacks the state rwsim-replay-2 records; "
                           "record the fight again");
  }
  if (format != kReplayFormat && format != kReplayFormatV3 && format != kReplayFormatV2) {
    root.at("format").fail("expected \"rwsim-replay-4\", \"rwsim-replay-3\" or \"rwsim-replay-2\"");
  }
  const Version version = format == kReplayFormatV2 ? Version::V2 : format == kReplayFormatV3 ? Version::V3 : Version::V4;
  root.expect_object({"format", "pack", "seed", "scenario", "update_rate_ticks", "start_tick", "timeout_ticks",
                      "action_schema", "map", "teams", "things", "frames", "rewards", "outcome"});
  Replay replay;
  const Field pack = root.at("pack");
  pack.expect_object({"source_hash", "game_version", "assembly_version"});
  replay.pack_source_hash = pack.at("source_hash").string();
  replay.game_version = pack.at("game_version").string();
  replay.assembly_version = pack.at("assembly_version").string();
  const std::int64_t seed = root.at("seed").int64();
  if (seed < 0) root.at("seed").fail("a seed is at least 0");
  replay.seed = static_cast<std::uint64_t>(seed);
  if (!root.at("scenario").json().is_object()) root.at("scenario").fail("expected an rwsim-scenario-1 object");
  replay.scenario = root.at("scenario").json();
  // The fight's ruleset (its scenario names one other than vanilla): only a
  // Combat Extended fight records Combat Extended's state.
  const Json* ruleset = replay.scenario.find("ruleset");
  const bool ce = ruleset != nullptr && ruleset->is_string() &&
                  ruleset->as_string() == ruleset_name(Ruleset::CombatExtended);
  replay.update_rate_ticks = root.at("update_rate_ticks").integer();
  replay.start_tick = root.at("start_tick").integer();
  replay.timeout_ticks = root.at("timeout_ticks").integer();
  replay.action_schema = root.at("action_schema").integer();
  if (replay.action_schema < 1) root.at("action_schema").fail("expected a schema version, 1 or more");

  const Field map = root.at("map");
  map.expect_object({"width", "height", "terrain_defs", "terrain", "roof_defs", "roofs"});
  replay.map.width = map.at("width").integer();
  replay.map.height = map.at("height").integer();
  if (replay.map.width <= 0 || replay.map.height <= 0) map.fail("expected a positive size");
  const std::size_t cells = static_cast<std::size_t>(replay.map.width) * static_cast<std::size_t>(replay.map.height);
  replay.map.terrain_defs = strings_from(map.at("terrain_defs"));
  replay.map.terrain = runs_from(map.at("terrain"), cells, static_cast<int>(replay.map.terrain_defs.size()));
  if (std::ranges::find(replay.map.terrain, -1) != replay.map.terrain.end()) map.at("terrain").fail("a cell has no terrain");
  replay.map.roof_defs = strings_from(map.at("roof_defs"));
  replay.map.roofs = runs_from(map.at("roofs"), cells, static_cast<int>(replay.map.roof_defs.size()));

  const Field teams = root.at("teams");
  for (std::size_t t = 0; t < teams.size(); ++t) {
    const Field f = teams[t];
    f.expect_object({"name", "faction", "role", "seat", "participants"});
    ReplayTeam team;
    team.name = f.at("name").string();
    team.faction = f.at("faction").integer();
    team.role = f.at("role").string();
    team.seat = f.at("seat").string();
    const Field participants = f.at("participants");
    for (std::size_t i = 0; i < participants.size(); ++i) {
      const Field p = participants[i];
      p.expect_object({"pawn", "controller", "vip_value"});
      team.participants.push_back({p.at("pawn").integer(), p.at("controller").string(), p.at("vip_value").number()});
    }
    replay.teams.push_back(std::move(team));
  }

  const Field things = root.at("things");
  for (std::size_t i = 0; i < things.size(); ++i) replay.things.push_back(thing_from(things[i], ce));

  const Field frames = root.at("frames");
  for (std::size_t i = 0; i < frames.size(); ++i) {
    const Field f = frames[i];
    f.expect_object({"tick", "events"});
    ReplayFrame frame;
    frame.tick = f.at("tick").integer();
    if (!replay.frames.empty() && frame.tick <= replay.frames.back().tick) f.at("tick").fail("ticks must ascend");
    const Field events = f.at("events");
    for (std::size_t j = 0; j < events.size(); ++j) {
      frame.events.push_back(event_from(events[j], version, ce, replay.action_schema));
    }
    replay.frames.push_back(std::move(frame));
  }

  const Field rewards = root.at("rewards");
  for (std::size_t i = 0; i < rewards.size(); ++i) {
    replay.rewards.push_back(format_fields::reward_event_from_json(rewards[i]));
  }
  replay.outcome = format_fields::outcome_from_json(root.at("outcome"));
  return replay;
}

int ReplayCountdown::at(int recorded, int tick) const {
  return held ? value : std::max(0, value - (tick - recorded));
}

// A counter that kept its value since the tick before (and is above 0) is
// held; any other is counting.
std::optional<ReplayCountdown> ReplayRecorder::observe(CountdownTrack& track, int live, int tick) {
  if (live == track.record.at(track.tick, tick)) return std::nullopt;
  const bool held = live > 0 && tick > track.tick && live == track.record.at(track.tick, tick - 1);
  track = {ReplayCountdown{live, held}, tick};
  return track.record;
}

ReplayFrame& ReplayRecorder::frame(int tick) {
  if (replay_.frames.empty() || replay_.frames.back().tick != tick) replay_.frames.push_back(ReplayFrame{tick, {}});
  return replay_.frames.back();
}

ReplayPawn ReplayRecorder::pawn_state(const World& world, const Pawn& pawn) const {
  ReplayPawn state;
  state.id = pawn.id;
  state.cell = pawn.position;
  state.rot = pawn.rotation.as_int();
  state.health = health::summary_health_percent(pawn);
  state.downed = pawn.downed();
  state.dead = pawn.dead();
  const Stance& stance = pawn.combat.stance;
  state.stance = std::string(stance_name(stance.kind));
  state.stance_ticks = ReplayCountdown{stance.busy() ? stance.ticks_left : 0, false};
  state.burst = detail::burst_shots_left(pawn);
  state.aim = stance.busy() ? target_record(stance.focus) : ReplayTarget{};
  state.stun = ReplayCountdown{pawn.combat.stunner.stun_ticks_left, false};
  state.stagger = ReplayCountdown{pawn.combat.stagger_ticks_left, false};
  state.stagger_factor = pawn.combat.stagger_move_speed_factor;
  const bool job = pawn.ai.cur_job.has_value() && pawn.ai.cur_job->def != nullptr;
  state.job = job ? pawn.ai.cur_job->def->def_name : std::string();
  state.job_target = job ? target_record(pawn.ai.cur_job->target_a) : ReplayTarget{};
  state.destination = pawn.pather.moving ? target_record(pawn.pather.destination) : ReplayTarget{};
  state.mental = pawn.ai.mind.mental_state.has_value() && pawn.ai.mind.mental_state->def != nullptr
                     ? pawn.ai.mind.mental_state->def->def_name
                     : std::string();
  state.intent = intent_record(pawn, pawn.ai.intent);
  state.lord = pawn.ai.lord;
  state.invisible = is_psychologically_invisible(world, pawn);
  if (world.ruleset() == Ruleset::CombatExtended) ce_pawn_state(world, pawn, state);
  return state;
}

ReplayTurret ReplayRecorder::turret_state(const World& world, const Building& turret) const {
  const TurretState& gun = *turret.turret;
  ReplayTurret state;
  state.id = turret.id;
  state.active = combat::turret_active(world, turret);
  state.powered = turret.power_on.value_or(true);
  state.stunned = combat::turret_stunned(turret);
  state.warmup = ReplayCountdown{gun.burst_warmup_ticks_left, false};
  state.cooldown = ReplayCountdown{gun.burst_cooldown_ticks_left, false};
  state.target = target_record(gun.target);
  if (turret.mech_power_cell.has_value()) state.battery = ReplayCountdown{turret.mech_power_cell->power_ticks_left, false};
  return state;
}

void ReplayRecorder::start_turret(const World& world, const Building& turret, ReplayFrame& into) {
  const ReplayTurret state = turret_state(world, turret);
  into.events.emplace_back(state);
  const int tick = world.tick();
  turrets_.push_back({state, {*state.warmup, tick}, {*state.cooldown, tick},
                      state.battery ? std::optional<CountdownTrack>(CountdownTrack{*state.battery, tick}) : std::nullopt});
}

void ReplayRecorder::start_shield(const World& world, const Thing& thing, ReplayFrame& into) {
  const ReplayShield state = shield_state(world, thing);
  into.events.emplace_back(state);
  const int tick = world.tick();
  shields_.push_back({state, {*state.charging, tick}, {*state.disarmed, tick},
                      state.expires ? std::optional<CountdownTrack>(CountdownTrack{*state.expires, tick}) : std::nullopt});
}

void ReplayRecorder::start_flight(const World& world, const Thing& flyer, ReplayFrame& into) {
  into.events.emplace_back(flight_record(flyer));
  flights_.emplace_back(flyer.id, flyer.pawn_flyer->dest_cell);
}

void ReplayRecorder::begin(const World& world, const AiContext& ai, const DataPack& pack,
                           const scenario::ScenarioSpec& spec, const scenario::ScenarioInstance& instance,
                           const EpisodeView& episode, int action_schema) {
  replay_ = Replay{};
  pending_.clear();
  pawns_.clear();
  turrets_.clear();
  shields_.clear();
  effects_.clear();
  flights_.clear();
  fires_.clear();
  doors_.clear();
  lords_.clear();
  replay_.pack_source_hash = pack.source_hash();
  replay_.game_version = pack.game_version();
  replay_.assembly_version = pack.assembly_version();
  replay_.seed = instance.seed;
  replay_.scenario = spec.to_json();
  replay_.update_rate_ticks = spec.options.update_rate_ticks;
  replay_.start_tick = episode.start_tick;
  replay_.timeout_ticks = episode.timeout_ticks;
  replay_.action_schema = action_schema;

  const Map& map = world.map();
  const IntVec2 size = map.size();
  replay_.map.width = size.x;
  replay_.map.height = size.z;
  const auto palette = [](std::vector<std::string>& defs, const std::string& name) {
    const auto found = std::ranges::find(defs, name);
    if (found != defs.end()) return static_cast<int>(found - defs.begin());
    defs.push_back(name);
    return static_cast<int>(defs.size() - 1);
  };
  const int cells = size.x * size.z;
  for (int index = 0; index < cells; ++index) {
    replay_.map.terrain.push_back(palette(replay_.map.terrain_defs, map.terrain_grid().terrain_at(index)->def_name));
    const RoofDef* roof = map.roof_grid().roof_at(index);
    replay_.map.roofs.push_back(roof != nullptr ? palette(replay_.map.roof_defs, roof->def_name) : -1);
  }

  for (std::size_t t = 0; t < episode.teams.size(); ++t) {
    const Team& team = episode.teams[t];
    ReplayTeam record;
    record.name = team.name;
    record.faction = instance.teams[t].faction;
    record.role = team_role_name(team.role);
    record.seat = seat_name(team.seat);
    for (const Participant& p : team.participants) {
      record.participants.push_back({p.pawn, controller_name(p), p.vip_value});
    }
    replay_.teams.push_back(std::move(record));
  }

  std::vector<const Building*> turrets;
  std::vector<const Thing*> shields;
  std::vector<const Thing*> flyers;
  for (const auto& owned : world.things()) {
    const Thing& thing = *owned;
    if (!thing.spawned || thing.destroyed) continue;
    if (thing.kind == ThingKind::Fire || thing.kind == ThingKind::Projectile || thing.kind == ThingKind::Explosion ||
        thing.projectile_ce.has_value()) {
      pending_.push_back(thing.id);
      continue;
    }
    replay_.things.push_back(thing_record(world, thing));
    if (const Building* building = as_building(thing); building != nullptr && building->door.has_value()) {
      doors_.emplace_back(thing.id, building->door->open);
    }
    if (const Building* building = as_building(thing); building != nullptr && building->turret.has_value()) {
      turrets.push_back(building);
    }
    if (thing.interceptor.has_value()) shields.push_back(&thing);
    if (thing.pawn_flyer.has_value()) flyers.push_back(&thing);
  }

  const int tick = world.tick();
  ReplayFrame& first = frame(tick);
  for (const Team& team : episode.teams) {
    for (const Participant& p : team.participants) {
      const ReplayPawn state = pawn_state(world, *as_pawn(*world.find(p.pawn)));
      first.events.emplace_back(state);
      pawns_.push_back({state, {*state.stance_ticks, tick}, {*state.stun, tick}, {*state.stagger, tick},
                        state.reload ? std::optional<CountdownTrack>(CountdownTrack{*state.reload, tick})
                                     : std::nullopt});
      poll_effects(world, *as_pawn(*world.find(p.pawn)));
    }
  }
  for (const auto& [id, open] : doors_) first.events.emplace_back(ReplayDoor{id, open});
  for (const auto& lord : ai.lords) {
    const std::string toil = lord->cur_lord_toil() != nullptr ? std::string(lord->cur_lord_toil()->class_name()) : "";
    first.events.emplace_back(ReplayLord{lord->load_id, toil, ""});
    lords_.emplace_back(lord->load_id, toil);
  }
  for (const Building* turret : turrets) start_turret(world, *turret, first);
  for (const Thing* shield : shields) start_shield(world, *shield, first);
  for (const Thing* flyer : flyers) start_flight(world, *flyer, first);
  gas_.assign(world.map().gas_grid().packed_densities().size(), 0u);
  poll_gas(world, true);
  flush(world);
}

void ReplayRecorder::flush(const World& world) {
  for (const ThingId id : pending_) {
    const Thing& thing = *world.find(id);
    ReplayFrame& f = frame(world.tick());
    if (const Projectile* projectile = as_projectile(thing)) {
      const ProjectileState& p = projectile->projectile;
      f.events.emplace_back(ReplayShot{id, thing.def->def_name, id_of(p.launcher), p.origin.x, p.origin.z,
                                       p.destination.x, p.destination.z, id_of(p.intended_target.thing),
                                       p.ticks_to_impact, std::nullopt});
    } else if (thing.projectile_ce.has_value()) {
      // ProjectileCE.Launch's origin and arc end (Vector2 x and z) and flight time.
      const ProjectileCeState& p = *thing.projectile_ce;
      f.events.emplace_back(ReplayShot{id, thing.def->def_name, id_of(p.launcher), p.origin.x, p.origin.y,
                                       p.destination.x, p.destination.y, id_of(p.intended_target.thing),
                                       p.ticks_to_impact, std::string(ce_shot_kind(thing))});
    } else if (const Explosion* explosion = as_explosion(thing)) {
      const ExplosionState& e = explosion->explosion;
      f.events.emplace_back(ReplayExplosion{id, thing.position, e.radius,
                                            e.dam_type != nullptr ? e.dam_type->def_name : std::string(),
                                            id_of(e.instigator)});
    } else if (const Fire* fire = as_fire(thing)) {
      f.events.emplace_back(
          ReplayFire{id, thing.position, fire->fire.fire_size, id_of(fire->fire.parent), id_of(fire->fire.instigator)});
      fires_.emplace_back(id, fire->fire.fire_size);
    } else {
      f.events.emplace_back(ReplaySpawn{thing_record(world, thing)});
      if (const Building* building = as_building(thing); building != nullptr && building->door.has_value()) {
        doors_.emplace_back(id, building->door->open);
      }
      if (const Building* building = as_building(thing); building != nullptr && building->turret.has_value()) {
        start_turret(world, *building, f);
      }
      if (thing.interceptor.has_value()) start_shield(world, thing, f);
      if (thing.pawn_flyer.has_value()) start_flight(world, thing, f);
    }
  }
  pending_.clear();
}

void ReplayRecorder::thing_spawned(const World& world, const Thing& thing) {
  flush(world);
  pending_.push_back(thing.id);
}

void ReplayRecorder::thing_despawned(const World& world, const Thing& thing) {
  flush(world);
  ReplayFrame& f = frame(world.tick());
  if (thing.kind == ThingKind::Projectile || thing.projectile_ce.has_value()) {
    f.events.emplace_back(ReplayImpact{thing.id, thing.position});
  } else if (thing.kind != ThingKind::Explosion) {
    f.events.emplace_back(ReplayDespawn{thing.id});
  }
  std::erase_if(doors_, [&](const auto& door) { return door.first == thing.id; });
  std::erase_if(turrets_, [&](const TurretTrack& turret) { return turret.last.id == thing.id; });
  std::erase_if(shields_, [&](const ShieldTrack& shield) { return shield.last.id == thing.id; });
  std::erase_if(flights_, [&](const auto& flight) { return flight.first == thing.id; });
  std::erase_if(fires_, [&](const auto& fire) { return fire.first == thing.id; });
}

void ReplayRecorder::damage_applied(const World& world, const Thing& victim, const DamageInfo& dinfo,
                                    float total_damage_dealt) {
  flush(world);
  frame(world.tick())
      .events.emplace_back(ReplayDamage{victim.id, dinfo.def != nullptr ? dinfo.def->def_name : std::string(),
                                        total_damage_dealt, id_of(dinfo.instigator),
                                        victim.kind == ThingKind::Pawn ? -1 : victim.hit_points, wearer_of(victim)});
}

void ReplayRecorder::pawn_died(const World& world, const Pawn& pawn, const DamageInfo* dinfo, bool was_spawned) {
  flush(world);
  frame(world.tick())
      .events.emplace_back(ReplayDeath{pawn.id, pawn.position, pawn.rotation.as_int(), was_spawned,
                                       dinfo != nullptr ? id_of(dinfo->instigator) : kNoThing});
}

void ReplayRecorder::melee_blow(const World& world, const Pawn& attacker, const Thing& target,
                                MeleeBlowResult result) {
  flush(world);
  frame(world.tick()).events.emplace_back(ReplayMelee{attacker.id, target.id, std::string(melee_result_name(result))});
}

void ReplayRecorder::beam_shot(const World& world, const Thing& caster, const LocalTarget& target, Cell source,
                               Cell hit) {
  flush(world);
  frame(world.tick())
      .events.emplace_back(
          ReplayBeam{caster.id, target_record(target), source, hit.is_valid() ? ReplayTarget{kNoThing, hit} : ReplayTarget{}});
}

void ReplayRecorder::ability_activated(const World& world, const Pawn& caster, const AbilityDef& def,
                                       const LocalTarget& target, const LocalTarget& destination) {
  flush(world);
  ReplayAbility e;
  e.caster = caster.id;
  e.ability = def.def_name;
  // A fight of schema v4 or v4_ce (action schema 4 or 5) names v4's families
  // too (Coagulate's heal_or_tend); every other replay keeps its bytes.
  const std::uint16_t effects = ability_effects(def, replay_.action_schema >= 4 ? UsableSet::V4 : UsableSet::Base);
  for (int k = 0; k < kEffectFamilies; ++k) {
    if ((effects & effect_bit(static_cast<EffectFamily>(k))) != 0) {
      e.effects.emplace_back(effect_family_name(static_cast<EffectFamily>(k)));
    }
  }
  e.target = target_record(target);
  e.destination = target_record(destination);
  frame(world.tick()).events.emplace_back(std::move(e));
}

void ReplayRecorder::explosion_cell(const World& world, const Explosion& explosion, Cell cell) {
  flush(world);
  // One event per explosion and tick: later cells of the tick join it.
  std::vector<ReplayEvent>& events = frame(world.tick()).events;
  for (auto it = events.rbegin(); it != events.rend(); ++it) {
    if (auto* blast = std::get_if<ReplayBlast>(&*it); blast != nullptr && blast->id == explosion.id) {
      blast->cells.push_back(cell);
      return;
    }
  }
  events.emplace_back(ReplayBlast{explosion.id, {cell}});
}

void ReplayRecorder::poll_lords(const World& world, const AiContext& ai) {
  for (const auto& lord : ai.lords) {
    const std::string toil = lord->cur_lord_toil() != nullptr ? std::string(lord->cur_lord_toil()->class_name()) : "";
    auto known = std::ranges::find_if(lords_, [&](const auto& l) { return l.first == lord->load_id; });
    if (known == lords_.end()) {
      lords_.emplace_back(lord->load_id, toil);
    } else if (known->second == toil) {
      continue;
    } else {
      known->second = toil;
    }
    const std::string trigger = lord->last_transition.tick == world.tick() ? lord->last_transition.trigger : "";
    frame(world.tick()).events.emplace_back(ReplayLord{lord->load_id, toil, trigger});
  }
}

void ReplayRecorder::poll_pawns(const World& world) {
  const int tick = world.tick();
  for (PawnTrack& track : pawns_) {
    const Pawn& pawn = *as_pawn(*world.find(track.last.id));
    const ReplayPawn now = pawn_state(world, pawn);
    ReplayPawn change = diff(track.last, now);
    change.stance_ticks = observe(track.stance_ticks, now.stance_ticks->value, tick);
    change.stun = observe(track.stun, now.stun->value, tick);
    change.stagger = observe(track.stagger, now.stagger->value, tick);
    if (track.reload) change.reload = observe(*track.reload, now.reload->value, tick);
    if (changed(change)) frame(tick).events.emplace_back(change);
    poll_effects(world, pawn);
  }
}

void ReplayRecorder::poll_effects(const World& world, const Pawn& pawn) {
  const int tick = world.tick();
  const auto timed = [&](int load_id) {
    return std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& h) {
      return h.load_id == load_id && health::has_disappears_comp(h);
    });
  };
  for (auto track = effects_.begin(); track != effects_.end();) {
    if (track->pawn == pawn.id && !timed(track->hediff)) {
      frame(tick).events.emplace_back(ReplayEffectEnd{pawn.id, track->hediff});
      track = effects_.erase(track);
    } else {
      ++track;
    }
  }
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (!health::has_disappears_comp(hediff)) continue;
    // HediffComp_Disappears removes its hediff once the count reaches 0.
    const int ticks = std::max(0, hediff.ticks_to_disappear);
    const auto track = std::ranges::find_if(
        effects_, [&](const EffectTrack& t) { return t.pawn == pawn.id && t.hediff == hediff.load_id; });
    if (track == effects_.end()) {
      const ReplayCountdown record{ticks, false};
      frame(tick).events.emplace_back(
          ReplayEffect{pawn.id, hediff.load_id, hediff.def->def_name, effect_family_of(hediff), record});
      effects_.push_back({pawn.id, hediff.load_id, {record, tick}});
    } else if (const std::optional<ReplayCountdown> record = observe(track->ticks, ticks, tick)) {
      frame(tick).events.emplace_back(ReplayEffect{pawn.id, hediff.load_id, std::nullopt, std::nullopt, *record});
    }
  }
}

void ReplayRecorder::poll_shields(const World& world) {
  const int tick = world.tick();
  for (ShieldTrack& track : shields_) {
    const ReplayShield now = shield_state(world, *world.find(track.last.id));
    ReplayShield change = diff(track.last, now);
    change.charging = observe(track.charging, now.charging->value, tick);
    change.disarmed = observe(track.disarmed, now.disarmed->value, tick);
    if (track.expires) change.expires = observe(*track.expires, now.expires->value, tick);
    if (changed(change)) frame(tick).events.emplace_back(change);
  }
}

void ReplayRecorder::poll_flights(const World& world) {
  for (auto& [id, cell] : flights_) {
    const Thing& flyer = *world.find(id);
    if (flyer.pawn_flyer->dest_cell == cell) continue;
    cell = flyer.pawn_flyer->dest_cell;
    frame(world.tick()).events.emplace_back(flight_record(flyer));
  }
}

void ReplayRecorder::poll_gas(const World& world, bool all) {
  const GasGrid& grid = world.map().gas_grid();
  // Without gas ever added, every cell holds what the first frame wrote.
  if (!grid.gas_added_this_fight()) return;
  const std::vector<std::uint32_t>& live = grid.packed_densities();
  std::array<ReplayGas, kGases.size()> records;
  for (std::size_t g = 0; g < kGases.size(); ++g) records[g].gas = std::string(gas_name(kGases[g]));
  for (std::size_t i = 0; i < live.size(); ++i) {
    if (live[i] == gas_[i]) continue;
    std::uint32_t written = gas_[i];
    for (std::size_t g = 0; g < kGases.size(); ++g) {
      const int now = gas_density(live[i], kGases[g]);
      const int before = gas_density(written, kGases[g]);
      if (now == before || !(all || now > before || now == 0)) continue;
      records[g].cells.emplace_back(static_cast<int>(i), now);
      const unsigned shift = static_cast<unsigned>(kGases[g]);
      written = (written & ~(0xFFu << shift)) | (static_cast<std::uint32_t>(now) << shift);
    }
    gas_[i] = written;
  }
  for (ReplayGas& record : records) {
    if (!record.cells.empty()) frame(world.tick()).events.emplace_back(std::move(record));
  }
}

void ReplayRecorder::after_decisions(const World& world) {
  flush(world);
  poll_pawns(world);
  poll_gas(world, false);
}

void ReplayRecorder::after_tick(const World& world, const AiContext& ai) {
  flush(world);
  const int tick = world.tick();
  poll_pawns(world);
  for (auto& [id, open] : doors_) {
    const Building& door = *as_building(*world.find(id));
    if (door.door->open != open) {
      open = door.door->open;
      frame(tick).events.emplace_back(ReplayDoor{id, open});
    }
  }
  for (TurretTrack& track : turrets_) {
    const ReplayTurret now = turret_state(world, *as_building(*world.find(track.last.id)));
    ReplayTurret change = diff(track.last, now);
    change.warmup = observe(track.warmup, now.warmup->value, tick);
    change.cooldown = observe(track.cooldown, now.cooldown->value, tick);
    if (track.battery) change.battery = observe(*track.battery, now.battery->value, tick);
    if (changed(change)) frame(tick).events.emplace_back(change);
  }
  poll_shields(world);
  poll_flights(world);
  for (auto& [id, size] : fires_) {
    const float now = as_fire(*world.find(id))->fire.fire_size;
    if (now != size) {
      size = now;
      frame(tick).events.emplace_back(ReplayFireSize{id, now});
    }
  }
  poll_gas(world, tick % kGasRecordIntervalTicks == 0);
  poll_lords(world, ai);
}

void ReplayRecorder::decision(const World& world, const Pawn& pawn, bool policy, const std::optional<Action>& action,
                              std::optional<ReplayCandidate> candidate, std::optional<ReplayUse> use,
                              const std::optional<PawnIntent>& intent) {
  flush(world);
  ReplayDecision record;
  record.pawn = pawn.id;
  record.policy = policy;
  record.action = action;
  record.candidate = std::move(candidate);
  record.use = std::move(use);
  if (intent) record.intent = intent_record(pawn, *intent);
  frame(world.tick()).events.emplace_back(std::move(record));
}

void ReplayRecorder::command_error(const World& world, ThingId pawn, std::string command, std::string exception) {
  flush(world);
  frame(world.tick()).events.emplace_back(ReplayCommandError{pawn, std::move(command), std::move(exception)});
}

void ReplayRecorder::rewards(std::span<const RewardEvent> events) {
  replay_.rewards.insert(replay_.rewards.end(), events.begin(), events.end());
}

void ReplayRecorder::finish(const Outcome& outcome) { replay_.outcome = outcome; }

}  // namespace rwsim::env
