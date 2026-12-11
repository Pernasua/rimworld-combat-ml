#pragma once

// RimWorld.Faction and FactionRelation: the fields hostility and fleeing read,
// and the predator threats a faction remembers.

#include <string>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def_fwd.hpp"
#include "rwsim/world/ids.hpp"

namespace rwsim {

class World;
struct Pawn;
struct Thing;

// RimWorld.FactionRelation.
struct FactionRelation {
  FactionId other = kNoFaction;
  int base_goodwill = 100;
  FactionRelationKind kind = FactionRelationKind::Neutral;
};

// RimWorld.PredatorThreat: a predator that hurt a member of the faction while
// hunting, and the tick of its latest such attack.
struct PredatorThreat {
  ThingId predator = kNoThing;
  int last_attack_ticks = 0;
};

struct Faction {
  // Faction.loadID, assigned by World::make_faction.
  FactionId id = kNoFaction;
  const FactionDef* def = nullptr;
  std::string name;
  // Faction.relations in list order.
  std::vector<FactionRelation> relations;
  bool defeated = false;
  bool hidden = false;
  bool temporary = false;
  bool never_flee = false;
  // Faction.predatorThreats in list order.
  std::vector<PredatorThreat> predator_threats;
};

// Faction.IsPlayer.
bool is_player(const Faction& faction);
// Faction.RelationWith: the stored relation with another faction. The game logs
// an error and returns a dummy relation for the faction itself or a missing
// entry; relations are complete for an episode, so the sim throws
// std::logic_error there.
const FactionRelation& relation_with(const Faction& faction, const Faction& other);
// Faction.RelationKindWith, BaseGoodwillWith and GoodwillWith. Goodwill is fixed
// for an episode and the GoodwillSituationManager cap is not modelled, so
// GoodwillWith equals the base goodwill.
FactionRelationKind relation_kind_with(const Faction& faction, const Faction& other);
int base_goodwill_with(const Faction& faction, const Faction& other);
int goodwill_with(const Faction& faction, const Faction& other);
// Scenario setup: stores one relation on both factions, as
// Faction.TryMakeInitialRelationsWith does for a pair without one, with the
// goodwill and kind the scenario gives instead of the ones it derives from
// GetInitialGoodwill. A later call for the pair overwrites both sides.
void set_relation(Faction& faction, Faction& other, int base_goodwill, FactionRelationKind kind);
// FactionUtility.HostileTo: false for a null faction or the faction itself,
// otherwise whether the stored relation kind is Hostile.
bool hostile_to(const Faction* faction, const Faction* other);

// Faction.HasPredatorRecentlyAttackedAnyone: whether the predator is on the
// faction's threat list (an expired entry stays until faction_manager_tick).
bool has_predator_recently_attacked_anyone(const Faction& faction, const Pawn& predator);

// The predator branch of Faction.Notify_MemberTookDamage on the member's
// Pawn.HomeFaction: nothing without an instigator or for the player faction;
// otherwise an instigator pawn whose current job is PredatorHunt goes on the
// threat list at the current tick (Faction.TookDamageFromPredator). The health
// area calls this from its Pawn_HealthTracker.PreApplyDamage port where the
// game notifies the home faction (Pawn_HealthTracker.cs:345), before the worn
// apparel's absorb checks. A colony slave's home faction is its
// Pawn_GuestTracker.SlaveFaction, which the sim does not model, so a colony
// slave hit by a hunting predator throws std::logic_error. The goodwill and
// factionHostileOnHarmByPlayer branches are deferred (relations are fixed for
// an episode).
void faction_notify_member_took_damage(World& world, const Pawn& member, const Thing* instigator);

// FactionManager.FactionManagerTick reduced to the predator threat expiry of
// each Faction.FactionTick, in faction list order. Each threat list is walked
// from its end; an expired entry (PredatorThreat.Expired: the predator is
// unspawned, or its last attack is at least 600 ticks old) is removed, and a
// predator still spawned is filed again in its map's AttackTargetsCache. The
// game loop calls this where TickManager.DoSingleTick calls World.WorldTick.
void faction_manager_tick(World& world);

}  // namespace rwsim
