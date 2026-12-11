// GenHostility, FactionUtility, the MentalState.ForceHostileTo overrides and
// the predator threats of Faction, on the vanilla pack. Each expectation is
// traced by hand through the C# rule order of GenHostility.HostileTo(Thing,
// Thing), numbered as the rules appear there: 1 a destroyed or identical pair,
// 4 hostileToAll, 5 traits, 6 ForceHostileTo, 7 IsPredatorHostileTo, 10 a pawn
// hosted by the other's faction, 11 two prisoners, 12 two slaves, 14 a host at
// peace with the other's faction, 16 non-aggressive roamers, 18 factionless
// humanlikes, 21 a null faction and 22 the faction relation.

#include <cstddef>
#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "rwsim/data/faction_defs.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/attack_targets_cache.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/mannable.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"
#include "world_fixture.hpp"

using namespace rwsim;
using rwsim::world_test::ids;

namespace {

// Test-only defs for properties no vanilla def carries: no TraitDef sets
// disableHostilityFromFaction and no DutyDef sets threatDisabled. The vanilla
// hostileToAll kinds (Nociosphere, FleshmassNucleus) are CompActivity entities
// that GenHostility.IsActivityDormant (rule 3, deferred) decides first, so the
// hostileToAll kind here is a fictional one on the Megaspider race. Built
// before the scene's World, so they outlive it.
struct FictionalDefs {
  TraitDef pirate_kinship;
  DutyDef stand_down;
  PawnKindDef ragewight;

  FictionalDefs() {
    const std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
    pirate_kinship.def_name = "PirateKinship";
    pirate_kinship.disable_hostility_from_faction = &pack->get<FactionDef>("Pirate");
    stand_down.def_name = "StandDown";
    stand_down.threat_disabled = true;
    ragewight.def_name = "Ragewight";
    ragewight.race = &pack->get<ThingDef>("Megaspider");
    ragewight.hostile_to_all = true;
  }
};

// A colony episode's vanilla factions on the fixture's 20x20 map: the colony at
// peace with the tribe and every other pair hostile, set before anything spawns
// because the attack targets cache files a target when it spawns. Pawns and
// buildings take the next free cell of rows 10 to 19 unless a test places them.
struct HostilityScene : FictionalDefs, world_test::Scene {
  Faction* tribe = nullptr;
  Faction* mechs = nullptr;
  Faction* insects = nullptr;
  Faction* entities = nullptr;
  Faction* horax = nullptr;
  int placed = 0;

  HostilityScene() {
    tribe = &add_faction("TribeCivil", "Tribe");
    mechs = &add_faction("Mechanoid", "Mechanoids");
    insects = &add_faction("Insect", "Insects");
    entities = &add_faction("Entities", "Entities");
    horax = &add_faction("HoraxCult", "Horax");
    std::deque<Faction>& factions = world.factions();
    for (std::size_t i = 0; i < factions.size(); ++i) {
      for (std::size_t j = i + 1; j < factions.size(); ++j) {
        set_relation(factions[i], factions[j], -100, FactionRelationKind::Hostile);
      }
    }
    set_relation(*colony, *tribe, 0, FactionRelationKind::Neutral);
  }

  Faction& add_faction(std::string_view def, std::string name) {
    return world.make_faction(&pack->get<FactionDef>(def), std::move(name));
  }
  const DutyDef& duty(std::string_view name) const { return pack->get<DutyDef>(name); }

  Cell place() {
    const int n = placed++;
    return Cell(n % 20, 10 + n / 20);
  }
  Pawn& pawn(std::string_view kind, const Faction* faction) { return spawn_pawn(kind, faction, place()); }
  Pawn& pawn_of_kind(const PawnKindDef& kind, const Faction* faction) {
    Pawn& made = *as_pawn(make_thing(world, kind.race));
    made.kind_def = &kind;
    made.faction = faction != nullptr ? faction->id : kNoFaction;
    spawn(world, made, place());
    return made;
  }
  Pawn& captive(std::string_view kind, const Faction* faction, const Faction& host, GuestStatus status) {
    Pawn& made = make_pawn(kind, faction);
    made.host_faction = host.id;
    made.guest_status = status;
    spawn(world, made, place());
    return made;
  }
  Building& building(std::string_view def, const Faction* faction, std::string_view stuff = "Steel") {
    return spawn_building(def, place(), faction, stuff);
  }
  void enter(Pawn& target, std::string_view state, const Faction* source = nullptr) {
    MentalStateRecord& record = target.ai.mind.mental_state.emplace();
    record.def = &pack->get<MentalStateDef>(state);
    record.source_faction = source != nullptr ? source->id : kNoFaction;
  }
  void give_job(Pawn& target, std::string_view job, Thing* target_a = nullptr) {
    Job& made = target.ai.cur_job.emplace();
    made.def = &pack->get<JobDef>(job);
    made.target_a = target_a;
  }
};

}  // namespace

TEST_CASE("faction relations read the stored kind and goodwill; self and missing relations throw") {
  HostilityScene s;
  CHECK(is_player(*s.colony));
  CHECK(!is_player(*s.pirates));
  CHECK(hostile_to(s.colony, s.pirates));
  CHECK(hostile_to(s.pirates, s.colony));
  CHECK(!hostile_to(s.colony, s.tribe));
  // FactionUtility.HostileTo: a null faction or the faction itself is never hostile.
  CHECK(!hostile_to(s.colony, s.colony));
  CHECK(!hostile_to(nullptr, s.colony));
  CHECK(!hostile_to(s.colony, nullptr));
  CHECK(relation_kind_with(*s.tribe, *s.colony) == FactionRelationKind::Neutral);
  CHECK_EQ(base_goodwill_with(*s.colony, *s.pirates), -100);
  CHECK_EQ(goodwill_with(*s.pirates, *s.colony), -100);
  CHECK_THROWS_AS(relation_with(*s.colony, *s.colony), std::logic_error);
  // A faction without relations. Nothing spawns after it: filing a target asks every faction.
  Faction& stranger = s.add_faction("TribeCivil", "Stranger");
  CHECK_THROWS_AS(relation_with(*s.colony, stranger), std::logic_error);
  CHECK_THROWS_AS(hostile_to(s.colony, &stranger), std::logic_error);

  // set_relation overwrites both sides in place.
  const std::size_t before = s.colony->relations.size();
  set_relation(*s.colony, *s.tribe, -80, FactionRelationKind::Hostile);
  CHECK_EQ(s.colony->relations.size(), before);
  CHECK(hostile_to(s.tribe, s.colony));
  CHECK_EQ(goodwill_with(*s.tribe, *s.colony), -80);
}

TEST_CASE("HostileTo for things: destroyed things, a thing itself and null factions, then the relation") {
  HostilityScene s;
  World& w = s.world;
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  Pawn& stray = s.pawn("Wolf_Timber", nullptr);
  // Plain faction pawns fall through every rule to the relation (rule 22).
  CHECK(hostile_to(w, colonist, raider));
  CHECK(hostile_to(w, raider, colonist));
  CHECK(!hostile_to(w, colonist, tribesman));
  CHECK(!hostile_to(w, colonist, colonist));
  // A factionless animal reaches the null faction rule (21) both ways.
  CHECK(!hostile_to(w, colonist, stray));
  CHECK(!hostile_to(w, stray, raider));
  CHECK(!hostile_to(w, stray, s.pirates));
  CHECK(!hostile_to(w, colonist, nullptr));
  // Buildings carry their faction into the relation; a factionless wall is hostile to nobody.
  Building& turret = s.building("Turret_MiniTurret", s.pirates);
  Building& wall = s.building("Wall", nullptr);
  CHECK(hostile_to(w, colonist, turret));
  CHECK(hostile_to(w, turret, colonist));
  CHECK(hostile_to(w, turret, s.colony));
  CHECK(!hostile_to(w, wall, colonist));
  CHECK(!hostile_to(w, wall, s.colony));
  // Rule 1, and Thing.Destroyed first in the Faction overload.
  destroy(w, raider);
  CHECK(!hostile_to(w, colonist, raider));
  CHECK(!hostile_to(w, raider, colonist));
  CHECK(!hostile_to(w, raider, s.colony));
}

TEST_CASE("factionless humanlikes are hostile only to factions with hostileToFactionlessHumanlikes") {
  HostilityScene s;
  World& w = s.world;
  Pawn& wild = s.pawn("WildMan", nullptr);
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  Pawn& cultist = s.pawn("Horaxian_Gunner", s.horax);
  Pawn& lancer = s.pawn("Mech_Lancer", s.mechs);
  Pawn& stray = s.pawn("Wolf_Timber", nullptr);
  // Rule 18 needs the flag on the other faction's def. HoraxCult, Mechanoid and Entities carry it;
  // PlayerColony and TribeCivil do not, so rule 21 ends with false there.
  CHECK(hostile_to(w, wild, cultist));
  CHECK(hostile_to(w, cultist, wild));
  CHECK(hostile_to(w, lancer, wild));
  CHECK(!hostile_to(w, wild, colonist));
  CHECK(!hostile_to(w, colonist, wild));
  CHECK(!hostile_to(w, wild, tribesman));
  // HostileTo(Thing, Faction) has the same rule.
  CHECK(hostile_to(w, wild, s.horax));
  CHECK(hostile_to(w, wild, s.entities));
  CHECK(!hostile_to(w, wild, s.colony));
  CHECK(!hostile_to(w, wild, s.tribe));
  // The flag applies to humanlikes only.
  CHECK(!hostile_to(w, stray, cultist));
  CHECK(!hostile_to(w, stray, s.horax));
}

TEST_CASE("hostileToAll kinds precede trait exemptions, which precede the faction relation") {
  HostilityScene s;
  World& w = s.world;
  Pawn& colonist = s.pawn("Colonist", s.colony);
  colonist.traits.push_back({&s.pirate_kinship, 0, false});
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& ragewight = s.pawn_of_kind(s.ragewight, nullptr);
  Pawn& pirate_ragewight = s.pawn_of_kind(s.ragewight, s.pirates);
  // Rule 4: a hostileToAll kind on either side wins, even factionless, against the trait and
  // against its own faction.
  CHECK(hostile_to(w, ragewight, colonist));
  CHECK(hostile_to(w, colonist, ragewight));
  CHECK(hostile_to(w, ragewight, s.colony));
  CHECK(hostile_to(w, pirate_ragewight, colonist));
  CHECK(hostile_to(w, pirate_ragewight, raider));
  // Rule 5: an unsuppressed trait disabling hostility from the other's faction, either way round.
  CHECK(!hostile_to(w, colonist, raider));
  CHECK(!hostile_to(w, raider, colonist));
  colonist.traits[0].suppressed = true;
  CHECK(hostile_to(w, colonist, raider));
  colonist.traits[0].suppressed = false;
  // HostileTo(Thing, Faction) has no trait rule.
  CHECK(hostile_to(w, colonist, s.pirates));
  // A trait naming the pirates does nothing against the tribe.
  set_relation(*s.colony, *s.tribe, -100, FactionRelationKind::Hostile);
  Pawn& tribal_raider = s.pawn("Tribal_Warrior", s.tribe);
  CHECK(hostile_to(w, colonist, tribal_raider));
}

TEST_CASE("berserk and warcall mental states force hostility, even against faction mates") {
  HostilityScene s;
  World& w = s.world;
  set_relation(*s.pirates, *s.tribe, 0, FactionRelationKind::Neutral);
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& mate = s.pawn("Colonist", s.colony);
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  CHECK(!hostile_to(w, mate, colonist));

  // Rule 6: MentalState_Berserk.ForceHostileTo is true for any thing and faction.
  s.enter(mate, "Berserk");
  CHECK(hostile_to(w, colonist, mate));
  CHECK(hostile_to(w, mate, colonist));
  CHECK(hostile_to(w, mate, s.colony));
  CHECK(force_hostile_to(w, mate, colonist));
  // Pawn.MentalState is null once dead, so a dead berserker is back to the relation.
  mate.health.state = PawnHealthState::Dead;
  CHECK(!mate.in_mental_state());
  CHECK(!hostile_to(w, mate, colonist));
  CHECK(!hostile_to(w, colonist, mate));
  mate.health.state = PawnHealthState::Mobile;

  // MentalState_BerserkWarcall with the pirates as source: the target is hostile
  // when it is hostile to the pirates (colony: yes, tribe after the override: no).
  s.enter(mate, "BerserkWarcall", s.pirates);
  CHECK(hostile_to(w, mate, colonist));
  CHECK(!hostile_to(w, mate, tribesman));
  CHECK(hostile_to(w, mate, s.colony));
  CHECK(!hostile_to(w, mate, s.tribe));
  // Without a source the faction rule is FactionUtility.HostileTo with a null faction.
  s.enter(mate, "BerserkWarcall");
  CHECK(!force_hostile_to(w, mate, *s.tribe));
  CHECK(!hostile_to(w, mate, s.tribe));
}

TEST_CASE("a warcall without a source answers through the other side's state or the order-free rules") {
  HostilityScene s;
  World& w = s.world;
  Pawn& mate = s.pawn("Colonist", s.colony);
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& ragewight = s.pawn_of_kind(s.ragewight, nullptr);
  Building& turret = s.building("Turret_MiniTurret", s.pirates);
  s.enter(mate, "BerserkWarcall");
  // MentalState_BerserkWarcall.ForceHostileTo(Thing) asks HostileTo(colonist, mate). Rules 1 to 5
  // do not decide and the colonist has no state, so the second half of rule 6 asks the warcall
  // again, which recurses without end in the game: the sim throws, whichever side is a. A turret
  // reaches the same rule 6.
  CHECK_THROWS_AS(hostile_to(w, mate, colonist), std::logic_error);
  CHECK_THROWS_AS(hostile_to(w, colonist, mate), std::logic_error);
  CHECK_THROWS_AS(force_hostile_to(w, mate, turret), std::logic_error);
  // A berserk colonist decides the first half of rule 6 of the inner call.
  s.enter(colonist, "Berserk");
  CHECK(force_hostile_to(w, mate, colonist));
  CHECK(hostile_to(w, mate, colonist));
  CHECK(hostile_to(w, colonist, mate));
  // A colonist in a warcall without a source asks the mate again, endlessly in the game too.
  s.enter(colonist, "BerserkWarcall");
  CHECK_THROWS_AS(force_hostile_to(w, mate, colonist), std::logic_error);
  // A colonist in the pirates' warcall answers HostileTo(mate, pirates): the colony's relation.
  s.enter(colonist, "BerserkWarcall", s.pirates);
  CHECK(force_hostile_to(w, mate, colonist));
  // Rule 4 of the inner call: a hostileToAll kind.
  CHECK(force_hostile_to(w, mate, ragewight));
  // Rule 5 of the inner call: the mate's trait disables hostility from the raider's faction.
  mate.traits.push_back({&s.pirate_kinship, 0, false});
  CHECK(!force_hostile_to(w, mate, raider));
  CHECK(!hostile_to(w, mate, raider));
  // Rule 1 of the inner call: the mate itself.
  CHECK(!force_hostile_to(w, mate, mate));
}

TEST_CASE("manhunters attack humanlikes, their factions, entities and mechanoids, not roamers or wild animals") {
  HostilityScene s;
  World& w = s.world;
  Pawn& wolf = s.pawn("Wolf_Timber", nullptr);
  s.enter(wolf, "Manhunter");
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& colony_cow = s.pawn("Cow", s.colony);
  Pawn& pirate_cow = s.pawn("Cow", s.pirates);
  Pawn& stray = s.pawn("Wolf_Timber", nullptr);
  Pawn& wild = s.pawn("WildMan", nullptr);
  Pawn& lancer = s.pawn("Mech_Lancer", s.mechs);
  Pawn& spider = s.pawn("Megaspider", s.insects);
  // ForceHostileTo(Thing): a non-roamer with a faction defers to ForceHostileTo(Faction),
  // true for a humanlike faction.
  CHECK(hostile_to(w, wolf, colonist));
  CHECK(hostile_to(w, colonist, wolf));
  // A roamer is never forced; the pirate cow then reaches rule 21 with the wolf's null faction,
  // and rule 16 spares the colony cow before that.
  CHECK(!hostile_to(w, wolf, pirate_cow));
  CHECK(!hostile_to(w, wolf, colony_cow));
  // A factionless target is forced only when it is a humanlike pawn.
  CHECK(hostile_to(w, wolf, wild));
  CHECK(!hostile_to(w, wolf, stray));
  // Non-humanlike factions: only the mechanoid faction (and Anomaly's entities).
  CHECK(hostile_to(w, wolf, lancer));
  CHECK(!hostile_to(w, wolf, spider));
  CHECK(hostile_to(w, wolf, s.colony));
  CHECK(hostile_to(w, wolf, s.mechs));
  CHECK(hostile_to(w, wolf, s.entities));
  CHECK(!hostile_to(w, wolf, s.insects));
  // A factionless building is not forced either.
  Building& wall = s.building("Wall", nullptr);
  CHECK(!hostile_to(w, wolf, wall));
}

TEST_CASE("a disturbed cocoon's insects spare insects and wild or roaming animals") {
  HostilityScene s;
  World& w = s.world;
  Pawn& spider = s.pawn("Megaspider", nullptr);
  s.enter(spider, "CocoonDisturbed");
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& other_spider = s.pawn("Megaspider", s.insects);
  Pawn& colony_wolf = s.pawn("Wolf_Timber", s.colony);
  Pawn& colony_cow = s.pawn("Cow", s.colony);
  Pawn& stray = s.pawn("Wolf_Timber", nullptr);
  Building& turret = s.building("Turret_MiniTurret", s.colony);
  CHECK(hostile_to(w, spider, colonist));
  CHECK(!hostile_to(w, spider, other_spider));
  CHECK(hostile_to(w, spider, colony_wolf));
  CHECK(!hostile_to(w, spider, colony_cow));
  CHECK(!hostile_to(w, spider, stray));
  CHECK(hostile_to(w, spider, turret));
  CHECK(hostile_to(w, spider, s.colony));
  CHECK(hostile_to(w, spider, s.insects));
}

TEST_CASE("prisoners and slaves: hosts, fellow captives and the host's non-enemies are not hostile") {
  HostilityScene s;
  World& w = s.world;
  Pawn& colonist = s.pawn("Colonist", s.colony);
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  Pawn& lancer = s.pawn("Mech_Lancer", s.mechs);
  Pawn& prisoner = s.captive("Mercenary_Gunner", s.pirates, *s.colony, GuestStatus::Prisoner);
  // Rule 10: a pawn hosted by the other's faction.
  CHECK(!hostile_to(w, colonist, prisoner));
  CHECK(!hostile_to(w, prisoner, colonist));
  CHECK(!hostile_to(w, prisoner, s.colony));
  // Rule 14: the prisoner's host (colony) is not hostile to the tribe.
  CHECK(!hostile_to(w, tribesman, prisoner));
  CHECK(!hostile_to(w, prisoner, tribesman));
  CHECK(!hostile_to(w, prisoner, s.tribe));
  // The host's enemies stay enemies (rule 14 fails, rule 22 decides).
  CHECK(hostile_to(w, prisoner, lancer));
  CHECK(hostile_to(w, prisoner, s.mechs));
  // A raider of the prisoner's own faction: the relation of a faction with itself is false.
  CHECK(!hostile_to(w, raider, prisoner));
  // Rule 11: two prisoners, whatever their factions and hosts.
  Pawn& other_prisoner = s.captive("Horaxian_Gunner", s.horax, *s.tribe, GuestStatus::Prisoner);
  CHECK(!hostile_to(w, prisoner, other_prisoner));
  // Rule 12: two slaves of hostile factions (a slave's faction is its host).
  Pawn& colony_slave = s.captive("Tribal_Warrior", s.colony, *s.colony, GuestStatus::Slave);
  Pawn& pirate_slave = s.captive("Tribal_Warrior", s.pirates, *s.pirates, GuestStatus::Slave);
  CHECK(!hostile_to(w, colony_slave, pirate_slave));
  // A slave against a free enemy passes rule 14 (its host is hostile) and reaches the relation.
  CHECK(hostile_to(w, colony_slave, raider));
  CHECK(hostile_to(w, raider, colony_slave));
}

TEST_CASE("colony roamers are not hostile unless aggro, fighting or recently engaged") {
  HostilityScene s;
  World& w = s.world;
  w.set_tick(1000);
  Pawn& cow = s.pawn("Cow", s.colony);
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& colonist = s.pawn("Colonist", s.colony);
  // Rule 16: Pawn.ThreatDisabledBecauseNonAggressiveRoamer on the colony cow.
  CHECK(!hostile_to(w, cow, raider));
  CHECK(!hostile_to(w, raider, cow));
  CHECK(threat_disabled(w, cow, &raider));
  CHECK(threat_disabled(w, cow, nullptr));
  // The raider is disabled as a target for the cow, not for a colonist.
  CHECK(threat_disabled(w, raider, &cow));
  CHECK(!threat_disabled(w, raider, &colonist));
  // Engaged within the last 360 ticks: 1000 < 700 + 360.
  cow.ai.mind.last_engage_target_tick = 700;
  CHECK(hostile_to(w, cow, raider));
  CHECK(!threat_disabled(w, cow, &raider));
  // 1000 < 640 + 360 is false: the exemption returns.
  cow.ai.mind.last_engage_target_tick = 640;
  CHECK(!hostile_to(w, cow, raider));
  // PawnUtility.IsFighting through the current job.
  s.give_job(cow, "AttackMelee", &raider);
  CHECK(hostile_to(w, cow, raider));
  s.give_job(cow, "GotoWander");
  CHECK(!hostile_to(w, cow, raider));
  cow.ai.cur_job.reset();
  // Tantrum (MentalState_TantrumAll) is an aggro state without a ForceHostileTo override.
  s.enter(cow, "Tantrum");
  CHECK(!force_hostile_to(w, cow, raider));
  CHECK(hostile_to(w, cow, raider));
  cow.ai.mind.mental_state.reset();
  // Only player roamers are exempt; HostileTo(Thing, Faction) has no roamer rule.
  Pawn& pirate_cow = s.pawn("Cow", s.pirates);
  CHECK(hostile_to(w, pirate_cow, colonist));
  CHECK(hostile_to(w, cow, s.pirates));
}

TEST_CASE("a hediff stage that removes the roam interval ends roaming and the roamer exemptions") {
  HostilityScene s;
  World& w = s.world;
  w.set_tick(1000);
  Pawn& cow = s.pawn("Cow", s.colony);
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& wolf = s.pawn("Wolf_Timber", nullptr);
  Pawn& spider = s.pawn("Megaspider", nullptr);
  s.enter(wolf, "Manhunter");
  s.enter(spider, "CocoonDisturbed");
  CHECK(roamer(cow));
  CHECK(threat_disabled(w, cow, &raider));
  CHECK(!hostile_to(w, wolf, cow));
  CHECK(!hostile_to(w, spider, cow));
  // Odyssey's SentienceCatalyst has a single stage with removeRoamMtb, so Pawn.RoamMtbDays is
  // null (HediffSet.RemoveRoamMtb) at any severity.
  const HediffDef& catalyst = s.pack->get<HediffDef>("SentienceCatalyst");
  REQUIRE(catalyst.stages.size() == 1);
  REQUIRE(catalyst.stages[0].remove_roam_mtb);
  HediffRecord& hediff = cow.health.hediffs.emplace_back();
  hediff.def = &catalyst;
  hediff.severity = 1.0f;
  CHECK(!roamer(cow));
  CHECK(!fence_blocked(cow));
  CHECK(!should_avoid_fences(cow));
  // No longer a non-aggressive roamer (rule 16): the cow meets the raider through the relation, and
  // MentalState_Manhunter and MentalState_CocoonDisturbed no longer spare it.
  CHECK(!threat_disabled(w, cow, &raider));
  CHECK(hostile_to(w, cow, raider));
  CHECK(hostile_to(w, wolf, cow));
  CHECK(hostile_to(w, spider, cow));
}

TEST_CASE("threat_disabled: unspawned, inactive, stand-down and downed pawns, foam turrets, unspawned hives") {
  HostilityScene s;
  World& w = s.world;
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& colonist = s.pawn("Colonist", s.colony);
  CHECK(!threat_disabled(w, raider, nullptr));
  const Cell raider_cell = raider.position;
  despawn(w, raider);
  CHECK(threat_disabled(w, raider, nullptr));
  spawn(w, raider, raider_cell);
  raider.ai.mind.active = false;
  CHECK(threat_disabled(w, raider, &colonist));
  raider.ai.mind.active = true;
  raider.ai.mind.duty.emplace().def = &s.stand_down;
  CHECK(threat_disabled(w, raider, &colonist));
  raider.ai.mind.duty->def = &s.duty("HuntEnemiesIndividual");
  CHECK(!threat_disabled(w, raider, &colonist));
  // Downed: disabled for everyone, including a hunter whose duty attacks the downed
  // when starving (the food need is out of scope, so nobody starves).
  raider.health.state = PawnHealthState::Down;
  CHECK(threat_disabled(w, raider, nullptr));
  colonist.ai.mind.duty.emplace().def = &s.duty("HuntEnemiesIndividual");
  colonist.ai.mind.duty->attack_downed_if_starving = true;
  CHECK(threat_disabled(w, raider, &colonist));
  raider.health.state = PawnHealthState::Mobile;

  Building& turret = s.building("Turret_MiniTurret", s.pirates);
  Building& foam = s.building("Turret_FoamTurret", s.pirates);
  Building& hive = s.building("Hive", nullptr, {});
  Building& wall = s.building("Wall", nullptr);
  CHECK(!threat_disabled(w, turret, nullptr));
  CHECK(threat_disabled(w, foam, nullptr));
  CHECK(!threat_disabled(w, hive, nullptr));
  despawn(w, hive);
  CHECK(threat_disabled(w, hive, nullptr));
  CHECK_THROWS_AS(threat_disabled(w, wall, nullptr), std::logic_error);

  CHECK(is_attack_target(raider));
  CHECK(is_attack_target(turret));
  CHECK(is_attack_target(foam));
  CHECK(is_attack_target(hive));
  CHECK(!is_attack_target(wall));
  CHECK(is_attack_target_searcher(raider));
  CHECK(is_attack_target_searcher(turret));
  CHECK(!is_attack_target_searcher(hive));
  CHECK(!is_attack_target_searcher(wall));
}

TEST_CASE("a turret is threat-disabled while unpowered or, when mannable, while nobody mans it") {
  HostilityScene s;
  World& w = s.world;
  w.set_tick(500);
  Building& mini = s.building("Turret_MiniTurret", s.pirates);
  Building& mortar = s.spawn_building("Turret_Mortar", Cell(4, 4), s.pirates, "Steel");
  // The sim has no power nets, so the mini-turret's CompPowerTrader starts on
  // until the scenario turns it off.
  CHECK(!threat_disabled(w, mini, nullptr));
  mini.power_on = false;
  CHECK(threat_disabled(w, mini, nullptr));
  CHECK(!is_potential_threat(w, mini));
  // The mortar has no power comp, and nobody has manned it.
  CHECK(threat_disabled(w, mortar, nullptr));
  CHECK(!is_active_threat_to(w, mortar, *s.colony));
  Thing* threat = nullptr;
  CHECK(!any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == nullptr);
  mini.power_on = true;
  CHECK(any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == &mini);
  // A pirate at the mortar on tick 500 keeps it a threat through tick 501.
  Pawn& gunner = s.pawn("Mercenary_Gunner", s.pirates);
  man_for_a_tick(w, mortar, gunner);
  CHECK(!threat_disabled(w, mortar, nullptr));
  CHECK(is_active_threat_to(w, mortar, *s.colony));
  w.set_tick(501);
  CHECK(!threat_disabled(w, mortar, nullptr));
  w.set_tick(502);
  CHECK(threat_disabled(w, mortar, nullptr));
}

TEST_CASE("potential and active threats exclude panic fleeing or captive pawns, hives and disabled turrets") {
  HostilityScene s;
  World& w = s.world;
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  CHECK(is_potential_threat(w, raider));
  CHECK(is_active_threat_to(w, raider, *s.colony));
  CHECK(is_active_threat_to(w, raider, *s.tribe));
  CHECK(is_potential_threat(w, tribesman));
  CHECK(!is_active_threat_to(w, tribesman, *s.colony));
  s.enter(raider, "PanicFlee");
  CHECK(!is_potential_threat(w, raider));
  CHECK(!is_active_threat_to(w, raider, *s.colony));
  raider.ai.mind.mental_state.reset();
  raider.health.state = PawnHealthState::Down;
  CHECK(!is_active_threat_to(w, raider, *s.colony));
  raider.health.state = PawnHealthState::Mobile;
  Pawn& prisoner = s.captive("Mercenary_Gunner", s.pirates, *s.tribe, GuestStatus::Prisoner);
  CHECK(!is_potential_threat(w, prisoner));
  CHECK(!is_active_threat_to(w, prisoner, *s.colony));

  Building& hive = s.building("Hive", nullptr, {});
  Building& turret = s.building("Turret_MiniTurret", s.pirates);
  Building& foam = s.building("Turret_FoamTurret", s.pirates);
  CHECK(!is_potential_threat(w, hive));
  CHECK(is_active_threat_to(w, turret, *s.colony));
  CHECK(!is_active_threat_to(w, turret, *s.pirates));
  CHECK(!is_active_threat_to(w, foam, *s.colony));
}

TEST_CASE("any_hostile_active_threat_to answers with the first active threat in the cache's set order") {
  HostilityScene s;
  World& w = s.world;
  Pawn& a = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(0, 0));
  Pawn& b = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(1, 0));
  Pawn& tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(2, 0));
  Thing* threat = nullptr;
  CHECK(any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == &a);
  // Despawning a frees slot 0 of the colony's .NET HashSet, and c takes it: the set reads c, b.
  despawn(w, a);
  Pawn& c = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(3, 0));
  CHECK_EQ(ids(s.map->attack_targets_cache().targets_hostile_to_colony()), ids({&c, &b}));
  CHECK(any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == &c);
  // A downed pawn is threat-disabled, so the search moves on to b.
  c.health.state = PawnHealthState::Down;
  CHECK(any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == &b);
  CHECK(any_hostile_active_threat_to(*s.map, *s.colony));
  CHECK(any_hostile_active_threat_to_player(*s.map));
  CHECK(is_active_threat_to_player(w, b));
  CHECK(!is_active_threat_to_player(w, c));
  CHECK(!is_active_threat_to_player(w, tribesman));
  // With both down there is none, and the out parameter is cleared.
  b.health.state = PawnHealthState::Down;
  CHECK(!any_hostile_active_threat_to(*s.map, *s.colony, threat));
  CHECK(threat == nullptr);
  CHECK(!any_hostile_active_threat_to(*s.map, *s.colony));
  CHECK(!any_hostile_active_threat_to_player(*s.map));
}

TEST_CASE("the player threat queries need a player faction") {
  World bare{world_test::vanilla_pack(), 1};
  bare.make_faction(&world_test::vanilla_pack()->get<FactionDef>("Pirate"), "Pirates");
  Map& map = bare.create_map({10, 10});
  CHECK_THROWS_AS(any_hostile_active_threat_to_player(map), std::logic_error);
  CHECK_THROWS_AS(is_active_threat_to_player(bare, bare.make<Building>()), std::logic_error);
}

TEST_CASE("a hunting predator is hostile to its prey's faction mates within 12 cells and to the faction anywhere") {
  HostilityScene s;
  World& w = s.world;
  Pawn& wolf = s.spawn_pawn("Wolf_Timber", nullptr, Cell(2, 2));
  Pawn& prey = s.spawn_pawn("Colonist", s.colony, Cell(14, 2));
  Pawn& far_prey = s.spawn_pawn("Colonist", s.colony, Cell(14, 3));
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(2, 8));
  Pawn& tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(3, 2));
  // Without a hunt the factionless wolf meets rule 21.
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, wolf, s.colony));
  // GenHostility.GetPreyOfMyFaction finds the prey 12 cells east, and IntVec3.InHorDistOf holds:
  // 12 * 12 + 0 * 0 = 144 <= 12 * 12. Rule 7 then makes every colonist hostile, both ways.
  s.give_job(wolf, "PredatorHunt", &prey);
  CHECK(hostile_to(w, wolf, colonist));
  CHECK(hostile_to(w, colonist, wolf));
  CHECK(hostile_to(w, wolf, prey));
  CHECK(hostile_to(w, wolf, s.colony));
  // Only the prey's faction counts.
  CHECK(!hostile_to(w, wolf, tribesman));
  CHECK(!hostile_to(w, wolf, s.tribe));
  // Prey 12 cells east and 1 north: 144 + 1 = 145 > 144. The Faction overload has no distance check.
  wolf.ai.cur_job->target_a = &far_prey;
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, colonist, wolf));
  CHECK(hostile_to(w, wolf, s.colony));
  // An ended driver, dead prey, prey of another faction and another job find no colony prey.
  wolf.ai.cur_job->target_a = &prey;
  wolf.ai.driver.ended = true;
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, wolf, s.colony));
  wolf.ai.driver.ended = false;
  prey.health.state = PawnHealthState::Dead;
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, wolf, s.colony));
  prey.health.state = PawnHealthState::Mobile;
  wolf.ai.cur_job->target_a = &tribesman;
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, wolf, s.colony));
  CHECK(hostile_to(w, wolf, tribesman));
  CHECK(hostile_to(w, wolf, s.tribe));
  s.give_job(wolf, "AttackMelee", &prey);
  CHECK(!hostile_to(w, wolf, colonist));
  CHECK(!hostile_to(w, wolf, s.colony));
}

TEST_CASE("a hunting predator that hurts a member is remembered by the member's faction") {
  HostilityScene s;
  World& w = s.world;
  Pawn& wolf = s.spawn_pawn("Wolf_Timber", nullptr, Cell(2, 2));
  Pawn& second_wolf = s.spawn_pawn("Wolf_Timber", nullptr, Cell(2, 4));
  Pawn& tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(3, 2));
  Pawn& far_tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(19, 19));
  Pawn& raider = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(5, 5));
  Building& turret = s.spawn_building("Turret_MiniTurret", Cell(6, 5), s.pirates, "Steel");
  s.give_job(wolf, "PredatorHunt", &tribesman);
  s.give_job(second_wolf, "PredatorHunt", &tribesman);
  // Faction.Notify_MemberTookDamage: an instigator whose job is PredatorHunt joins the list at the
  // current tick (Faction.TookDamageFromPredator).
  w.set_tick(100);
  faction_notify_member_took_damage(w, tribesman, &wolf);
  REQUIRE(s.tribe->predator_threats.size() == 1);
  CHECK_EQ(s.tribe->predator_threats[0].predator, wolf.id);
  CHECK_EQ(s.tribe->predator_threats[0].last_attack_ticks, 100);
  // Another bite renews the entry in place; another predator is appended.
  w.set_tick(250);
  faction_notify_member_took_damage(w, tribesman, &wolf);
  w.set_tick(300);
  faction_notify_member_took_damage(w, tribesman, &second_wolf);
  REQUIRE(s.tribe->predator_threats.size() == 2);
  CHECK_EQ(s.tribe->predator_threats[0].predator, wolf.id);
  CHECK_EQ(s.tribe->predator_threats[0].last_attack_ticks, 250);
  CHECK_EQ(s.tribe->predator_threats[1].predator, second_wolf.id);
  CHECK_EQ(s.tribe->predator_threats[1].last_attack_ticks, 300);
  CHECK(has_predator_recently_attacked_anyone(*s.tribe, wolf));
  // Remembered, the wolf stays hostile to the tribe and every member at any distance after its
  // hunt ends (Faction.HasPredatorRecentlyAttackedAnyone in both IsPredatorHostileTo overloads).
  wolf.ai.cur_job.reset();
  CHECK(hostile_to(w, wolf, far_tribesman));
  CHECK(hostile_to(w, far_tribesman, wolf));
  CHECK(hostile_to(w, wolf, s.tribe));
  CHECK(!hostile_to(w, wolf, s.colony));
  // Nothing without an instigator, for an instigator that is not hunting (the wolf now, the
  // raider, a turret), for a factionless member, or for the player faction even when hunted.
  Pawn& colonist = s.spawn_pawn("Colonist", s.colony, Cell(6, 6));
  Pawn& stray = s.spawn_pawn("Wolf_Timber", nullptr, Cell(7, 7));
  faction_notify_member_took_damage(w, tribesman, nullptr);
  faction_notify_member_took_damage(w, tribesman, &wolf);
  faction_notify_member_took_damage(w, tribesman, &raider);
  faction_notify_member_took_damage(w, tribesman, &turret);
  faction_notify_member_took_damage(w, stray, &second_wolf);
  faction_notify_member_took_damage(w, colonist, &second_wolf);
  REQUIRE(s.tribe->predator_threats.size() == 2);
  CHECK_EQ(s.tribe->predator_threats[0].last_attack_ticks, 250);
  CHECK_EQ(s.tribe->predator_threats[1].last_attack_ticks, 300);
  CHECK(s.colony->predator_threats.empty());
  // A colony slave's home faction is its SlaveFaction, which the sim does not model.
  Pawn& slave = s.captive("Tribal_Warrior", s.colony, *s.colony, GuestStatus::Slave);
  CHECK_THROWS_AS(faction_notify_member_took_damage(w, slave, &second_wolf), std::logic_error);
  faction_notify_member_took_damage(w, slave, &raider);
  CHECK(s.colony->predator_threats.empty());
}

TEST_CASE("faction_manager_tick forgets a predator 600 ticks after its last bite or once it despawns") {
  HostilityScene s;
  World& w = s.world;
  AttackTargetsCache& cache = s.map->attack_targets_cache();
  Pawn& wolf = s.spawn_pawn("Wolf_Timber", nullptr, Cell(2, 2));
  Pawn& tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(3, 2));
  s.give_job(wolf, "PredatorHunt", &tribesman);
  w.set_tick(100);
  faction_notify_member_took_damage(w, tribesman, &wolf);
  // JobDriver_PredatorHunt refiles the wolf after a bite; then its hunt ends.
  cache.update_target(wolf);
  wolf.ai.cur_job.reset();
  CHECK(cache.targets_hostile_to_faction(s.tribe->id).contains(&wolf));
  // PredatorThreat.Expired is TicksGame >= lastAttackTicks + 600: not yet at 699.
  w.set_tick(699);
  faction_manager_tick(w);
  CHECK(has_predator_recently_attacked_anyone(*s.tribe, wolf));
  CHECK(cache.targets_hostile_to_faction(s.tribe->id).contains(&wolf));
  // At 700 = 100 + 600 it expires, and Faction.FactionTick refiles the wolf, now hostile to nobody.
  w.set_tick(700);
  faction_manager_tick(w);
  CHECK(s.tribe->predator_threats.empty());
  CHECK(!hostile_to(w, wolf, s.tribe));
  CHECK(!cache.targets_hostile_to_faction(s.tribe->id).contains(&wolf));
  // An unspawned predator expires at the next tick, however recent its bite.
  s.give_job(wolf, "PredatorHunt", &tribesman);
  faction_notify_member_took_damage(w, tribesman, &wolf);
  REQUIRE(s.tribe->predator_threats.size() == 1);
  despawn(w, wolf);
  faction_manager_tick(w);
  CHECK(s.tribe->predator_threats.empty());
}

TEST_CASE("faction_manager_tick expires a faction's threats from the end, which orders the freed cache slots") {
  HostilityScene s;
  World& w = s.world;
  AttackTargetsCache& cache = s.map->attack_targets_cache();
  Pawn& p0 = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(0, 0));
  Pawn& tribesman = s.spawn_pawn("Tribal_Warrior", s.tribe, Cell(5, 5));
  Pawn& wolf1 = s.spawn_pawn("Wolf_Timber", nullptr, Cell(4, 5));
  Pawn& wolf2 = s.spawn_pawn("Wolf_Timber", nullptr, Cell(6, 5));
  w.set_tick(100);
  for (Pawn* wolf : {&wolf1, &wolf2}) {
    s.give_job(*wolf, "PredatorHunt", &tribesman);
    cache.update_target(*wolf);
    faction_notify_member_took_damage(w, tribesman, wolf);
  }
  for (Pawn* wolf : {&wolf1, &wolf2}) {
    wolf->ai.cur_job.reset();
    cache.update_target(*wolf);
  }
  // The tribe's set holds the raider in slot 0 and the wolves in slots 1 and 2; refiling a wolf
  // frees its slot and takes it straight back.
  CHECK_EQ(ids(cache.targets_hostile_to_faction(s.tribe->id)), ids({&p0, &wolf1, &wolf2}));
  // Both threats expire at 700. Walking the list from the end refiles wolf2 and then wolf1, so the
  // .NET HashSet's free list starts at slot 1, then slot 2, and the next raiders fill them in spawn
  // order. A walk from the front would free slot 2 last and list p0, p2, p1.
  w.set_tick(700);
  faction_manager_tick(w);
  Pawn& p1 = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(0, 1));
  Pawn& p2 = s.spawn_pawn("Mercenary_Gunner", s.pirates, Cell(0, 2));
  CHECK_EQ(ids(cache.targets_hostile_to_faction(s.tribe->id)), ids({&p0, &p1, &p2}));
}

TEST_CASE("machines like pawns that are neither factionless beasts, their prisoners nor enemies") {
  HostilityScene s;
  World& w = s.world;
  Pawn& wild = s.pawn("WildMan", nullptr);
  CHECK(!machines_like(w, s.mechs, wild));
  wild.host_faction = s.mechs->id;
  CHECK(machines_like(w, s.mechs, wild));
  wild.guest_status = GuestStatus::Prisoner;
  CHECK(!machines_like(w, s.mechs, wild));
  Pawn& stray = s.pawn("Wolf_Timber", nullptr);
  CHECK(!machines_like(w, s.mechs, stray));
  // A factionless humanlike who is not a wild man passes the first rule.
  Pawn& loner = s.pawn("Colonist", nullptr);
  CHECK(machines_like(w, s.mechs, loner));
  Pawn& raider = s.pawn("Mercenary_Gunner", s.pirates);
  CHECK(!machines_like(w, s.mechs, raider));
  // A factionless machine (a null faction): Faction.HostileTo(null) is false, and the stray's null host
  // faction is the machine's, so it likes both.
  CHECK(machines_like(w, nullptr, stray));
  CHECK(machines_like(w, nullptr, raider));
  Pawn& tribesman = s.pawn("Tribal_Warrior", s.tribe);
  CHECK(!machines_like(w, s.mechs, tribesman));
  set_relation(*s.tribe, *s.mechs, 0, FactionRelationKind::Neutral);
  CHECK(machines_like(w, s.mechs, tribesman));
  // A prisoner of the machines' faction is disliked even if its faction is friendly.
  tribesman.host_faction = s.mechs->id;
  tribesman.guest_status = GuestStatus::Prisoner;
  CHECK(!machines_like(w, s.mechs, tribesman));
}

TEST_CASE("pawn status helpers follow the Pawn and guest tracker properties") {
  HostilityScene s;
  World& w = s.world;
  Pawn& colonist = s.pawn("Colonist", s.colony);
  CHECK(is_colonist(w, colonist));
  CHECK(is_free_colonist(w, colonist));
  CHECK(is_free_non_slave_colonist(w, colonist));
  CHECK(is_colonist_player_controlled(w, colonist));
  CHECK(colonist.is_freeman());
  s.enter(colonist, "PanicFlee");
  CHECK(!is_colonist_player_controlled(w, colonist));
  CHECK(!in_aggro_mental_state(colonist));
  s.enter(colonist, "Tantrum");
  CHECK(in_aggro_mental_state(colonist));
  colonist.ai.mind.mental_state.reset();
  const Cell colonist_cell = colonist.position;
  despawn(w, colonist);
  CHECK(!is_colonist_player_controlled(w, colonist));
  spawn(w, colonist, colonist_cell);

  // A secure slave counts as a colonist and is player controlled; an insecure one is neither.
  Pawn& slave = s.captive("Tribal_Warrior", s.colony, *s.colony, GuestStatus::Slave);
  CHECK(slave_is_secure(slave));
  CHECK(is_colonist(w, slave));
  CHECK(!is_free_colonist(w, slave));
  CHECK(is_slave_of_colony(w, slave));
  CHECK(is_colonist_player_controlled(w, slave));
  slave.released = true;
  CHECK(!slave_is_secure(slave));
  CHECK(!is_colonist(w, slave));
  slave.released = false;
  s.give_job(slave, "GotoWander");
  slave.ai.cur_job->exit_map_on_arrival = true;
  CHECK(!slave_is_secure(slave));
  despawn(w, slave);
  CHECK(slave_is_secure(slave));
  CHECK(is_colonist(w, slave));
  CHECK(!is_colonist_player_controlled(w, slave));
  Pawn& pirate_slave = s.captive("Tribal_Warrior", s.pirates, *s.pirates, GuestStatus::Slave);
  CHECK(!is_slave_of_colony(w, pirate_slave));

  Pawn& prisoner = s.captive("Mercenary_Gunner", s.pirates, *s.colony, GuestStatus::Prisoner);
  CHECK(prisoner.is_prisoner());
  CHECK(is_prisoner_of_colony(w, prisoner));
  CHECK(!is_colonist(w, prisoner));
  CHECK(!prisoner.is_freeman());
  Pawn& tribal_prisoner = s.captive("Mercenary_Gunner", s.pirates, *s.tribe, GuestStatus::Prisoner);
  CHECK(!is_prisoner_of_colony(w, tribal_prisoner));

  // Pawn.FenceBlocked reads the job's ignoreFenceBlocked, which vanilla sets on GotoShip.
  Pawn& cow = s.pawn("Cow", s.colony);
  CHECK(roamer(cow));
  CHECK(fence_blocked(cow));
  CHECK(should_avoid_fences(cow));
  s.give_job(cow, "GotoShip");
  CHECK(!fence_blocked(cow));
  s.give_job(cow, "GotoWander");
  CHECK(fence_blocked(cow));
  s.give_job(cow, "AttackMelee", &colonist);
  CHECK(fence_blocked(cow));
  CHECK(is_fighting(cow));
  CHECK(!is_fighting(colonist));
  CHECK(!roamer(colonist));

  Pawn& wild = s.pawn("WildMan", nullptr);
  CHECK(is_wild_man(wild));
  CHECK(non_humanlike_or_wild_man(wild));
  CHECK(!is_wild_man(colonist));
  CHECK(!non_humanlike_or_wild_man(colonist));
  CHECK(non_humanlike_or_wild_man(cow));
  CHECK(humanlike(colonist));
  CHECK(!humanlike(cow));

  Pawn& blank = w.make<Pawn>();
  blank.def = world_test::thing_def("Human");
  CHECK_THROWS_AS(kind_def_of(blank), std::logic_error);
  CHECK_THROWS_AS(race_props(w.make<Pawn>()), std::logic_error);
}
