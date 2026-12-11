#pragma once

// What a real RimWorld 1.6 game lets a scenario's listed pawn have: the one
// check of a PawnSpec's kind, weapon and loadout overrides (docs/scenario.md,
// "Loadout overrides"), which ScenarioSpec::from_json runs on every listed
// pawn and the tests run on specs they build.
//
// The principle: a loadout is legal when a player can reach it in the game,
// exploits included, since players knowingly use every mechanic that can be
// used. What the game's generators or the healing specification's caps
// produce is not the bound. So the check refuses two things only, each with
// its reason: what no player path reaches, and what the sim does not run
// (a deferred rule, named as such). In order:
//   - a kind or def name the pack does not have, a weapon that is not one or
//     whose stuff cannot make it (ThingMaker and StuffProperties.CanMake);
//   - a royal title the kind is given that grants abilities: reachable, but
//     Pawn_RoyaltyTracker.UpdateAvailableAbilities is deferred;
//   - a loadout field on a kind that is not humanlike: genes, a psylink and an
//     inventory are a humanlike's (Pawn_GeneTracker, the psychic entropy
//     tracker of a flesh pawn, Pawn_InventoryTracker);
//   - genes: one of each (Pawn_GeneTracker holds a def once), each with its
//     prerequisite (GeneDef.prerequisite, which both of the game's gene
//     editors require even with their restrictions off,
//     GeneCreationDialogBase.CanAccept), and no gene giving an ability the
//     vanilla AI casts (aiCanUse) whose effect the sim does not run. Two genes
//     sharing an exclusionTag pass: the xenogerm editor assembles them (and the
//     xenotype editor with its restrictions off), and the game overrides one
//     (Pawn_GeneTracker.CheckForOverrides), as the generator does;
//   - the psylink: a level of 1 to the psylink's maxSeverity (Hediff_Level
//     clamps to it) and a psyfocus of 0 to 1 (the tracker clamps to it); each
//     psycast held once (Pawn_AbilityTracker.GainAbility keeps one per def)
//     and one the sim runs. A psycast above the level passes: the psytrainer
//     teaches it to any psylinked pawn after a warning
//     (CompUseEffect_GainAbility.ConfirmMessage), and the pawn holds it
//     without casting it (Psycast.GizmoDisabled and CanCast ask for the
//     level);
//   - apparel: apparel at all, of stuff that can make it, worn by adults,
//     covering a part of the kind's body (ApparelProperties.PawnCanWear,
//     HasPartsToWear); one utility or belt-layer item, since two listed
//     apparel that cannot be worn together cannot both be worn
//     (ApparelUtility.CanWearTogether: Pawn_ApparelTracker.Wear takes the other
//     off); and none giving an ability or a verb other than a utility pack's,
//     which the sim does not run;
//   - a shield that blocks its wearer's ranged verbs (CompShield
//     blocksRangedWeapons, the shield belt) beside a ranged primary, unless the
//     pawn says allow_blocked_shots: the game lets a pawn wear both (a player
//     forces it; its generators never pair them, and a colonist's own apparel
//     choice drops the belt), so the opt-in records the intent to test blocked
//     shots and forbids nothing;
//   - carried things: weapons (sidearms) made as the game makes them, any
//     number (a caravan's goods, a drafted pick-up away from home, Combat
//     Extended's pick-up and loadouts put weapons in an inventory); drugs the
//     fight takes (CompProperties_Drug isCombatEnhancingDrug: the sim ingests
//     no other), medicine
//     (ThingDef.IsMedicine), rounds on the combat_extended ruleset (AmmoDefs,
//     and a loaded round of the weapon's ammo set), each listed once with a
//     count of at least 1, carried as stacks of at most the def's stackLimit.
//     No count or total is capped, and no load is weighed: no player path stops a pawn's
//     inventory short of any count. Drafted pick-up away from the home map
//     takes any item up to MassUtility.Capacity (PawnUtility.GetMaxAllowedToPickUp
//     caps a take group only on the home map), counted with the gear worn at
//     the time, so a pawn loaded with no gear on then puts it on; the drug
//     policy (JobGiver_MoveDrugsToInventory, up to the Drug take group's 3 of
//     each drug) and the inventory stock (JobGiver_TakeForInventoryStock) take
//     without weighing; and a caravan's trade hands its goods to an
//     over-encumbered pawn when every pawn is
//     (CaravanInventoryUtility.FindPawnToMoveInventoryTo), whose caravan can
//     settle where it stands. Combat Extended's pick-up asks
//     CompInventory.CanFitInInventory, but a backpack or vest's CarryBulk and
//     CarryWeight lift it and taking that apparel off drops nothing (the
//     over-bulk drop in CompInventory.CompTickInterval is commented out), and
//     the caravan path is the game's;
//   - starting conditions: injuries that are injury hediffs (Hediff_Injury)
//     on parts the race's body has, at severities above 0 whose sum on a part
//     stays below a grown adult's health of the part (BodyPartDef.GetMaxHealth;
//     injuries that reach it destroy the part, which then is missing), and a
//     fire of 0.1 to 1.75 (Fire.MinFireSize to its growth's cap). The build
//     checks each injury against the built pawn's own part health.

#include <stdexcept>
#include <string>

namespace rwsim {
class DataPack;
}  // namespace rwsim

namespace rwsim::scenario {

struct PawnSpec;

// A loadout the game would not let the pawn have, or that the sim does not
// run: the path of the value inside the pawn ("psycasts.abilities[0]") and
// the reason. what() is "path: reason".
class LoadoutRefusal : public std::invalid_argument {
 public:
  LoadoutRefusal(std::string path, std::string reason);
  const std::string& path() const { return path_; }
  const std::string& reason() const { return reason_; }

 private:
  std::string path_;
  std::string reason_;
};

// Throws LoadoutRefusal for the first rule above the spec breaks.
void validate_ingame_loadout(const DataPack& pack, const PawnSpec& spec);

}  // namespace rwsim::scenario
