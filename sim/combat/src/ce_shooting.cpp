// Combat Extended's shooting verb: CombatExtended.Verb_LaunchProjectileCE
// with Verb_ShootCE, Verb_ShootCEOneUse and Verb_LaunchProjectileStaticCE,
// CombatExtended.ShiftVecReport and GenSightCE (combat/ce_shooting.hpp).

#include "rwsim/combat/ce_shooting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "ability_internal.hpp"
#include "ce_internal.hpp"
#include "internal.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_bipod.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_lighting.hpp"
#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/combat/ce_trajectory.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/data/verb_properties.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/gen_sight.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/fire_modes.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/reachability.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_class.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/things_tracker.hpp"

namespace rwsim::combat::ce {

CeDefs::CeDefs(const DataPack& pack)
    : aiming_accuracy(pack.get<StatDef>("AimingAccuracy")),
      sights_efficiency(pack.get<StatDef>("SightsEfficiency")),
      sway_factor(pack.get<StatDef>("SwayFactor")),
      shot_spread(pack.get<StatDef>("ShotSpread")),
      recoil(pack.get<StatDef>("Recoil")),
      burst_shot_count(pack.get<StatDef>("BurstShotCount")),
      recoil_multiplier(pack.get<StatDef>("CE_RangedWeapon_RecoilMultiplier")),
      night_vision_efficiency(pack.get<StatDef>("NightVisionEfficiency")),
      sight(pack.get<PawnCapacityDef>("Sight")),
      hearing(pack.get<PawnCapacityDef>("Hearing")),
      hunt(pack.get<JobDef>("Hunt")) {}

const CeDefs& CeDefs::of(const DataPack& pack) { return pack.derived<CeDefs>(); }

namespace {

using detail::VerbDefinition;

// Verb_ShootCE.AimTicksMin, AimTicksMax and SuppressionSwayFactor.
constexpr int kAimTicksMin = 30;
constexpr int kAimTicksMax = 240;
constexpr float kSuppressionSwayFactor = 1.5f;
// GasUtility.BlindingGasAccuracyPenalty.
constexpr float kBlindingGasAccuracyPenalty = 0.7f;
// ShootTuning.MeleeRange.
constexpr float kMeleeRange = 1.42f;
// TryFindCEShootLineFromTo's leanOffset.
constexpr float kLeanOffset = 0.5f - 0.001f;

const StatSource& require_stats(const World& world) {
  if (world.stats == nullptr) throw std::logic_error("Combat Extended's shooting requires World.stats");
  return *world.stats;
}

float stat(const World& world, const Thing& thing, const StatDef& def) {
  return require_stats(world).stat_value(thing, def, true);
}

// Whether one of the def's comps has properties of the class (a comp the
// pack binds as the CompProperties base keeps its class name).
bool has_comp_properties_class(const ThingDef& def, std::string_view class_name) {
  return std::ranges::any_of(def.comps, [&](const Poly<CompProperties>& comp) {
    return comp != nullptr && comp->class_name == class_name;
  });
}

const VerbPropertiesCE& props_ce_of(const VerbDefinition& definition) {
  if (definition.properties->ce == nullptr) {
    throw std::logic_error(definition.properties->verb_class + " has no VerbPropertiesCE");
  }
  return *definition.properties->ce;
}

bool is_shoot_ce(const VerbDefinition& definition) { return definition.properties->is_shoot_ce_verb(); }

// Whether the verb is a CombatExtended.Verb_ShootMortarCE: that class, or
// Verb_ShootFlareCE, its one subclass.
bool is_mortar_verb(const VerbDefinition& definition) {
  const std::string& verb_class = definition.properties->verb_class;
  return verb_class == "Verb_ShootMortarCE" || verb_class == "Verb_ShootFlareCE";
}

// Verb_LaunchProjectileCE.CompAmmo: the EquipmentSource's CompAmmoUser (the
// weapon thing), null without one.
Thing* comp_ammo(const VerbDefinition& definition) {
  return definition.equipment != nullptr && has_ammo_user(*definition.equipment) ? definition.equipment : nullptr;
}

// Verb_ShootCE.Projectile over Verb_LaunchProjectileCE's: a Verb_ShootCE whose
// weapon has a round loaded (CompAmmoUser.CurrentAmmo) fires that round's
// projectile (CurAmmoProjectile); otherwise the verb's defaultProjectile
// (CompChangeableProjectile holds a shell only once one is loaded into a
// mortar, which no one does in the sim).
const ThingDef* projectile_def(const VerbDefinition& definition) {
  if (definition.properties->is_shoot_ce_verb()) {
    if (const Thing* weapon = comp_ammo(definition); weapon != nullptr && current_ammo(*weapon) != nullptr) {
      return cur_ammo_projectile(*weapon);
    }
  }
  return definition.properties->default_projectile;
}

// Verb_LaunchProjectileCE.projectilePropsCE: null for a projectile without
// ProjectilePropertiesCE.
const ProjectilePropertiesCE* projectile_props_ce(const VerbDefinition& definition) {
  const ThingDef* projectile = projectile_def(definition);
  if (projectile == nullptr || !projectile->projectile.has_value()) return nullptr;
  return projectile->projectile->ce.get();
}

const ProjectilePropertiesCE& require_projectile_props_ce(const VerbDefinition& definition) {
  const ProjectilePropertiesCE* props = projectile_props_ce(definition);
  if (props == nullptr) {
    throw std::logic_error(definition.properties->verb_class + " fires a projectile without ProjectilePropertiesCE");
  }
  return *props;
}

const Building* as_ce_turret(const Thing& thing) {
  const Building* building = as_building(thing);
  if (building == nullptr || !building->turret.has_value() || !is_a(*building, "Building_TurretGunCE")) return nullptr;
  return building;
}

// Verb_LaunchProjectileCE.ShooterPawn: the caster, else a turret's crew
// (CE_Utility.TryGetTurretOperator: CompMannable.ManningPawn of a
// Building_Turret).
const Pawn* shooter_pawn(const World& world, const Thing& caster) {
  if (const Pawn* pawn = as_pawn(caster)) return pawn;
  const Building* building = as_building(caster);
  if (building != nullptr && building->turret.has_value() && building->mannable.has_value()) {
    return manning_pawn(world, *building);
  }
  return nullptr;
}

// Verb_LaunchProjectileCE.Shooter.
const Thing& shooter(const World& world, const Thing& caster) {
  const Pawn* pawn = shooter_pawn(world, caster);
  return pawn != nullptr ? *pawn : caster;
}

// Verb_LaunchProjectileCE.CompFireModes: the EquipmentSource's.
const FireModesState* fire_modes(const VerbDefinition& definition) {
  if (definition.equipment == nullptr || !definition.equipment->fire_modes.has_value()) return nullptr;
  return &*definition.equipment->fire_modes;
}

const CompProperties_FireModes& fire_modes_props(const VerbDefinition& definition) {
  const auto* props = definition.equipment->def->comp_properties<CompProperties_FireModes>();
  if (props == nullptr) throw std::logic_error(describe(*definition.equipment) + " has no CompProperties_FireModes");
  return *props;
}

bool suppress_fire(const VerbDefinition& definition) {
  const FireModesState* modes = fire_modes(definition);
  return modes != nullptr && modes->current_aim_mode == AimMode::SuppressFire;
}

// Verb_ShootCE.IsSuppressed: CompSuppressable.isSuppressed of the shooter
// pawn, false without the comp.
bool is_suppressed(const World& world, const Thing& caster) {
  const Pawn* pawn = shooter_pawn(world, caster);
  return pawn != nullptr && pawn->combat.ce.suppressable.has_value() && pawn->combat.ce.suppressable->is_suppressed;
}

bool blind(const World& world, const Pawn* pawn) {
  return pawn != nullptr && !health::capable_of(world, *pawn, CeDefs::of(world.pack()).sight);
}

// LocalTargetInfo.Pawn.
const Pawn* target_pawn(LocalTarget target) { return target.thing != nullptr ? as_pawn(*target.thing) : nullptr; }

// Verb_ShootCE.ShouldAimFor.
bool should_aim_for_mode(const World& world, const Thing& caster, AimMode mode) {
  if (const Pawn* pawn = shooter_pawn(world, caster)) {
    if (pawn->ai.cur_job.has_value() && pawn->ai.cur_job->def == &CeDefs::of(world.pack()).hunt) return true;
    if (is_suppressed(world, caster)) return false;
    // The RunAndGun check: a moving shooter does not aim.
    if (pawn->spawned && pawn->pather.moving) return false;
  }
  return mode == AimMode::AimedShot;
}

// Verb_ShootCE.ShouldAim: ShouldAimFor the gun's mode, never without
// CompFireModes.
bool should_aim(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const FireModesState* modes = fire_modes(definition);
  return modes != nullptr && should_aim_for_mode(world, caster, modes->current_aim_mode);
}

// Verb_LaunchProjectileCE.ShootingAccuracy: the shooter's ShootingAccuracyPawn
// (ShootingAccuracyTurret for a turret), at most 4.5.
float shooting_accuracy_of(const World& world, const Thing& caster) {
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const Thing& shooter_thing = shooter(world, caster);
  const StatDef& accuracy =
      as_pawn(shooter_thing) != nullptr ? defs.shooting_accuracy_pawn : defs.shooting_accuracy_turret;
  return mathf::min(stat(world, shooter_thing, accuracy), 4.5f);
}

// Verb_LaunchProjectileCE.AimingAccuracy: the shooter's, at most 1.5.
float aiming_accuracy_of(const World& world, const Thing& caster) {
  return mathf::min(stat(world, shooter(world, caster), CeDefs::of(world.pack()).aiming_accuracy), 1.5f);
}

// Verb_LaunchProjectileCE.SightsEfficiency: the EquipmentSource's, else 1.
float sights_efficiency_of(const World& world, const VerbDefinition& definition) {
  if (definition.equipment == nullptr) return 1.0f;
  return stat(world, *definition.equipment, CeDefs::of(world.pack()).sights_efficiency);
}

// Verb_LaunchProjectileCE.SwayAmplitude, the base before Verb_ShootCE's.
float base_sway_amplitude(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const float sway_factor =
      definition.equipment != nullptr ? stat(world, *definition.equipment, CeDefs::of(world.pack()).sway_factor) : 1.0f;
  return mathf::max(0.0f, (4.5f - shooting_accuracy_of(world, caster)) * sway_factor);
}

// Verb_ShootCE.SwayAmplitude and SwayAmplitudeFor over the base: the sway of a
// shot that aims or not.
float sway_amplitude_aiming(const World& world, const Thing& caster, const VerbDefinition& definition, bool aims) {
  const float sway = base_sway_amplitude(world, caster, definition);
  if (!is_shoot_ce(definition)) return sway;
  float sights = sights_efficiency_of(world, definition);
  if (blind(world, shooter_pawn(world, caster))) sights = 0.0f;
  if (aims) return sway * mathf::max(0.0f, 1.0f - aiming_accuracy_of(world, caster)) / mathf::max(1.0f, sights);
  if (is_suppressed(world, caster)) return sway * kSuppressionSwayFactor;
  return sway;
}

float sway_amplitude_of(const World& world, const Thing& caster, const VerbDefinition& definition) {
  return sway_amplitude_aiming(world, caster, definition, should_aim(world, caster, definition));
}

// The ShotSpread stat of the weapon times the round's spreadMult
// (ShiftVecReportFor's spreadDegrees).
float spread_degrees_of(const World& world, const VerbDefinition& definition) {
  const ProjectilePropertiesCE* props = projectile_props_ce(definition);
  const float spread_mult = props != nullptr ? props->spread_mult : 0.0f;
  const float spread =
      definition.equipment != nullptr ? stat(world, *definition.equipment, CeDefs::of(world.pack()).shot_spread) : 0.0f;
  return spread * spread_mult;
}

float recoil_amount_of(const World& world, const VerbDefinition& definition) {
  const VerbPropertiesCE& props = props_ce_of(definition);
  const ProjectilePropertiesCE* projectile = projectile_props_ce(definition);
  const CeDefs& defs = CeDefs::of(world.pack());
  const float equipment_term =
      definition.equipment != nullptr ? stat(world, *definition.equipment, defs.recoil_multiplier) - 1.0f : 0.0f;
  const float projectile_term = projectile != nullptr ? projectile->recoil_multiplier - 1.0f : 0.0f;
  const float offset = projectile != nullptr ? projectile->recoil_offset : 0.0f;
  float recoil =
      mathf::max(0.0f, verb_props_recoil_amount(definition) * (1.0f + equipment_term + projectile_term) + offset);
  if (props.use_equipment_stat_values && definition.equipment != nullptr) {
    const float modified = stat(world, *definition.equipment, defs.recoil);
    if (modified > 0.0f) recoil = modified;
  }
  return recoil;
}

// Verb_LaunchProjectileCE.ShotHeight (Verb_ShootCE's for an instant
// projectile that flies overhead): CollisionVertical(caster).shotHeight.
float shot_height_of(const World& world, const Thing& caster, const VerbDefinition& definition) {
  if (is_shoot_ce(definition)) {
    const ProjectilePropertiesCE& props = require_projectile_props_ce(definition);
    const ThingDef* projectile = projectile_def(definition);
    if (props.is_instant && projectile->projectile->fly_overhead) return 4.0f;
  }
  return collision_vertical(world, &caster).shot_height;
}

// Verb_LaunchProjectileCE.CompCharges: the EquipmentSource's, null without
// one.
const CompProperties_Charges* comp_charges(const VerbDefinition& definition) {
  return definition.equipment != nullptr ? definition.equipment->def->comp_properties<CompProperties_Charges>()
                                         : nullptr;
}

// CompCharges.GetChargeBracket: the first charge speed whose arc at
// MaxRangeAngle (45 degrees) reaches the range (CE_Utility.MaxProjectileRange),
// as (speed, that reach); none when no charge reaches it (an empty list also
// logs an error in the game).
std::optional<Vector2> charge_bracket(const CompProperties_Charges& charges, float range, float shot_height,
                                      float gravity_per_width) {
  const float max_range_angle = mathf::kDeg2Rad * 45.0f;
  for (const int speed : charges.charge_speeds) {
    const float reach = max_projectile_range(shot_height, static_cast<float>(speed), max_range_angle, gravity_per_width);
    if (range <= reach) return Vector2(static_cast<float>(speed), reach);
  }
  return std::nullopt;
}

// Verb_LaunchProjectileCE.ShotSpeed: with CompCharges, the speed of the charge
// bracket for the distance to the verb's current target, kept in the verb's
// shotSpeed (which holds the last one when no charge reaches); otherwise the
// projectile's speed. A verb the sim has not made yet is a fresh one: its
// current target is invalid, which no charge reaches, and shotSpeed is -1.
float shot_speed_of(const World& world, const Thing& caster, const VerbDefinition& definition) {
  if (const CompProperties_Charges* charges = comp_charges(definition)) {
    const VerbInstance* verb = detail::find_verb_instance(caster, definition.ref);
    if (verb == nullptr || !verb->ce.has_value()) return -1.0f;
    const float range = (verb->current_target.cell_of() - caster.position).length_horizontal();
    if (const std::optional<Vector2> bracket =
            charge_bracket(*charges, range, shot_height_of(world, caster, definition),
                           gravity_per_width(require_projectile_props_ce(definition)))) {
      verb->ce->shot_speed = bracket->x;
    }
    return verb->ce->shot_speed;
  }
  const ThingDef* projectile = projectile_def(definition);
  return projectile->projectile->speed;
}

// Verb_LaunchProjectileCE.ShotSource: the caster's DrawPos at the shot height.
Vector3 shot_source_of(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const Vector3 pos = draw_pos(world, caster);
  return {pos.x, shot_height_of(world, caster, definition), pos.z};
}

// CE_Utility.GetLightingShift.
float lighting_shift(const World& world, const Thing& shooter_thing, float glow_at_target) {
  return mathf::max(
      (1.0f - glow_at_target) * (1.0f - stat(world, shooter_thing, CeDefs::of(world.pack()).night_vision_efficiency)),
      0.0f);
}

// The CE verb's state on its instance, made with the instance.
CeVerbState& ce_state(VerbInstance& verb) {
  if (!verb.ce.has_value()) throw std::logic_error("the verb instance has no Combat Extended state");
  return *verb.ce;
}

// ---- ShiftVecReport ------------------------------------------------------------

// CE_Utility.GenRandInCircle: two draws, the angle then the range, in double.
Vector2 gen_rand_in_circle(float radius, Rand& rand) {
  const double angle = static_cast<double>(rand.value()) * 3.141592653589793 * 2.0;
  const double range = static_cast<double>(rand.value()) * static_cast<double>(radius);
  return {static_cast<float>(range * std::cos(angle)), static_cast<float>(range * std::sin(angle))};
}

// Rand.InsideUnitCircle: Value * 2 - 1 for x and y until the point falls in
// the unit circle.
Vector2 inside_unit_circle(Rand& rand) {
  Vector2 result;
  do {
    result = Vector2(rand.value() - 0.5f, rand.value() - 0.5f) * 2.0f;
  } while (result.sqr_magnitude() > 1.0f);
  return result;
}

// ShiftVecReport.targetIsMoving.
bool target_is_moving(const ShiftVecReport& report) {
  const Pawn* pawn = target_pawn(report.target);
  return pawn != nullptr && pawn->spawned && pawn->pather.moving && !pawn->combat.stunner.stunned();
}

// CE_Utility.GetMoveSpeed: the pawn's speed in cells per second from its
// MoveSpeed stat, the path cost of its next cell and its job's locomotion
// urgency, 0 when it does not move. Building.PathWalkCostFor has no vanilla
// override the sim models, so an edifice adds 0.
float get_move_speed(const World& world, const Pawn& pawn) {
  if (!pawn.pather.moving) return 0.0f;
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  float move_per_tick = 60.0f / require_stats(world).stat_value(pawn, defs.move_speed, false);
  move_per_tick += static_cast<float>(world.map().pathing().for_pawn(&pawn).path_grid.calculated_cost_at(
      pawn.pather.next_cell, false, pawn.position));
  if (pawn.ai.cur_job.has_value()) {
    switch (pawn.ai.cur_job->locomotion_urgency) {
      case LocomotionUrgency::Amble:
        move_per_tick *= 3.0f;
        if (move_per_tick < 60.0f) move_per_tick = 60.0f;
        break;
      case LocomotionUrgency::Walk:
        move_per_tick *= 2.0f;
        if (move_per_tick < 50.0f) move_per_tick = 50.0f;
        break;
      case LocomotionUrgency::Jog:
      case LocomotionUrgency::None:
        break;
      case LocomotionUrgency::Sprint:
        move_per_tick = static_cast<float>(mathf::round_to_int(move_per_tick * 0.75f));
        break;
    }
  }
  return 60.0f / move_per_tick;
}

// ShiftVecReport.leadDist.
float lead_dist(const World& world, const ShiftVecReport& report) {
  if (!target_is_moving(report)) return 0.0f;
  return get_move_speed(world, *target_pawn(report.target)) * (report.shot_dist / report.shot_speed);
}

// ShiftVecReport.leadShift.
float lead_shift(const World& world, const ShiftVecReport& report) {
  const float lead = lead_dist(world, report);
  const float blind_or_lit = report.blind_firing ? 1.0f : report.lighting_shift;
  return lead * mathf::min(report.accuracy_factor() * 0.25f, 2.5f) +
         mathf::min(blind_or_lit * lighting_range_multiplier(report.shot_dist) * lead * 0.25f,
                    report.blind_firing ? 100.0f : 2.0f) +
         mathf::min((report.blind_firing ? 0.0f : report.smoke_density) * 0.5f, 2.0f);
}

// ShiftVecReport.PredictPawnPos: the pawn's draw position t seconds on along
// its heading to its next cell.
Vector3 predict_pawn_pos(const World& world, const Pawn& pawn, float t) {
  Vector3 pos = draw_pos(world, pawn);
  pos.y = 0.0f;
  if (!pawn.pather.moving || t <= 0.0f) return pos;
  Vector3 next = pawn.pather.next_cell.to_vector3_shifted();
  next.y = 0.0f;
  Vector3 heading = next - pos;
  if (heading.sqr_magnitude() < 1e-6f) {
    heading = (pawn.pather.next_cell - pawn.position).to_vector3();
    heading.y = 0.0f;
  }
  if (heading.sqr_magnitude() < 1e-6f) return pos;
  const float travel = get_move_speed(world, pawn) * t;
  return pos + heading.normalized() * travel;
}

// ShiftVecReport.GetRandLeadVec: the moving target's predicted offset over the
// flight time, refined twice, with Rand.Range(-leadShift, leadShift) on its
// length.
Vector2 rand_lead_vec(const World& world, const ShiftVecReport& report, Rand& rand) {
  if (report.blind_firing || !target_is_moving(report)) return {};
  const Pawn& pawn = *target_pawn(report.target);
  float t = report.shot_speed > 0.0f ? report.shot_dist / report.shot_speed : 0.0f;
  Vector3 predicted = predict_pawn_pos(world, pawn, t);
  for (int i = 0; i < 2 && report.shot_speed > 0.0f; ++i) {
    predicted = predict_pawn_pos(world, pawn, t);
    t = (Vector2(predicted.x, predicted.z) - report.shot_source).magnitude() / report.shot_speed;
  }
  const Vector3 current = draw_pos(world, pawn);
  Vector3 delta = predicted - current;
  delta.y = 0.0f;
  Vector3 dir = delta;
  if (dir.sqr_magnitude() < 1e-6f) {
    dir = (pawn.pather.next_cell - pawn.position).to_vector3();
    dir.y = 0.0f;
  }
  if (dir.sqr_magnitude() < 1e-6f) return {};
  const float shift = lead_shift(world, report);
  const float magnitude = delta.magnitude() + rand.range(-shift, shift);
  const Vector3 move = dir.normalized() * magnitude;
  return {move.x, move.z};
}

// ---- GenSightCE -------------------------------------------------------------------

// A cell GenSightCE.PointsOnLineOfSight yields with the y it gives it: the
// truncated height of the walk for the cells after the first, which the
// game's IntVec3 equality compares.
struct LosPoint {
  Cell cell;
  int y = 0;
};

bool nearly_equal(float a, float b) {
  if (a == b) return true;
  return mathf::abs(a - b) < 0.0001f;
}

bool position_within_vector(Vector3 current, Vector3 end, int step_x, int step_z) {
  if ((step_x > 0 && current.x >= end.x) || (step_x < 0 && current.x <= end.x)) return false;
  if ((step_z > 0 && current.z >= end.z) || (step_z < 0 && current.z <= end.z)) return false;
  return true;
}

double distance_sqr(Vector3 a, Vector3 b) {
  const double dx = static_cast<double>(b.x - a.x);
  const double dz = static_cast<double>(b.z - a.z);
  return dx * dx + dz * dz;
}

// GenSightCE.PointsOnLineOfSight(Vector3, Vector3) with its y components.
std::vector<LosPoint> los_points(Vector3 start, Vector3 end) {
  std::vector<LosPoint> points;
  if (start.x == end.x || start.z == end.z) {
    // PointsOnStraightLineOfSight: the start's cell, then one step of x or z
    // at a time through the end, truncating the walked coordinate.
    Cell current = start.to_cell();
    if (start.x == end.x) {
      const int step = end.z - start.z >= 0.0f ? 1 : -1;
      for (float z = start.z; step > 0 ? z <= end.z : z >= end.z; z += static_cast<float>(step)) {
        current.z = static_cast<int>(z);
        points.push_back({current, 0});
      }
    } else {
      const int step = end.x - start.x >= 0.0f ? 1 : -1;
      for (float x = start.x; step > 0 ? x <= end.x : x >= end.x; x += static_cast<float>(step)) {
        current.x = static_cast<int>(x);
        points.push_back({current, 0});
      }
    }
    return points;
  }
  const Vector3 ray = end - start;
  Vector3 current = start;
  const int step_x = ray.x >= 0.0f ? 1 : -1;
  const int step_z = ray.z >= 0.0f ? 1 : -1;
  const float xz_ratio = ray.x / ray.z;
  points.push_back({start.to_cell(), 0});
  while (position_within_vector(current, end, step_x, step_z)) {
    float next_x_distance = static_cast<float>(step_x);
    const float x_fraction = std::fmod(current.x, 1.0f);
    if (!nearly_equal(x_fraction, 0.0f) && !nearly_equal(mathf::abs(x_fraction), 1.0f)) {
      next_x_distance = (x_fraction >= 0.5f ? 1.0f - x_fraction : x_fraction) * static_cast<float>(step_x);
    }
    const Vector3 next_x(current.x + next_x_distance, current.y, current.z + next_x_distance / xz_ratio);
    float next_z_distance = static_cast<float>(step_z);
    const float z_fraction = std::fmod(current.z, 1.0f);
    if (!nearly_equal(z_fraction, 0.0f) && !nearly_equal(mathf::abs(z_fraction), 1.0f)) {
      next_z_distance = (z_fraction >= 0.5f ? 1.0f - z_fraction : z_fraction) * static_cast<float>(step_z);
    }
    const Vector3 next_z(current.x + next_z_distance * xz_ratio, current.y, current.z + next_z_distance);
    current = distance_sqr(current, next_x) < distance_sqr(current, next_z) ? next_x : next_z;
    if (!position_within_vector(current, end, step_x, step_z)) continue;
    const float nudge_x = 0.0001f * static_cast<float>(step_x);
    const float nudge_z = 0.0001f * static_cast<float>(step_z);
    const int y = static_cast<int>(current.y);
    const int x = static_cast<int>(current.x + nudge_x);
    const int z = static_cast<int>(current.z + nudge_z);
    points.push_back({Cell(x, z), y});
    if (nearly_equal(current.x, static_cast<float>(mathf::round_to_int(current.x))) &&
        nearly_equal(current.z, static_cast<float>(mathf::round_to_int(current.z)))) {
      points.push_back({Cell(static_cast<int>(current.x + nudge_x - static_cast<float>(step_x)), z), y});
      points.push_back({Cell(x, static_cast<int>(current.z + nudge_z - static_cast<float>(step_z))), y});
    }
  }
  return points;
}

// ---- Cover, height and line of fire ------------------------------------------------

// The cover and smoke on the near half of the line from the target to the
// caster (Verb_LaunchProjectileCE.GetHighestCoverAndSmokeForTarget).
// GetHighestCoverAndSmokeForTarget with the caster at root and the target at
// target_cell. On its own cell the caster is a pawn on the line like any (an
// instant round's line reaches it); placed elsewhere it is not where it
// stands, so it is no cover there.
CoverAndSmoke cover_and_smoke_from(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                                   LocalTarget target, Cell target_cell) {
  CoverAndSmoke result;
  const Map& map = world.map();
  const Thing* target_thing = target.thing;
  // GenSightCE.AllPointsOnLineOfSight: GenSight.PointsOnLineOfSight.
  const std::vector<Cell> cells = gen_sight::points_on_line_of_sight(target_cell, root);
  if (cells.size() < 3) return result;
  const ProjectilePropertiesCE* props = projectile_props_ce(definition);
  const bool instant = props != nullptr && props->is_instant;
  const std::size_t end = instant ? cells.size() : cells.size() / 2;
  float highest = 0.0f;
  for (std::size_t i = 0; i < end; ++i) {
    const Cell cell = cells[i];
    if (!cell.in_bounds(map.size())) continue;
    if (cell.adjacent_to_8way(root)) continue;
    if (map.gas_grid().any_gas(cell, GasType::BlindSmoke)) result.smoke_density += kBlindingGasAccuracyPenalty;
    if (!result.roofed) result.roofed = map.roof_grid().roof_at(cell) != nullptr;
    if (!instant && i > cells.size() / 2) continue;
    Thing* pawn = gen_grid::get_first_pawn(cell, map);
    Thing* cover = pawn == nullptr ? gen_grid::get_cover(cell, map) : pawn;
    if (cover != nullptr && cover != target_thing && (cover != &caster || root == caster.position) &&
        cover->def->fillage() == FillCategory::Partial && !is_plant(*cover) && !is_a(*cover, "Building_TrapExplosive")) {
      const float height = collision_vertical(world, cover).max();
      if (result.cover == nullptr || highest < height) {
        result.cover = cover;
        highest = height;
      }
    }
  }
  return result;
}

CoverAndSmoke cover_and_smoke(const World& world, const Thing& caster, const VerbDefinition& definition,
                              LocalTarget target) {
  return cover_and_smoke_from(world, caster, definition, caster.position, target, target.cell_of());
}

// Verb_LaunchProjectileCE.AdjustShotHeight: a shooter below the visible part
// of the target rises to its centre (no higher than its own top) and returns
// the angle that takes off the shot.
float adjust_shot_height(const World& world, const Thing& caster, const VerbDefinition& definition,
                         const Thing& target, float& shot_height) {
  const CoverAndSmoke cover = cover_and_smoke(world, caster, definition, LocalTarget(const_cast<Thing*>(&target)));
  const float shooter_height = bounds_for(world, &caster).max().y;
  const float cover_height = bounds_for(world, cover.cover).max().y;
  float visible_center = (bounds_for(world, &target).max().y - cover_height) / 2.0f + cover_height;
  if (visible_center > shot_height) {
    if (visible_center > shooter_height) visible_center = shooter_height;
    const float distance = target.position.distance_to(caster.position);
    const float triangle_height = visible_center - shot_height;
    const float wobble = -mathf::atan2(triangle_height, distance);
    shot_height = visible_center;
    return wobble;
  }
  return 0.0f;
}

// Verb_LaunchProjectileCE.CanHitCellFromCellIgnoringRange.
bool can_hit_cell_from_cell(const World& world, const Thing& caster, const VerbDefinition& definition,
                            Vector3 shot_source, Cell target_loc, const Thing* target_thing) {
  const VerbProperties& verb = *definition.properties;
  const Map& map = world.map();
  if (verb.must_cast_on_open_ground &&
      (!gen_grid::standable(target_loc, map) || map.thing_grid().cell_contains(target_loc, ThingCategory::Pawn))) {
    return false;
  }
  if (!verb.require_line_of_sight) return true;
  Vector3 target_pos;
  if (target_thing != nullptr) {
    float shot_height = shot_source.y;
    static_cast<void>(adjust_shot_height(world, caster, definition, *target_thing, shot_height));
    shot_source.y = shot_height;
    const Vector3 draw = draw_pos(world, *target_thing);
    // A pawn adds its PawnLeaner.LeanOffset * 0.6, which the sim does not
    // model (0: docs/ARCHITECTURE.md, Combat Extended shooting, Approximations).
    target_pos = Vector3(draw.x, collision_vertical(world, target_thing).max(), draw.z);
  } else {
    target_pos = target_loc.to_vector3_shifted();
  }
  const Ray shot_line(shot_source, target_pos - shot_source);
  const bool suppressing = suppress_fire(definition);
  const Pawn* shooter = shooter_pawn(world, caster);
  const VerbPropertiesCE& props = props_ce_of(definition);
  const auto can_shoot_through = [&](Cell cell) {
    if (highest_cover_at(world, cell) < shot_source.y) return true;
    Thing* first_pawn = gen_grid::get_first_pawn(cell, map);
    const Thing* cover = first_pawn != nullptr ? first_pawn : gen_grid::get_cover(cell, map);
    if (cover == nullptr || cover == shooter || cover == &caster || cover == target_thing || is_plant(*cover)) {
      return true;
    }
    const Pawn* cover_pawn = as_pawn(*cover);
    if (cover_pawn != nullptr && hostile_to(world, *cover, caster)) return true;
    // The shooter does not fire past a standing friend or ally, unless the
    // friend is beside it (over the shoulder).
    if (cover_pawn != nullptr && !cover_pawn->downed() && cover_pawn->faction != kNoFaction && shooter != nullptr &&
        shooter->faction != kNoFaction && !gen_adj::adjacent_to_8way_or_inside(*cover_pawn, caster)) {
      const Faction* shooter_faction = world.find_faction(shooter->faction);
      const Faction* cover_faction = world.find_faction(cover_pawn->faction);
      if (shooter->faction == cover_pawn->faction ||
          relation_kind_with(*shooter_faction, *cover_faction) == FactionRelationKind::Ally) {
        return false;
      }
    }
    if ((props.ignore_partial_los_blocker || suppressing) && cover->def->fillage() != FillCategory::Full) return true;
    const Bounds bounds = bounds_for(world, cover);
    // Adjacent partial cover: simplified for play, and never behind the shooter.
    if (cover->def->fillage() != FillCategory::Full && gen_adj::adjacent_to_8way_or_inside(*cover, caster)) {
      const float cell_target_dist = cell.distance_to(target_loc);
      const float shot_target_dist = shot_source.to_cell().distance_to(target_loc);
      if (shot_target_dist > cell_target_dist) return cover_pawn != nullptr || bounds.size().y < shot_source.y;
    }
    float distance = 0.0f;
    return !bounds.intersect_ray(shot_line, distance);
  };
  const Cell source_cell = shot_source.to_cell();
  for (const LosPoint& point : los_points(shot_source, target_loc.to_vector3_shifted())) {
    // IntVec3 equality compares y as well, which the walk's later cells carry.
    const bool is_source = point.y == 0 && point.cell == source_cell;
    const bool is_target = point.y == 0 && point.cell == target_loc;
    if (!is_source && !is_target && !can_shoot_through(point.cell)) return false;
  }
  return true;
}

// Verb_LaunchProjectileCE.CanHitFromCellIgnoringRange(Vector3, ...).
bool can_hit_from_shot_source(const World& world, const Thing& caster, const VerbDefinition& definition,
                              Vector3 shot_source, LocalTarget target, Cell& good_dest) {
  if (target.thing != nullptr && target.thing->map != caster.map) {
    good_dest = Cell::invalid();
    return false;
  }
  if (can_hit_cell_from_cell(world, caster, definition, shot_source, target.cell_of(), target.thing)) {
    good_dest = target.cell_of();
    return true;
  }
  good_dest = Cell::invalid();
  return false;
}

// Verse.Verb.OutOfRange with the CE verb's EffectiveRange.
bool out_of_range(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                  LocalTarget target, CellRect occupied) {
  const float min_range = detail::effective_min_range(world, caster, definition, target);
  const float range = ce::effective_range(world, caster, definition);
  const float distance_squared = occupied.closest_dist_squared_to(root);
  return distance_squared > range * range || distance_squared < min_range * min_range;
}

// Verb_LaunchProjectileCE.GetTargetHeight: the height the shot aims at,
// above the cover, at the centre of mass, the head or the legs of a pawn by
// the shooter's skill and the target's armor; suppressing is whether the gun
// fires suppressively (CompFireModes.CurrentAimMode's SuppressFire, the
// cast's; an observer asks for a mode).
// The victim's CollisionVertical is its own unless given (an observer's
// target standing where it is not).
float target_height_for(const World& world, const Thing& caster, const VerbDefinition& definition,
                        LocalTarget current_target, const Thing* cover, bool roofed, bool suppressing,
                        const CollisionVertical* victim_vertical = nullptr) {
  const FloatRange cover_range = collision_vertical(world, cover).height_range;
  const ThingDef* projectile = projectile_def(definition);
  if (projectile->projectile->fly_overhead) return cover_range.max;
  const CollisionVertical victim =
      victim_vertical != nullptr ? *victim_vertical : collision_vertical(world, current_target.thing);
  FloatRange range = victim.height_range;
  const FireModesState* modes = fire_modes(definition);
  if (range.min < cover_range.max) {
    range.min = cover_range.max;
    if (range.max <= cover_range.max && (suppressing || props_ce_of(definition).ignore_partial_los_blocker)) {
      range.max = cover_range.max * 2.0f;
    }
  } else if (const Pawn* victim_pawn = target_pawn(current_target)) {
    range.min = victim.bottom_height();
    range.max = victim.middle_height();
    const bool appropriate_aim_mode = !suppressing;
    // ShootingAccuracy's getter sets isTurretMannable before the `|` reads it.
    const float accuracy = shooting_accuracy_of(world, caster);
    const Building* building = as_building(caster);
    const bool turret_mannable = building != nullptr && building->mannable.has_value();
    const bool accurate = accuracy >= 2.45f || turret_mannable;
    if (accurate) {
      const Pawn* caster_pawn = as_pawn(caster);
      const FactionId shooter_faction = caster_pawn != nullptr ? caster_pawn->faction : caster.faction;
      const Faction* player = world.player_faction();
      const bool player_shooter = player != nullptr && shooter_faction == player->id;
      if (player_shooter && (modes == nullptr || modes->target_mode != TargettingMode::Automatic)) {
        if (appropriate_aim_mode) {
          if (modes != nullptr && modes->target_mode == TargettingMode::Head) {
            range.min = victim.middle_height();
            range.max = victim.max();
          } else if (modes != nullptr && modes->target_mode == TargettingMode::Legs) {
            range.min = victim.min();
            range.max = victim.bottom_height();
          } else {
            range.min = victim.bottom_height();
            range.max = victim.middle_height();
          }
        }
      } else if (race_props(*victim_pawn).humanlike()) {
        if (appropriate_aim_mode) {
          const StatDef& armor_sharp = stats::StatDefOf::of(world.pack()).armor_rating_sharp;
          const std::vector<const BodyPartRecord*> parts = health::not_missing_parts(*victim_pawn);
          const BodyPartRecord* torso = nullptr;
          for (const BodyPartRecord* part : parts) {
            if (part->is_core_part()) {
              torso = part;
              break;
            }
          }
          if (torso == nullptr) throw std::logic_error(describe(*victim_pawn) + " has no core part");
          const auto named = [&](std::string_view name) {
            for (const BodyPartRecord* part : parts) {
              if (part->def->def_name == name) return part;
            }
            return torso;
          };
          const BodyPartRecord* head = named("Head");
          const BodyPartRecord* leg = named("Leg");
          const auto covers = [](const Thing& apparel, const BodyPartRecord& part) {
            for (const BodyPartGroupDef* group : part.groups) {
              const std::vector<const BodyPartGroupDef*>& groups = apparel.def->apparel->body_part_groups;
              if (std::ranges::find(groups, group) != groups.end()) return true;
            }
            return false;
          };
          // MaxByWithFallback over the worn apparel covering the part, by its
          // ArmorRating_Sharp: the first maximum, null without one.
          const auto best_armor = [&](const BodyPartRecord& part) -> const Thing* {
            const Thing* best = nullptr;
            float best_rating = 0.0f;
            for (const Thing* apparel : victim_pawn->apparel) {
              if (!covers(*apparel, part)) continue;
              const float rating = stat(world, *apparel, armor_sharp);
              if (best == nullptr || rating > best_rating) {
                best = apparel;
                best_rating = rating;
              }
            }
            return best;
          };
          const auto rating_or = [&](const Thing* apparel, float fallback) {
            return apparel != nullptr ? stat(world, *apparel, armor_sharp) : fallback;
          };
          const Thing* torso_armor = best_armor(*torso);
          const Thing* helmet = best_armor(*head);
          const Thing* leg_armor = best_armor(*leg);
          const float penetration = require_projectile_props_ce(definition).armor_penetration_sharp;
          const Thing* targeted = torso_armor;
          const bool torso_stronger = rating_or(torso_armor, 0.1f) >= rating_or(helmet, 0.0f);
          const bool pierces_torso = penetration >= rating_or(torso_armor, 0.1f);
          if (torso_stronger && !pierces_torso) targeted = helmet;
          const bool legs_weaker = rating_or(targeted, 0.0f) >= rating_or(leg_armor, 0.0f) + 4.0f;
          const bool pierces_helmet = penetration >= rating_or(helmet, 0.1f);
          if (legs_weaker && !pierces_helmet && !pierces_torso) targeted = leg_armor;
          // With no helmet, a null target armor is the helmet's and aims high.
          if (targeted == helmet) {
            range.min = victim.middle_height();
            range.max = victim.max();
          } else if (targeted == leg_armor) {
            range.min = victim.min();
            range.max = victim.bottom_height();
          }
        } else {
          range.min = victim.middle_height();
          range.max = victim.max();
        }
      }
    }
  }
  // FloatRange.Average: (min + max) / 2.
  float height = (range.min + range.max) / 2.0f;
  if (const ProjectilePropertiesCE* props = projectile_props_ce(definition)) height += props->aim_height_offset;
  if (height > kWallCollisionHeight && roofed) height = kWallCollisionHeight;
  return height;
}

// ---- Shot mechanics ---------------------------------------------------------------

// Verb_LaunchProjectileCE.GetSwayVec: the sway's phase by TicksAbs (TicksGame
// in the sim) plus the shooter's id.
void sway_vec(const World& world, const Thing& caster, const VerbDefinition& definition, float& rotation,
              float& angle) {
  const float ticks = static_cast<float>(world.tick() + static_cast<int>(shooter(world, caster).id));
  const float amplitude = sway_amplitude_of(world, caster, definition);
  rotation += amplitude * mathf::sin(ticks * 0.022f);
  angle += mathf::kDeg2Rad * 0.25f * amplitude * mathf::sin(ticks * 0.0165f);
}

// Verb_LaunchProjectileCE.GetRecoilVec.
void recoil_vec(const World& world, const Thing& caster, const VerbDefinition& definition, CeVerbState& ce,
                float& rotation, float& angle, Rand& rand) {
  const float recoil = recoil_amount_of(world, definition);
  const float max_x = recoil * 0.5f;
  const float min_x = -max_x;
  const float max_y = recoil;
  const float min_y = -recoil / 3.0f;
  const float accuracy = shooting_accuracy_of(world, caster);
  const float magnitude =
      ce.num_shots_fired == 0
          ? 0.0f
          : mathf::pow(5.0f - accuracy, static_cast<float>(std::min(10, ce.num_shots_fired)) / 6.25f);
  const float next_magnitude =
      mathf::pow(5.0f - accuracy, static_cast<float>(std::min(10, ce.num_shots_fired + 1)) / 6.25f);
  rotation += magnitude * rand.range(min_x, max_x);
  const float trd = rand.range(min_y, max_y);
  angle += magnitude * mathf::kDeg2Rad * trd;
  ce.last_recoil_deg += next_magnitude * trd;
}

// Verb_LaunchProjectileCE.LockRotationAndAngle: mid-burst without a retarget.
bool lock_rotation_and_angle(const CeVerbState& ce) { return !ce.did_retarget && ce.num_shots_fired > 0; }

// Verb_LaunchProjectileCE.ShiftTarget(report, v, out targetHeight,
// calculateMechanicalOnly, isInstant): the aim point and the shot's angle and
// rotation for one pellet.
float shift_target(const World& world, const Thing& caster, const VerbDefinition& definition, VerbInstance& verb,
                   ShiftVecReport& report, Vector3 v, bool mechanical_only, bool instant, Rand& rand) {
  CeVerbState& ce = ce_state(verb);
  float target_height = 0.0f;
  if (!mechanical_only) {
    const Vector3 u = draw_pos(world, caster);
    ce.source_loc = Vector2(u.x, u.z);
    if (ce.num_shots_fired == 0) {
      // ShiftVecReport.GetRandDist: the burst's range estimate.
      const float shift = report.dist_shift();
      ce.estimated_targ_dist = report.shot_dist + rand.range(-shift, shift);
    }
    ce.new_target_loc = Vector2(v.x, v.z);
    // ShiftVecReport.GetRandCircularVec.
    ce.new_target_loc =
        ce.new_target_loc +
        gen_rand_in_circle(report.visibility_shift() + report.circular_miss_radius + report.indirect_fire_shift, rand);
    ce.new_target_loc = ce.source_loc + (ce.new_target_loc - ce.source_loc).normalized() * ce.estimated_targ_dist;
    if (!instant) ce.new_target_loc = ce.new_target_loc + rand_lead_vec(world, report, rand);
    ce.rotation_degrees = 0.0f;
    ce.angle_radians = 0.0f;
    sway_vec(world, caster, definition, ce.rotation_degrees, ce.angle_radians);
    recoil_vec(world, caster, definition, ce, ce.rotation_degrees, ce.angle_radians, rand);
    target_height = target_height_for(world, caster, definition, verb.current_target, report.cover, report.roofed,
                                      suppress_fire(definition));
    report.target_height = target_height;
    if (!lock_rotation_and_angle(ce)) {
      Vector3 source = u;
      source.y = shot_height_of(world, caster, definition);
      Vector3 target = ce.new_target_loc.to_vector3();
      target.y = target_height;
      ce.last_shot_angle = ce::shot_angle(*projectile_def(definition)->projectile, source, target,
                                          shot_speed_of(world, caster, definition));
    }
    ce.angle_radians += ce.last_shot_angle;
  }
  const ProjectilePropertiesCE& props = require_projectile_props_ce(definition);
  // ShiftVecReport.GetRandSpreadVec: Rand.InsideUnitCircle * spreadDegrees.
  const Vector2 spread =
      props.is_instant && props.damage_falloff ? Vector2() : inside_unit_circle(rand) * report.spread_degrees;
  if (!lock_rotation_and_angle(ce)) {
    ce.last_shot_rotation = ce::shot_rotation(draw_pos(world, caster), ce.new_target_loc.to_vector3());
  }
  ce.shot_rotation = std::fmod(ce.last_shot_rotation + ce.rotation_degrees + spread.x, 360.0f);
  ce.shot_angle = ce.angle_radians + spread.y * mathf::kDeg2Rad;
  ce.distance = (ce.new_target_loc - ce.source_loc).magnitude();
  // IncrementBarrelCount: no weapon of the pack has a MultiBarrelExtension,
  // so the barrel offset is zero.
  ++ce.multi_barrel_index;
  return target_height;
}

// Verb_LaunchProjectileCE.GetMinCollisionDistance.
float min_collision_distance(float target_distance) {
  constexpr float kShortRange = 1.5f;
  constexpr float kLongRangeMultiplier = 0.2f;
  if (target_distance <= kShortRange / kLongRangeMultiplier) return mathf::min(kShortRange, target_distance * 0.75f);
  return target_distance * kLongRangeMultiplier;
}

// Verb_LaunchProjectileCE.resetRetarget.
void reset_retarget(CeVerbState& ce) {
  ce.shooting_at_downed = false;
  ce.last_target = LocalTarget::invalid();
  ce.last_target_pos = Cell::invalid();
  ce.has_last_shoot_line = false;
  ce.repeating = false;
  ce.stored_shot_reduction.reset();
  ce.did_retarget = false;
}

// Verb_LaunchProjectileCE.Retarget: mid-burst, a shooter whose pawn target
// went down or out of sight switches to a hostile pawn of the target's
// faction near the line to its last position (Settings.midBurstRetarget is on
// by default).
bool retarget(World& world, Thing& caster, const VerbDefinition& definition, VerbInstance& verb) {
  CeVerbState& ce = ce_state(verb);
  if (!ce.do_retarget) return false;
  ce.do_retarget = false;
  if (!detail::same_target(verb.current_target, ce.last_target)) {
    ce.last_target = verb.current_target;
    ce.last_target_pos = verb.current_target.cell_of();
    const Pawn* pawn = target_pawn(verb.current_target);
    ce.shooting_at_downed = pawn == nullptr || pawn->downed();
    return false;
  }
  if (ce.shooting_at_downed) return false;
  const Map& map = world.map();
  const VerbProperties& props = *definition.properties;
  Cell unused;
  const Pawn* current = target_pawn(verb.current_target);
  if (current == nullptr || current->downed() ||
      !can_hit_from_cell_ignoring_range(map, caster.position, verb.current_target, props, unused)) {
    const ThingsTracker* tracker = map.things_tracker();
    if (tracker == nullptr) throw std::logic_error("Combat Extended's ThingsTracker is missing from the map");
    Pawn* new_target = nullptr;
    for (Thing* thing : tracker->pawns_near_segment(caster.position, ce.last_target_pos, 3.0f, false, true)) {
      Pawn* candidate = as_pawn(*thing);
      if (candidate == nullptr) continue;
      const FactionId current_faction = current != nullptr ? current->faction : kNoFaction;
      if (candidate->faction != current_faction) continue;
      // In CE 1.6 Retarget() calls possibleTarget.Faction.HostileTo(caster.Faction);
      // for factionless manhunting animals, check pawn-level hostility instead of throwing.
      const bool hostile = candidate->faction != kNoFaction
                               ? hostile_to(world.find_faction(candidate->faction), world.find_faction(caster.faction))
                               : hostile_to(world, *candidate, caster);
      if (!hostile) continue;
      if (candidate->downed()) continue;
      if (!can_hit_from_cell_ignoring_range(map, caster.position, LocalTarget(candidate), props, unused)) continue;
      new_target = candidate;
      break;
    }
    if (new_target != nullptr) {
      verb.current_target = LocalTarget(new_target);
      ce.last_target = verb.current_target;
      ce.last_target_pos = verb.current_target.cell_of();
      ce.shooting_at_downed = false;
      // A Building_TurretGunCE turns its top to the new target (drawing only).
      return true;
    }
    ce.shooting_at_downed = true;
    return false;
  }
  return false;
}

// Verb_LaunchProjectileCE.KeepBurstOnNoShootLine.
bool keep_burst_on_no_shoot_line(const Thing& caster, const VerbDefinition& definition, VerbInstance& verb,
                                 bool suppressing, ShootLine& line) {
  CeVerbState& ce = ce_state(verb);
  if (!ce.has_last_shoot_line) {
    line = ShootLine{};
    return false;
  }
  line = ShootLine{ce.last_shoot_line_source, ce.last_shoot_line_dest};
  if (lock_rotation_and_angle(ce)) {
    if (props_ce_of(definition).interruptible_burst && !suppressing) return false;
    verb.current_target = LocalTarget(ce.last_target_pos);
    return true;
  }
  if (!suppressing) return false;
  const LocalTarget target = verb.current_target;
  if (!target.is_valid() || (target.thing != nullptr && target.thing->destroyed)) return false;
  line = ShootLine{caster.position, target.cell_of()};
  ce.has_last_shoot_line = true;
  ce.last_shoot_line_source = line.source;
  ce.last_shoot_line_dest = line.dest;
  return true;
}

}  // namespace

void self_consume(World& world, const Thing& caster, const detail::VerbDefinition& definition, bool destroy_weapon) {
  const Pawn* shooter = shooter_pawn(world, caster);
  Pawn* pawn = shooter != nullptr ? as_pawn(*world.find(shooter->id)) : nullptr;
  const bool inventory = pawn != nullptr && has_inventory(*pawn);
  const ThingDef* used = definition.equipment != nullptr ? definition.equipment->def : nullptr;
  if (destroy_weapon && definition.equipment != nullptr && !definition.equipment->destroyed) {
    destroy(world, *definition.equipment);
  }
  if (!inventory || cur_job_def(*pawn) == &CeAmmoDefOf::of(world.pack()).opportunistic_attack) return;
  for (Thing* gun : ranged_weapon_list(*pawn)) {
    if (gun->def == used) {
      try_switch_to_weapon(world, *pawn, *gun);
      return;
    }
  }
  switch_to_next_viable_weapon(world, *pawn, false, false);
}

namespace {

// Verb_ShootCE.RecalculateWarmupTicks: an aimed repeat shot at nearly the
// same bearing skips part of its warmup (Settings.fasterRepeatShots is on by
// default), unless the weapon's CompAmmoUser has no magazine.
void recalculate_warmup_ticks(World& world, Thing& caster, const VerbDefinition& definition, VerbInstance& verb) {
  if (!is_shoot_ce(definition)) return;
  if (const Thing* weapon = comp_ammo(definition); weapon != nullptr && !has_magazine(world, *weapon)) return;
  CeVerbState& ce = ce_state(verb);
  const Vector3 u = draw_pos(world, caster);
  // A pawn target adds its PawnLeaner.LeanOffset * 0.5, which is 0 in the sim.
  const Vector3 v = verb.current_target.thing != nullptr ? draw_pos(world, *verb.current_target.thing)
                                                         : verb.current_target.cell.to_vector3_shifted();
  const Vector3 d = v - u;
  const float new_shot_rotation = std::fmod(-90.0f + mathf::kRad2Deg * mathf::atan2(d.z, d.x), 360.0f);
  const float delta = mathf::abs(new_shot_rotation - ce.last_shot_rotation) + ce.last_recoil_deg;
  ce.last_recoil_deg = 0.0f;
  const float max_reduction =
      ce.stored_shot_reduction.has_value() ? *ce.stored_shot_reduction
                                           : (suppress_fire(definition) ? 0.1f : (ce.is_aiming ? 0.5f : 0.25f));
  const float reduction = mathf::max(max_reduction, delta / 45.0f);
  ce.stored_shot_reduction = reduction;
  if (reduction >= 1.0f) return;
  // BurstWarmupTicksLeft: a Building_TurretGunCE's burstWarmupTicksLeft (set
  // only while it is above 0), else the caster pawn's Stance_Warmup of this
  // verb (Verb.WarmupStance); the game logs an error for neither.
  if (Building* turret = as_building(caster); turret != nullptr && as_ce_turret(*turret) != nullptr) {
    int& left = turret->turret->burst_warmup_ticks_left;
    const int value = static_cast<int>(static_cast<float>(left) * reduction);
    if (left > 0) left = value;
    return;
  }
  Pawn* pawn = as_pawn(caster);
  if (pawn != nullptr && pawn->spawned && pawn->combat.stance.kind == StanceKind::Warmup &&
      pawn->combat.stance.verb == definition.ref) {
    pawn->combat.stance.ticks_left = static_cast<int>(static_cast<float>(pawn->combat.stance.ticks_left) * reduction);
  }
}

// Verb_LaunchProjectileCE.WarmupComplete after Verb_ShootCE's aim.
void launch_projectile_warmup_complete(World& world, Thing& caster, const VerbDefinition& definition) {
  VerbInstance& verb = detail::verb_instance(world, caster, definition.ref);
  CeVerbState& ce = ce_state(verb);
  ce.last_target = LocalTarget::invalid();
  const Pawn* pawn = shooter_pawn(world, caster);
  // ShooterPawn.pather is null once the pawn despawned (a jump started).
  if (pawn != nullptr && !pawn->spawned) return;
  if (pawn != nullptr && pawn->spawned && target_pawn(verb.current_target) != nullptr) {
    // The attack taunt's chance; the taunt itself is a mote.
    Rand rand = detail::open_stream(world, caster, rng::kCeWarmup);
    static_cast<void>(rand.chance(0.25f));
  }
  ce.num_shots_fired = 0;
  // Verse.Verb.WarmupComplete; the battle log entry is out of scope.
  verb.burst_shots_left = shots_per_burst(world, definition);
  verb.state = VerbState::Bursting;
  detail::try_cast_next_burst_shot(world, caster, definition.ref);
}

}  // namespace

// ---- ShiftVecReport ----------------------------------------------------------------

float ShiftVecReport::accuracy_factor() const { return (1.5f - aiming_accuracy) / sights_efficiency; }

float ShiftVecReport::environment_shift() const {
  return ((blind_firing ? 1.0f : lighting_shift) * 7.0f + weather_shift * 1.5f) * lighting_range_multiplier(shot_dist) +
         smoke_density;
}

float ShiftVecReport::visibility_shift() const {
  float se = sights_efficiency;
  if (se < 0.02f) se = 0.02f;
  return environment_shift() * (shot_dist / 50.0f / se) * (2.0f - aiming_accuracy);
}

float ShiftVecReport::dist_shift() const {
  return shot_dist * (shot_dist / mathf::max(max_range, 20.0f)) * mathf::min(accuracy_factor() * 0.5f, 0.8f);
}

float lighting_range_multiplier(float range) {
  static const SimpleCurve curve = SimpleCurve::sorted(
      {{5.0f, 0.05f}, {10.0f, 0.15f}, {22.0f, 0.475f}, {35.0f, 1.0f}, {60.0f, 1.2f}, {90.0f, 2.0f}});
  return curve.evaluate(range);
}

std::vector<Cell> points_on_line_of_sight_ce(Vector3 start, Vector3 end) {
  std::vector<Cell> cells;
  for (const LosPoint& point : los_points(start, end)) cells.push_back(point.cell);
  return cells;
}

// ---- The verb's members --------------------------------------------------------------

namespace {

// The CE launch verb of the caster the public members name.
VerbDefinition require_ce_verb(const World& world, const Thing& caster, VerbRef verb) {
  VerbDefinition definition = detail::require_verb(world, caster, verb);
  if (!definition.properties->is_ce_launch_verb()) {
    throw std::logic_error(definition.properties->verb_class + " of " + describe(caster) +
                           " is not a Combat Extended launch verb");
  }
  return definition;
}

// Verb_ShootMortarCE.GetMissRadiusForDist, with Verb_ShootFlareCE's
// MISSRADIUS_FACTOR (0.4): circularError times 1 - p up to half the reach and
// 0.5 + (p - 0.5) / 2 past it, p being the distance over the verb's range or,
// with CompCharges, over the reach of the distance's charge bracket.
float miss_radius_for_dist(const World& world, const Thing& caster, const VerbDefinition& definition,
                           float targ_dist) {
  float max_range = verb_props_range(definition);
  if (const CompProperties_Charges* charges = comp_charges(definition)) {
    if (const std::optional<Vector2> bracket =
            charge_bracket(*charges, targ_dist, shot_height_of(world, caster, definition),
                           gravity_per_width(require_projectile_props_ce(definition)))) {
      max_range = bracket->y;
    }
  }
  const float range_percent = targ_dist / max_range;
  const float factor = range_percent <= 0.5f ? 1.0f - range_percent : 0.5f + (range_percent - 0.5f) / 2.0f;
  const float radius = props_ce_of(definition).circular_error * factor;
  return definition.properties->verb_class == "Verb_ShootFlareCE" ? radius * 0.4f : radius;
}

// Verb_LaunchProjectileCE.ShiftVecReportFor(target, targetCell) with the
// caster at root, the sway given and the cover sought on the line to
// cover_cell (the cast's: the caster's cell, SwayAmplitude and the target's
// own cell, as GetHighestCoverAndSmokeForTarget reads target.Cell), with
// Verb_ShootMortarCE's override for its verbs and Verb_ShootFlareCE's: the
// miss radius for the distance, and a shot past 75 cells or without
// GenSight.LineOfSight (the first cell skipped) from root to the target's
// cell fires indirectly: indirectFirePenalty times the distance, with no
// weather or lighting shift. An ArtilleryMarker on the target (CE's
// binoculars, Verb_MarkForArtilleryCE) would lend its spotter's aim; the sim
// makes none. Verb_ShootFlareCE's one-target overload (the distance times
// 0.9) serves only the tooltip.
ShiftVecReport make_shift_vec_report_from(const World& world, const Thing& caster, const VerbDefinition& definition,
                                          Cell root, LocalTarget target, Cell target_cell, float sway_degrees,
                                          Cell cover_cell) {
  const Map& map = world.map();
  ShiftVecReport report;
  report.target = target;
  report.aiming_accuracy = aiming_accuracy_of(world, caster);
  report.sights_efficiency = sights_efficiency_of(world, definition);
  // CompUniqueWeapon.IgnoreAccuracyMaluses needs a weapon trait, which no
  // weapon has (docs/ARCHITECTURE.md, Combat Extended shooting, Deferred).
  const Pawn* pawn = shooter_pawn(world, caster);
  report.blind_firing = blind(world, pawn);
  if (report.blind_firing) report.sights_efficiency = 0.0f;
  report.shot_dist = (target_cell - root).length_horizontal();
  // Caster.TrueCenter(): the draw position on the caster's own cell.
  const Vector3 origin = root == caster.position ? draw_pos(world, caster) : root.to_vector3_shifted();
  report.shot_source = Vector2(origin.x, origin.z);
  report.max_range = ce::effective_range(world, caster, definition);
  report.lighting_shift = lighting_shift(world, shooter(world, caster), combat_glow_at_for(world, root, target_cell));
  if (!map.roof_grid().roofed(root) || !map.roof_grid().roofed(target_cell)) {
    report.weather_shift = 1.0f - map.conditions.weather_accuracy_multiplier;
  }
  report.shot_speed = shot_speed_of(world, caster, definition);
  report.sway_degrees = sway_degrees;
  report.spread_degrees = spread_degrees_of(world, definition);
  const CoverAndSmoke cover = cover_and_smoke_from(world, caster, definition, root, target, cover_cell);
  report.cover = cover.cover;
  report.smoke_density = cover.smoke_density;
  report.roofed = cover.roofed;
  if (is_mortar_verb(definition)) {
    report.circular_miss_radius = miss_radius_for_dist(world, caster, definition, report.shot_dist);
    if (report.shot_dist > 75.0f || !gen_sight::line_of_sight(root, target.cell_of(), map, true)) {
      report.indirect_fire_shift = props_ce_of(definition).indirect_fire_penalty * report.shot_dist;
      report.weather_shift = 0.0f;
      report.lighting_shift = 0.0f;
    }
  }
  return report;
}

ShiftVecReport make_shift_vec_report(const World& world, const Thing& caster, const VerbDefinition& definition,
                                     LocalTarget target, Cell target_cell) {
  return make_shift_vec_report_from(world, caster, definition, caster.position, target, target_cell,
                                    sway_amplitude_of(world, caster, definition), target.cell_of());
}

}  // namespace

float shooting_accuracy(const World& world, const Thing& caster, VerbRef verb) {
  static_cast<void>(require_ce_verb(world, caster, verb));
  return shooting_accuracy_of(world, caster);
}

float aiming_accuracy(const World& world, const Thing& caster, VerbRef verb) {
  static_cast<void>(require_ce_verb(world, caster, verb));
  return aiming_accuracy_of(world, caster);
}

float sights_efficiency(const World& world, const Thing& caster, VerbRef verb) {
  return sights_efficiency_of(world, require_ce_verb(world, caster, verb));
}

float sway_amplitude(const World& world, const Thing& caster, VerbRef verb) {
  return sway_amplitude_of(world, caster, require_ce_verb(world, caster, verb));
}

float recoil_amount(const World& world, const Thing& caster, VerbRef verb) {
  return recoil_amount_of(world, require_ce_verb(world, caster, verb));
}

float shot_height(const World& world, const Thing& caster, VerbRef verb) {
  return shot_height_of(world, caster, require_ce_verb(world, caster, verb));
}

int shots_per_burst(const World& world, const Thing& caster, VerbRef verb) {
  return shots_per_burst(world, require_ce_verb(world, caster, verb));
}

CoverAndSmoke highest_cover_and_smoke_for_target(const World& world, const Thing& caster, VerbRef verb,
                                                 LocalTarget target) {
  return cover_and_smoke(world, caster, require_ce_verb(world, caster, verb), target);
}

ShiftVecReport shift_vec_report_for(const World& world, const Thing& caster, VerbRef verb, LocalTarget target,
                                    Cell target_cell) {
  return make_shift_vec_report(world, caster, require_ce_verb(world, caster, verb), target, target_cell);
}

// ---- What CE expects of a shot ---------------------------------------------------------

namespace {

// The probability that a * sin(phase) + N(0, sigma) stays at or below t, the
// phase uniform: the sway's sine (an arcsine law of amplitude a) under the
// shot's other, normal-approximated errors. Gauss-Hermite over the normal
// (eight nodes) of the arcsine law's distribution function, which is
// continuous, so a narrow normal costs no accuracy.
float sine_plus_normal_cdf(float a, float sigma, float t) {
  const auto arcsine_cdf = [a](float x) {
    if (x <= -a) return 0.0f;
    if (x >= a) return 1.0f;
    return 0.5f + mathf::asin(x / a) / mathf::kPi;
  };
  const auto normal_cdf = [](float z) {
    return static_cast<float>(0.5 * std::erfc(-static_cast<double>(z) / 1.4142135623730951));
  };
  if (!(sigma > 1e-6f)) {
    if (a > 0.0f) return arcsine_cdf(t);
    return t >= 0.0f ? 1.0f : 0.0f;
  }
  if (!(a > 1e-6f)) return normal_cdf(t / sigma);
  // Over four deviations past an edge of the arcsine law the normal's tail
  // left is below 4e-5; inside, as far from both edges, the smoothing is the
  // law's second derivative times sigma^2 / 2, within 2e-4 of the exact
  // convolution. Either spares the sum, the estimate's cost.
  if (t >= a + 4.0f * sigma) return 1.0f;
  if (t <= -a - 4.0f * sigma) return 0.0f;
  if (mathf::abs(t) < a - 4.0f * sigma) {
    const float room = a * a - t * t;
    return arcsine_cdf(t) + sigma * sigma / 2.0f * t / (mathf::kPi * room * mathf::sqrt(room));
  }
  // Gauss-Hermite nodes and weights (physicists'), the weights over sqrt(pi).
  static constexpr std::array<double, 4> kNodes{0.381186990207322, 1.157193712446780, 1.981656756695843,
                                                2.930637420257244};
  static constexpr std::array<double, 4> kWeights{0.661147012558241, 0.207802325814892, 0.0170779830074134,
                                                  0.000199604072211368};
  double total = 0.0;
  for (std::size_t i = 0; i < kNodes.size(); ++i) {
    const float spread = static_cast<float>(1.4142135623730951 * kNodes[i]) * sigma;
    total += kWeights[i] * (static_cast<double>(arcsine_cdf(t - spread)) + arcsine_cdf(t + spread));
  }
  return static_cast<float>(total / 1.7724538509055159);
}

// What a burst's shots err by at the target, in cells, for each shot alike:
// the sway's amplitudes sideways and up, the deviations of the errors
// approximated as normal, and the target window.
struct ShotErrors {
  float distance = 0.0f;
  // Verb_LaunchProjectileCE.GetSwayVec: rotation SwayAmplitude * sin(ticks *
  // 0.022) degrees, angle 0.25 * SwayAmplitude * sin(ticks * 0.0165)
  // degrees, each phase uniform over the shots.
  float sway_side = 0.0f;
  float sway_up = 0.0f;
  // The rest sideways (spread, the aim point's circle, the lead) and up (the
  // spread, the range error's rise), before the recoil.
  float sigma_side = 0.0f;
  float sigma_up = 0.0f;
  // GetRecoilVec's scale: ShootingAccuracy and RecoilAmount.
  float shooting_accuracy = 0.0f;
  float recoil = 0.0f;
  int shots = 1;
  // The window: the box's width across the line, the aim height and the
  // visible span above the cover.
  float width = 0.0f;
  float aim_height = 0.0f;
  float low = 0.0f;
  float top = 0.0f;
};

// The mean over the burst's shots of the share that hits: sideways inside
// the width, up within the span, each shot after the first adding its
// recoil (GetRecoilVec: the rotation uniform over +-RecoilAmount / 2 and the
// angle over [-RecoilAmount / 3, RecoilAmount], degrees, times
// (5 - ShootingAccuracy) ^ (min(10, shots fired) / 6.25)) at its mean and
// variance.
float burst_hit_share(const ShotErrors& e) {
  if (!(e.width > 0.0f) || !(e.top > e.low)) return 0.0f;
  const float sqrt12 = mathf::sqrt(12.0f);
  const float scale = e.distance * mathf::kDeg2Rad;
  float total = 0.0f;
  for (int k = 0; k < e.shots; ++k) {
    const float magnitude =
        k == 0 ? 0.0f : mathf::pow(5.0f - e.shooting_accuracy, static_cast<float>(std::min(10, k)) / 6.25f);
    const float recoil_side = magnitude * e.recoil / sqrt12 * scale;
    const float recoil_up = magnitude * (e.recoil * 4.0f / 3.0f) / sqrt12 * scale;
    const float rise = magnitude * (e.recoil / 3.0f) * scale;
    const float sigma_side = mathf::sqrt(e.sigma_side * e.sigma_side + recoil_side * recoil_side);
    const float sigma_up = mathf::sqrt(e.sigma_up * e.sigma_up + recoil_up * recoil_up);
    const float side = 2.0f * sine_plus_normal_cdf(e.sway_side, sigma_side, e.width / 2.0f) - 1.0f;
    const float up = sine_plus_normal_cdf(e.sway_up, sigma_up, e.top - e.aim_height - rise) -
                     sine_plus_normal_cdf(e.sway_up, sigma_up, e.low - e.aim_height - rise);
    total += mathf::max(side, 0.0f) * mathf::max(up, 0.0f);
  }
  return total / static_cast<float>(e.shots);
}

// The errors of a shot of the caster's verb from root at the target (its box,
// its CollisionVertical and its cell given), in the aim mode, as
// ShiftVecReportFor and ShiftTarget make them.
ShotErrors shot_errors(const World& world, const Thing& caster, const VerbDefinition& definition, AimMode mode,
                       Cell root, const Thing& target, Cell target_cell, const Bounds& box,
                       const CollisionVertical& victim) {
  const float sway = sway_amplitude_aiming(world, caster, definition, should_aim_for_mode(world, caster, mode));
  const ShiftVecReport report = make_shift_vec_report_from(
      world, caster, definition, root, LocalTarget(const_cast<Thing*>(&target)), target_cell, sway, target_cell);
  ShotErrors e;
  e.distance = report.shot_dist;
  const float scale = e.distance * mathf::kDeg2Rad;
  e.sway_side = sway * scale;
  e.sway_up = 0.25f * sway * scale;
  // ShiftTarget's GetRandSpreadVec: InsideUnitCircle * spreadDegrees, none
  // for an instant round with damage falloff; a uniform disk deviates half its
  // radius each way.
  const ProjectilePropertiesCE* props = projectile_props_ce(definition);
  const bool spreads = props == nullptr || !(props->is_instant && props->damage_falloff);
  const float spread = spreads ? report.spread_degrees * scale / 2.0f : 0.0f;
  // GetRandCircularVec: a uniform angle and a uniform radius up to the
  // visibility, circular miss and indirect fire shifts: each way radius /
  // sqrt(6).
  const float circle = (report.visibility_shift() + report.circular_miss_radius + report.indirect_fire_shift) /
                       mathf::sqrt(6.0f);
  // GetRandLeadVec: a moving target's predicted offset plus Rand.Range(
  // -leadShift, leadShift) along its heading, across the line by the sine of
  // the heading's angle to it.
  Vector2 bearing = Vector2(static_cast<float>(target_cell.x - root.x), static_cast<float>(target_cell.z - root.z));
  if (bearing.sqr_magnitude() > 0.0f) bearing = bearing.normalized();
  float lead_side = 0.0f;
  float lead_along = 0.0f;
  if (const Pawn* moving = as_pawn(target); moving != nullptr && !report.blind_firing && target_is_moving(report)) {
    Vector2 heading(static_cast<float>(moving->pather.next_cell.x - moving->position.x),
                    static_cast<float>(moving->pather.next_cell.z - moving->position.z));
    if (heading.sqr_magnitude() > 0.0f) {
      heading = heading.normalized();
      const float lead = lead_shift(world, report) / mathf::sqrt(3.0f);
      const float cross = mathf::abs(heading.x * bearing.y - heading.y * bearing.x);
      lead_side = lead * cross;
      lead_along = lead * mathf::sqrt(mathf::max(0.0f, 1.0f - cross * cross));
    }
  }
  e.sigma_side = mathf::sqrt(spread * spread + circle * circle + lead_side * lead_side);
  // The aim height (GetTargetHeight) at the estimated distance: the arc's
  // slope there turns a range error (GetRandDist's +-distShift, the circle's
  // and the lead's part along the line) into a rise.
  e.aim_height = target_height_for(world, caster, definition, LocalTarget(const_cast<Thing*>(&target)),
                                   report.cover, report.roofed, mode == AimMode::SuppressFire, &victim);
  const float speed = report.shot_speed;
  float slope = 0.0f;
  if (e.distance > 0.0f) {
    slope = (e.aim_height - shot_height_of(world, caster, definition)) / e.distance;
    if (speed > 0.0f && props != nullptr) {
      slope -= gravity_per_width(*props) * e.distance / (2.0f * speed * speed);
    }
  }
  const float range_error = mathf::sqrt(report.dist_shift() * report.dist_shift() / 3.0f + circle * circle +
                                        lead_along * lead_along);
  const float range_rise = mathf::abs(slope) * range_error;
  e.sigma_up = mathf::sqrt(spread * spread + range_rise * range_rise);
  e.shooting_accuracy = shooting_accuracy_of(world, caster);
  e.recoil = recoil_amount_of(world, definition);
  e.shots = std::max(shots_per_burst(world, definition), 1);
  // The box across the line: CE_Utility.GetBoundsFor's footprint, its depth
  // and width seen along the bearing; up, the span above the cover.
  const Vector3 size = box.size();
  e.width = size.x * mathf::abs(bearing.y) + size.z * mathf::abs(bearing.x);
  if (bearing.sqr_magnitude() == 0.0f) e.width = mathf::max(size.x, size.z);
  e.low = victim.height_range.min;
  e.top = victim.height_range.max;
  if (report.cover != nullptr) e.low = mathf::max(e.low, collision_vertical(world, report.cover).max());
  return e;
}

}  // namespace

bool should_aim_for(const World& world, const Thing& caster, VerbRef verb, AimMode mode) {
  const VerbDefinition definition = require_ce_verb(world, caster, verb);
  return is_shoot_ce(definition) && should_aim_for_mode(world, caster, mode);
}

float sway_amplitude_for(const World& world, const Thing& caster, VerbRef verb, AimMode mode) {
  const VerbDefinition definition = require_ce_verb(world, caster, verb);
  return sway_amplitude_aiming(world, caster, definition, should_aim_for_mode(world, caster, mode));
}

int aim_ticks(float distance) {
  return static_cast<int>(
      mathf::lerp(static_cast<float>(kAimTicksMin), static_cast<float>(kAimTicksMax), distance / 100.0f));
}

float repeat_warmup_share(const World& world, const Thing& caster, VerbRef verb, AimMode mode) {
  const VerbDefinition definition = require_ce_verb(world, caster, verb);
  if (!is_shoot_ce(definition)) return 1.0f;
  if (const Thing* weapon = comp_ammo(definition); weapon != nullptr && !has_magazine(world, *weapon)) return 1.0f;
  const float least = mode == AimMode::SuppressFire ? 0.1f : 0.25f;
  const int shots = shots_per_burst(world, definition);
  const float accuracy = shooting_accuracy_of(world, caster);
  const float recoil = recoil_amount_of(world, definition);
  float last_recoil_deg = 0.0f;
  for (int k = 0; k < shots; ++k) {
    last_recoil_deg += mathf::pow(5.0f - accuracy, static_cast<float>(std::min(10, k + 1)) / 6.25f) * recoil / 3.0f;
  }
  const float share = mathf::max(least, last_recoil_deg / 45.0f);
  return share < 1.0f ? share : 1.0f;
}

float burst_hit_chance(const World& world, const Thing& caster, VerbRef verb, AimMode mode, Cell root,
                       const Thing& target, Cell target_cell, const Bounds& target_bounds,
                       const CollisionVertical& target_vertical) {
  const VerbDefinition definition = require_ce_verb(world, caster, verb);
  return burst_hit_share(
      shot_errors(world, caster, definition, mode, root, target, target_cell, target_bounds, target_vertical));
}

float mechanical_hit_chance(const World& world, const Thing& caster, VerbRef verb, AimMode mode, float distance) {
  const VerbDefinition definition = require_ce_verb(world, caster, verb);
  const float sway = sway_amplitude_aiming(world, caster, definition, should_aim_for_mode(world, caster, mode));
  ShotErrors e;
  e.distance = distance;
  const float scale = distance * mathf::kDeg2Rad;
  e.sway_side = sway * scale;
  e.sway_up = 0.25f * sway * scale;
  const ProjectilePropertiesCE* props = projectile_props_ce(definition);
  const bool spreads = props == nullptr || !(props->is_instant && props->damage_falloff);
  const float spread = spreads ? spread_degrees_of(world, definition) * scale / 2.0f : 0.0f;
  e.sigma_side = spread;
  e.sigma_up = spread;
  e.shooting_accuracy = shooting_accuracy_of(world, caster);
  e.recoil = recoil_amount_of(world, definition);
  e.shots = std::max(shots_per_burst(world, definition), 1);
  // A standing humanlike (BoundsInjector.ForPawn: 0.5 wide, 1 tall) square to
  // the line, the shot at the middle of its body (GetTargetHeight's bottom to
  // middle: 0.45 to 0.85).
  e.width = 0.5f;
  e.low = 0.0f;
  e.top = 1.0f;
  e.aim_height = (kBodyRegionBottomHeight + kBodyRegionMiddleHeight) / 2.0f;
  return burst_hit_share(e);
}

// ---- The dispatch members (ce_internal.hpp) ----------------------------------------

bool allows_projectile(const VerbDefinition& definition) {
  const ThingDef* projectile = projectile_def(definition);
  if (projectile == nullptr) return false;
  const std::vector<const ThingDef*>& disallowed = props_ce_of(definition).disallowed_projectile_defs;
  return std::ranges::find(disallowed, projectile) == disallowed.end();
}

const ThingDef* verb_projectile(const VerbDefinition& definition) { return projectile_def(definition); }

bool needs_reload_to_attack(const World& world, const Thing& caster, const VerbDefinition& definition) {
  if (!is_shoot_ce(definition)) return false;
  const Thing* weapon = comp_ammo(definition);
  if (weapon == nullptr) return false;
  // isAttacking: the shooter pawn's job is AttackStatic, or the verb warms up
  // (Verb.WarmingUp: a spawned pawn caster's Stance_Warmup of this verb).
  const Pawn* shooter = shooter_pawn(world, caster);
  const JobDef* job = shooter != nullptr ? cur_job_def(*shooter) : nullptr;
  bool attacking = job != nullptr && job == &CeAmmoDefOf::of(world.pack()).attack_static;
  if (const Pawn* pawn = as_pawn(caster); pawn != nullptr && pawn->spawned) {
    attacking = attacking || (pawn->combat.stance.kind == StanceKind::Warmup && pawn->combat.stance.verb == definition.ref);
  }
  return attacking && !can_be_fired_now(world, *weapon);
}

bool try_start_cast_reload_check(World& world, Thing& caster, const VerbDefinition& definition,
                                 LocalTarget cast_target, LocalTarget destination) {
  if (Pawn* pawn = as_pawn(caster); pawn != nullptr && pawn->def->comp_properties<CompProperties_TacticalManager>() != nullptr) {
    return world.listener == nullptr ||
           world.listener->ce_try_start_cast_checks(world, *pawn, definition.ref, cast_target, destination);
  }
  Thing* weapon = comp_ammo(definition);
  if (weapon == nullptr || !has_magazine(world, *weapon) || cur_mag_count(*weapon) > 0) return true;
  try_start_reload(world, *weapon);
  return false;
}

void start_attack_reload(World& world, Thing& caster, const VerbDefinition& definition) {
  try_start_reload(world, *comp_ammo(definition));
  if (VerbInstance* verb = detail::find_verb_instance(caster, definition.ref); verb != nullptr && verb->ce) {
    reset_retarget(*verb->ce);
  }
}

float effective_range(const World& world, const Thing& caster, const VerbDefinition& definition) {
  const VerbProperties& props = *definition.properties;
  // Verse.Verb.EffectiveRange: VerbProperties.AdjustedRange, whose weather
  // cap the sim's weather never sets.
  const float base =
      props.range_stat != nullptr ? stat(world, caster, *props.range_stat) : verb_props_range(definition);
  const ProjectilePropertiesCE* projectile = projectile_props_ce(definition);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const float equipment_term =
      definition.equipment != nullptr ? stat(world, *definition.equipment, defs.ranged_weapon_range_multiplier) - 1.0f
                                      : 0.0f;
  const float projectile_term = projectile != nullptr ? projectile->effective_range_multiplier - 1.0f : 0.0f;
  const float offset = projectile != nullptr ? projectile->effective_range_offset : 0.0f;
  return mathf::max(0.0f, base * (1.0f + equipment_term + projectile_term) + offset);
}

float warmup_time(const World& world, const VerbDefinition& definition) {
  const ProjectilePropertiesCE* projectile = projectile_props_ce(definition);
  const stats::StatDefOf& defs = stats::StatDefOf::of(world.pack());
  const float equipment_term =
      definition.equipment != nullptr ? stat(world, *definition.equipment, defs.ranged_weapon_warmup_multiplier) - 1.0f
                                      : 0.0f;
  const float projectile_term = projectile != nullptr ? projectile->warmup_multiplier - 1.0f : 0.0f;
  const float offset = projectile != nullptr ? projectile->warmup_offset : 0.0f;
  return mathf::max(0.0f, verb_props_warmup_time(definition) * (1.0f + equipment_term + projectile_term) + offset);
}

int shots_per_burst(const World& world, const VerbDefinition& definition) {
  const VerbPropertiesCE& props = props_ce_of(definition);
  const StatDef& burst_stat = CeDefs::of(world.pack()).burst_shot_count;
  if (!is_shoot_ce(definition)) {
    // Verb_LaunchProjectileCE.ShotsPerBurst over Verse.Verb's 1.
    float shots = 1.0f;
    if (props.use_equipment_stat_values && definition.equipment != nullptr) {
      const float modified = stat(world, *definition.equipment, burst_stat);
      if (modified > 0.0f) shots = modified;
    }
    return static_cast<int>(shots);
  }
  // Verb_ShootCE.ShotsPerBurstFor(CompFireModes?.CurrentFireMode ?? AutoFire).
  if (const FireModesState* modes = fire_modes(definition)) {
    if (modes->current_fire_mode == FireMode::SingleFire) return 1;
    if (modes->current_fire_mode == FireMode::BurstFire && fire_modes_props(definition).aimed_burst_shot_count > 0) {
      return fire_modes_props(definition).aimed_burst_shot_count;
    }
  }
  float shots = static_cast<float>(definition.properties->burst_shot_count);
  // `!EquipmentSource.TryGetComp<CompUnderBarrel>()?.usingUnderBarrel ?? false`
  // holds only for a weapon with CompUnderBarrel not switched to it, which
  // the sim never switches.
  const bool under_barrel_off = definition.equipment != nullptr &&
                                has_comp_properties_class(*definition.equipment->def, "CompProperties_UnderBarrel");
  if (props.use_equipment_stat_values && definition.equipment != nullptr && under_barrel_off) {
    const float modified = stat(world, *definition.equipment, burst_stat);
    if (modified > 0.0f) shots = modified;
  }
  // CompUniqueWeapon's burst multipliers need a weapon trait, which no weapon has.
  return static_cast<int>(shots);
}

bool try_find_shoot_line(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                         LocalTarget target, ShootLine& line, Vector3& target_pos) {
  const Map& map = world.map();
  target_pos = target_pawn(target) != nullptr ? draw_pos(world, *target.thing) : target.cell_of().to_vector3_shifted();
  if (target.has_thing() && target.thing->map != caster.map) {
    line = ShootLine{};
    return false;
  }
  if (ce::effective_range(world, caster, definition) <= kMeleeRange) {
    line = ShootLine{root, target_pos.to_cell()};
    return can_reach_immediate(root, target, map, PathEndMode::Touch, nullptr);
  }
  const CellRect rect = target.has_thing() ? gen_adj::occupied_rect(*target.thing) : CellRect::single_cell(target.cell);
  if (out_of_range(world, caster, definition, root, target, rect)) {
    line = ShootLine{root, target_pos.to_cell()};
    return false;
  }
  if (projectile_def(definition)->projectile->fly_overhead) {
    line = ShootLine{root, target_pos.to_cell()};
    return true;
  }
  Vector3 shot_source = root.to_vector3_shifted();
  shot_source.y = shot_height_of(world, caster, definition);
  // Multi-cell turrets shoot from their draw position.
  if (caster.def->building.has_value() && caster.def->building->is_turret()) {
    shot_source = shot_source_of(world, caster, definition);
  }
  Cell dest;
  if (can_hit_from_shot_source(world, caster, definition, shot_source, target, dest)) {
    line = ShootLine{root, dest};
    return true;
  }
  if (as_pawn(caster) != nullptr) {
    std::vector<Cell> leans = shoot_lean::sources_from_to(root, rect.closest_cell_to(root), map);
    // OrderBy, stable, by the distance to the target's cell.
    const Cell target_cell = target.cell_of();
    std::ranges::stable_sort(
        leans, [&](Cell a, Cell b) { return a.distance_to(target_cell) < b.distance_to(target_cell); });
    for (const Cell lean : leans) {
      const Vector3 offset = (lean - root).to_vector3() * kLeanOffset;
      if (can_hit_from_shot_source(world, caster, definition, shot_source + offset, target, dest)) {
        line = ShootLine{lean, dest};
        return true;
      }
    }
  }
  line = ShootLine{root, target.cell_of()};
  return false;
}

bool can_hit_target_from(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                         LocalTarget target) {
  const Pawn* pawn = shooter_pawn(world, caster);
  if (is_shoot_ce(definition) && pawn != nullptr && blind(world, pawn)) {
    // Verb_ShootCE.CanHitTargetFrom: blind and deaf cannot shoot; blind can
    // within 5 cells, or at a target lit enough for its distance.
    if (!health::capable_of(world, *pawn, CeDefs::of(world.pack()).hearing)) return false;
    const float dist = target.cell_of().distance_to(root);
    if (dist >= 5.0f) {
      const float glow = glow_for_cell(world, target.cell_of());
      if (glow / dist < 0.1f) return false;
    }
  }
  // Verb_LaunchProjectileCE.CanHitTargetFrom; a turret targeting the world
  // map does not exist in the sim.
  const Map& map = world.map();
  if (caster.map == nullptr || !target.cell_of().in_bounds(map.size()) || !root.in_bounds(map.size())) return false;
  if (target.thing != nullptr && target.thing == &caster) return definition.properties->target_params.can_target_self;
  const ThingDef* projectile = projectile_def(definition);
  if (projectile->projectile->fly_overhead) {
    const RoofDef* roof = map.roof_grid().roof_at(target.cell_of());
    if (roof != nullptr && roof->is_thick_roof) return false;
  }
  if (pawn != nullptr) {
    // ShooterPawn.story (a humanlike's) with WorkTags.Violent disabled.
    if (race_props(*pawn).humanlike() && work_tag_is_disabled(*pawn, WorkTags::Violent)) return false;
    // Apparel.AllowVerbCast of each worn apparel (a CE shield's one-handed
    // rule, CompShield_PatchCompAllowVerbCast for a belt); a turret's crew,
    // which keeps its belt, mans only the deferred manned turrets.
    if (as_pawn(caster) != nullptr && apparel_prevents_shooting(*pawn, *definition.properties)) return false;
  }
  ShootLine line;
  Vector3 unused;
  if (!try_find_shoot_line(world, caster, definition, root, target, line, unused)) {
    // Within the minimum range, a verb with minRangeInCover may still shoot
    // from cover over the line's middle cells; the failed search leaves the
    // default line, whose points are its one cell, so there are none.
    return false;
  }
  return true;
}

void warmup_complete(World& world, Thing& caster, const VerbDefinition& definition) {
  if (!is_shoot_ce(definition)) {
    launch_projectile_warmup_complete(world, caster, definition);
    return;
  }
  VerbInstance& verb = detail::verb_instance(world, caster, definition.ref);
  CeVerbState& ce = ce_state(verb);
  const float target_dist = (verb.current_target.cell_of() - caster.position).length_horizontal();
  const int aim_ticks = static_cast<int>(
      mathf::lerp(static_cast<float>(kAimTicksMin), static_cast<float>(kAimTicksMax), target_dist / 100.0f));
  if (should_aim(world, caster, definition) && !ce.is_aiming) {
    if (Building* turret = as_building(caster); turret != nullptr && as_ce_turret(*turret) != nullptr) {
      turret->turret->burst_warmup_ticks_left += aim_ticks;
      ce.is_aiming = true;
      return;
    }
    if (Pawn* pawn = as_pawn(caster)) {
      ce.is_aiming = true;
      // new Stance_Warmup(aimTicks, currentTarget, this): its constructor keeps
      // a target's shield showing, as Verse.Verb.TryStartCastOn's does.
      const LocalTarget target = verb.current_target;
      if (target.thing != nullptr && detail::warmup_keeps_target_shield_displayed(*pawn, definition.ref)) {
        if (Pawn* shielded = as_pawn(*target.thing); shielded != nullptr && shielded->combat.shield) {
          shielded->combat.shield->last_keep_display_tick = world.tick();
        }
      }
      detail::set_stance(world, *pawn,
                         detail::make_busy_stance(world, StanceKind::Warmup, aim_ticks, target, definition.ref));
      recalculate_warmup_ticks(world, caster, definition, detail::verb_instance(world, caster, definition.ref));
      return;
    }
  }
  launch_projectile_warmup_complete(world, caster, definition);
  // The instance list may have been rebuilt by the burst.
  if (VerbInstance* after = detail::find_verb_instance(caster, definition.ref); after != nullptr && after->ce) {
    after->ce->is_aiming = false;
  }
  // The Shooting experience (SkillRecord.Learn) is left out, as for Verb_Shoot.
}

namespace {

// Verb_LaunchProjectileCE.TryCastShot.
bool launch_cast_shot(World& world, Thing& caster, const VerbDefinition& definition) {
  VerbInstance* verb = &detail::verb_instance(world, caster, definition.ref);
  CeVerbState* ce = &ce_state(*verb);
  ce->did_retarget = retarget(world, caster, definition, *verb);
  ce->repeating = true;
  ce->do_retarget = true;
  ce->stored_shot_reduction.reset();
  const bool suppressing = suppress_fire(definition);
  ShootLine line;
  Vector3 target_loc;
  if (try_find_shoot_line(world, caster, definition, caster.position, verb->current_target, line, target_loc)) {
    ce->has_last_shoot_line = true;
    ce->last_shoot_line_source = line.source;
    ce->last_shoot_line_dest = line.dest;
  } else if (!keep_burst_on_no_shoot_line(caster, definition, *verb, suppressing, line)) {
    return false;
  }
  const ProjectilePropertiesCE& props = require_projectile_props_ce(definition);
  if (props.pellet_count < 1) return false;
  const bool instant = props.is_instant;
  const ThingDef& projectile_thing_def = *projectile_def(definition);
  ShiftVecReport report = make_shift_vec_report(world, caster, definition, verb->current_target, target_loc.to_cell());
  Rand rand = detail::open_stream(world, caster, rng::kCeShot);
  bool mechanics_only = false;
  for (int i = 0; i < props.pellet_count; ++i) {
    Thing& projectile = make_thing(world, &projectile_thing_def);
    spawn(world, projectile, line.source);
    // The spawn can rebuild the caster's instance list (a listener's sync).
    verb = &detail::verb_instance(world, caster, definition.ref);
    ce = &ce_state(*verb);
    ProjectileCeState& state = state_of(projectile);
    state.intended_target_height =
        shift_target(world, caster, definition, *verb, report, target_loc, mechanics_only, instant, rand);
    state.can_target_self = false;
    const Cell target_cell = verb->current_target.cell_of();
    const Vector2 target_center(static_cast<float>(target_cell.x) + 0.5f, static_cast<float>(target_cell.z) + 0.5f);
    state.min_collision_distance = min_collision_distance((ce->source_loc - target_center).magnitude());
    state.intended_target = verb->current_target;
    // The first other pawn in the caster's cell (GiddyUp's mount).
    state.mount = nullptr;
    for (Thing* thing : gen_grid::get_thing_list(caster.position, world.map())) {
      if (as_pawn(*thing) != nullptr && thing != &caster) {
        state.mount = thing;
        break;
      }
    }
    state.accuracy_factor =
        report.accuracy_factor() * report.sway_degrees * (static_cast<float>(ce->num_shots_fired + 1) * 0.75f);
    // CompUniqueWeapon's trait overrides need a weapon trait, which no weapon has.
    CeLaunchParams params;
    // Shooter: the caster, or a turret's crew (the records' owner).
    params.launcher = world.find(shooter(world, caster).id);
    params.origin = ce->source_loc;
    params.shot_angle = ce->shot_angle;
    params.shot_rotation = ce->shot_rotation;
    params.shot_height = shot_height_of(world, caster, definition);
    params.shot_speed = shot_speed_of(world, caster, definition);
    params.equipment = definition.equipment;
    params.distance = ce->distance;
    if (instant) {
      ray_cast(world, projectile, params, verb_props_range(definition), report.spread_degrees, rand);
    } else {
      launch(world, projectile, params, rand);
    }
    mechanics_only = true;
  }
  notify_shots_fired_at(world, caster.position,
                        mathf::max(0.0f, definition.properties->muzzle_flash_scale * props.muzzle_flash_multiplier +
                                             props.muzzle_flash_offset));
  verb = detail::find_verb_instance(caster, definition.ref);
  if (verb == nullptr) return true;
  ++ce_state(*verb).num_shots_fired;
  // CompReloadable.UsedOnce: a launch from apparel with a
  // CompApparelReloadable (the grenadier and phoenix armors, the flare pack)
  // spends a charge; a charged pack without one (the turret and deadlife
  // packs) is used up by Verb_ShootCEOneUse.SelfConsume instead.
  if (shooter_pawn(world, caster) != nullptr && definition.ref.source == VerbSource::Apparel &&
      definition.equipment != nullptr &&
      definition.equipment->def->comp_properties<CompProperties_ApparelReloadable>() != nullptr) {
    apparel_used_once(world, *definition.equipment);
    verb = detail::find_verb_instance(caster, definition.ref);
    if (verb == nullptr) return true;
  }
  verb->last_shot_tick = world.tick();
  // Rand.Chance(weaponDeteriorationChance): every projectile of the pack has
  // 0, and require_supported_cast refuses any other.
  return true;
}

// Verb_ShootCE.OnCastSuccessful after a shot of a weapon with CompAmmoUser
// (the records and the casings are out of scope): the shot's rounds are
// spent (the ammo set's ammoConsumedPerShot times the verb's
// ammoConsumedPerShotCount); a shooter pawn whose weapon cannot fire now
// starts its reload and resets the retarget; a weapon without a magazine that
// used its last round notes the engagement, then CompAmmoUser.Notify_PostShotFired
// decides the cast.
bool on_cast_successful(World& world, Thing& caster, const VerbDefinition& definition, Thing& weapon) {
  const CompProperties_AmmoUser& props = *ammo_user_props(weapon);
  const int per_shot = (props.ammo_set != nullptr ? props.ammo_set->ammo_consumed_per_shot : 1) *
                       props_ce_of(definition).ammo_consumed_per_shot_count;
  notify_shot_fired(world, weapon, per_shot);
  const Pawn* shooter = shooter_pawn(world, caster);
  if (shooter != nullptr && !can_be_fired_now(world, weapon)) {
    try_start_reload(world, weapon);
    if (VerbInstance* verb = detail::find_verb_instance(caster, definition.ref); verb != nullptr && verb->ce) {
      reset_retarget(*verb->ce);
    }
  }
  if (!has_magazine(world, weapon) && use_ammo(weapon)) {
    if (!has_ammo_or_magazine(world, weapon)) {
      // The muzzle flash and sounds are effects; a shooter with a thinker
      // notes the engagement (Pawn_MindState.lastEngageTargetTick).
      if (shooter != nullptr && world.listener != nullptr) {
        world.listener->engaged_target(world, *as_pawn(*world.find(shooter->id)));
      }
    }
    return notify_post_shot_fired(world, weapon);
  }
  return true;
}

// Verb_ShootCE.TryCastShot over Verb_LaunchProjectileCE.TryCastShot: the
// weapon's CompAmmoUser prepares the shot first (TryPrepareShot), and a shot
// that goes off ends in OnCastSuccessful.
bool cast_shot(World& world, Thing& caster, const VerbDefinition& definition) {
  Thing* weapon = is_shoot_ce(definition) ? comp_ammo(definition) : nullptr;
  if (weapon != nullptr && !try_prepare_shot(world, *weapon)) return false;
  if (!launch_cast_shot(world, caster, definition)) return false;
  return weapon != nullptr ? on_cast_successful(world, caster, definition, *weapon) : true;
}

}  // namespace

bool try_cast_shot(World& world, Thing& caster, const VerbDefinition& definition) {
  const bool cast = cast_shot(world, caster, definition);
  const std::string& verb_class = definition.properties->verb_class;
  if (verb_class != "Verb_ShootCEOneUse" && verb_class != "Verb_ShootCEOneUseStatic") return cast;
  // Verb_ShootCEOneUse.TryCastShot: the burst's last shot, a failed shot with
  // an empty magazine, or a burst that fails after its first shot, uses the
  // weapon up.
  const VerbInstance* verb = detail::find_verb_instance(caster, definition.ref);
  if (verb == nullptr) return cast;
  if (cast) {
    if (verb->burst_shots_left <= 1) self_consume(world, caster, definition);
    return true;
  }
  const Thing* weapon = comp_ammo(definition);
  if ((weapon != nullptr && has_magazine(world, *weapon) && cur_mag_count(*weapon) <= 0) ||
      verb->burst_shots_left < definition.properties->burst_shot_count) {
    self_consume(world, caster, definition);
  }
  return false;
}

void reset(VerbInstance& verb) {
  if (verb.ce.has_value()) reset_retarget(*verb.ce);
}

void verb_tick_ce(World& world, Thing& caster, VerbRef ref) {
  VerbInstance* verb = detail::find_verb_instance(caster, ref);
  if (verb == nullptr || !verb->ce.has_value()) return;
  const std::optional<VerbDefinition> definition = detail::resolve_verb(world, caster, ref);
  if (!definition || !is_shoot_ce(*definition)) return;
  if (verb->ce->is_aiming) {
    if (!should_aim(world, caster, *definition)) warmup_complete(world, caster, *definition);
    verb = detail::find_verb_instance(caster, ref);
    const Pawn* pawn = shooter_pawn(world, caster);
    if (verb != nullptr && verb->ce.has_value() && as_ce_turret(caster) == nullptr &&
        (pawn == nullptr || pawn->combat.stance.kind != StanceKind::Warmup)) {
      verb->ce->is_aiming = false;
    }
  }
  // Verb_ShootCE.isBipodGun with Settings.bipodMechanics (on by default):
  // BipodComp.SetUpStart(CasterPawn).
  if (definition->equipment != nullptr && definition->equipment->bipod.has_value()) {
    set_up_start(world, *definition->equipment, as_pawn(caster));
  }
}

void cast_started(World& world, Thing& caster, const VerbDefinition& definition) {
  VerbInstance* verb = detail::find_verb_instance(caster, definition.ref);
  if (verb == nullptr) return;
  if (ce_state(*verb).repeating && ce::warmup_time(world, definition) > 0.0f) {
    recalculate_warmup_ticks(world, caster, definition, *verb);
  }
}

void require_supported_cast(const VerbDefinition& definition) {
  const VerbProperties& props = *definition.properties;
  const std::string& verb_class = props.verb_class;
  // Verb_ShootMortarCE.TryCastShot calls Verb_ShootCE for a local target.
  // The Legionary's thermal bolt uses this route. Global shelling and
  // building mortar jobs have separate entry points.
  if (verb_class != "Verb_ShootCE" && verb_class != "Verb_ShootCEOneUse" && verb_class != "Verb_ShootCEOneUseStatic" &&
      verb_class != "Verb_LaunchProjectileCE" && verb_class != "Verb_LaunchProjectileStaticCE" &&
      verb_class != "Verb_ShootMortarCE" && verb_class != "Verb_ShootFlareCE" && verb_class != "Verb_AbilityShootCE") {
    throw std::logic_error("Combat Extended's " + verb_class +
                           " is not ported (docs/ARCHITECTURE.md, Combat Extended shooting, Deferred)");
  }
  // The projectile the shot launches: the loaded round's for a Verb_ShootCE
  // whose weapon has one.
  const ThingDef* projectile = projectile_def(definition);
  if (projectile == nullptr) throw std::logic_error(verb_class + " without a defaultProjectile");
  require_supported_projectile(*projectile);
}

}  // namespace rwsim::combat::ce
