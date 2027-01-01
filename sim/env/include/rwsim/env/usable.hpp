#pragma once

// Usable things (DESIGN.md "Buffs, drugs and abilities", "Actions"): what a
// pawn can use through the Use ability action, behind one interface so the
// ability rows, the masks and the execution treat every kind alike. Each
// usable answers three questions:
//   - its mechanics (usable_mechanics): readiness, costs, targeting and the
//     effect families, as the ability row shows them, with no def ids;
//   - whether a use at a target (and a destination for a dual-target usable)
//     is legal now (usable_refusal): the kind's one legality query, exactly
//     what its use path checks;
//   - the use itself (use_usable): the kind's one use entry point.
//
// The kinds:
//   - abilities (psycasts and gene abilities, combat's AbilityState,
//     addressed by AbilityState::id): legality combat::cast_refusal, use ai's
//     queue_casting_job, the player's cast path;
//   - worn packs (the utility packs' apparel verbs, addressed by the verb's
//     VerbRef): mechanics combat::pack_info, legality
//     combat::pack_use_refusal, use ai's use_pack, the player's use path. A
//     self pop (the smokepop belt, the low-shield and firefoam packs) takes
//     the pawn itself as its target;
//   - carried combat drugs (addressed by the drug's ThingDef): mechanics ai's
//     drug_info, legality ai's drug_use_refusal, use ai's use_drug (the gear
//     tab's consume order). A drug takes the pawn itself;
//   - under Combat Extended, the reload of the primary gun (Reload) and the
//     switch to another round of its ammo set the pawn carries (SwitchAmmo,
//     addressed by the round's AmmoDef): CombatExtended.Command_Reload's
//     options, whose legality is combat's ammunition rules (whether
//     CompAmmoUser.TryStartReload starts the ReloadWeapon job; for a switch,
//     the round on offer, ammo_options) and whose use is the option's action
//     (combat's try_start_reload, switch_ammo). Both take the pawn itself;
//   - in schemas v4 and v4_ce, three of the orders a player gives a drafted
//     pawn (UsableSet::V4): the field tend (FieldTend: ai's
//     field_tend_refusal and order_field_tend, the pawn itself or a
//     teammate; under Combat Extended the same order stabilizes where CE's
//     does), beating out the fire on a burning teammate (BeatFire: ai's
//     beat_fire_refusal and order_beat_fire) and carrying a downed teammate
//     to a cell (Carry: ai's carry_refusal for the teammate,
//     carry_to_cell_refusal for the cell, carry_to_cell: the carry, the
//     move and the Drop);
//   - in schemas v4 and v4_ce, the weapon orders (UsableSet::V4,
//     ai/equip.hpp): the switch to a weapon the pawn carries (SwitchWeapon,
//     one per carried weapon, addressed by the weapon: switch_weapon_refusal
//     and order_switch_weapon; it takes the pawn itself), the Equip order on
//     a weapon on the ground (Pickup: equip_refusal and order_equip) and
//     with Combat Extended or Simple Sidearms the inventory pickup
//     (PickupToInventory: pick_up_refusal and order_pick_up). A pick-up
//     targets the ability cell a weapon lies on (weapon_at; the weapon
//     generator proposes them, ability_cells.hpp);
//   - in schemas v4_gear and v4_ce_gear, the gear orders (ai/gear.hpp): the
//     Wear order on apparel lying on the map (WearApparel: wear_refusal and
//     order_wear) and an outfit stand's Swap outfit (UseOutfitStand:
//     use_outfit_stand_refusal and order_use_outfit_stand). Each targets an
//     ability cell, the apparel's (apparel_at) or the stand's (the gear
//     generator proposes both, ability_cells.hpp).
//
// A pawn's usables (usable_things) are its covered abilities in the game's
// order (its own, then its primary's CompEquippableAbility, such as the
// hellcat rifle's burner), then its pack verbs (combat::pack_verbs: worn
// order, then verb order), then its combat drugs (ai's usable_drugs:
// inventory order), then under Combat Extended its primary gun's Reload (a
// gun with a magazine) and a SwitchAmmo per round of the set it carries but
// the selected one (the set's order); a decision of schema v4 or v4_ce then
// lists the drafted orders that have a subject (drafted_order_usables) and
// the weapon orders (weapon_order_usables). An
// ability is covered when the sim runs its whole cast (ai's
// ability_cast_ported) and it has an effect the schema's effect fields show
// (schemas v2 and v3_ce: the first kV2EffectFamilies; v4 and v4_ce also
// heal_or_tend, so Coagulate); any other is uncovered and hidden from the
// brain (DESIGN.md "Uncovered abilities": the solar pinhole, castable but
// without a combat effect, is one), and the legality query is never asked
// about it (combat's query throws for a comp outside the suite).

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/combat/ce_armor.hpp"
#include "rwsim/combat/combat_state.hpp"
#include "rwsim/world/target.hpp"

namespace rwsim {
class World;
struct AiContext;
struct Pawn;
struct Building;
struct AbilityDef;
struct AbilityState;
struct Thing;
struct ThingDef;
}  // namespace rwsim

namespace rwsim::env {

class ExternalController;

enum class UsableKind : std::uint8_t {
  Ability,
  Pack,
  Drug,
  Reload,
  SwitchAmmo,
  FieldTend,
  BeatFire,
  Carry,
  SwitchWeapon,
  Pickup,
  PickupToInventory,
  ManTurret,
  TargetTurret,
  WearApparel,
  UseOutfitStand,
};

// The usables a schema exposes: Base for schemas v2 and v3_ce; V4 for v4 and
// v4_ce, which also cover the abilities whose only effect v4 shows
// (Coagulate's heal_or_tend) and list the drafted orders
// (drafted_order_usables).
enum class UsableSet : std::uint8_t { Base, V4 };

// How a usable picks its target, from its targeting rules:
//   self: it needs no target and acts on its user (AbilityDef.targetRequired
//     false);
//   cell: it targets the ground (targetParams.canTargetLocations), an area
//     effect or a placement;
//   dual_pawn_to_cell: it takes a thing and a destination cell
//     (CompAbilityEffect_WithDest with destination Selected, as Skip);
//   pawn_enemy, pawn_ally, pawn_any: it targets a pawn, and its effects all
//     harm (damage, stun, debuff, berserk), all help (buff, invisibility,
//     shield bubble, heal_or_tend), or are mixed or neutral (teleport).
//     The field tend and beating a fire are pawn_ally, a carry
//     dual_pawn_to_cell (the downed teammate, then the cell it is dropped
//     on).
enum class TargetMode : std::uint8_t { Self, PawnEnemy, PawnAlly, PawnAny, Cell, DualPawnToCell };
inline constexpr int kTargetModes = 6;
std::string_view target_mode_name(TargetMode mode);

// DESIGN.md's effect list, one bit each in UsableMechanics::effects. An
// ability's families come from its effect comps: Stun stun; GiveHediff
// invisibility for a hediff with an invisibility comp, else debuff for a
// hediff the game marks bad (HediffDef.isBad), else buff; GiveMentalState
// berserk (a forced mental state); Teleport teleport_or_jump; ForceJob
// debuff; Wallraise wallraise; Smokepop smoke; Spawn shield_bubble for a
// thing with a projectile interceptor, spawn_turret for a turret;
// Flashstorm, LaunchProjectile, FireSpew and FireBurst damage; SprayLiquid
// firefoam when its projectile's damage extinguishes, else damage. A
// Teleport comp with stunTicks also stuns the pawn it moves (the skips). A
// jump ability's effect is its verb (Verb_CastAbilityJump, Longjump):
// teleport_or_jump. A pack's family is its effect's; a combat drug is a
// buff. The last three are schema v4's (its effects_v4 field; schema v2's
// effects field holds the first kV2EffectFamilies): Coagulate and the field
// tend heal_or_tend, beating a burning ally's fire extinguish_fire, carrying
// a downed ally carry_downed.
enum class EffectFamily : std::uint8_t {
  Damage,
  Stun,
  Debuff,
  Buff,
  TeleportOrJump,
  Wallraise,
  Smoke,
  ShieldBubble,
  Invisibility,
  Berserk,
  SpawnTurret,
  Firefoam,
  HealOrTend,
  ExtinguishFire,
  CarryDowned,
};
inline constexpr int kEffectFamilies = 15;
inline constexpr int kV2EffectFamilies = 12;
std::string_view effect_family_name(EffectFamily family);
constexpr std::uint16_t effect_bit(EffectFamily family) {
  return static_cast<std::uint16_t>(1u << static_cast<unsigned>(family));
}

struct Usable {
  UsableKind kind = UsableKind::Ability;
  // AbilityState::id of an ability.
  int id = -1;
  // The apparel verb of a pack.
  VerbRef verb{};
  // The ThingDef of a combat drug.
  const ThingDef* drug = nullptr;
  // The round (AmmoDef) a SwitchAmmo selects.
  const ThingDef* ammo = nullptr;
  // The carried weapon a SwitchWeapon draws.
  Thing* weapon = nullptr;
  friend bool operator==(const Usable&, const Usable&) = default;
};

// What schema v4's weapon fields show of a weapon, by its own def and stats
// before any wielder's: whether it is ranged (ThingDef.IsRangedWeapon), its
// primary verb's range (VerbProperties.range), and its damage per second and
// armor penetration. A ranged weapon's are its projectile's for the weapon
// (ProjectileProperties.GetDamageAmount and GetArmorPenetration; under Combat
// Extended the loaded round's, else the selected one's, with CE's sharp
// penetration in mm RHA for a sharp damage type and its blunt one in MPa)
// times the burst, over the verb's warmup, the weapon's RangedWeapon_Cooldown
// and the burst's intervals; a melee weapon's are vanilla's
// MeleeWeapon_AverageDPS and MeleeWeapon_AverageArmorPenetration formulas
// with no wielder under both rulesets (Combat Extended's workers for them
// are not ported).
struct WeaponDescription {
  bool present = false;
  bool ranged = false;
  float range = 0.0f;
  float dps = 0.0f;
  float armor_penetration = 0.0f;
};

// A usable's row as the ability family shows it.
struct UsableMechanics {
  // Every check of the use path that does not read the target passes:
  // off cooldown, charges left, affordable (psyfocus, neural heat), not
  // already queued, the user able to act.
  bool ready = false;
  // Ability.CooldownTicksRemaining while it cools down, else 0 (packs have
  // no cooldown).
  int cooldown_ticks_left = 0;
  // A drug's charges are the doses carried, its maximum the same (the row
  // goes with the last dose).
  bool uses_charges = false;
  int charges = 0;
  int max_charges = 0;
  // The warmup if the use started now (combat::warmup_ticks).
  int warmup_ticks = 0;
  // Verb.EffectiveRange; AbilityDef.EffectRadius; whether the verb needs a
  // line of sight to its target (VerbProperties.requireLineOfSight).
  float range = 0.0f;
  float effect_radius = 0.0f;
  bool needs_los = false;
  // Ability.FinalPsyfocusCost and AbilityDef.EntropyGain (before the user's
  // PsychicEntropyGain); the effect's duration (AbilityDef.EffectDuration for
  // the user) in ticks. A pack or a drug spends neither and shows no effect
  // duration (a drug's high runs on its severity, which the self row's
  // drug_buff_ticks_left shows once taken).
  float psyfocus_cost = 0.0f;
  float entropy_gain = 0.0f;
  int effect_duration_ticks = 0;
  bool is_drug = false;
  TargetMode target_mode = TargetMode::Self;
  std::uint16_t effects = 0;
  // Combat Extended's ammunition (schema v3_ce): a Reload or a SwitchAmmo,
  // and the penetration of the round it loads (the selected round, the
  // round switched to: combat::ce::round_penetration from the gun). A
  // reload's warmup is its first wait (ai's ce_reload_wait_ticks).
  bool is_reload = false;
  bool is_ammo_switch = false;
  combat::ce::Penetration round_penetration;
  // Schema v4: an ability's hemogen cost (CompProperties_AbilityHemogenCost.
  // hemogenCost, Coagulate's 0.2), 0 for a usable that spends none. A field
  // tend's charges are the medicine the pawn carries, its maximum the same:
  // it tends without medicine when none is left, so its row stays.
  float hemogen_cost = 0.0f;
  // Schema v4's weapon orders: a SwitchWeapon, a Pickup (the Equip order) or
  // a PickupToInventory, and for a switch the carried weapon it draws. Each
  // acts at once or after a walk: no warmup, range or charges.
  bool is_weapon_switch = false;
  bool is_weapon_pickup = false;
  bool is_pickup_to_inventory = false;
  WeaponDescription weapon;
  bool is_man_turret = false;
  bool is_target_turret = false;
  // Schema v12's gear orders: a WearApparel or a UseOutfitStand, each acting
  // after a walk and its EquipDelay wait, which the cell's gear shows.
  bool is_wear_apparel = false;
  bool is_use_outfit_stand = false;
};

// What schema v12's gear fields show of the apparel lying on a cell, or the
// outfit stand there, as the Wear order or the stand's swap would change the
// pawn now: the overall armor after it less the armor before (armor_of over
// the worn list that would result: under Combat Extended in mm RHA, MPa and
// the heat share), whether it would give the pawn a shield belt (an apparel
// with CompShield), a utility pack (an apparel with a pack verb,
// combat::pack_effect) or more vacuum resistance (the VacuumResistance
// offsets of the worn apparel) than it has, the job's wait in ticks
// (wear_duration_ticks, the swap plan's duration) and, for a stand, the
// change in damage per second of its weapon over the pawn's primary
// (describe_weapon) when the swap would equip it and whether it deals EMP
// damage. upgrade: any armor delta is positive or it gives a shield belt, a
// pack, vacuum resistance or a stronger weapon (the gear generator's first
// key).
struct GearDescription {
  bool apparel = false;
  bool outfit_stand = false;
  float sharp_delta = 0.0f;
  float blunt_delta = 0.0f;
  float heat_delta = 0.0f;
  bool gives_shield_belt = false;
  bool gives_utility_pack = false;
  bool gives_vacsuit = false;
  int equip_ticks = 0;
  float stand_weapon_dps_delta = 0.0f;
  bool stand_weapon_emp = false;
  bool upgrade = false;
};

// The pawn's covered abilities of the set, own and equipped, in
// Pawn_AbilityTracker.AllAbilitiesForReading order.
std::vector<const AbilityState*> covered_abilities(const Pawn& pawn, UsableSet set = UsableSet::Base);
// The pawn's usables of the set in a stable order: its covered abilities in
// Pawn_AbilityTracker.AllAbilitiesForReading order, then its pack verbs,
// then its combat drugs, then under Combat Extended its Reload and SwitchAmmo
// options. The drafted orders are drafted_order_usables'.
void usable_things(World& world, const Pawn& pawn, std::vector<Usable>& out, UsableSet set = UsableSet::Base);
// Appends the drafted orders of schemas v4 and v4_ce that have a subject
// among the pawn and its teammates (the decision's teammate rows): the field
// tend when one of them has a hediff needing tending
// (Pawn_HealthTracker.HasHediffsNeedingTend), beating a fire when a teammate
// burns (FireUtility.IsBurning), carrying when a teammate is downed. The
// float menu offers each order on a pawn that qualifies.
void drafted_order_usables(const Pawn& pawn, std::span<Pawn* const> teammates, std::vector<Usable>& out);
// Appends the weapon orders of schemas v4 and v4_ce: a SwitchWeapon for each
// weapon the pawn's inventory holds (an item with CompEquippable, inventory
// order). A weapon on the map adds Pickup, and Combat Extended or Simple
// Sidearms also adds PickupToInventory.
void weapon_order_usables(const World& world, const Pawn& pawn, std::vector<Usable>& out);
// The weapon a pick-up at the cell takes: the first weapon (an item with
// CompEquippable) among the cell's things, null when none lies there.
// The emplacement a turret order addresses, and the emplacement the current
// ManTurret or ReloadTurret job addresses.
Building* mannable_at(const Pawn& pawn, Cell cell);
Building* crewed_turret(const Pawn& pawn);
bool turret_crew_reloading(const World& world, const Pawn& pawn, const Building& turret);
Thing* weapon_at(const World& world, Cell cell);
WeaponDescription describe_weapon(World& world, const Thing& weapon);
// Appends the gear orders of schemas v4_gear and v4_ce_gear: the
// WearApparel when apparel lies spawned on the map, and UseOutfitStand when
// the pawn may swap at a stocked outfit stand.
void gear_order_usables(const World& world, const Pawn& pawn, std::vector<Usable>& out);
// The apparel the Wear order at the cell takes: the first apparel among the
// cell's things, null when none lies there.
Thing* apparel_at(const World& world, Cell cell);
// The gear at the cell (the apparel there, else the outfit stand that is
// its edifice) as the pawn would take it; empty without either.
GearDescription describe_gear(World& world, const Pawn& pawn, Cell cell);

UsableMechanics usable_mechanics(World& world, Pawn& pawn, const Usable& usable);
// What a usable is, for records (the replay) only, never for the brain:
// "ability", "pack", "drug", "reload", "switch_ammo", "field_tend",
// "beat_fire", "carry", "switch_weapon", "pickup" or "pickup_inventory", and
// its def used at the target: the AbilityDef, the pack apparel's ThingDef,
// the drug's, the gun's or the round's, the medicine the field tend uses on
// the target (field_tend_plan's; "" without medicine), "" for beating a fire
// and for a carry, the weapon's for a weapon order ("" for a pick-up at a
// cell where no weapon lies).
std::string_view usable_kind_name(UsableKind kind);
std::string usable_def_name(World& world, const Pawn& pawn, const Usable& usable, LocalTarget target);
// Whether a usable kind's def reads its target: the drafted orders
// (FieldTend, BeatFire, Carry) and the pick-ups (Pickup, PickupToInventory).
bool usable_def_reads_target(UsableKind kind);
// The def of a usable whose def reads no target; throws
// std::invalid_argument for a kind whose def does.
std::string usable_def_name(const Pawn& pawn, const Usable& usable);
// The target mode of an ability's def, its effect families the set's
// schemas show (v2 and v3_ce the first kV2EffectFamilies; v4 and v4_ce all,
// with Coagulate's heal_or_tend), and whether it is covered in the set (a
// usable thing). The target mode reads every family.
TargetMode ability_target_mode(const AbilityDef& def);
// CompAbilityEffect_Explosion reads the component radius directly, even
// for self-casts without Ability_EffectRadius (the Odyssey EMP pulser).
float ability_blast_radius(const AbilityDef& def, float ordinary_radius);
std::uint16_t ability_effects(const AbilityDef& def, UsableSet set = UsableSet::Base);
bool ability_covered(const AbilityDef& def, UsableSet set = UsableSet::Base);

// UsableMechanics::ready alone, without the rest of the row.
bool usable_ready(World& world, Pawn& pawn, const Usable& usable);
// Whether the usable takes a second target, a destination cell.
bool usable_needs_destination(const Pawn& pawn, const Usable& usable);
// The legality query: true when the use path would accept the use at the
// target (and destination; ignored by a usable that takes none) now. A use
// ordered while the user is busy or stunned is accepted: it waits, as in the
// game.
bool usable_legal(World& world, Pawn& pawn, const Usable& usable, LocalTarget target,
                  LocalTarget destination = LocalTarget::invalid());
// For a dual-target usable: whether the first target passes every check of
// the query that does not read the destination, a necessary condition for
// any use at it (the mask asks the destinations only of such targets).
bool usable_target_legal(World& world, Pawn& pawn, const Usable& usable, LocalTarget target);
// The warmup of a legal use at the target: the row's, except a field
// tend's, which is one treatment of the order its plan gives for the patient
// (field_tend_plan: under Combat Extended a stabilize waits a tenth of a
// tend). The ability row shows a field tend's at its first allowed target.
int usable_warmup_at(World& world, Pawn& pawn, const Usable& usable, const UsableMechanics& mechanics,
                     LocalTarget target);
// The use entry point: orders the use when the legality query accepts it;
// returns whether it did. The use is one job, after which the pawn returns
// to its intent.
bool use_usable(World& world, AiContext& ai, Pawn& pawn, const Usable& usable, LocalTarget target,
                LocalTarget destination = LocalTarget::invalid(), ExternalController* control = nullptr);

}  // namespace rwsim::env
