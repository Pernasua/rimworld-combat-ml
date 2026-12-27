#pragma once

// RimWorld.GenHostility, the MentalState.ForceHostileTo overrides and the
// IAttackTarget.ThreatDisabled rules that read plain world state. The sight
// area evaluates targets with these; AttackTargetsCache stores membership only.

namespace rwsim {

class Map;
class World;
struct Thing;
struct Pawn;
struct Faction;

// GenHostility.HostileTo(Thing, Thing), in the game's order of rules,
// including the predator rules (GenHostility.IsPredatorHostileTo).
bool hostile_to(const World& world, const Thing& a, const Thing& b);
// GenHostility.HostileTo(Thing, Faction); false for a null faction.
bool hostile_to(const World& world, const Thing& thing, const Faction* faction);
// MentalState.ForceHostileTo(Thing) and ForceHostileTo(Faction) of the pawn's
// current mental state (false outside one), dispatched on MentalStateDef.stateClass.
// A berserk warcall without a source faction throws std::logic_error where the
// game would recurse without end (MentalState_BerserkWarcall.ForceHostileTo).
bool force_hostile_to(const World& world, const Pawn& pawn, const Thing& other);
bool force_hostile_to(const World& world, const Pawn& pawn, const Faction& faction);
// TraitSet.DisableHostilityFrom: an unsuppressed trait of the pawn disables
// hostility from the other pawn's faction.
bool traits_disable_hostility_from(const World& world, const Pawn& pawn, const Pawn& other);
// GenAI.MachinesLike: whether a machine faction's doors and turrets treat the
// pawn as a friend; the machine faction is null for a factionless turret.
bool machines_like(const World& world, const Faction* machine_faction, const Pawn& pawn);
// `thing is IAttackTarget` and `thing is IAttackTargetSearcher`, answered by
// the thing kind and the class table (thing_class.hpp): pawns, turrets
// (Building_Turret) and hives are targets; hives search for nothing.
bool is_attack_target(const Thing& thing);
bool is_attack_target_searcher(const Thing& thing);
// A downed mutant can remain an active attacker during a crawl job.
bool crawling_attacker(const World& world, const Pawn& pawn);
// Whether an ongoing attack still has a living target. A crawling shambler can still fight.
bool attack_target_available(const World& world, const Thing& target);
// IAttackTarget.ThreatDisabled for an attack target (Pawn.ThreatDisabled,
// Building_Turret.ThreatDisabled, Hive.ThreatDisabled); throws std::logic_error
// for a thing that is not an attack target. A turret is disabled while
// Building::power_on is false or, when mannable, while nobody mans it.
bool threat_disabled(const World& world, const Thing& target, const Pawn* disabled_for);
// Pawn.ThreatDisabledBecauseNonAggressiveRoamer.
bool threat_disabled_because_non_aggressive_roamer(const World& world, const Pawn& pawn, const Pawn* other);
// GenHostility.IsPotentialThreat and IsActiveThreatTo(target, faction, ignoreHives: true, canBeFogged: false).
bool is_potential_threat(const World& world, const Thing& target);
bool is_active_threat_to(const World& world, const Thing& target, const Faction& faction);
// GenHostility.IsActiveThreatToPlayer (canBeFogged: false); throws
// std::logic_error without a player faction.
bool is_active_threat_to_player(const World& world, const Thing& target);
// GenHostility.AnyHostileActiveThreatTo(map, faction[, out threat]) with
// countDormantPawnsAsHostile and canBeFogged false: whether a target of the
// map's AttackTargetsCache.TargetsHostileToFaction is an active threat to the
// faction. The threat is the first one in the set's enumeration order, null
// when there is none.
bool any_hostile_active_threat_to(const Map& map, const Faction& faction);
bool any_hostile_active_threat_to(const Map& map, const Faction& faction, Thing*& threat);
// GenHostility.AnyHostileActiveThreatToPlayer; throws std::logic_error without
// a player faction.
bool any_hostile_active_threat_to_player(const Map& map);

}  // namespace rwsim
