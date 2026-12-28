#pragma once

// A listed pawn's loadout overrides (PawnSpec: xenotype, genes, psycasts,
// apparel, weapon, medicine and drugs; docs/scenario.md), applied where the game's pawn
// generation gives each (PawnGenerator.TryGenerateNewPawnInternal): the genes
// through the generation request, so the generator's traits, skills,
// hediffs and gear follow from them and each gene's abilities come from
// Pawn_GeneTracker.AddGene; then, on the generated pawn, the psylink and its
// psycasts (where the generator gives a titled pawn its psylink), and the
// gear in GenerateGearFor's order: apparel, carried medicine, drugs and rounds
// (the inventory), the weapon. ScenarioSpec::from_json has validated the spec
// against the pack (validate_ingame_loadout), so the overrides apply without
// throwing for a valid spec.

namespace rwsim {

class DataPack;
class World;
struct Pawn;

namespace scenario {

struct PawnSpec;
struct PawnGenerationRequest;

// PawnGenerationRequest.ForcedXenotype (the spec's xenotype) and
// ForcedXenogenes (its genes, in order); a spec without them leaves the
// request as it is.
void force_genes(const DataPack& pack, const PawnSpec& spec, PawnGenerationRequest& request);

// The overrides on the generated, unspawned pawn, in this order:
//   1. the psylink: a pawn without one gets a PsychicAmplifier at level 1
//      (PawnUtility.ChangePsylinkLevel, as the generator adds a titled
//      pawn's), then Hediff_Level.SetLevelTo the spec's level, each level
//      gained giving its random psycast when the pawn holds none of that
//      level (health's set_psylink_level); a psycast list then replaces every
//      psycast the pawn holds (Pawn_AbilityTracker.RemoveAbility, then
//      GainAbility in the list's order); the psyfocus, when given, is
//      Pawn_PsychicEntropyTracker.currentPsyfocus as a save holds it;
//   2. the apparel in list order, each made (Normal quality) and worn
//      through Pawn_ApparelTracker.Wear, which takes off the worn apparel it
//      cannot be worn with;
//   3. the medicine: every medicine the pawn carries (ThingDef.IsMedicine)
//      is destroyed, then each listed medicine is made in the inventory as
//      stacks of its count, each at most the def's stack limit; then the
//      drugs the same way (an inventory item with CompDrug),
//      PawnInventoryGenerator.GenerateInventoryFor's order (CompInventory
//      takes the load when the pawn spawns, PostSpawnSetup);
//   4. under the Combat Extended ruleset, the rounds: every AmmoDef the pawn
//      carries is destroyed, then each listed round joins the inventory as
//      stacks of its count (ThingOwner.TryAdd of each, CompInventory
//      updated);
//   5. the weapon: Pawn_EquipmentTracker.DestroyEquipment of the primary,
//      then AddEquipment of the made weapon (Normal quality); under the
//      Combat Extended ruleset a weapon with CompAmmoUser gets a full
//      magazine (CompAmmoUser.ResetAmmoCount) of loaded_ammo, else of its
//      selected round, as the generator loads the weapons it gives
//      (LoadoutPropertiesExtension.LoadWeaponWithRandAmmo). An explicit
//      loaded_rounds then restores the count within the live capacity.
void apply_loadout(World& world, Pawn& pawn, const PawnSpec& spec);

// The fight-start convention for the gear of a player faction's pawn, once
// its generation and loadout gave it: a colony's guns have been on the map or
// through a saved game before a raid comes (crafted, found, loaded), so each
// gun with a BipodComp the pawn holds or carries runs PostExposeData's
// PostLoadInit (combat's bipod_post_load_init): the comp finds its
// CompFireModes and folds the bipod, and a drafted colonist then sets it up
// while it waits, as BipodComp.ShouldSetUp lets a running colony's. A
// raider's generated gun never spawned and keeps no CompFireModes, as in the
// game. A gun without the comp (every gun of a vanilla pack) is untouched.
void load_colony_gear(Pawn& pawn);

}  // namespace scenario
}  // namespace rwsim
