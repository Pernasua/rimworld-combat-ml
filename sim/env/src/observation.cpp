#include "rwsim/env/observation.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

#include "ce_features.hpp"
#include "env_internal.hpp"
#include "native_attacks.hpp"
#include "rwsim/ai/attack_target_finder.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/explosive.hpp"
#include "rwsim/combat/fire.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/projectile_interceptor.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/drugs.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/sight/cover.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/destroy_after_delay.hpp"
#include "rwsim/world/door.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/lifespan.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/path_follower.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "shared_work.hpp"

namespace rwsim::env {

std::string_view transform_name(FieldTransform transform) {
  switch (transform) {
    case FieldTransform::Linear: return "linear";
    case FieldTransform::Log1p: return "log1p";
    case FieldTransform::Flag: return "flag";
    case FieldTransform::OneHot: return "one_hot";
    case FieldTransform::MultiHot: return "multi_hot";
    case FieldTransform::Ticks: return "ticks";
    case FieldTransform::RelPos: return "rel_pos";
  }
  throw std::logic_error("unknown field transform");
}

const FeatureField& TokenFamily::field(std::string_view field_name) const {
  for (const FeatureField& f : fields) {
    if (f.name == field_name) return f;
  }
  throw std::out_of_range("token family " + name + " has no field " + std::string(field_name));
}

const TokenFamily* ObservationSchema::find_family(std::string_view name) const {
  for (const TokenFamily& f : families) {
    if (f.name == name) return &f;
  }
  return nullptr;
}

const TokenFamily& ObservationSchema::family(std::string_view name) const {
  if (const TokenFamily* f = find_family(name)) return *f;
  throw std::out_of_range("observation schema has no token family " + std::string(name));
}

std::string_view schema_format(int version) {
  switch (version) {
    case 1: return kSchemaFormatV1;
    case 2: return kSchemaFormat;
    case 3: return kSchemaFormatV3;
    case 4: return kSchemaFormatV4;
    case 5: return kSchemaFormatV4Ce;
    case 6: return kSchemaFormatV4Power;
    case 7: return kSchemaFormatV4CePower;
    case 8: return "rwsim-obs-schema-8";
    case 9: return "rwsim-obs-schema-9";
    case 10: return "rwsim-obs-schema-10";
    case 11: return "rwsim-obs-schema-11";
    case 12: return "rwsim-obs-schema-12";
    case 13: return "rwsim-obs-schema-13";
    case 14: return "rwsim-obs-schema-14";
    case 15: return "rwsim-obs-schema-15";
  }
  throw std::invalid_argument("no observation schema of version " + std::to_string(version));
}

namespace {

using Labels = std::span<const char* const>;

constexpr const char* kStanceLabels[] = {"mobile", "warmup", "cooldown"};
constexpr const char* kIntentLabels[] = {"native", "idle", "move", "attack"};
constexpr const char* kControllerLabels[] = {"vanilla", "policy", "bot"};
constexpr const char* kRelationLabels[] = {"friendly", "hostile", "neutral"};
constexpr const char* kPowerRoleLabels[] = {"producer", "battery", "transmitter"};
constexpr const char* kRoleLabels[] = {"attacker", "defender", "skirmisher"};
constexpr const char* kSeatLabels[] = {"raider", "ally", "colonist"};
constexpr const char* kVerbSlotLabels[] = {"primary", "melee"};
// Schema v3_ce's verb slots, and the aim_mode column a v3_ce verb row sets.
constexpr const char* kCeVerbSlotLabels[] = {"aimed_shot", "snapshot", "suppress_fire", "melee"};
static_assert(std::size(kCeVerbSlotLabels) == kCeVerbSlots);
constexpr const char* kHazardKindLabels[] = {"explosive_projectile", "wick", "fire"};
constexpr const char* kDamageKindLabels[] = {"bomb", "flame", "emp", "other"};
constexpr const char* kGeneratorLabels[] = {"current", "cover",     "firing_line", "peek",  "kite",      "support",
                                            "crossfire", "breach", "retreat",    "guard", "objective", "random"};
constexpr const char* kActionKindLabels[] = {"continue", "idle", "move", "attack", "use_ability"};
constexpr const char* kAreaKindLabels[] = {"shield", "smoke", "wall"};
constexpr const char* kTargetModeLabels[] = {"self",     "pawn_enemy", "pawn_ally",
                                             "pawn_any", "cell",       "dual_pawn_to_cell"};
constexpr const char* kEffectFamilyLabels[] = {"damage",       "stun",  "debuff",        "buff",
                                               "teleport_or_jump", "wallraise", "smoke", "shield_bubble",
                                               "invisibility", "berserk", "spawn_turret", "firefoam"};
// Schema v4's effect families, its effects_v4 field after v2's effects.
constexpr const char* kV4EffectFamilyLabels[] = {"heal_or_tend", "extinguish_fire", "carry_downed"};
constexpr const char* kAbilityCellGeneratorLabels[] = {"self",        "enemy", "beside_enemy", "cluster",
                                                       "fire_line",   "beside_ally", "choke", "flank",
                                                       "beyond_wall", "candidate"};
// Schema v4's ability cell generators, its generators_v4 field after v2's
// generators.
constexpr const char* kV4AbilityCellGeneratorLabels[] = {"weapon"};
static_assert(std::size(kTargetModeLabels) == kTargetModes);
static_assert(std::size(kEffectFamilyLabels) == kV2EffectFamilies);
static_assert(std::size(kV4EffectFamilyLabels) == kEffectFamilies - kV2EffectFamilies);
static_assert(std::size(kAbilityCellGeneratorLabels) == kV2AbilityCellGenerators);
static_assert(std::size(kV4AbilityCellGeneratorLabels) + kV2AbilityCellGenerators ==
              static_cast<int>(AbilityCellGenerator::Mannable));

// Schema v2 shows a shot at the pawn as incoming fire for this long.
constexpr int kIncomingFireTicks = 300;

constexpr float kPositionScale = 1.0f / 40.0f;
constexpr float kTickScale = 1.0f / 60.0f;
// Schema v3_ce's scales: armor and penetration in mm RHA (20 mm a unit) and
// in MPa (100 MPa a unit), CollisionVertical heights (a wall 2 high a unit).
constexpr float kRhaScale = 0.05f;
constexpr float kMpaScale = 0.01f;
constexpr float kHeightScale = 0.5f;
// Schema v4's scales: five carried medicine a unit, the Medicine skill's 20
// levels a unit.
constexpr float kMedicineCountScale = 0.2f;
constexpr float kSkillScale = 1.0f / 20.0f;

// ---- Sinks: one template per family writes its fields in schema order -----

// A family's template names every field of every schema version; a sink of
// a schema takes the fields of the versions it holds (v2 skips v3_ce's and
// v4's, v4 v3_ce's).
bool holds_version(std::uint32_t field_versions, int version) { return ((field_versions >> version) & 1u) != 0; }

class SchemaSink {
 public:
  SchemaSink(TokenFamily& family, std::uint32_t field_versions) : family_(family), field_versions_(field_versions) {}

  // The fields after this call were added by the schema version.
  void since(int version) { version_ = version; }
  void linear(const char* name, float, float scale = 1.0f) { add(name, 1, FieldTransform::Linear, scale); }
  void log1p(const char* name, float, float scale = 1.0f) { add(name, 1, FieldTransform::Log1p, scale); }
  void flag(const char* name, bool) { add(name, 1, FieldTransform::Flag, 1.0f); }
  void one_hot(const char* name, int, Labels labels) { add(name, static_cast<int>(labels.size()), FieldTransform::OneHot, 1.0f, labels); }
  void multi_hot(const char* name, unsigned, Labels labels) {
    add(name, static_cast<int>(labels.size()), FieldTransform::MultiHot, 1.0f, labels);
  }
  void ticks(const char* name, int) { add(name, 2, FieldTransform::Ticks, kTickScale); }
  void rel_pos(const char* name, int, int) { add(name, 5, FieldTransform::RelPos, kPositionScale); }

 private:
  void add(const char* name, int width, FieldTransform transform, float scale, Labels labels = {}) {
    if (!holds_version(field_versions_, version_)) return;
    FeatureField field;
    field.name = name;
    field.offset = family_.width;
    field.width = width;
    field.transform = transform;
    field.scale = scale;
    field.since_version = version_;
    for (const char* label : labels) field.labels.emplace_back(label);
    if (std::ranges::any_of(family_.fields, [&](const FeatureField& f) { return f.name == field.name; })) {
      throw std::logic_error("token family " + family_.name + " repeats field " + field.name);
    }
    family_.fields.push_back(std::move(field));
    family_.width += width;
  }

  TokenFamily& family_;
  std::uint32_t field_versions_ = 0;
  int version_ = 1;
};

class RowSink {
 public:
  RowSink(std::span<float> row, const TokenFamily& family, std::uint32_t field_versions)
      : row_(row), family_(family), field_versions_(field_versions) {}

  void since(int version) { version_ = version; }
  void linear(const char* name, float v, float scale = 1.0f) { put(name, v * scale); }
  void log1p(const char* name, float v, float scale = 1.0f) {
    put(name, static_cast<float>(std::log1p(static_cast<double>(mathf::max(v, 0.0f) * scale))));
  }
  void flag(const char* name, bool v) { put(name, v ? 1.0f : 0.0f); }
  void one_hot(const char* name, int index, Labels labels) {
    for (int i = 0; i < static_cast<int>(labels.size()); ++i) put(name, i == index ? 1.0f : 0.0f);
  }
  void multi_hot(const char* name, unsigned bits, Labels labels) {
    for (std::size_t i = 0; i < labels.size(); ++i) put(name, (bits >> i) & 1u ? 1.0f : 0.0f);
  }
  void ticks(const char* name, int t) {
    log1p(name, static_cast<float>(t), kTickScale);
    put(name, t > 0 ? 1.0f : 0.0f);
  }
  void rel_pos(const char* name, int dx, int dz) {
    const float distance = mathf::sqrt(static_cast<float>(dx * dx + dz * dz));
    put(name, static_cast<float>(dx) * kPositionScale);
    put(name, static_cast<float>(dz) * kPositionScale);
    log1p(name, distance);
    put(name, distance > 0.0f ? static_cast<float>(dx) / distance : 0.0f);
    put(name, distance > 0.0f ? static_cast<float>(dz) / distance : 0.0f);
  }
  void finish() const {
    if (column_ != family_.width) throw std::logic_error("token family " + family_.name + " row width mismatch");
  }

 private:
  void put(const char* name, float v) {
    if (!holds_version(field_versions_, version_)) return;
    if (!std::isfinite(v)) throw std::logic_error(std::string("feature ") + family_.name + "." + name + " is not finite");
    row_[static_cast<std::size_t>(column_++)] = v;
  }

  std::span<float> row_;
  const TokenFamily& family_;
  std::uint32_t field_versions_ = 0;
  int version_ = 1;
  int column_ = 0;
};

// ---- Rows ------------------------------------------------------------------

template <class S>
void write_health(S& s, const detail::HealthSummary& h) {
  s.linear("summary_health", h.summary_health);
  s.linear("pain", h.pain);
  s.linear("consciousness", h.consciousness);
  s.linear("moving", h.moving);
  s.linear("manipulation", h.manipulation);
  s.linear("sight", h.sight);
  s.log1p("bleed_rate", h.bleed_rate);
  s.ticks("ticks_to_death_by_blood_loss", h.ticks_to_death_by_blood_loss);
}

template <class S>
void write_weapon(S& s, const detail::WeaponSummary& w) {
  s.flag("weapon_ranged", w.ranged);
  s.linear("weapon_range", w.range, kPositionScale);
  s.linear("weapon_min_range", w.min_range, kPositionScale);
  s.ticks("weapon_warmup", w.warmup_ticks);
  s.ticks("weapon_cooldown", w.cooldown_ticks);
  s.linear("weapon_burst_shots", static_cast<float>(w.burst_shots), 0.1f);
  s.ticks("weapon_burst_interval", w.burst_interval_ticks);
  s.log1p("weapon_damage", w.damage, 0.1f);
  s.linear("weapon_armor_penetration", w.armor_penetration);
  s.linear("weapon_stopping_power", w.stopping_power);
  s.log1p("weapon_ranged_dps", w.ranged_dps, 0.1f);
  s.log1p("melee_dps", w.melee_dps, 0.1f);
  s.linear("melee_armor_penetration", w.melee_armor_penetration);
  s.linear("weapon_explosion_radius", w.explosion_radius, 0.1f);
  s.flag("weapon_targets_cells", w.can_target_locations);
  s.linear("weapon_accuracy_touch", w.accuracy_touch);
  s.linear("weapon_accuracy_short", w.accuracy_short);
  s.linear("weapon_accuracy_medium", w.accuracy_medium);
  s.linear("weapon_accuracy_long", w.accuracy_long);
}

struct StanceRow {
  int kind = 0;
  int warmup = 0;
  int cooldown = 0;
  int burst_shots_left = 0;
  int stun = 0;
  int stagger = 0;
  float stagger_move_speed_factor = 0.0f;
};

StanceRow stance_row(const Pawn& pawn) {
  StanceRow row;
  row.kind = static_cast<int>(pawn.combat.stance.kind);
  row.warmup = detail::warmup_ticks_left(pawn);
  row.cooldown = detail::cooldown_ticks_left(pawn);
  row.burst_shots_left = detail::burst_shots_left(pawn);
  row.stun = pawn.combat.stunner.stun_ticks_left;
  row.stagger = pawn.combat.stagger_ticks_left;
  row.stagger_move_speed_factor = pawn.combat.stagger_ticks_left > 0 ? pawn.combat.stagger_move_speed_factor : 0.0f;
  return row;
}

template <class S>
void write_stance(S& s, const StanceRow& r) {
  s.one_hot("stance", r.kind, kStanceLabels);
  s.ticks("warmup_ticks_left", r.warmup);
  s.ticks("cooldown_ticks_left", r.cooldown);
  s.linear("burst_shots_left", static_cast<float>(r.burst_shots_left), 0.1f);
  s.ticks("stun_ticks_left", r.stun);
  s.ticks("stagger_ticks_left", r.stagger);
  s.linear("stagger_move_speed_factor", r.stagger_move_speed_factor);
}

struct SpacePawnRow {
  float vacuum = 0.0f;
  float resistance = 0.0f;
  float exposure = 0.0f;
};

SpacePawnRow space_pawn_row(const Pawn& pawn, const VacuumGrid& vacuum) {
  if (!pawn.spawned) return {};
  SpacePawnRow row{vacuum.at(pawn.position), vacuum_resistance(pawn), 0.0f};
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (hediff.def->def_name == "VacuumExposure") row.exposure = hediff.severity;
  }
  return row;
}

template <class S>
void write_space_pawn(S& s, const SpacePawnRow& row) {
  s.since(8);
  s.linear("vacuum", row.vacuum);
  s.linear("vacuum_resistance", row.resistance);
  s.linear("vacuum_exposure", row.exposure);
}

struct SelfRow {
  detail::HealthSummary health;
  float pain_shock_margin = 0.0f;
  StanceRow stance;
  float shield = 0.0f;
  bool has_shield = false;
  int shield_reset_ticks = 0;
  float armor_sharp = 0.0f;
  float armor_blunt = 0.0f;
  float armor_heat = 0.0f;
  int combat_drugs = 0;
  int intent = 0;
  bool intent_has_target = false;
  int intent_dx = 0;
  int intent_dz = 0;
  int intent_age = 0;
  bool job_matches_intent = false;
  int ticks_since_harm = 0;
  int ticks_since_ranged_harm = 0;
  bool melee_locked = false;
  bool drafted = false;
  bool downed = false;
  float ticks_per_move = 0.0f;
  float body_size = 0.0f;
  // v2.
  detail::Psychic psychic;
  bool invisible = false;
  int drug_buff_ticks = 0;
  detail::EffectTicks effects;
  bool in_smoke = false;
  bool inside_friendly_shield = false;
  bool inside_hostile_shield = false;
  float incoming_fire_dx = 0.0f;
  float incoming_fire_dz = 0.0f;
  // v3_ce (with armor_sharp and armor_blunt, CE's overall armor).
  detail::CePawnFeatures ce;
  float sway = 0.0f;
  // v4.
  int medicine_count = 0;
  float medicine_potency = 0.0f;
  int medical_skill = 0;
  bool on_fire = false;
  float hemogen = 0.0f;
  SpacePawnRow space;
  bool manning_turret = false;
  bool turret_is_mortar = false;
  bool turret_ready = false;
  bool turret_reloading = false;
  float turret_ammo = 0.0f;
  float turret_min_range = 0.0f;
  float turret_max_range = 0.0f;
  bool turret_forced_target = false;
  bool turret_supply = false;
  bool suiting_up = false;
  int suit_up_ticks_left = 0;
};

template <class S>
void write_self(S& s, const SelfRow& r) {
  write_health(s, r.health);
  s.linear("pain_shock_margin", r.pain_shock_margin);
  write_stance(s, r.stance);
  s.linear("shield_energy", r.shield);
  s.flag("has_shield", r.has_shield);
  s.ticks("shield_reset_ticks", r.shield_reset_ticks);
  s.linear("armor_sharp", r.armor_sharp, 0.5f);
  s.linear("armor_blunt", r.armor_blunt, 0.5f);
  s.linear("armor_heat", r.armor_heat, 0.5f);
  s.linear("combat_drugs", static_cast<float>(r.combat_drugs), 0.25f);
  s.one_hot("intent", r.intent, kIntentLabels);
  s.flag("intent_has_target", r.intent_has_target);
  s.rel_pos("intent_target", r.intent_dx, r.intent_dz);
  s.ticks("intent_age", r.intent_age);
  s.flag("job_matches_intent", r.job_matches_intent);
  s.ticks("ticks_since_harm", r.ticks_since_harm);
  s.ticks("ticks_since_ranged_harm", r.ticks_since_ranged_harm);
  s.flag("melee_locked", r.melee_locked);
  s.flag("drafted", r.drafted);
  s.flag("downed", r.downed);
  s.log1p("ticks_per_move", r.ticks_per_move, kTickScale);
  s.linear("body_size", r.body_size);
  s.since(2);
  s.linear("psylink_level", static_cast<float>(r.psychic.psylink_level), 1.0f / 6.0f);
  s.linear("psyfocus", r.psychic.psyfocus);
  s.linear("entropy_fraction", r.psychic.entropy_fraction);
  s.linear("max_entropy", r.psychic.max_entropy, 0.01f);
  s.linear("psychic_sensitivity", r.psychic.sensitivity);
  s.flag("is_invisible", r.invisible);
  s.ticks("drug_buff_ticks_left", r.drug_buff_ticks);
  s.ticks("buff_ticks_left", r.effects.buff);
  s.ticks("debuff_ticks_left", r.effects.debuff);
  s.flag("in_smoke", r.in_smoke);
  s.flag("inside_friendly_shield", r.inside_friendly_shield);
  s.flag("inside_hostile_shield", r.inside_hostile_shield);
  s.linear("incoming_fire_dx", r.incoming_fire_dx);
  s.linear("incoming_fire_dz", r.incoming_fire_dz);
  s.since(3);
  s.linear("suppression_frac", r.ce.suppression, 0.1f);
  s.flag("is_crouching", r.ce.crouching);
  s.flag("is_hunkered", r.ce.hunkered);
  s.linear("mag_frac", r.ce.magazine);
  s.log1p("reserve_ammo_frac", r.ce.reserve);
  s.flag("is_reloading", r.ce.reloading);
  s.log1p("reload_ticks_left", static_cast<float>(r.ce.reload_ticks_left), kTickScale);
  s.linear("carry_bulk_frac", r.ce.bulk);
  s.linear("aim_sway", r.sway, 0.1f);
  s.linear("armor_sharp_rha", r.armor_sharp, kRhaScale);
  s.linear("armor_blunt_mpa", r.armor_blunt, kMpaScale);
  s.since(4);
  s.linear("medicine_count", static_cast<float>(r.medicine_count), kMedicineCountScale);
  s.linear("medicine_potency", r.medicine_potency);
  s.linear("medical_tend_skill", static_cast<float>(r.medical_skill), kSkillScale);
  s.flag("is_on_fire", r.on_fire);
  s.linear("hemogen", r.hemogen);
  write_space_pawn(s, r.space);
  s.since(10);
  s.flag("is_manning_turret", r.manning_turret);
  s.flag("manning_turret_is_mortar", r.turret_is_mortar);
  s.flag("manning_turret_ready", r.turret_ready);
  s.flag("manning_turret_reloading", r.turret_reloading);
  s.linear("manning_turret_ammo_frac", r.turret_ammo);
  s.linear("manning_turret_min_range_norm", r.turret_min_range, kPositionScale);
  s.linear("manning_turret_max_range_norm", r.turret_max_range, kPositionScale);
  s.flag("manning_turret_has_forced_target", r.turret_forced_target);
  s.flag("manning_turret_supply_available", r.turret_supply);
  s.since(12);
  s.flag("is_suiting_up", r.suiting_up);
  s.ticks("suit_up_ticks_left", r.suit_up_ticks_left);
}

// The v3_ce fields teammate and enemy rows share: the row's pawn's
// suppression, crouch, magazine, reload and Combat Extended armor.
template <class S>
void write_ce_pawn(S& s, const detail::CePawnFeatures& ce, float armor_sharp, float armor_blunt) {
  s.since(3);
  s.linear("suppression_frac", ce.suppression, 0.1f);
  s.flag("is_crouching", ce.crouching);
  s.flag("is_hunkered", ce.hunkered);
  s.linear("mag_frac", ce.magazine);
  s.flag("is_reloading", ce.reloading);
  s.linear("armor_sharp_rha", armor_sharp, kRhaScale);
  s.linear("armor_blunt_mpa", armor_blunt, kMpaScale);
}

// The v2 fields teammate and enemy rows share: what the row's pawn shows of
// the full suite's mechanics, and the down model both ways between it
// ("them") and the deciding pawn ("me").
struct PawnSuiteRow {
  bool invisible = false;
  int drug_buff_ticks = 0;
  detail::EffectTicks effects;
  bool berserk = false;
  bool in_smoke = false;
  bool inside_shield = false;
  float psyfocus = 0.0f;
  float entropy_fraction = 0.0f;
  int ready_abilities = 0;
  int shots_to_down_them = 0;
  int shots_to_down_me = 0;
};

template <class S>
void write_pawn_suite(S& s, const PawnSuiteRow& r) {
  s.since(2);
  s.flag("is_invisible", r.invisible);
  s.ticks("drug_buff_ticks_left", r.drug_buff_ticks);
  s.ticks("buff_ticks_left", r.effects.buff);
  s.ticks("debuff_ticks_left", r.effects.debuff);
  s.flag("berserk", r.berserk);
  s.flag("in_smoke", r.in_smoke);
  s.flag("inside_shield", r.inside_shield);
  s.linear("psyfocus", r.psyfocus);
  s.linear("entropy_fraction", r.entropy_fraction);
  s.linear("ready_abilities_count", static_cast<float>(r.ready_abilities), 0.25f);
  s.log1p("shots_to_down_them", static_cast<float>(r.shots_to_down_them));
  s.log1p("shots_to_down_me", static_cast<float>(r.shots_to_down_me));
}

struct ContextRow {
  int role = 0;
  int seat = 0;
  float value_of_lives = 0.0f;
  float vip_value = 0.0f;
  bool carrying_objective = false;
  float base_protection_weight = 0.0f;
  float spite_weight = 0.0f;
  bool has_allowed_area = false;
  float allowed_radius = 0.0f;
  int area_dx = 0;
  int area_dz = 0;
  bool inside_allowed_area = false;
  int standing_teammates = 0;
  int standing_enemies = 0;
  float strength_share = 0.0f;
  float health_share = 0.0f;
  float give_up_progress = 0.0f;
  float colony_damage_progress = 0.0f;
  int elapsed_ticks = 0;
  bool has_timeout = false;
  int ticks_left = 0;
  bool has_objective = false;
  int objective_dx = 0;
  int objective_dz = 0;
  bool in_vacuum = false;
};

template <class S>
void write_context(S& s, const ContextRow& r) {
  s.one_hot("role", r.role, kRoleLabels);
  s.one_hot("seat", r.seat, kSeatLabels);
  s.linear("value_of_lives", r.value_of_lives);
  s.linear("vip_value", r.vip_value);
  s.flag("carrying_objective", r.carrying_objective);
  s.linear("base_protection_weight", r.base_protection_weight);
  s.linear("spite_weight", r.spite_weight);
  s.flag("has_allowed_area", r.has_allowed_area);
  s.linear("allowed_radius", r.allowed_radius, kPositionScale);
  s.rel_pos("allowed_center", r.area_dx, r.area_dz);
  s.flag("inside_allowed_area", r.inside_allowed_area);
  s.log1p("standing_teammates", static_cast<float>(r.standing_teammates));
  s.log1p("standing_enemies", static_cast<float>(r.standing_enemies));
  s.linear("strength_share", r.strength_share);
  s.linear("health_share", r.health_share);
  s.linear("give_up_progress", r.give_up_progress);
  s.linear("colony_damage_progress", r.colony_damage_progress);
  s.ticks("elapsed_ticks", r.elapsed_ticks);
  s.flag("has_timeout", r.has_timeout);
  s.ticks("ticks_left", r.ticks_left);
  s.flag("has_objective", r.has_objective);
  s.rel_pos("objective", r.objective_dx, r.objective_dz);
  s.since(8);
  s.flag("in_vacuum", r.in_vacuum);
}

struct VerbRow {
  // The row (the verb slot of the schema) and the verb it shows (slot's
  // one-hot: kVerbSlotPrimary or kVerbSlotMelee).
  int row = 0;
  int slot = 0;
  bool melee = false;
  bool available = false;
  float range = 0.0f;
  float min_range = 0.0f;
  int warmup = 0;
  int cooldown = 0;
  int burst_shots = 0;
  int burst_interval = 0;
  float damage = 0.0f;
  float armor_penetration = 0.0f;
  float dps = 0.0f;
  float stopping_power = 0.0f;
  float explosion_radius = 0.0f;
  bool targets_cells = false;
  float accuracy_touch = 0.0f;
  float accuracy_short = 0.0f;
  float accuracy_medium = 0.0f;
  float accuracy_long = 0.0f;
  // v3_ce.
  detail::CeVerbFeatures ce;
};

template <class S>
void write_verb(S& s, const VerbRow& r) {
  s.one_hot("slot", r.slot, kVerbSlotLabels);
  s.flag("melee", r.melee);
  s.flag("available", r.available);
  s.linear("range", r.range, kPositionScale);
  s.linear("min_range", r.min_range, kPositionScale);
  s.ticks("warmup", r.warmup);
  s.ticks("cooldown", r.cooldown);
  s.linear("burst_shots", static_cast<float>(r.burst_shots), 0.1f);
  s.ticks("burst_interval", r.burst_interval);
  s.log1p("damage", r.damage, 0.1f);
  s.linear("armor_penetration", r.armor_penetration);
  s.log1p("dps", r.dps, 0.1f);
  s.linear("stopping_power", r.stopping_power);
  s.linear("explosion_radius", r.explosion_radius, 0.1f);
  s.flag("targets_cells", r.targets_cells);
  s.linear("accuracy_touch", r.accuracy_touch);
  s.linear("accuracy_short", r.accuracy_short);
  s.linear("accuracy_medium", r.accuracy_medium);
  s.linear("accuracy_long", r.accuracy_long);
  s.since(3);
  s.one_hot("aim_mode", r.ce.aim_mode, kCeVerbSlotLabels);
  s.linear("penetration_rha", r.ce.penetration.sharp, kRhaScale);
  s.linear("penetration_mpa", r.ce.penetration.blunt, kMpaScale);
  s.log1p("suppression_power", r.ce.suppression_power, 0.01f);
  s.log1p("ammo_cost_per_burst", static_cast<float>(r.ce.ammo_cost));
  s.linear("recoil_per_shot", r.ce.recoil, 0.25f);
  s.log1p("pellet_count_log", static_cast<float>(r.ce.pellets - 1));
  s.flag("shrapnel_flag", r.ce.shrapnel);
  s.flag("emp_flag", r.ce.emp);
  s.flag("incendiary_flag", r.ce.incendiary);
  s.flag("has_ammo_for_burst", r.ce.has_ammo_for_burst);
}

struct TeammateRow {
  int dx = 0;
  int dz = 0;
  detail::HealthSummary health;
  bool downed = false;
  bool fleeing = false;
  detail::WeaponSummary weapon;
  float shield = 0.0f;
  bool has_shield = false;
  int combat_drugs = 0;
  float cover = 0.0f;
  float vip_value = 0.0f;
  bool carrying_objective = false;
  int controller = 0;
  bool intent_known = false;
  int intent = -1;
  bool intent_has_target = false;
  int intent_dx = 0;
  int intent_dz = 0;
  int intent_age = 0;
  StanceRow stance;
  PawnSuiteRow suite;
  // v3_ce.
  detail::CePawnFeatures ce;
  float armor_sharp = 0.0f;
  float armor_blunt = 0.0f;
  // v4.
  bool on_fire = false;
  SpacePawnRow space;
};

template <class S>
void write_teammate(S& s, const TeammateRow& r) {
  s.rel_pos("pos", r.dx, r.dz);
  write_health(s, r.health);
  s.flag("downed", r.downed);
  s.flag("fleeing", r.fleeing);
  write_weapon(s, r.weapon);
  s.linear("shield_energy", r.shield);
  s.flag("has_shield", r.has_shield);
  s.linear("combat_drugs", static_cast<float>(r.combat_drugs), 0.25f);
  s.linear("cover", r.cover);
  s.linear("vip_value", r.vip_value);
  s.flag("is_carrying_objective", r.carrying_objective);
  s.one_hot("controller", r.controller, kControllerLabels);
  s.flag("intent_known", r.intent_known);
  s.one_hot("intent", r.intent, kIntentLabels);
  s.flag("intent_has_target", r.intent_has_target);
  s.rel_pos("intent_target", r.intent_dx, r.intent_dz);
  s.ticks("intent_age", r.intent_age);
  write_stance(s, r.stance);
  write_pawn_suite(s, r.suite);
  write_ce_pawn(s, r.ce, r.armor_sharp, r.armor_blunt);
  s.since(4);
  s.flag("is_on_fire", r.on_fire);
  write_space_pawn(s, r.space);
}

struct EnemyRow {
  int dx = 0;
  int dz = 0;
  detail::HealthSummary health;
  bool downed = false;
  bool fleeing = false;
  detail::WeaponSummary weapon;
  float armor_sharp = 0.0f;
  float armor_blunt = 0.0f;
  float armor_heat = 0.0f;
  float shield = 0.0f;
  bool has_shield = false;
  StanceRow stance;
  float my_hit_chance = 0.0f;
  float their_hit_chance = 0.0f;
  float my_cover = 0.0f;
  float their_cover = 0.0f;
  float my_dps = 0.0f;
  float their_dps = 0.0f;
  bool melee_reachable = false;
  int melee_eta = 0;
  bool ally_in_line_of_fire = false;
  bool can_shoot_now = false;
  bool can_melee_now = false;
  bool sees_me = false;
  bool aiming_at_me = false;
  int teammates_targeting = 0;
  PawnSuiteRow suite;
  // v3_ce (with armor_sharp and armor_blunt, CE's overall armor): the shares
  // of a hit's damage each side's main attack gets through the other's armor
  // (detail::ce_damage_share).
  detail::CePawnFeatures ce;
  float penetrate_them_sharp = 0.0f;
  float penetrate_them_blunt = 0.0f;
  float penetrate_me_sharp = 0.0f;
  float penetrate_me_blunt = 0.0f;
  SpacePawnRow space;
  detail::NativeAttacks native;
  detail::WeaponSummary mounted;
  float mounted_hit = 0.0f;
};

template <class S>
void write_enemy(S& s, const EnemyRow& r) {
  s.rel_pos("pos", r.dx, r.dz);
  write_health(s, r.health);
  s.flag("downed", r.downed);
  s.flag("fleeing", r.fleeing);
  write_weapon(s, r.weapon);
  s.linear("armor_sharp", r.armor_sharp, 0.5f);
  s.linear("armor_blunt", r.armor_blunt, 0.5f);
  s.linear("armor_heat", r.armor_heat, 0.5f);
  s.linear("shield_energy", r.shield);
  s.flag("has_shield", r.has_shield);
  write_stance(s, r.stance);
  s.linear("my_hit_chance", r.my_hit_chance);
  s.linear("their_hit_chance", r.their_hit_chance);
  s.linear("my_cover", r.my_cover);
  s.linear("their_cover", r.their_cover);
  s.log1p("my_dps", r.my_dps, 0.1f);
  s.log1p("their_dps", r.their_dps, 0.1f);
  s.flag("melee_reachable", r.melee_reachable);
  s.ticks("melee_eta", r.melee_eta);
  s.flag("ally_in_line_of_fire", r.ally_in_line_of_fire);
  s.flag("can_shoot_now", r.can_shoot_now);
  s.flag("can_melee_now", r.can_melee_now);
  s.flag("sees_me", r.sees_me);
  s.flag("aiming_at_me", r.aiming_at_me);
  s.linear("teammates_targeting", static_cast<float>(r.teammates_targeting), 0.25f);
  write_pawn_suite(s, r.suite);
  write_ce_pawn(s, r.ce, r.armor_sharp, r.armor_blunt);
  s.linear("can_penetrate_them_sharp", r.penetrate_them_sharp);
  s.linear("can_penetrate_them_blunt", r.penetrate_them_blunt);
  s.linear("they_can_penetrate_me_sharp", r.penetrate_me_sharp);
  s.linear("they_can_penetrate_me_blunt", r.penetrate_me_blunt);
  write_space_pawn(s, r.space);
  s.since(14);
  s.flag("mounted_gun", r.mounted.ranged);
  s.linear("mounted_range", r.mounted.range, kPositionScale);
  s.log1p("mounted_damage", r.mounted.damage, 0.1f);
  s.linear("mounted_armor_penetration", r.mounted.armor_penetration);
  s.log1p("mounted_dps", r.mounted.ranged_dps, 0.1f);
  s.linear("mounted_hit_chance", r.mounted_hit);
  s.flag("innate_shot", r.native.innate_shot);
  s.ticks("innate_cooldown", r.native.innate_cooldown);
  s.linear("innate_range", r.native.innate_range, kPositionScale);
  s.log1p("innate_damage", r.native.innate_damage, 0.1f);
  s.linear("innate_armor_penetration", r.native.innate_armor_penetration);
  s.linear("innate_radius", r.native.innate_radius, 0.1f);
  s.flag("innate_overhead", r.native.innate_overhead);
  s.linear("consume_range", r.native.consume_range, kPositionScale);
  s.ticks("consume_cooldown", r.native.consume_cooldown);
  s.flag("consume_body_eligible", r.native.consume_body_eligible);
  s.flag("digesting", r.native.digesting);
  s.flag("digesting_ally", r.native.digesting_ally);
  s.flag("shambler", r.native.shambler);
  s.flag("ghoul", r.native.ghoul);
  s.flag("can_attack_crawling", r.native.can_attack_crawling);
  s.flag("crawling", r.native.crawling);
  s.flag("airborne", r.native.airborne);
  s.flag("hypnotizing", r.native.hypnotizing);
  s.flag("hypnotizing_ally", r.native.hypnotizing_ally);
  s.linear("spray_range", r.native.spray_range, kPositionScale);
  s.ticks("spray_cooldown", r.native.spray_cooldown);
  s.linear("entity_skip_range", r.native.entity_skip_range, kPositionScale);
  s.linear("roar_range", r.native.roar_range, kPositionScale);
  s.linear("pulse_range", r.native.pulse_range, kPositionScale);
  s.linear("carrier_reserve", static_cast<float>(r.native.carrier_reserve), 1.0f / 24.0f);
  s.linear("carrier_ready", static_cast<float>(r.native.carrier_ready), 1.0f / 3.0f);
  s.linear("resurrect_charges", static_cast<float>(r.native.resurrect_charges), 1.0f / 30.0f);
  s.ticks("resurrect_cooldown", r.native.resurrect_cooldown);
  s.linear("resurrect_range", r.native.resurrect_range, kPositionScale);
  s.linear("resurrect_radius", r.native.resurrect_radius, kPositionScale);
  s.flag("resurrecting", r.native.resurrecting);
  s.linear("death_refusal_uses", static_cast<float>(r.native.death_refusal_uses), 0.25f);
}

struct StructureRow {
  int dx = 0;
  int dz = 0;
  int relation = 0;
  float hp_fraction = 0.0f;
  float max_hp = 0.0f;
  bool turret = false;
  bool door = false;
  bool wall = false;
  bool cover = false;
  bool power_or_explosive = false;
  bool flammable = false;
  bool high_value = false;
  bool path_blocker = false;
  float fill_percent = 0.0f;
  bool impassable = false;
  bool door_open = false;
  int ticks_to_open = 0;
  bool can_open_door = false;
  bool free_passage = false;
  bool turret_active = false;
  float turret_range = 0.0f;
  int turret_warmup = 0;
  int turret_cooldown = 0;
  bool turret_can_hit_me = false;
  bool can_shoot_now = false;
  bool can_melee_now = false;
  // v3_ce.
  detail::CeStructureFeatures ce;
  int power_role = -1;
  int powered_defenses = 0;
  bool oxygen_pump = false;
  bool vacuum_barrier = false;
  bool life_support_powered = false;
};

template <class S>
void write_structure(S& s, const StructureRow& r) {
  s.rel_pos("pos", r.dx, r.dz);
  s.one_hot("relation", r.relation, kRelationLabels);
  s.linear("hp_fraction", r.hp_fraction);
  s.log1p("max_hp", r.max_hp, 0.01f);
  s.flag("turret", r.turret);
  s.flag("door", r.door);
  s.flag("wall", r.wall);
  s.flag("cover", r.cover);
  s.flag("power_or_explosive", r.power_or_explosive);
  s.flag("flammable", r.flammable);
  s.flag("high_value", r.high_value);
  s.flag("path_blocker", r.path_blocker);
  s.linear("fill_percent", r.fill_percent);
  s.flag("impassable", r.impassable);
  s.flag("door_open", r.door_open);
  s.ticks("ticks_to_open", r.ticks_to_open);
  s.flag("can_open_door", r.can_open_door);
  s.flag("free_passage", r.free_passage);
  s.flag("turret_active", r.turret_active);
  s.linear("turret_range", r.turret_range, kPositionScale);
  s.ticks("turret_warmup_ticks_left", r.turret_warmup);
  s.ticks("turret_cooldown_ticks_left", r.turret_cooldown);
  s.flag("turret_can_hit_me", r.turret_can_hit_me);
  s.flag("can_shoot_now", r.can_shoot_now);
  s.flag("can_melee_now", r.can_melee_now);
  s.since(3);
  s.linear("cover_height", r.ce.cover_height, kHeightScale);
  s.flag("is_embrasure", r.ce.embrasure);
  s.flag("blocks_standing_only", r.ce.blocks_standing_only);
  s.since(6);
  s.one_hot("power_role", r.power_role, kPowerRoleLabels);
  s.log1p("powered_defenses", static_cast<float>(r.powered_defenses));
  s.since(8);
  s.flag("oxygen_pump", r.oxygen_pump);
  s.flag("vacuum_barrier", r.vacuum_barrier);
  s.flag("life_support_powered", r.life_support_powered);
}

struct HazardRow {
  int dx = 0;
  int dz = 0;
  // v1's kind and damage, -1 (no column) for a v2 area.
  int kind = 0;
  float radius = 0.0f;
  int ticks_to_blast = 0;
  bool inside_blast = false;
  int damage = 0;
  float fire_size = 0.0f;
  // v2: an area that changes shots or ways (a shield bubble, a smoke cloud,
  // a raised wall), -1 for a v1 hazard.
  int area_kind = -1;
  float area_radius = 0.0f;
  int remaining_ticks = 0;
  bool inside_area = false;
  bool area_active = false;
  bool blocks_outgoing = false;
  float shield_hp_fraction = 0.0f;
};

template <class S>
void write_hazard(S& s, const HazardRow& r) {
  s.rel_pos("pos", r.dx, r.dz);
  s.one_hot("kind", r.kind, kHazardKindLabels);
  s.linear("blast_radius", r.radius, 0.1f);
  s.ticks("ticks_to_blast", r.ticks_to_blast);
  s.flag("inside_blast", r.inside_blast);
  s.one_hot("damage", r.damage, kDamageKindLabels);
  s.linear("fire_size", r.fire_size);
  s.since(2);
  s.one_hot("area_kind", r.area_kind, kAreaKindLabels);
  s.linear("area_radius", r.area_radius, 0.1f);
  s.ticks("remaining_ticks", r.remaining_ticks);
  s.flag("inside_area", r.inside_area);
  s.flag("area_active", r.area_active);
  s.flag("blocks_outgoing", r.blocks_outgoing);
  s.linear("shield_hp_fraction", r.shield_hp_fraction);
}

struct CellTargetRow {
  int dx = 0;
  int dz = 0;
  float radius = 0.0f;
  int enemies_in_blast = 0;
  int allies_in_blast = 0;
  bool can_hit_now = false;
};

template <class S>
void write_cell_target(S& s, const CellTargetRow& r) {
  s.rel_pos("pos", r.dx, r.dz);
  s.linear("blast_radius", r.radius, 0.1f);
  s.linear("enemies_in_blast", static_cast<float>(r.enemies_in_blast), 0.25f);
  s.linear("allies_in_blast", static_cast<float>(r.allies_in_blast), 0.25f);
  s.flag("can_hit_now", r.can_hit_now);
}

struct CandidateRow {
  int dx = 0;
  int dz = 0;
  const Candidate* candidate = nullptr;
  // v3_ce: the cover a crouch on the cell rises to
  // (combat::ce::highest_partial_cover_around), an embrasure beside it, the
  // DangerTracker's danger there (DangerAt) and whether no enemy row sees
  // the cell and no danger lies on it.
  float crouch_cover_height = 0.0f;
  bool embrasure_fire = false;
  float suppression_exposure = 0.0f;
  bool safe_reload = false;
  float vacuum = 0.0f;
};

template <class S>
void write_candidate(S& s, const CandidateRow& r) {
  const Candidate none{};
  const Candidate& c = r.candidate != nullptr ? *r.candidate : none;
  const auto distance = [&](const char* name, const char* has, float d) {
    s.flag(has, d >= 0.0f);
    s.log1p(name, d);
  };
  s.rel_pos("pos", r.dx, r.dz);
  s.ticks("travel_ticks", c.travel_ticks);
  s.multi_hot("generators", c.generators, kGeneratorLabels);
  s.linear("cover", c.cover);
  s.log1p("enemy_los", static_cast<float>(c.enemy_los));
  s.linear("my_hit_chance", c.my_hit_chance);
  s.linear("their_hit_chance", c.their_hit_chance);
  distance("nearest_enemy_distance", "has_enemy", c.nearest_enemy_distance);
  s.flag("range_advantage", c.range_advantage);
  s.linear("crossfire_angle", c.crossfire_angle, 1.0f / 180.0f);
  s.flag("friendly_fire_free", c.friendly_fire_free);
  s.flag("in_friendly_turret_arc", c.in_friendly_turret_arc);
  s.flag("in_hostile_turret_arc", c.in_hostile_turret_arc);
  s.flag("adjacent_to_friendly_door", c.adjacent_to_friendly_door);
  s.flag("adjacent_to_hostile_door", c.adjacent_to_hostile_door);
  s.flag("adjacent_to_breach", c.adjacent_to_breach);
  distance("nearest_teammate_distance", "has_teammate", c.nearest_teammate_distance);
  distance("nearest_vip_distance", "has_vip", c.nearest_vip_distance);
  distance("objective_distance", "has_objective", c.objective_distance);
  s.flag("reserved", c.reserved);
  s.linear("avoid_weight", static_cast<float>(c.avoid_weight), 1.0f / 255.0f);
  s.since(3);
  s.linear("crouch_cover_height", r.crouch_cover_height, kHeightScale);
  s.flag("embrasure_fire_flag", r.embrasure_fire);
  s.linear("suppression_exposure", r.suppression_exposure);
  s.flag("safe_reload_cell_flag", r.safe_reload);
  s.since(8);
  s.linear("vacuum", r.vacuum);
}

struct AbilityFeatureRow {
  UsableMechanics m;
  bool has_legal_use = false;
};

// Schema v4's weapon fields: a carried weapon a switch draws, or the weapon
// lying on an ability cell (usable.hpp's WeaponDescription).
template <class S>
void write_weapon(S& s, const WeaponDescription& w) {
  s.flag("weapon_ranged", w.ranged);
  s.linear("weapon_range", w.range, kPositionScale);
  s.log1p("weapon_dps", w.dps);
  s.log1p("weapon_armor_penetration", w.armor_penetration);
}

template <class S>
void write_ability(S& s, const AbilityFeatureRow& r) {
  s.since(2);
  const UsableMechanics& m = r.m;
  s.flag("available_now", m.ready);
  s.flag("has_legal_use", r.has_legal_use);
  s.ticks("cooldown_ticks_left", m.cooldown_ticks_left);
  s.flag("uses_charges", m.uses_charges);
  s.linear("charges_left",
           !m.uses_charges ? 1.0f
           : m.max_charges > 0 ? static_cast<float>(m.charges) / static_cast<float>(m.max_charges)
                               : 0.0f);
  s.ticks("warmup_ticks", m.warmup_ticks);
  s.linear("range", m.range, kPositionScale);
  s.linear("effect_radius", m.effect_radius, 0.1f);
  s.flag("needs_los", m.needs_los);
  s.linear("psyfocus_cost", m.psyfocus_cost);
  s.linear("entropy_gain", m.entropy_gain, 0.01f);
  s.ticks("effect_duration", m.effect_duration_ticks);
  s.flag("is_drug", m.is_drug);
  s.one_hot("target_mode", static_cast<int>(m.target_mode), kTargetModeLabels);
  s.multi_hot("effects", m.effects, kEffectFamilyLabels);
  s.since(3);
  s.flag("is_reload", m.is_reload);
  s.flag("is_ammo_switch", m.is_ammo_switch);
  s.linear("alt_penetration_rha", m.round_penetration.sharp, kRhaScale);
  s.linear("alt_penetration_mpa", m.round_penetration.blunt, kMpaScale);
  s.since(4);
  s.multi_hot("effects_v4", static_cast<unsigned>(m.effects) >> kV2EffectFamilies, kV4EffectFamilyLabels);
  s.linear("hemogen_cost", m.hemogen_cost);
  s.flag("is_weapon_switch", m.is_weapon_switch);
  s.flag("is_weapon_pickup", m.is_weapon_pickup);
  s.flag("is_pickup_to_inventory", m.is_pickup_to_inventory);
  write_weapon(s, m.weapon);
  s.since(10);
  s.flag("is_man_turret", m.is_man_turret);
  s.flag("is_target_turret", m.is_target_turret);
  s.since(12);
  s.flag("is_wear_apparel", m.is_wear_apparel);
  s.flag("is_use_outfit_stand", m.is_use_outfit_stand);
}

struct AbilityCellRow {
  int dx = 0;
  int dz = 0;
  const AbilityCell* cell = nullptr;
  // The cell's gear armor deltas on the self family's armor scales: the
  // overall rating's half, under Combat Extended sharp in kRhaScale and blunt
  // in kMpaScale units.
  float sharp_delta = 0.0f;
  float blunt_delta = 0.0f;
  float heat_delta = 0.0f;
};

template <class S>
void write_ability_cell(S& s, const AbilityCellRow& r) {
  s.since(2);
  const AbilityCell none{};
  const AbilityCell& c = r.cell != nullptr ? *r.cell : none;
  const auto distance = [&](const char* name, const char* has, float d) {
    s.flag(has, d >= 0.0f);
    s.log1p(name, d);
  };
  s.rel_pos("pos", r.dx, r.dz);
  s.multi_hot("generators", c.generators, kAbilityCellGeneratorLabels);
  s.flag("reachable", c.travel_ticks >= 0);
  s.ticks("travel_ticks", c.travel_ticks);
  s.flag("standable", c.standable);
  s.flag("occupied", c.occupied);
  s.linear("cover", c.cover);
  s.log1p("enemy_los", static_cast<float>(c.enemy_los));
  s.linear("enemies_near", static_cast<float>(c.enemies_near), 0.25f);
  s.linear("allies_near", static_cast<float>(c.allies_near), 0.25f);
  distance("nearest_enemy_distance", "has_enemy", c.nearest_enemy_distance);
  distance("nearest_teammate_distance", "has_teammate", c.nearest_teammate_distance);
  s.flag("in_smoke", c.in_smoke);
  s.flag("in_friendly_turret_arc", c.in_friendly_turret_arc);
  s.flag("in_hostile_turret_arc", c.in_hostile_turret_arc);
  s.since(4);
  s.multi_hot("generators_v4", static_cast<unsigned>(c.generators) >> kV2AbilityCellGenerators,
              kV4AbilityCellGeneratorLabels);
  s.flag("has_weapon", c.weapon.present);
  write_weapon(s, c.weapon);
  s.since(10);
  s.flag("generator_mannable", (c.generators & ability_cell_bit(AbilityCellGenerator::Mannable)) != 0);
  s.flag("cell_has_friendly_mannable", c.friendly_mannable);
  s.flag("cell_mannable_is_mortar", c.mannable_is_mortar);
  s.flag("cell_mannable_is_manned_by_other", c.mannable_is_manned_by_other);
  s.flag("cell_mannable_has_supply", c.mannable_has_supply);
  s.flag("cell_mannable_in_range_of_enemy", c.mannable_in_range_of_enemy);
  s.since(12);
  const GearDescription& g = c.gear;
  s.flag("generator_gear", (c.generators & ability_cell_bit(AbilityCellGenerator::Gear)) != 0);
  s.flag("cell_has_apparel", g.apparel);
  s.flag("cell_has_outfit_stand", g.outfit_stand);
  s.linear("gear_sharp_armor_delta", r.sharp_delta);
  s.linear("gear_blunt_armor_delta", r.blunt_delta);
  s.linear("gear_heat_armor_delta", r.heat_delta);
  s.flag("gear_gives_shield_belt", g.gives_shield_belt);
  s.flag("gear_gives_utility_pack", g.gives_utility_pack);
  s.flag("gear_gives_vacsuit", g.gives_vacsuit);
  s.log1p("gear_equip_delay_norm", static_cast<float>(g.equip_ticks), kTickScale);
  s.linear("gear_stand_weapon_dps_delta", g.stand_weapon_dps_delta, 0.1f);
  s.flag("gear_stand_weapon_emp", g.stand_weapon_emp);
}

// ---- The schema --------------------------------------------------------------

template <class Row, class Write>
TokenFamily make_family(const char* name, int max_rows, std::uint32_t field_versions, Write write,
                        int since_version = 1) {
  TokenFamily family;
  family.name = name;
  family.since_version = since_version;
  family.max_rows = max_rows;
  SchemaSink sink(family, field_versions);
  write(sink, Row{});
  return family;
}

void place_families(ObservationSchema& schema) {
  schema.feature_size = 0;
  schema.token_mask_size = 0;
  for (TokenFamily& family : schema.families) {
    family.feature_offset = schema.feature_size;
    family.mask_offset = schema.token_mask_size;
    schema.feature_size += family.max_rows * family.width;
    schema.token_mask_size += family.max_rows;
  }
  schema.kind_mask_offset = 0;
  schema.move_mask_offset = kActionKinds;
  schema.attack_mask_offset = kActionKinds + kMaxCandidates;
  schema.action_mask_size = kActionKinds + kMaxCandidates + schema.attack_options();
}

// The field version set of the versions listed.
constexpr std::uint32_t versions(std::initializer_list<int> list) {
  std::uint32_t out = 0;
  for (const int v : list) out |= 1u << static_cast<unsigned>(v);
  return out;
}

// A schema of the families' templates, each sink taking the fields of the
// versions the schema holds: v2 (1, 2), v3_ce (1 to 3, four verb rows and
// slots), v4 (1, 2, 4) and v4_ce (1 to 4).
ObservationSchema make_schema(std::string name, int version, std::uint32_t field_versions, Ruleset ruleset,
                              const ObservationSchema* base) {
  ObservationSchema schema;
  schema.name = std::move(name);
  schema.version = version;
  schema.field_versions = field_versions;
  schema.ruleset = ruleset;
  schema.base = base;
  schema.verb_slots = ruleset == Ruleset::CombatExtended ? kCeVerbSlots : kMaxVerbSlots;
  const std::uint32_t v = field_versions;
  schema.families.push_back(
      make_family<SelfRow>("self", 1, v, [](auto& s, const SelfRow& r) { write_self(s, r); }));
  schema.families.push_back(
      make_family<ContextRow>("context", 1, v, [](auto& s, const ContextRow& r) { write_context(s, r); }));
  schema.families.push_back(
      make_family<VerbRow>("verb", schema.verb_slots, v, [](auto& s, const VerbRow& r) { write_verb(s, r); }));
  schema.families.push_back(make_family<TeammateRow>("teammate", kMaxTeammates, v,
                                                     [](auto& s, const TeammateRow& r) { write_teammate(s, r); }));
  schema.families.push_back(
      make_family<EnemyRow>("enemy", kMaxEnemies, v, [](auto& s, const EnemyRow& r) { write_enemy(s, r); }));
  schema.families.push_back(make_family<StructureRow>("structure", kMaxStructureTargets, v,
                                                      [](auto& s, const StructureRow& r) { write_structure(s, r); }));
  schema.families.push_back(
      make_family<HazardRow>("hazard", kMaxHazards, v, [](auto& s, const HazardRow& r) { write_hazard(s, r); }));
  schema.families.push_back(make_family<CellTargetRow>(
      "cell_target", kMaxCellTargets, v, [](auto& s, const CellTargetRow& r) { write_cell_target(s, r); }));
  schema.families.push_back(make_family<CandidateRow>("candidate", kMaxCandidates, v,
                                                      [](auto& s, const CandidateRow& r) { write_candidate(s, r); }));
  schema.families.push_back(make_family<AbilityFeatureRow>(
      "ability", kMaxAbilities, v, [](auto& s, const AbilityFeatureRow& r) { write_ability(s, r); }, 2));
  schema.families.push_back(make_family<AbilityCellRow>(
      "ability_cell", kMaxAbilityCells, v, [](auto& s, const AbilityCellRow& r) { write_ability_cell(s, r); }, 2));
  place_families(schema);
  schema.ability_mask_offset = schema.action_mask_size;
  schema.ability_target1_mask_offset = schema.ability_mask_offset + kMaxAbilities;
  schema.ability_target2_mask_offset = schema.ability_target1_mask_offset + kMaxAbilities * kAbilityTargets;
  schema.action_mask_size = schema.ability_target2_mask_offset + kMaxAbilities * kMaxAbilityCells;
  return schema;
}

// v2 without what v2 added: each v1 family with its v1 fields (a prefix of
// its v2 fields), and the ability family reserved with no rows as v1 had it.
ObservationSchema make_v1(const ObservationSchema& v2) {
  ObservationSchema schema;
  schema.name = "v1";
  schema.version = 1;
  schema.field_versions = versions({1});
  for (const TokenFamily& source : v2.families) {
    TokenFamily family;
    family.name = source.name;
    family.since_version = 1;
    if (source.since_version == 1) {
      family.max_rows = source.max_rows;
      for (const FeatureField& field : source.fields) {
        if (field.since_version > 1) continue;
        family.fields.push_back(field);
        family.width += field.width;
      }
    } else if (source.name != "ability") {
      continue;
    }
    schema.families.push_back(std::move(family));
  }
  place_families(schema);
  return schema;
}

// ---- Row computation ---------------------------------------------------------

using detail::Armor;

bool job_matches_intent(const Pawn& pawn) {
  const PawnIntent& intent = pawn.ai.intent;
  const JobDef* job = cur_job_def(pawn);
  if (job == nullptr) return false;
  const std::string& name = job->def_name;
  switch (intent.kind) {
    case IntentKind::Native: return false;
    case IntentKind::ManTurret:
      return (name == "ManTurret" || name == "ReloadTurret") && pawn.ai.cur_job->target_a == intent.target;
    case IntentKind::Idle: return name == "Wait" || name == "Wait_Combat";
    case IntentKind::Move:
      return (name == "Goto" && pawn.ai.cur_job->target_a.cell_of() == intent.target.cell_of()) ||
             ((name == "Wait" || name == "Wait_Combat") && pawn.position == intent.target.cell_of());
    case IntentKind::Attack:
      return (name == "AttackStatic" || name == "AttackMelee" || name == "UseVerbOnThing") &&
             pawn.ai.cur_job->target_a == intent.target;
  }
  return false;
}

int intent_age(const World& world, const Participant* participant) {
  return participant != nullptr && participant->intent_tick >= 0 ? world.tick() - participant->intent_tick : 0;
}

// Schema v4's self fields: the medicine the pawn carries and the best of it
// (HealthAIUtility.FindBestMedicine's inventory search), its Medicine skill
// (SkillRecord.GetLevel, which MedicalTendQuality and MedicalTendSpeed
// read), whether a fire burns on it (the attached Fire) and its hemogen
// (Gene_Resource.Value, Coagulate's resource).
void fill_v4_self(const World& world, const Pawn& pawn, SelfRow& row) {
  row.medicine_count = detail::carried_medicine(pawn);
  row.medicine_potency = detail::best_carried_medicine_potency(world, pawn);
  row.medical_skill = stats::skill_level(world.pack(), pawn, world.pack().get<SkillDef>("Medicine"));
  row.on_fire = combat::attached_fire(pawn) != nullptr;
  row.hemogen = health::hemogen_value(pawn);
}

SelfRow self_row(const DecisionContext& ctx, const Armor& armor, bool v4) {
  const World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  SelfRow row;
  row.health = detail::health_summary(world, pawn);
  row.pain_shock_margin = detail::stat_value(world, pawn, stats::StatDefOf::of(world.pack()).pain_shock_threshold) - row.health.pain;
  row.stance = stance_row(pawn);
  const ShieldState* shield = detail::live_shield(pawn);
  row.shield = detail::shield_fraction(world, pawn);
  row.has_shield = shield != nullptr;
  row.shield_reset_ticks = shield != nullptr ? mathf::max(shield->ticks_to_reset, 0) : 0;
  row.armor_sharp = armor.sharp;
  row.armor_blunt = armor.blunt;
  row.armor_heat = armor.heat;
  row.combat_drugs = detail::carried_combat_drugs(pawn);
  row.intent = static_cast<int>(pawn.ai.intent.kind == IntentKind::ManTurret ? IntentKind::Idle : pawn.ai.intent.kind);
  const Cell intent_cell = detail::target_cell(pawn.ai.intent.target);
  row.intent_has_target = intent_cell.is_valid();
  if (row.intent_has_target) {
    row.intent_dx = intent_cell.x - pawn.position.x;
    row.intent_dz = intent_cell.z - pawn.position.z;
  }
  row.intent_age = intent_age(world, ctx.self);
  row.job_matches_intent = job_matches_intent(pawn);
  row.ticks_since_harm = world.tick() - pawn.ai.mind.last_harm_tick;
  row.ticks_since_ranged_harm = world.tick() - pawn.ai.mind.last_ranged_harm_tick;
  const Faction* player = world.player_faction();
  row.melee_locked = (player == nullptr || pawn.faction != player->id) && pawn.spawned &&
                     combat::melee_threat_still_threat(world, pawn) &&
                     pawn.ai.mind.melee_threat->position.adjacent_to_8way_or_inside(pawn.position);
  row.drafted = pawn.drafted;
  row.downed = pawn.downed();
  row.ticks_per_move = ticks_per_move(world, pawn, false);
  row.body_size = body_size(pawn);
  row.psychic = detail::psychic(world, pawn);
  row.invisible = is_psychologically_invisible(world, pawn);
  row.drug_buff_ticks = health::drug_buff_ticks_left(world, pawn);
  row.effects = detail::effect_ticks_left(pawn);
  row.in_smoke = pawn.spawned && ctx.map().gas_grid().any_gas(pawn.position, GasType::BlindSmoke);
  const detail::ShieldCover shields = detail::shield_cover(world, pawn);
  row.inside_friendly_shield = shields.friendly;
  row.inside_hostile_shield = shields.hostile;
  if (ctx.self != nullptr && ctx.self->incoming_fire_tick >= 0 &&
      world.tick() - ctx.self->incoming_fire_tick <= kIncomingFireTicks) {
    const Cell from = ctx.self->incoming_fire_from;
    const float dx = static_cast<float>(from.x - pawn.position.x);
    const float dz = static_cast<float>(from.z - pawn.position.z);
    const float distance = mathf::sqrt(dx * dx + dz * dz);
    if (distance > 0.0f) {
      row.incoming_fire_dx = dx / distance;
      row.incoming_fire_dz = dz / distance;
    }
  }
  if (ctx.combat_extended) {
    row.ce = detail::ce_pawn_features(world, pawn);
    const VerbSlot& primary = ctx.verbs[kVerbSlotPrimary];
    if (primary.present && primary.info.properties->is_ce_launch_verb()) {
      row.sway = combat::ce::sway_amplitude(world, pawn, primary.ref);
    }
  }
  if (v4) fill_v4_self(world, pawn, row);
  return row;
}

// The v2 fields of a teammate or enemy row: its pawn's state and the down
// model both ways with the deciding pawn.
PawnSuiteRow pawn_suite_row(const DecisionContext& ctx, Pawn& other, const detail::WeaponSummary& my_weapon,
                            const Armor& my_armor, const detail::WeaponSummary& their_weapon,
                            const Armor& their_armor) {
  World& world = *ctx.world;
  PawnSuiteRow row;
  row.invisible = is_psychologically_invisible(world, other);
  row.drug_buff_ticks = health::drug_buff_ticks_left(world, other);
  row.effects = detail::effect_ticks_left(other);
  row.berserk = detail::berserk(other);
  row.in_smoke = other.spawned && ctx.map().gas_grid().any_gas(other.position, GasType::BlindSmoke);
  row.inside_shield = detail::shield_cover(world, other).any;
  const detail::Psychic psychic = detail::psychic(world, other);
  row.psyfocus = psychic.psyfocus;
  row.entropy_fraction = psychic.entropy_fraction;
  row.ready_abilities = detail::ready_usables(ctx, other);
  row.shots_to_down_them = detail::shots_to_down(world, my_weapon, other, their_armor);
  row.shots_to_down_me = detail::shots_to_down(world, their_weapon, *ctx.pawn, my_armor);
  return row;
}

ContextRow context_row(const DecisionContext& ctx) {
  const World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  const Team& team = *ctx.team;
  ContextRow row;
  row.role = static_cast<int>(team.role);
  row.seat = static_cast<int>(team.seat);
  row.value_of_lives = team.value_of_lives;
  row.vip_value = ctx.self->vip_value;
  row.carrying_objective = ctx.self->is_carrying_objective;
  row.base_protection_weight = team.base_protection_weight;
  row.spite_weight = team.spite_weight;
  if (const std::optional<AllowedArea>& area = ctx.self->allowed_area) {
    row.has_allowed_area = true;
    row.allowed_radius = area->radius;
    row.area_dx = area->center.x - pawn.position.x;
    row.area_dz = area->center.z - pawn.position.z;
    row.inside_allowed_area = area->contains(pawn.position);
  }
  row.standing_teammates = ctx.standing_teammates;
  row.standing_enemies = ctx.standing_enemies;
  const int total = ctx.standing_teammates + ctx.standing_enemies;
  row.strength_share = total > 0 ? static_cast<float>(ctx.standing_teammates) / static_cast<float>(total) : 0.0f;
  float team_health = pawn.downed() ? 0.0f : health::summary_health_percent(pawn);
  for (const Pawn* mate : ctx.teammates) {
    if (!mate->downed()) team_health += health::summary_health_percent(*mate);
  }
  float enemy_health = 0.0f;
  for (const Pawn* enemy : ctx.enemies) {
    if (!enemy->downed()) enemy_health += health::summary_health_percent(*enemy);
  }
  row.health_share = team_health + enemy_health > 0.0f ? team_health / (team_health + enemy_health) : 0.0f;
  row.give_up_progress = team.give_up_progress;
  row.colony_damage_progress = team.colony_damage_progress;
  row.elapsed_ticks = world.tick() - ctx.episode->start_tick;
  row.has_timeout = ctx.episode->timeout_ticks > 0;
  if (row.has_timeout) row.ticks_left = mathf::max(ctx.episode->timeout_ticks - row.elapsed_ticks, 0);
  const std::vector<Cell> objectives = ctx.objective_cells();
  if (!objectives.empty()) {
    const Cell nearest = *std::ranges::min_element(objectives, [&](Cell a, Cell b) {
      return a.distance_to_squared(pawn.position) < b.distance_to_squared(pawn.position);
    });
    row.has_objective = true;
    row.objective_dx = nearest.x - pawn.position.x;
    row.objective_dz = nearest.z - pawn.position.z;
  }
  return row;
}

VerbRow verb_row(const DecisionContext& ctx, int slot_index, const detail::WeaponSummary& weapon) {
  World& world = *ctx.world;
  const VerbSlot& slot = ctx.verbs[static_cast<std::size_t>(slot_index)];
  VerbRow row;
  row.slot = slot_index;
  row.melee = slot.melee;
  row.available = ctx.can_act && combat::verb_available(world, *ctx.pawn, slot.ref);
  row.range = slot.info.effective_range;
  row.min_range = slot.info.effective_min_range;
  row.warmup = slot.info.warmup_ticks;
  row.cooldown = slot.info.cooldown_ticks;
  if (slot.melee) {
    row.damage = slot.info.damage_amount;
    row.armor_penetration = weapon.melee_armor_penetration;
    row.dps = weapon.melee_dps;
    return row;
  }
  row.burst_shots = weapon.burst_shots;
  row.burst_interval = weapon.burst_interval_ticks;
  row.damage = weapon.damage;
  row.armor_penetration = weapon.armor_penetration;
  row.dps = weapon.ranged_dps;
  row.stopping_power = weapon.stopping_power;
  row.explosion_radius = weapon.explosion_radius;
  row.targets_cells = weapon.can_target_locations;
  row.accuracy_touch = weapon.accuracy_touch;
  row.accuracy_short = weapon.accuracy_short;
  row.accuracy_medium = weapon.accuracy_medium;
  row.accuracy_long = weapon.accuracy_long;
  return row;
}

// The mask allows an attack on the target slot with the primary verb (in
// v3_ce, in one of its aim modes), or with the melee attack (the last verb
// slot of either layout).
bool can_shoot_at(const ActionMask& mask, int target_slot) {
  for (int verb = 0; verb + 1 < mask.verb_slots; ++verb) {
    if (mask.attack[static_cast<std::size_t>(attack_option(target_slot, verb, mask.verb_slots))] != 0) return true;
  }
  return false;
}

bool can_melee_at(const ActionMask& mask, int target_slot) {
  return mask.attack[static_cast<std::size_t>(attack_option(target_slot, mask.verb_slots - 1, mask.verb_slots))] != 0;
}

TeammateRow teammate_row(const DecisionContext& ctx, std::size_t mate_index, Pawn& mate,
                         const detail::WeaponSummary& my_weapon, const Armor& my_armor, bool v4) {
  World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  TeammateRow row;
  row.dx = mate.position.x - pawn.position.x;
  row.dz = mate.position.z - pawn.position.z;
  row.health = detail::health_summary(world, mate);
  row.downed = mate.downed();
  row.fleeing = detail::fleeing(mate);
  row.weapon = detail::weapon_summary(ctx, mate);
  row.shield = detail::shield_fraction(world, mate);
  row.has_shield = detail::live_shield(mate) != nullptr;
  row.combat_drugs = detail::carried_combat_drugs(mate);
  for (const Pawn* enemy : ctx.enemies) {
    if (!attack_target_available(world, *enemy)) continue;
    row.cover = calculate_overall_block_chance(LocalTarget(&mate), enemy->position, ctx.map());
    break;
  }
  const Participant* participant = ctx.teammate_participant(mate_index);
  if (participant != nullptr) {
    row.vip_value = participant->vip_value;
    row.carrying_objective = participant->is_carrying_objective;
    row.controller = static_cast<int>(participant->controller);
  }
  row.intent_known = detail::intent_visible(ctx, participant);
  if (row.intent_known) {
    row.intent = static_cast<int>(mate.ai.intent.kind == IntentKind::ManTurret ? IntentKind::Idle : mate.ai.intent.kind);
    const Cell cell = detail::target_cell(mate.ai.intent.target);
    row.intent_has_target = cell.is_valid();
    if (row.intent_has_target) {
      row.intent_dx = cell.x - pawn.position.x;
      row.intent_dz = cell.z - pawn.position.z;
    }
    row.intent_age = intent_age(world, participant);
  }
  row.stance = stance_row(mate);
  const Armor armor = detail::armor_of(ctx, mate);
  row.suite = pawn_suite_row(ctx, mate, my_weapon, my_armor, row.weapon, armor);
  if (ctx.combat_extended) {
    row.ce = detail::ce_pawn_features(world, mate);
    row.armor_sharp = armor.sharp;
    row.armor_blunt = armor.blunt;
  }
  if (v4) row.on_fire = combat::attached_fire(mate) != nullptr;
  return row;
}

// Damage per second after the victim's overall armor: the ranged verb's at
// the hit chance against the armor of its damage's category, else the melee
// DPS against sharp armor. Under Combat Extended the share each lets through
// is the env's model of CE's armor (detail::hit_damage_share), the melee
// blow's by its own damage's category.
float dps_after_armor(const World& world, const detail::WeaponSummary& weapon, float hit_chance, const Armor& victim) {
  if (world.ruleset() == Ruleset::CombatExtended) {
    if (weapon.ranged) {
      return weapon.ranged_dps * hit_chance *
             detail::hit_damage_share(world, weapon.hit_damage_def, weapon.armor_penetration, victim);
    }
    return weapon.melee_dps *
           detail::hit_damage_share(world, weapon.hit_damage_def, weapon.melee_armor_penetration, victim);
  }
  if (weapon.ranged) {
    return weapon.ranged_dps * hit_chance * detail::armor_damage_factor(victim.of(weapon.armor_stat), weapon.armor_penetration);
  }
  return weapon.melee_dps * detail::armor_damage_factor(victim.sharp, weapon.melee_armor_penetration);
}

// Schema v3_ce's penetration fields: the share of the attacker's main hit's
// damage, sharp or blunt, that the victim's armor lets through; 0 without a
// main hit.
float penetration_share(const detail::WeaponSummary& attacker, const Armor& victim, bool sharp) {
  if (!(attacker.hit_damage > 0.0f)) return 0.0f;
  return sharp ? detail::ce_damage_share(victim.ce_sharp, attacker.hit_penetration.sharp, true, false)
               : detail::ce_damage_share(victim.ce_blunt, attacker.hit_penetration.blunt, false, false);
}

// The chance a shot of the shooter's ranged verb from where it stands hits
// the target there: 0 without a line; under Combat Extended for its launch
// verbs CE's burst estimate in the gun's aim mode
// (combat::ce::burst_hit_chance), else ShotReport.HitReportFor's.
float shot_hit_chance(World& world, Pawn& shooter, VerbRef verb, Pawn& target) {
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, shooter, verb, LocalTarget(&target));
  if (!info) return 0.0f;
  if (world.ruleset() == Ruleset::CombatExtended && info->properties->is_ce_launch_verb()) {
    if (!combat::can_hit_target_from(world, shooter, verb, shooter.position, LocalTarget(&target))) return 0.0f;
    return combat::ce::burst_hit_chance(world, shooter, verb, detail::current_aim_mode(world, verb), shooter.position,
                                        target, target.position, combat::ce::bounds_for(world, &target),
                                        combat::ce::collision_vertical(world, &target));
  }
  const ShotReport report = hit_report_for(world, shooter, LocalTarget(&target), *info->properties,
                                           info->equipment_source, info->effective_range, info->effective_min_range);
  return report.shoot_line.is_valid() ? report.total_estimated_hit_chance : 0.0f;
}

EnemyRow enemy_row(const DecisionContext& ctx, const ActionMask& mask, int index, const detail::WeaponSummary& my_weapon,
                   const Armor& my_armor, bool native_attacks) {
  Pawn& enemy = *ctx.enemies[static_cast<std::size_t>(index)];
  World& world = *ctx.world;
  Pawn& pawn = *ctx.pawn;
  const Map& map = ctx.map();
  EnemyRow row;
  row.dx = enemy.position.x - pawn.position.x;
  row.dz = enemy.position.z - pawn.position.z;
  row.health = detail::health_summary(world, enemy);
  row.downed = enemy.downed();
  row.fleeing = detail::fleeing(enemy);
  row.weapon = detail::weapon_summary(ctx, enemy);
  const Armor armor = detail::armor_of(ctx, enemy);
  row.armor_sharp = armor.sharp;
  row.armor_blunt = armor.blunt;
  row.armor_heat = armor.heat;
  row.shield = detail::shield_fraction(world, enemy);
  row.has_shield = detail::live_shield(enemy) != nullptr;
  row.stance = stance_row(enemy);
  row.suite = pawn_suite_row(ctx, enemy, my_weapon, my_armor, row.weapon, armor);
  if (ctx.combat_extended) {
    row.ce = detail::ce_pawn_features(world, enemy);
    row.penetrate_them_sharp = penetration_share(my_weapon, armor, true);
    row.penetrate_them_blunt = penetration_share(my_weapon, armor, false);
    row.penetrate_me_sharp = penetration_share(row.weapon, my_armor, true);
    row.penetrate_me_blunt = penetration_share(row.weapon, my_armor, false);
  }
  if (!pawn.spawned) return row;

  const VerbSlot& mine = ctx.verbs[kVerbSlotPrimary];
  if (mine.present && !mine.melee) {
    row.my_hit_chance = shot_hit_chance(world, pawn, mine.ref, enemy);
  }
  const auto ref = detail::observed_weapon_verb(world, enemy);
  if (ref && row.weapon.ranged) row.their_hit_chance = shot_hit_chance(world, enemy, *ref, pawn);
  row.my_cover = calculate_overall_block_chance(LocalTarget(&pawn), enemy.position, map);
  row.their_cover = calculate_overall_block_chance(LocalTarget(&enemy), pawn.position, map);
  row.my_dps = dps_after_armor(world, my_weapon, row.my_hit_chance, armor);
  row.their_dps = dps_after_armor(world, row.weapon, row.their_hit_chance, my_armor);
  if (native_attacks) row.native = detail::native_attacks(world, enemy, pawn);
  if (const auto gun = combat::mounted_gun(world, enemy)) {
    if (gun == ref) {
      row.mounted = row.weapon;
      row.mounted_hit = row.their_hit_chance;
    } else {
      row.mounted = detail::ranged_weapon(world, enemy, *gun);
      row.mounted_hit = shot_hit_chance(world, enemy, *gun, pawn);
      row.their_dps += dps_after_armor(world, row.mounted, row.mounted_hit, my_armor);
    }
  }
  int eta = -1;
  for (const Cell offset : gen_adj::kAdjacentCellsAndInside) {
    const int ticks = ctx.travel_ticks(enemy.position + offset);
    if (ticks >= 0 && (eta < 0 || ticks < eta)) eta = ticks;
  }
  row.melee_reachable = eta >= 0;
  row.melee_eta = mathf::max(eta, 0);
  const Vector3 origin = pawn.position.to_vector3_shifted();
  for (const Cell cell : gen_sight::points_on_line_of_sight(pawn.position, enemy.position)) {
    if (cell == pawn.position || cell == enemy.position) continue;
    for (const Pawn* mate : ctx.teammates) {
      if (!mate->downed() && mate->position == cell &&
          (ctx.combat_extended || combat::intercept_chance_factor_from_distance(origin, cell) > 0.0f)) {
        row.ally_in_line_of_fire = true;
      }
    }
  }
  row.can_shoot_now = can_shoot_at(mask, index);
  row.can_melee_now = can_melee_at(mask, index);
  row.sees_me = can_see(world, enemy, pawn);
  row.aiming_at_me = detail::aim_target(enemy) == &pawn;
  for (std::size_t i = 0; i < ctx.teammates.size(); ++i) {
    const Pawn& mate = *ctx.teammates[i];
    if (mate.downed()) continue;
    const Thing* target = detail::aim_target(mate);
    if (target == nullptr && mate.ai.intent.kind == IntentKind::Attack &&
        detail::intent_visible(ctx, ctx.teammate_participant(i))) {
      target = mate.ai.intent.target.thing;
    }
    if (target == &enemy) ++row.teammates_targeting;
  }
  return row;
}

StructureRow structure_row(const DecisionContext& ctx, const ActionMask& mask, const StructureInfo& info, int index) {
  World& world = *ctx.world;
  Pawn& pawn = *ctx.pawn;
  Thing& target = *info.thing;
  Building* building = as_building(target);
  StructureRow row;
  row.dx = target.position.x - pawn.position.x;
  row.dz = target.position.z - pawn.position.z;
  row.relation = static_cast<int>(info.relation);
  row.max_hp = detail::stat_value(world, target, stats::StatDefOf::of(world.pack()).max_hit_points);
  row.hp_fraction = row.max_hp > 0.0f ? mathf::clamp01(static_cast<float>(target.hit_points) / row.max_hp) : 0.0f;
  row.turret = info.turret;
  row.door = info.door;
  row.wall = info.wall;
  row.cover = info.cover;
  row.power_or_explosive = info.power_or_explosive;
  row.flammable = info.flammable;
  row.high_value = info.high_value;
  row.path_blocker = info.path_blocker;
  row.fill_percent = target.def->fill_percent;
  row.impassable = target.def->passability == Traversability::Impassable;
  if (building != nullptr && building->door) {
    row.door_open = building->door->open;
    row.ticks_to_open = building->door->open ? 0 : ticks_to_open_now(world, *building);
    row.can_open_door = pawn_can_open(world, *building, pawn);
    row.free_passage = free_passage(world, *building);
  }
  if (info.turret && building != nullptr) {
    row.turret_active = detail::turret_can_fire(world, *building);
    row.turret_range = combat::turret_effective_range(world, *building);
    row.turret_warmup = building->turret->burst_warmup_ticks_left;
    row.turret_cooldown = building->turret->burst_cooldown_ticks_left;
    row.turret_can_hit_me = pawn.spawned && combat::can_hit_target_from(world, *building, combat::turret_attack_verb(world, *building),
                                                                        building->position, LocalTarget(&pawn));
  }
  row.can_shoot_now = can_shoot_at(mask, kStructureSlotBase + index);
  row.can_melee_now = can_melee_at(mask, kStructureSlotBase + index);
  if (ctx.combat_extended && building != nullptr) row.ce = detail::ce_structure_features(ctx, *building);
  switch (info.power_role) {
    case PowerRole::Producer: row.power_role = 0; break;
    case PowerRole::Battery: row.power_role = 1; break;
    case PowerRole::Transmitter: row.power_role = 2; break;
    default: break;
  }
  row.powered_defenses = info.powered_defenses;
  return row;
}

int damage_kind(const DamageDef* damage) {
  if (damage == nullptr) return 3;
  if (damage->def_name == "Bomb") return 0;
  if (damage->def_name == "Flame") return 1;
  if (damage->def_name == "EMP") return 2;
  return 3;
}

// A v2 area row's common fields at the cell.
HazardRow area_row(const Pawn& pawn, int kind, Cell at) {
  HazardRow row;
  row.kind = -1;
  row.damage = -1;
  row.area_kind = kind;
  row.dx = at.x - pawn.position.x;
  row.dz = at.z - pawn.position.z;
  return row;
}

// The shield bubbles (things with a CompProjectileInterceptor that stops
// ground shots): radius, the ticks left of a deployed one
// (CompDestroyAfterDelay) or of an activated one's active duration, whether
// it is active, blocks shots leaving it and its hit points left.
void shield_rows(const DecisionContext& ctx, std::vector<HazardRow>& out) {
  const World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  const Vector3 me = pawn.position.to_vector3_shifted();
  for (const Thing* thing : ctx.map().lister_things().things_in_group(ThingRequestGroup::ProjectileInterceptor)) {
    if (!thing->spawned || thing->destroyed) continue;
    const CompProperties_ProjectileInterceptor& props = combat::interceptor_props(*thing);
    if (!props.intercept_ground_projectiles) continue;
    HazardRow row = area_row(pawn, 0, thing->position);
    row.area_radius = props.radius;
    if (thing->def->comp_properties<CompProperties_DestroyAfterDelay>() != nullptr) {
      row.remaining_ticks = mathf::max(destroy_after_delay_ticks_left(world, *thing), 0);
    } else if (props.activated) {
      row.remaining_ticks = mathf::max(combat::interceptor_remaining_ticks(world, *thing), 0);
    }
    const Vector3 center = thing->position.to_vector3_shifted();
    const float dx = me.x - center.x;
    const float dz = me.z - center.z;
    row.inside_area = pawn.spawned && dx * dx + dz * dz <= props.radius * props.radius;
    row.area_active = combat::interceptor_active(world, *thing);
    row.blocks_outgoing = props.intercept_outgoing_projectiles;
    const int max_hp = combat::interceptor_hit_points_max(*thing);
    row.shield_hp_fraction = max_hp > 0 ? static_cast<float>(thing->interceptor->current_hit_points) /
                                              static_cast<float>(max_hp)
                                        : 1.0f;
    out.push_back(row);
  }
}

// The smoke clouds: the 8-way connected groups of cells holding blind smoke
// (GasGrid), each at its rounded centroid with the radius of a disc of its
// cell count, and the ticks its densest cell needs to clear at GasGrid's
// dissipation (RoundToInt(4 * f) a visit, f 0.5 under a roof, a visit every
// area / ceil(area / 64) ticks); inside when the pawn's cell is in it.
void smoke_rows(const DecisionContext& ctx, std::vector<HazardRow>& out) {
  const Map& map = ctx.map();
  const GasGrid& gas = map.gas_grid();
  const int total_smoke = gas.blind_smoke_cell_count();
  if (!gas.calculate_gas_effects() || total_smoke == 0) return;
  const Pawn& pawn = *ctx.pawn;
  const IntVec2 size = map.size();
  const int area = size.x * size.z;
  const int per_tick = mathf::ceil_to_int(static_cast<float>(area) * (1.0f / 64.0f));
  const int period = (area + per_tick - 1) / per_tick;
  const std::uint32_t* packed = gas.packed_densities().data();
  std::vector<std::uint8_t> seen(static_cast<std::size_t>(area), 0);
  std::vector<Cell> stack;
  int found_smoke = 0;
  for (int index = 0; index < area && found_smoke < total_smoke; ++index) {
    if ((packed[index] & 0xFFu) == 0u || seen[static_cast<std::size_t>(index)] != 0) continue;
    const Cell start = map.cell_indices().index_to_cell(index);
    seen[static_cast<std::size_t>(index)] = 1;
    stack.assign(1, start);
    int cells = 0;
    long sum_x = 0;
    long sum_z = 0;
    int densest = 0;
    Cell densest_cell = start;
    bool inside = false;
    while (!stack.empty()) {
      const Cell c = stack.back();
      stack.pop_back();
      ++cells;
      ++found_smoke;
      sum_x += c.x;
      sum_z += c.z;
      inside = inside || c == pawn.position;
      const int density = static_cast<int>(packed[map.cell_indices().cell_to_index(c)] & 0xFFu);
      if (density > densest) {
        densest = density;
        densest_cell = c;
      }
      for (const Cell offset : gen_adj::kAdjacentCells) {
        const Cell next = c + offset;
        if (!next.in_bounds(size)) continue;
        const int next_idx = map.cell_indices().cell_to_index(next);
        if (seen[static_cast<std::size_t>(next_idx)] != 0 || (packed[next_idx] & 0xFFu) == 0u) continue;
        seen[static_cast<std::size_t>(next_idx)] = 1;
        stack.push_back(next);
      }
    }
    const Cell centre(mathf::round_to_int(static_cast<float>(sum_x) / static_cast<float>(cells)),
                      mathf::round_to_int(static_cast<float>(sum_z) / static_cast<float>(cells)));
    HazardRow row = area_row(pawn, 1, centre);
    row.area_radius = mathf::sqrt(static_cast<float>(cells) / mathf::kPi);
    const int drop = mathf::round_to_int(static_cast<float>(GasGrid::kDissipationBlindSmoke) *
                                         (map.roof_grid().roofed(densest_cell) ? 0.5f : 1.0f));
    row.remaining_ticks = (densest + drop - 1) / drop * period;
    row.inside_area = inside;
    row.area_active = true;
    out.push_back(row);
  }
}

// The raised walls: 8-way connected groups of temporary impassable
// buildings (a CompLifespan, as Wallraise's RaisedRocks), each at its
// rounded centroid with the radius of a disc of its cell count and the ticks
// its longest-lived rock has left (lifespan_ticks_left; rocks age 250 at a
// time on rare ticks).
void wall_rows(const DecisionContext& ctx, std::vector<HazardRow>& out) {
  const Map& map = ctx.map();
  const std::vector<const Thing*>& candidates = map.lister_things().lifespan_impassable_buildings();
  if (candidates.empty()) return;
  const Pawn& pawn = *ctx.pawn;
  std::vector<const Thing*> rocks;
  rocks.reserve(candidates.size());
  for (const Thing* thing : candidates) {
    if (thing->spawned && !thing->destroyed) rocks.push_back(thing);
  }
  if (rocks.empty()) return;
  std::vector<bool> taken(rocks.size(), false);
  for (std::size_t first = 0; first < rocks.size(); ++first) {
    if (taken[first]) continue;
    taken[first] = true;
    std::vector<std::size_t> group{first};
    for (std::size_t k = 0; k < group.size(); ++k) {
      for (std::size_t other = 0; other < rocks.size(); ++other) {
        if (!taken[other] && rocks[other]->position.adjacent_to_8way_or_inside(rocks[group[k]]->position)) {
          taken[other] = true;
          group.push_back(other);
        }
      }
    }
    long sum_x = 0;
    long sum_z = 0;
    int left = 0;
    for (const std::size_t i : group) {
      sum_x += rocks[i]->position.x;
      sum_z += rocks[i]->position.z;
      left = mathf::max(left, lifespan_ticks_left(*rocks[i]));
    }
    const float count = static_cast<float>(group.size());
    const Cell centre(mathf::round_to_int(static_cast<float>(sum_x) / count),
                      mathf::round_to_int(static_cast<float>(sum_z) / count));
    HazardRow row = area_row(pawn, 2, centre);
    row.area_radius = mathf::sqrt(count / mathf::kPi);
    row.remaining_ticks = mathf::max(left, 0);
    row.area_active = true;
    out.push_back(row);
  }
}

void hazard_rows(const DecisionContext& ctx, std::vector<HazardRow>& out) {
  out.clear();
  const World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  for (const Thing* thing : ctx.map().lister_things().hazard_candidates()) {
    if (!thing->spawned || thing->destroyed) continue;
    HazardRow row;
    if (const Projectile* projectile = as_projectile(*thing)) {
      const std::optional<ProjectileProperties>& props = projectile->def->projectile;
      if (!props || props->explosion_radius <= 0.0f) continue;
      row.kind = 0;
      row.radius = props->explosion_radius;
      row.ticks_to_blast = projectile->projectile.landed ? projectile->projectile.ticks_to_detonation
                                                          : projectile->projectile.ticks_to_impact + props->explosion_delay;
      row.damage = damage_kind(props->damage_def);
    } else if (thing->projectile_ce.has_value()) {
      // Combat Extended's explosive rounds (ProjectileCE_Explosive): the fuse
      // of a landed one (ticksToDetonation), else the flight left and the
      // explosionDelay its impact starts.
      const std::optional<ProjectileProperties>& props = thing->def->projectile;
      if (!props || props->explosion_radius <= 0.0f) continue;
      const ProjectileCeState& state = *thing->projectile_ce;
      row.kind = 0;
      row.radius = props->explosion_radius;
      row.ticks_to_blast = state.landed ? state.ticks_to_detonation : state.ticks_to_impact + props->explosion_delay;
      row.damage = damage_kind(props->damage_def);
    } else if (thing->explosive && thing->explosive->wick_started) {
      row.kind = 1;
      row.radius = combat::explosive_radius(*thing);
      row.ticks_to_blast = thing->explosive->wick_ticks_left;
      row.damage = damage_kind(&combat::explosive_damage_type(world, *thing));
    } else if (thing->hunter_drone && thing->hunter_drone->wick_started) {
      // CompHunterDrone carries its own fuse even after losing its melee tool.
      const auto& props = *thing->def->comp_properties<CompProperties_HunterDrone>();
      row.kind = 1;
      row.radius = props.explosion_radius;
      row.ticks_to_blast = thing->hunter_drone->wick_ticks;
      row.damage = props.explosion_damage_type ? damage_kind(props.explosion_damage_type) : 0;
    } else if (const Building* building = as_building(*thing);
               building != nullptr && building->power && building->power->battery_wick_ticks > 0) {
      // Building_Battery.Tick detonates a flame explosion of radius in [1.5, 3.0].
      row.kind = 1;
      row.radius = 3.0f;
      row.ticks_to_blast = building->power->battery_wick_ticks;
      row.damage = 1;
    } else if (const Fire* fire = as_fire(*thing)) {
      row.kind = 2;
      row.damage = 1;
      row.fire_size = fire->fire.fire_size;
    } else {
      continue;
    }
    const Cell at = thing->position;
    row.dx = at.x - pawn.position.x;
    row.dz = at.z - pawn.position.z;
    row.inside_blast = row.radius > 0.0f && pawn.position.in_hor_dist_of(at, row.radius);
    out.push_back(row);
  }
  shield_rows(ctx, out);
  smoke_rows(ctx, out);
  wall_rows(ctx, out);
  std::stable_sort(out.begin(), out.end(), [](const HazardRow& a, const HazardRow& b) {
    return a.dx * a.dx + a.dz * a.dz < b.dx * b.dx + b.dz * b.dz;
  });
  if (out.size() > static_cast<std::size_t>(kMaxHazards)) out.resize(kMaxHazards);
}

// Writes the rows of a family of a schema holding the field versions and
// marks them valid.
template <class Row, class Write>
void write_rows(std::uint32_t field_versions, const TokenFamily& family, const ObservationBuffers& out,
                const std::vector<Row>& rows, Write write) {
  const std::size_t count = std::min(rows.size(), static_cast<std::size_t>(family.max_rows));
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t start = static_cast<std::size_t>(family.feature_offset) + i * static_cast<std::size_t>(family.width);
    RowSink sink(out.features.subspan(start, static_cast<std::size_t>(family.width)), family, field_versions);
    write(sink, rows[i]);
    sink.finish();
    out.token_mask[static_cast<std::size_t>(family.mask_offset) + i] = 1;
  }
}

}  // namespace

std::string_view verb_slot_name(const ObservationSchema& schema, int verb_slot) {
  const Labels labels = schema.verb_slots == kCeVerbSlots ? Labels(kCeVerbSlotLabels) : Labels(kVerbSlotLabels);
  if (verb_slot < 0 || static_cast<std::size_t>(verb_slot) >= labels.size()) {
    throw std::out_of_range("schema v" + std::to_string(schema.version) + " has no verb slot " +
                            std::to_string(verb_slot));
  }
  return labels[static_cast<std::size_t>(verb_slot)];
}

const ObservationSchema& ObservationSchema::v1() {
  // v2's fields and families without its base, which is this schema.
  static const ObservationSchema schema = make_v1(make_schema("v2", 2, versions({1, 2}), Ruleset::Vanilla, nullptr));
  return schema;
}

const ObservationSchema& ObservationSchema::v2() {
  static const ObservationSchema schema = make_schema("v2", 2, versions({1, 2}), Ruleset::Vanilla, &v1());
  return schema;
}

const ObservationSchema& ObservationSchema::v3_ce() {
  static const ObservationSchema schema =
      make_schema("v3_ce", 3, versions({1, 2, 3}), Ruleset::CombatExtended, &v2());
  return schema;
}

const ObservationSchema& ObservationSchema::v4() {
  static const ObservationSchema schema = make_schema("v4", 4, versions({1, 2, 4}), Ruleset::Vanilla, &v2());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce() {
  static const ObservationSchema schema =
      make_schema("v4_ce", 5, versions({1, 2, 3, 4}), Ruleset::CombatExtended, &v3_ce());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_power() {
  static const ObservationSchema schema =
      make_schema("v4_power", 6, versions({1, 2, 4, 6}), Ruleset::Vanilla, &v4());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce_power() {
  static const ObservationSchema schema =
      make_schema("v4_ce_power", 7, versions({1, 2, 3, 4, 6}), Ruleset::CombatExtended, &v4_ce());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_space() {
  static const ObservationSchema schema =
      make_schema("v4_space", 8, versions({1, 2, 4, 6, 8}), Ruleset::Vanilla, &v4_power());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce_space() {
  static const ObservationSchema schema =
      make_schema("v4_ce_space", 9, versions({1, 2, 3, 4, 6, 8}), Ruleset::CombatExtended, &v4_ce_power());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_mount() {
  static const ObservationSchema schema =
      make_schema("v4_mount", 10, versions({1, 2, 4, 6, 8, 10}), Ruleset::Vanilla, &v4_space());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce_mount() {
  static const ObservationSchema schema =
      make_schema("v4_ce_mount", 11, versions({1, 2, 3, 4, 6, 8, 10}), Ruleset::CombatExtended, &v4_ce_space());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_gear() {
  static const ObservationSchema schema =
      make_schema("v4_gear", 12, versions({1, 2, 4, 6, 8, 10, 12}), Ruleset::Vanilla, &v4_mount());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce_gear() {
  static const ObservationSchema schema =
      make_schema("v4_ce_gear", 13, versions({1, 2, 3, 4, 6, 8, 10, 12}), Ruleset::CombatExtended, &v4_ce_mount());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_dlc() {
  static const ObservationSchema schema =
      make_schema("v4_dlc", 14, versions({1, 2, 4, 6, 8, 10, 12, 14}), Ruleset::Vanilla, &v4_gear());
  return schema;
}

const ObservationSchema& ObservationSchema::v4_ce_dlc() {
  static const ObservationSchema schema =
      make_schema("v4_ce_dlc", 15, versions({1, 2, 3, 4, 6, 8, 10, 12, 14}), Ruleset::CombatExtended, &v4_ce_gear());
  return schema;
}

const ObservationSchema& ObservationSchema::of(Ruleset ruleset) {
  return ruleset == Ruleset::CombatExtended ? v3_ce() : v2();
}

const ObservationSchema* ObservationSchema::named(std::string_view name) {
  for (const ObservationSchema* schema : {&v2(), &v3_ce(), &v4(), &v4_ce(), &v4_power(), &v4_ce_power(),
                                         &v4_space(), &v4_ce_space(), &v4_mount(), &v4_ce_mount(), &v4_gear(),
                                         &v4_ce_gear(), &v4_dlc(), &v4_ce_dlc()}) {
    if (schema->name == name) return schema;
  }
  return nullptr;
}

namespace {

Json names_json(std::span<const char* const> names) {
  Json out = Json::array();
  for (const char* name : names) out.push_back(name);
  return out;
}

}  // namespace

Json schema_json(const ObservationSchema& schema) {
  // The schema this one extends, whose layout a weight surgery reads, named
  // by its name: v1 for v2, v2 for v3_ce and v4, v3_ce for v4_ce.
  const ObservationSchema* base = schema.base;
  const std::string base_key = base != nullptr ? base->name : std::string();
  const std::string base_offset_key = base_key + "_offset";
  Json root = Json::object();
  root.set("format", std::string(schema_format(schema.version)));
  root.set("version", schema.version);
  root.set("feature_size", schema.feature_size);
  root.set("token_mask_size", schema.token_mask_size);
  root.set("action_mask_size", schema.action_mask_size);
  if (base != nullptr) {
    Json sizes = Json::object();
    sizes.set("feature_size", base->feature_size);
    sizes.set("token_mask_size", base->token_mask_size);
    sizes.set("action_mask_size", base->action_mask_size);
    root.set(base_key, std::move(sizes));
  }
  Json families = Json::array();
  for (const TokenFamily& family : schema.families) {
    Json f = Json::object();
    f.set("name", family.name);
    f.set("since_version", family.since_version);
    f.set("max_rows", family.max_rows);
    f.set("width", family.width);
    f.set("feature_offset", family.feature_offset);
    f.set("mask_offset", family.mask_offset);
    const TokenFamily* old = base != nullptr ? base->find_family(family.name) : nullptr;
    if (base != nullptr) {
      if (old == nullptr) {
        f.set(base_key, Json());
      } else {
        Json layout = Json::object();
        layout.set("max_rows", old->max_rows);
        layout.set("width", old->width);
        layout.set("feature_offset", old->feature_offset);
        layout.set("mask_offset", old->mask_offset);
        f.set(base_key, std::move(layout));
      }
    }
    Json fields = Json::array();
    for (const FeatureField& field : family.fields) {
      Json entry = Json::object();
      entry.set("name", field.name);
      entry.set("offset", field.offset);
      entry.set("width", field.width);
      entry.set("transform", std::string(transform_name(field.transform)));
      entry.set("scale", field.scale);
      if (!field.labels.empty()) {
        Json labels = Json::array();
        for (const std::string& label : field.labels) labels.push_back(label);
        entry.set("labels", std::move(labels));
      }
      if (base != nullptr) {
        entry.set("since_version", field.since_version);
        int base_offset = -1;
        if (old != nullptr) {
          for (const FeatureField& was : old->fields) {
            if (was.name == field.name) base_offset = was.offset;
          }
        }
        entry.set(base_offset_key, base_offset);
      }
      fields.push_back(std::move(entry));
    }
    f.set("fields", std::move(fields));
    families.push_back(std::move(f));
  }
  root.set("families", std::move(families));

  Json actions = Json::object();
  actions.set("kinds", names_json(kActionKindLabels));
  actions.set("kind_offset", schema.kind_mask_offset);
  actions.set("move_offset", schema.move_mask_offset);
  actions.set("move_size", kMaxCandidates);
  actions.set("move_family", "candidate");
  actions.set("attack_offset", schema.attack_mask_offset);
  actions.set("attack_size", schema.attack_options());
  actions.set("verb_slots",
              schema.verb_slots == kCeVerbSlots ? names_json(kCeVerbSlotLabels) : names_json(kVerbSlotLabels));
  Json target_slots = Json::array();
  const auto slot = [](Json& list, const char* family, int first, int rows) {
    Json entry = Json::object();
    entry.set("family", family);
    entry.set("first_slot", first);
    entry.set("rows", rows);
    list.push_back(std::move(entry));
  };
  slot(target_slots, "enemy", 0, kMaxEnemies);
  slot(target_slots, "structure", kStructureSlotBase, kMaxStructureTargets);
  slot(target_slots, "cell_target", kCellSlotBase, kMaxCellTargets);
  actions.set("attack_target_slots", std::move(target_slots));
  actions.set("attack_option", "target_slot * verb_slots + verb_slot");
  if (schema.has_abilities()) {
    actions.set("ability_offset", schema.ability_mask_offset);
    actions.set("ability_size", kMaxAbilities);
    actions.set("ability_family", "ability");
    actions.set("ability_target1_offset", schema.ability_target1_mask_offset);
    actions.set("ability_target1_size", kAbilityTargets);
    Json ability_slots = Json::array();
    slot(ability_slots, "self", kAbilityTargetSelf, 1);
    slot(ability_slots, "teammate", kAbilityTargetTeammateBase, kMaxTeammates);
    slot(ability_slots, "enemy", kAbilityTargetEnemyBase, kMaxEnemies);
    slot(ability_slots, "ability_cell", kAbilityTargetCellBase, kMaxAbilityCells);
    actions.set("ability_target1_slots", std::move(ability_slots));
    actions.set("ability_target2_offset", schema.ability_target2_mask_offset);
    actions.set("ability_target2_size", kMaxAbilityCells);
    actions.set("ability_target2_family", "ability_cell");
    actions.set("ability_target1_index", "ability_row * ability_target1_size + target_slot");
    actions.set("ability_target2_index", "ability_row * ability_target2_size + ability_cell_row");
  }
  root.set("actions", std::move(actions));

  root.set("candidate_generators", names_json(kGeneratorLabels));
  if (schema.version >= 2) {
    root.set("ability_cell_generators", names_json(kAbilityCellGeneratorLabels));
    root.set("ability_target_modes", names_json(kTargetModeLabels));
    root.set("ability_effect_families", names_json(kEffectFamilyLabels));
  }
  return root;
}

void project_observation(const ObservationSchema& from, const ObservationSchema& to, const ObservationBuffers& in,
                         const ObservationBuffers& out) {
  const auto fits = [](const ObservationSchema& s, const ObservationBuffers& b) {
    return b.features.size() >= static_cast<std::size_t>(s.feature_size) &&
           b.token_mask.size() >= static_cast<std::size_t>(s.token_mask_size) &&
           b.action_mask.size() >= static_cast<std::size_t>(s.action_mask_size);
  };
  if (!fits(from, in) || !fits(to, out)) throw std::invalid_argument("project_observation: buffers too small");
  std::fill_n(out.features.begin(), to.feature_size, 0.0f);
  std::fill_n(out.token_mask.begin(), to.token_mask_size, std::uint8_t{0});
  std::fill_n(out.action_mask.begin(), to.action_mask_size, std::uint8_t{0});
  // Between verb slot layouts a verb row goes by the verb it uses: the melee
  // attack is the last slot of each layout, the slots before it the primary
  // verb's.
  const bool remap_verbs = from.verb_slots != to.verb_slots;
  const auto melee_slot = [](const ObservationSchema& s, int slot) { return slot == s.verb_slots - 1; };
  for (const TokenFamily& target : to.families) {
    const TokenFamily* source = from.find_family(target.name);
    if (source == nullptr) continue;
    const auto present = [&](int row) {
      return in.token_mask[static_cast<std::size_t>(source->mask_offset + row)] != 0;
    };
    // Row by row: a family's rows need not be a prefix (a verb row sits at
    // its slot).
    for (int row = 0; row < target.max_rows; ++row) {
      int from_row = row < source->max_rows ? row : -1;
      if (remap_verbs && target.name == "verb") {
        from_row = -1;
        for (int candidate = 0; candidate < source->max_rows && from_row < 0; ++candidate) {
          if (melee_slot(from, candidate) == melee_slot(to, row) && present(candidate)) from_row = candidate;
        }
      }
      if (from_row < 0 || !present(from_row)) continue;
      out.token_mask[static_cast<std::size_t>(target.mask_offset + row)] = 1;
      for (const FeatureField& field : target.fields) {
        const auto found =
            std::ranges::find_if(source->fields, [&](const FeatureField& f) { return f.name == field.name; });
        if (found == source->fields.end()) continue;
        if (found->width != field.width) {
          throw std::invalid_argument("project_observation: " + target.name + "." + field.name + " has another width");
        }
        const auto begin = in.features.begin() + source->feature_offset + from_row * source->width + found->offset;
        std::copy(begin, begin + field.width,
                  out.features.begin() + target.feature_offset + row * target.width + field.offset);
      }
    }
  }
  const auto part = [&](int from_offset, int to_offset, int size) {
    if (from_offset < 0 || to_offset < 0) return;
    std::copy_n(in.action_mask.begin() + from_offset, size, out.action_mask.begin() + to_offset);
  };
  part(from.kind_mask_offset, to.kind_mask_offset, kActionKinds);
  part(from.move_mask_offset, to.move_mask_offset, kMaxCandidates);
  if (!remap_verbs) {
    part(from.attack_mask_offset, to.attack_mask_offset, from.attack_options());
  } else {
    // An option of the target's verb is legal when an option of a source verb
    // of the same kind (the primary verb's or the melee attack) at that
    // target is.
    for (int target_slot = 0; target_slot < kAttackTargetSlots; ++target_slot) {
      for (int verb = 0; verb < to.verb_slots; ++verb) {
        std::uint8_t legal = 0;
        for (int source_verb = 0; source_verb < from.verb_slots; ++source_verb) {
          if (melee_slot(from, source_verb) != melee_slot(to, verb)) continue;
          legal |= in.action_mask[static_cast<std::size_t>(
              from.attack_mask_offset + attack_option(target_slot, source_verb, from.verb_slots))];
        }
        out.action_mask[static_cast<std::size_t>(to.attack_mask_offset +
                                                  attack_option(target_slot, verb, to.verb_slots))] = legal;
      }
    }
  }
  part(from.ability_mask_offset, to.ability_mask_offset, kMaxAbilities);
  part(from.ability_target1_mask_offset, to.ability_target1_mask_offset, kMaxAbilities * kAbilityTargets);
  part(from.ability_target2_mask_offset, to.ability_target2_mask_offset, kMaxAbilities * kMaxAbilityCells);
  if (!to.has_abilities()) {
    out.action_mask[static_cast<std::size_t>(to.kind_mask_offset + static_cast<int>(ActionKind::UseAbility))] = 0;
  }
}

void ObservationBuilder::build(World& world, const EpisodeView& episode, Pawn& pawn, const ObservationBuffers& out,
                               ObservationCache* cache, const ObservationSchema* schema,
                               std::optional<std::span<const Cell>> override_random_candidates) {
  const ObservationSchema& s = schema != nullptr ? *schema : ObservationSchema::of(world.ruleset());
  if (s.ruleset != world.ruleset()) {
    throw std::invalid_argument("observation schema " + s.name + " observes the " +
                                std::string(ruleset_name(s.ruleset)) + " ruleset, not the world's " +
                                std::string(ruleset_name(world.ruleset())));
  }
  const std::uint32_t versions = s.field_versions;
  const bool v4 = s.holds(4);
  if (out.features.size() < static_cast<std::size_t>(s.feature_size) ||
      out.token_mask.size() < static_cast<std::size_t>(s.token_mask_size) ||
      out.action_mask.size() < static_cast<std::size_t>(s.action_mask_size)) {
    throw std::invalid_argument("observation buffers are smaller than the schema");
  }
  // Env already installs this scope around batches, while direct builds can
  // also share their supplied cache for the space fields and candidate search.
  const World::ObserverReads observer(world);
  const ObservationCache::StatScope stats(world.map().vacuum() != nullptr ? cache : nullptr, world);
  build_decision_context(world, episode, pawn, ctx_, true, cache);
  const VacuumGrid* vacuum = s.holds(8) ? ctx_.map().vacuum() : nullptr;
  ctx_.usables = s.usables();
  ctx_.mount = s.holds(10);
  ctx_.gear = s.holds(12);
  collect_targets(ctx_, targets_);
  generate_candidates(ctx_, targets_, scratch_, candidates_, override_random_candidates);
  build_action_mask(ctx_, candidates_, targets_, mask_);
  build_ability_rows(ctx_, targets_, candidates_, abilities_, ability_cells_, mask_);

  std::fill(out.features.begin(), out.features.begin() + s.feature_size, 0.0f);
  std::fill(out.token_mask.begin(), out.token_mask.begin() + s.token_mask_size, std::uint8_t{0});

  const detail::WeaponSummary my_weapon = detail::weapon_summary(ctx_, pawn);
  const Armor my_armor = detail::armor_of(ctx_, pawn);
  SelfRow self = self_row(ctx_, my_armor, v4);
  if (vacuum != nullptr) self.space = space_pawn_row(pawn, *vacuum);
  if (ctx_.mount) {
    if (Building* turret = crewed_turret(pawn)) {
      const TurretState& state = *turret->turret;
      self.manning_turret = manning_pawn(world, *turret) == &pawn && pawn.ai.cur_job->def->def_name == "ManTurret";
      self.turret_is_mortar = combat::is_mortar(*turret->def);
      self.turret_reloading = turret_crew_reloading(world, pawn, *turret);
      self.turret_ammo = combat::turret_loads_shells(*turret) && state.loaded_shell == nullptr ? 0.0f : 1.0f;
      if (const Thing* gun = combat::ce::turret_ammo_gun(*turret)) {
        const int capacity = combat::ce::mag_size(world, *gun);
        if (capacity > 0) {
          self.turret_ammo = static_cast<float>(combat::ce::cur_mag_count(*gun)) / static_cast<float>(capacity);
        }
      }
      self.turret_ready = self.manning_turret && !self.turret_reloading && self.turret_ammo > 0.0f &&
                          detail::turret_can_fire(world, *turret) &&
                          (!combat::turret_projectile_overhead(world, *turret) ||
                           !ctx_.map().roof_grid().roofed(turret->position)) &&
                          state.burst_warmup_ticks_left == 0 && state.burst_cooldown_ticks_left == 0;
      self.turret_min_range = combat::turret_effective_min_range(world, *turret);
      self.turret_max_range = combat::turret_effective_range(world, *turret);
      self.turret_forced_target = state.forced_target.is_valid();
      self.turret_supply = self.turret_reloading || turret_has_supply(world, pawn, *turret);
    }
  }
  if (ctx_.gear) {
    self.suiting_up = on_gear_job(pawn);
    self.suit_up_ticks_left = gear_job_ticks_left(pawn);
  }
  write_rows(versions, s.family("self"), out, std::vector<SelfRow>{self},
             [](auto& sink, const SelfRow& r) { write_self(sink, r); });
  ContextRow context = context_row(ctx_);
  context.in_vacuum = vacuum != nullptr;
  write_rows(versions, s.family("context"), out, std::vector<ContextRow>{context},
             [](auto& sink, const ContextRow& r) { write_context(sink, r); });

  // A verb row's position follows its slot, so a missing slot leaves its row
  // empty rather than moving the later slots up. Under Combat Extended the
  // slots are the ways to attack, each showing the verb it uses.
  std::vector<VerbRow> verbs;
  if (ctx_.combat_extended) {
    for (int slot = 0; slot < kCeVerbSlots; ++slot) {
      const CeVerbSlot& ce = ctx_.ce_verbs[static_cast<std::size_t>(slot)];
      if (!ce.present) continue;
      VerbRow row = verb_row(ctx_, ce.verb, my_weapon);
      row.row = slot;
      row.ce = detail::ce_verb_features(ctx_, slot);
      if (ce.aim_mode) {
        // The row's own mode: its warmup, sustained damage and accuracy.
        const detail::CeModeNumbers numbers = detail::ce_mode_numbers(
            world, pawn, ctx_.verbs[static_cast<std::size_t>(ce.verb)].info, *ce.aim_mode, row.burst_shots,
            row.damage);
        row.warmup = numbers.warmup_ticks;
        row.dps = numbers.dps;
        row.accuracy_touch = numbers.accuracy[0];
        row.accuracy_short = numbers.accuracy[1];
        row.accuracy_medium = numbers.accuracy[2];
        row.accuracy_long = numbers.accuracy[3];
      }
      verbs.push_back(row);
    }
  } else {
    for (int slot = 0; slot < kMaxVerbSlots; ++slot) {
      if (!ctx_.verbs[static_cast<std::size_t>(slot)].present) continue;
      VerbRow row = verb_row(ctx_, slot, my_weapon);
      row.row = slot;
      verbs.push_back(row);
    }
  }
  const TokenFamily& verb_family = s.family("verb");
  for (const VerbRow& row : verbs) {
    const std::size_t start = static_cast<std::size_t>(verb_family.feature_offset) +
                              static_cast<std::size_t>(row.row) * static_cast<std::size_t>(verb_family.width);
    RowSink sink(out.features.subspan(start, static_cast<std::size_t>(verb_family.width)), verb_family, versions);
    write_verb(sink, row);
    sink.finish();
    out.token_mask[static_cast<std::size_t>(verb_family.mask_offset + row.row)] = 1;
  }

  std::vector<TeammateRow> teammates;
  teammates.reserve(ctx_.teammates.size());
  for (std::size_t i = 0; i < ctx_.teammates.size(); ++i) {
    Pawn* mate = ctx_.teammates[i];
    teammates.push_back(teammate_row(ctx_, i, *mate, my_weapon, my_armor, v4));
    if (vacuum != nullptr) teammates.back().space = space_pawn_row(*mate, *vacuum);
  }
  write_rows(versions, s.family("teammate"), out, teammates,
             [](auto& sink, const TeammateRow& r) { write_teammate(sink, r); });

  std::vector<EnemyRow> enemies;
  for (std::size_t row = 0; row < ctx_.enemies.size(); ++row) {
    enemies.push_back(enemy_row(ctx_, mask_, static_cast<int>(row), my_weapon, my_armor, s.holds(14)));
    if (vacuum != nullptr) enemies.back().space = space_pawn_row(*ctx_.enemies[row], *vacuum);
  }
  write_rows(versions, s.family("enemy"), out, enemies, [](auto& sink, const EnemyRow& r) { write_enemy(sink, r); });

  std::vector<StructureRow> structures;
  for (int row = 0; row < targets_.structure_rows(); ++row) {
    const StructureInfo& info = targets_.structures[static_cast<std::size_t>(row)];
    structures.push_back(structure_row(ctx_, mask_, info, row));
    if (vacuum != nullptr) {
      const Building* b = as_building(*info.thing);
      auto& features = structures.back();
      features.oxygen_pump = b != nullptr && b->def->comp_properties<CompProperties_OxygenPusher>() != nullptr;
      features.vacuum_barrier = b != nullptr && b->def->thing_class == "Building_VacBarrier";
      features.life_support_powered =
          b != nullptr && (features.oxygen_pump || features.vacuum_barrier) && b->power_on.value_or(false);
    }
  }
  write_rows(versions, s.family("structure"), out, structures,
             [](auto& sink, const StructureRow& r) { write_structure(sink, r); });

  std::vector<HazardRow> hazards;
  hazard_rows(ctx_, hazards);
  write_rows(versions, s.family("hazard"), out, hazards, [](auto& sink, const HazardRow& r) { write_hazard(sink, r); });

  std::vector<CellTargetRow> cell_targets;
  for (std::size_t index = 0; index < targets_.cells.size(); ++index) {
    const CellTarget& target = targets_.cells[index];
    CellTargetRow row;
    row.dx = target.cell.x - pawn.position.x;
    row.dz = target.cell.z - pawn.position.z;
    row.radius = targets_.cell_blast_radius;
    row.enemies_in_blast = target.enemies_in_blast;
    row.allies_in_blast = target.allies_in_blast;
    row.can_hit_now = can_shoot_at(mask_, kCellSlotBase + static_cast<int>(index));
    cell_targets.push_back(row);
  }
  write_rows(versions, s.family("cell_target"), out, cell_targets,
             [](auto& sink, const CellTargetRow& r) { write_cell_target(sink, r); });

  std::vector<CandidateRow> candidates;
  for (const Candidate& candidate : candidates_) {
    CandidateRow row{candidate.cell.x - pawn.position.x, candidate.cell.z - pawn.position.z, &candidate};
    if (ctx_.combat_extended) {
      row.crouch_cover_height = detail::crouch_cover_height(ctx_, candidate.cell);
      row.embrasure_fire = detail::beside_embrasure(ctx_.map(), candidate.cell);
      row.suppression_exposure = combat::ce::danger_at(world, candidate.cell);
      row.safe_reload = candidate.enemy_los == 0 && row.suppression_exposure == 0.0f;
    }
    if (vacuum != nullptr) row.vacuum = vacuum->at(candidate.cell);
    candidates.push_back(row);
  }
  write_rows(versions, s.family("candidate"), out, candidates,
             [](auto& sink, const CandidateRow& r) { write_candidate(sink, r); });

  std::vector<AbilityFeatureRow> abilities;
  for (std::size_t row = 0; row < abilities_.rows.size(); ++row) {
    abilities.push_back({abilities_.rows[row].mechanics, mask_.ability[row] != 0});
  }
  write_rows(versions, s.family("ability"), out, abilities,
             [](auto& sink, const AbilityFeatureRow& r) { write_ability(sink, r); });

  std::vector<AbilityCellRow> cells;
  for (const AbilityCell& cell : ability_cells_) {
    AbilityCellRow row{cell.cell.x - pawn.position.x, cell.cell.z - pawn.position.z, &cell};
    const bool ce = ctx_.combat_extended;
    row.sharp_delta = cell.gear.sharp_delta * (ce ? kRhaScale : 0.5f);
    row.blunt_delta = cell.gear.blunt_delta * (ce ? kMpaScale : 0.5f);
    row.heat_delta = cell.gear.heat_delta * 0.5f;
    cells.push_back(row);
  }
  write_rows(versions, s.family("ability_cell"), out, cells,
             [](auto& sink, const AbilityCellRow& r) { write_ability_cell(sink, r); });

  std::uint8_t* action = out.action_mask.data();
  std::copy(mask_.kinds.begin(), mask_.kinds.end(), action + s.kind_mask_offset);
  std::copy(mask_.move.begin(), mask_.move.end(), action + s.move_mask_offset);
  std::copy_n(mask_.attack.begin(), s.attack_options(), action + s.attack_mask_offset);
  std::copy(mask_.ability.begin(), mask_.ability.end(), action + s.ability_mask_offset);
  std::copy(mask_.ability_target1.begin(), mask_.ability_target1.end(), action + s.ability_target1_mask_offset);
  std::copy(mask_.ability_target2.begin(), mask_.ability_target2.end(), action + s.ability_target2_mask_offset);
}

Action sample_legal_action(SeededRand& rand, std::span<const std::uint8_t> mask, const ObservationSchema& schema) {
  const auto legal = [&](int offset, int count) {
    std::vector<int> out;
    for (int i = 0; i < count; ++i) {
      if (mask[static_cast<std::size_t>(offset + i)] != 0) out.push_back(i);
    }
    return out;
  };
  const auto pick = [&](const std::vector<int>& from) {
    return from[static_cast<std::size_t>(rand.range(0, static_cast<int>(from.size())))];
  };
  std::vector<int> kinds;
  for (const ActionKind kind : {ActionKind::Continue, ActionKind::Idle, ActionKind::Move, ActionKind::Attack,
                                ActionKind::UseAbility}) {
    if (mask[static_cast<std::size_t>(schema.kind_mask_offset) + static_cast<std::size_t>(kind)] != 0) {
      kinds.push_back(static_cast<int>(kind));
    }
  }
  const auto kind = static_cast<ActionKind>(pick(kinds));
  if (kind == ActionKind::Move) return {kind, pick(legal(schema.move_mask_offset, kMaxCandidates))};
  if (kind == ActionKind::Attack) return {kind, pick(legal(schema.attack_mask_offset, schema.attack_options()))};
  if (kind == ActionKind::UseAbility) {
    const int row = pick(legal(schema.ability_mask_offset, kMaxAbilities));
    const int target = pick(legal(schema.ability_target1_mask_offset + row * kAbilityTargets, kAbilityTargets));
    const std::vector<int> ends = legal(schema.ability_target2_mask_offset + row * kMaxAbilityCells, kMaxAbilityCells);
    return {kind, row, target, ends.empty() ? -1 : pick(ends)};
  }
  return {kind, -1};
}

}  // namespace rwsim::env
