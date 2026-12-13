#pragma once

// Declarations shared by the combat sources and not part of the area's
// public interface.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "rwsim/core/rng.hpp"
#include "rwsim/sight/shoot_line.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim {
struct CompProperties_AIUSablePack;
}  // namespace rwsim

namespace rwsim::combat::detail {

// One verb a pawn has, as VerbTracker.InitVerbs builds it: the properties,
// the tool and maneuver it comes from, and its direct owner.
struct VerbDefinition {
  VerbRef ref;
  const VerbProperties* properties = nullptr;
  const Tool* tool = nullptr;
  Thing* equipment = nullptr;
  std::optional<stats::HediffVerbSource> hediff_source;
  bool from_pawn_native_verbs = false;
  int tool_index = -1;
};

std::vector<VerbDefinition> definitions_for_pawn(const World& world, const Pawn& pawn, bool include_terrain = false);
// The verbs a caster has (Verb.caster): a pawn's (definitions_for_pawn) and a
// turret's, its gun's CompEquippable verbs (Building_TurretGun.UpdateGunVerbs);
// none for any other thing.
std::vector<VerbDefinition> definitions_for(const World& world, const Thing& caster);
// VerbTracker.PrimaryVerb of the equipment's CompEquippable: the first verb
// whose properties are primary, usable or not.
std::optional<VerbDefinition> equipment_primary_verb(const World& world, Thing& equipment);
// VerbTracker.AllVerbs of the equipment's CompEquippable, in InitVerbs order.
std::vector<VerbDefinition> equipment_definitions(const World& world, Thing& equipment);
std::optional<VerbDefinition> resolve_verb(const World& world, const Thing& caster, VerbRef ref);
// resolve_verb for a ref the caller holds as current; a ref that no longer
// resolves is a defect and throws std::logic_error.
VerbDefinition require_verb(const World& world, const Thing& caster, VerbRef ref);
// The caster's runtime verbs: CombatState::verbs of a pawn, TurretState::verbs
// of a turret.
VerbInstance* find_verb_instance(Thing& caster, VerbRef ref);
const VerbInstance* find_verb_instance(const Thing& caster, VerbRef ref);
// The caster's instance of a resolvable verb, syncing the instance list first
// when the verb has none yet (a weapon equipped since the last sync, a
// turret's gun verbs before their first use).
VerbInstance& verb_instance(const World& world, Thing& caster, VerbRef ref);
void sync_verb_instances(Pawn& pawn, const std::vector<VerbDefinition>& definitions);

// The next combat stream of a thing in the current tick (CombatRngCounter).
Rand open_stream(World& world, Thing& entity, std::uint16_t purpose);

// RimWorld.TargetingParameters.CanTarget(TargetInfo) without a validator,
// onlyTargetFactions or targetSpecificThing (runtime members no ability or
// pack sets); ability.cpp. Throws std::logic_error for a member that needs
// state the sim does not model.
bool can_target(const World& world, const TargetingParameters& params, LocalTarget target);

// LocalTargetInfo's == operator: things compare when either side has one,
// else cells when either is valid; two invalid targets are equal.
bool same_target(LocalTarget a, LocalTarget b);

// Pawn_StanceTracker.SetStance: the stance becomes current and the job driver
// hears of it (WorldListener::stance_changed).
void set_stance(World& world, Pawn& pawn, Stance stance);
// Stance_Busy(ticks, focusTarg, verb) and Stance_Warmup's constructor.
Stance make_busy_stance(const World& world, StanceKind kind, int ticks, LocalTarget focus, VerbRef verb);

// StunHandler.Notify_DamageApplied, StunFor and StunHandlerTick for the
// stunner of a pawn (CombatState::stunner) or a building (Building::stunner).
void stun_notify_damage_applied(World& world, Thing& parent, StunHandlerState& stunner, const DamageInfo& dinfo);
void stun_for(StunHandlerState& stunner, int ticks, bool disable_rotation = false);
void stun_handler_tick(StunHandlerState& stunner, const Thing& parent);
// StaggerHandler.StaggerHandlerTick.
void stagger_handler_tick(Pawn& pawn);

// The verb property members of Verse.Verb and its subclasses.
// Verb.ShotsPerBurst: BurstShotCount for Verb_Shoot, Verb_ShootOneUse and
// Verb_ShootBeam (with Verb_ArcSprayIncinerator), 1 for the other classes.
int shots_per_burst(const VerbProperties& properties);
// VerbProperties.AdjustedRange with Verb_LaunchProjectile.EffectiveRange's
// weapon multiplier, and VerbProperties.EffectiveMinRange with
// VerbUtility.AllowAdjacentShot (always allowed for a caster that is not a pawn).
float effective_range(const World& world, const Thing& caster, const VerbDefinition& definition);
float effective_min_range(const World& world, const Thing& caster, const VerbDefinition& definition,
                          LocalTarget target);
// Verb.WarmupTime with Verb_LaunchProjectile's RangedWeapon_WarmupMultiplier.
float warmup_time(const World& world, const VerbDefinition& definition);
// Verb.TryFindShootLineFromTo: the line when one exists; otherwise the game's
// fallback ShootLine(root, target.Cell) with false.
bool try_find_shoot_line(const World& world, const Thing& caster, const VerbDefinition& definition, Cell root,
                         LocalTarget target, ShootLine& line);
// Verb.ApparelPreventsShooting: a worn shield belt whose CompShield blocks
// ranged weapons refuses Verb_LaunchProjectile verbs of a pawn caster
// (CompShield.CompAllowVerbCast).
bool apparel_prevents_shooting(const Thing& caster, const VerbProperties& properties);
// Verb.Available with Verb_LaunchProjectile.Available.
bool available(const World& world, const Thing& caster, const VerbDefinition& definition);
// VerbUtility.GetProjectile's projectile for a verb that launches one: the
// loaded shell's projectile or the verb's defaultProjectile, and under
// Combat Extended's Harmony_VerbUtility a CE launch verb's Projectile,
// the loaded round's for a Verb_ShootCE.
const ThingDef* verb_projectile(const VerbDefinition& definition);
// Verb.Available where the game's rules call it (Pawn.TryGetAttackVerb,
// Verb.TryCastNextBurstShot): Verb_ShootCE's refusal for a reload starts the
// reload (CompAmmoUser.TryStartReload); observers ask available alone.
bool available_acting(World& world, Thing& caster, const VerbDefinition& definition);
// Verb.IsStillUsableBy and Verb.IsUsableOn.
bool is_still_usable_by(const World& world, const Pawn& pawn, const VerbDefinition& definition);
bool is_usable_on(const VerbDefinition& definition, const Thing* target);
// Whether Pawn_MeleeVerbs.ChooseMeleeVerb would find a verb for the target
// without drawing: the updated available list without terrain tools (the
// list a choice falls back to) holds a verb whose VerbEntry.GetSelectionWeight
// for the target is above 0.
bool any_melee_verb_usable_on(const World& world, const Pawn& pawn, const Thing& target);

// Verb.Reset (Verb_LaunchProjectile.Reset also clears the forced miss cache).
void reset_verb(VerbInstance& verb);
void mounted_turret_tick(World& world, Pawn& pawn);
// Verb.WarmupComplete, Verb.TryCastNextBurstShot and Verb.VerbTick for the
// caster's verb.
void warmup_complete(World& world, Thing& caster, VerbRef ref);
void try_cast_next_burst_shot(World& world, Thing& caster, VerbRef ref);
void verb_tick(World& world, Thing& caster, VerbRef ref);

// Verb_ShootBeam and Verb_ArcSprayIncinerator (beam.cpp): whether the verb
// class is one of them, their WarmupComplete (the spray, the path, the first
// shot) and TryCastShot.
bool is_beam_verb(const VerbProperties& properties);
// LocalTargetInfo.CenterVector3: a spawned thing's draw position, a held
// thing's holder's cell centre, else the cell's centre.
Vector3 center_vector3(const World& world, LocalTarget target);
void beam_warmup_complete(World& world, Thing& caster, const VerbDefinition& definition);
bool try_cast_shot_beam(World& world, Thing& caster, const VerbDefinition& definition);

// Verb_LaunchProjectile.TryCastShot (Verb_Shoot adds only records) and
// Verb_MeleeAttack.TryCastShot with the damage of Verb_MeleeAttackDamage.
bool try_cast_shot_launch_projectile(World& world, Thing& caster, VerbRef ref);
bool try_cast_shot_melee(World& world, Pawn& caster, VerbRef ref);
// Verb_BeatFire.TryCastShot and Verb_Ignite.TryCastShot (native_verbs.cpp).
bool try_cast_shot_beat_fire(World& world, Pawn& caster, VerbRef ref);
bool try_cast_shot_ignite(World& world, Pawn& caster, VerbRef ref);

// Building_TurretGun.BurstComplete, the castCompleteCallback of a turret's
// gun verbs, and ResetCurrentTarget (turret.cpp).
void burst_complete(World& world, Building& turret);
void reset_current_target(TurretState& state);

// Whether casting the verb is ported; throws std::logic_error naming the
// deferred verb or projectile class otherwise.
void require_supported_cast(const VerbDefinition& definition);

// CompExplosive's ThingComp overrides (explosive.cpp): PostPreApplyDamage
// (true when the detonation destroyed the thing, which absorbs the damage),
// PostPostApplyDamage, CompTick, PostDeSpawn and PostDestroy.
bool explosive_post_pre_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo);
void explosive_post_post_apply_damage(World& world, Thing& thing, const DamageInfo& dinfo);
void explosive_comp_tick(World& world, Thing& thing);
void explosive_post_despawn(Thing& thing);
void explosive_post_destroy(World& world, Thing& thing, DestroyMode mode);

// The parts of Verse.Explosion and GenExplosion Combat Extended's ExplosionCE
// shares (explosion.cpp): the damage workers whose explosion rules are
// ported (throws for another), GenExplosion.CalculateNeededLOSToCells,
// Explosion.AddCellsNeighbors, the sort of the cells by affect tick (latest
// first, List.Sort), StartExplosion's region walk telling the pawns
// (Thing.Notify_Explosion), Explosion.AffectCell and TrySpawnSingleThing
// (on the stream given, else, when it makes a filth puddle, on one of the
// explosion's).
void require_supported_explosion_worker(const DamageDef& def);
// Why explosions of the damage def are not ported, the message
// require_supported_explosion_worker throws; empty when they are.
std::string explosion_worker_refusal(const DamageDef& def);
void calculate_needed_los_to_cells(const Map& map, Cell position, float direction, std::optional<Cell>& cell1,
                                   std::optional<Cell>& cell2);
void add_cells_neighbors(const Map& map, ExplosionState& state);
void sort_cells_by_affect_tick(Explosion& explosion);
void notify_explosion(World& world, Explosion& explosion);
void affect_explosion_cell(World& world, Explosion& explosion, Cell c, Rand& rand);
void try_spawn_explosion_single_thing(World& world, Explosion& explosion, const ThingDef* def, Rand* rand);
// FilthMaker.TryMakeFilth of a filth an explosion or an impact spawns:
// Combat Extended's IncendiaryFuel (ce_fire.cpp); any other filth is
// deferred with filth (docs/ARCHITECTURE.md, Deferred (combat)).
void try_make_explosion_filth(World& world, const ThingDef& filth, Cell cell, int count, Rand& rand);
// Whether the def's thingClass is Combat Extended's IncendiaryFuel.
bool is_incendiary_fuel(const ThingDef& def);
// Filth.SpawnSetup and IncendiaryFuel.SpawnSetup for a puddle just spawned
// (its growTick and disappear draw, then the fires on its cell).
void filth_spawn_setup(World& world, Thing& fuel, Rand& rand);
// StatExtension.GetStatValueAbstract for a TerrainDef (fire.cpp). The stats
// area evaluates no terrain request; for a stat with no parts, post-process
// curve, factors or rounding (Flammability, FilthMultiplier)
// StatWorker.GetValueUnfinalized gives the terrain's statBases entry, else
// the stat's defaultBaseValue, and FinalizeValue clamps it to the stat's
// range; anything else throws.
// Fire.TrySpread after its pick of the target cell (fire.cpp): on the map and
// on the cell's fire chance, a 0.1 fire next door, else a Spark launched to
// the cell along a clear line.
void try_spread_to(World& world, Fire& fire, Cell c, bool adjacent, Rand& rand);

// CompApparelReloadable.CompTick (replenishAfterCooldown) and
// CompAIUsablePack.CompTick with CompFirefoamPack (apparel_verbs.cpp).
void apparel_reloadable_comp_tick(Thing& apparel);
void ai_usable_pack_comp_tick(World& world, Thing& apparel, const CompProperties_AIUSablePack& props);
void release_gas_comp_tick(World& world, Thing& thing);
void hunter_drone_comp_tick(World& world, Thing& thing);
void hunter_drone_comp_tick_interval(World& world, Pawn& pawn, int delta);
// The TryCastShot of the pack verbs that launch nothing (Verb_SmokePop,
// Verb_DeployBroadshield, Verb_FirefoamPop, Verb_Jump), empty for any other
// verb class (apparel_verbs.cpp).
std::optional<bool> try_cast_shot_apparel(World& world, Thing& caster, const VerbDefinition& definition);
bool is_apparel_cast_verb(const VerbProperties& props);

// Verse.RoofCollapserImmediate.DropRoofInCells for one cell, under a roof
// that is not thick (the overhead flight's ImpactSomething destroys a
// projectile under a thick one first): nothing without a roof; else phase one
// crushes the cell's items, plants, buildings and pawns, the last first
// (ThinRoofCrushDamageRange 15 to 30 drawn from rand, times a building's
// roofCollapseDamageMultiplier, GenMath.RoundRandom; Crush with no armor
// penetration at the top outside, SourceCategory.Collapse), and phase two
// takes the roof away (VanishOnCollapse). The rubble it leaves
// (filthLeaving) is filth the sim does not make; the battle log, the dust
// puff, the CollapseDodged tales and the sound are not modelled. A roof that
// leaves a thing (collapseLeavingThingDef) throws std::logic_error.
void drop_roof_in_cell(World& world, Cell c, Rand& rand);
// ImpactSomething's roof check for an overhead projectile in either ruleset.
bool overhead_impact_blocked(World& world, Cell c, Rand& rand);
Thing* mortar_colony_target(World& world, Building& turret, const VerbDefinition& attack, Rand& rand);

}  // namespace rwsim::combat::detail
