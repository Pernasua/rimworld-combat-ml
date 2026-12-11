#pragma once

// Schema v3_ce's Combat Extended features (docs/formats.md,
// "rwsim-obs-schema-3"): what the rows show of Combat Extended's state under
// its ruleset. Each read changes nothing and draws nothing; combat owns the
// rules they read.

#include <array>

#include "env_internal.hpp"
#include "rwsim/combat/ce_armor.hpp"

namespace rwsim::env::detail {

// What a pawn's row shows of Combat Extended (the self, teammate and enemy
// fields); all 0 under the vanilla ruleset and for what a pawn lacks (the
// comp, a gun with CompAmmoUser).
struct CePawnFeatures {
  // CompSuppressable: currentSuppression over SuppressionThreshold (at most
  // 20, for a pawn whose threshold is 0), and IsHunkering (combat's observed
  // reads, which refresh no cache).
  float suppression = 0.0f;
  bool hunkered = false;
  // CE_Utility.IsCrouching: the crouch of a crouch job behind cover.
  bool crouching = false;
  // The primary gun's CompAmmoUser: CurMagCount over MagSize with a
  // magazine, and the rounds of its ammo set the pawn carries (MagsLeft's
  // count, combat::ce::carried_rounds) over MagSize, a round being a
  // magazine of a gun without one.
  float magazine = 0.0f;
  float reserve = 0.0f;
  // The current job is CE's ReloadWeapon, and the ticks its reload toil's
  // wait has left (0 outside the wait).
  bool reloading = false;
  int reload_ticks_left = 0;
  // CompInventory's bulk over the CarryBulk stat.
  float bulk = 0.0f;
};
CePawnFeatures ce_pawn_features(const World& world, const Pawn& pawn);

// What a v3_ce verb row shows of the way it attacks (CeVerbSlot).
struct CeVerbFeatures {
  // The verb slot (kCeVerbSlotAimedShot to kCeVerbSlotMelee).
  int aim_mode = -1;
  // The loaded round's penetration (combat::ce::round_penetration), the
  // melee slot's blow's (melee_penetration).
  combat::ce::Penetration penetration;
  // The suppression one burst adds to a pawn it flies past
  // (ProjectileCE.ApplySuppression's amount before the pawn's armor, times
  // AddSuppression's SuppressionMultiplier, for every pellet of every shot).
  float suppression_power = 0.0f;
  // The rounds one burst spends, and whether the gun holds them.
  int ammo_cost = 0;
  bool has_ammo_for_burst = false;
  // Verb_LaunchProjectileCE.RecoilAmount; ProjectilePropertiesCE.pelletCount.
  float recoil = 0.0f;
  int pellets = 0;
  // The round throws fragments (CompProperties_Fragments), deals EMP
  // (DamageDefOf.EMP) or heat damage (CE's Heat armor category), itself or
  // as secondary damage.
  bool shrapnel = false;
  bool emp = false;
  bool incendiary = false;
};
// Under the Combat Extended ruleset, for a present CE verb slot.
CeVerbFeatures ce_verb_features(const DecisionContext& ctx, int ce_verb_slot);

// The ranged numbers of a Combat Extended gun fired in an aim mode, as the
// game's rules give them for the mode (combat's CE expectations, read without
// changing the world):
//   - warmup_ticks: a new attack's ticks to its first shot: the verb's warmup,
//     the aim Verb_ShootCE.WarmupComplete adds to a shot that aims
//     (ShouldAimFor) at a target half the effective range away;
//   - dps: damage * shots over a cycle of sustained fire at one still target,
//     whose casts keep RecalculateWarmupTicks' share of the warmup and aim
//     (suppressive fire the least), then the cooldown and the burst;
//   - accuracy: the burst's hit chance against a standing humanlike in the
//     open at 3, 12, 25 and 40 cells (mechanical_hit_chance), the distances
//     of the vanilla accuracy stats CE's guns no longer have.
struct CeModeNumbers {
  int warmup_ticks = 0;
  float dps = 0.0f;
  std::array<float, 4> accuracy{};
};
// For the pawn's CE launch verb (its VerbInfo, with the burst of the gun's
// fire mode and its damage) in the aim mode.
CeModeNumbers ce_mode_numbers(const World& world, const Pawn& pawn, const combat::VerbInfo& info, AimMode mode,
                              int burst_shots, float damage);
// The aim mode the gun holds now (CompFireModes.CurrentAimMode); Snapshot for
// a gun without the comp, which fires nothing else.
AimMode current_aim_mode(const World& world, VerbRef verb);

// What a v3_ce structure row shows: CollisionVertical's top (WallCollisionHeight
// 2 for a full building), whether it is an embrasure (is_embrasure), and
// whether it covers only a standing pawn's lower body: partial cover (not a
// plant) lower than the deciding pawn's standing shot height, which a pawn
// beside it fires over (Verb_LaunchProjectileCE's adjacent cover rule).
struct CeStructureFeatures {
  float cover_height = 0.0f;
  bool embrasure = false;
  bool blocks_standing_only = false;
};
CeStructureFeatures ce_structure_features(const DecisionContext& ctx, const Building& building);

// A building that stops movement but not the shots over its top: impassable
// with partial fillage (CombatExtended's CE_Embrasure, 0.7 high; also the
// ancient barriers and containers).
bool is_embrasure(const ThingDef& def);
// The cell has an embrasure among its eight neighbours (an edifice).
bool beside_embrasure(const Map& map, Cell cell);

}  // namespace rwsim::env::detail
