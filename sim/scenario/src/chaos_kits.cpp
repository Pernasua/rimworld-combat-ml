#include "chaos_kits.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

#include "rwsim/combat/ce_projectile.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/ce_defs.hpp"

#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/rng_purposes.hpp"
#include "rwsim/scenario/scenario_spec.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::scenario {

namespace {

using Choices = std::array<std::string_view, 3>;

// Each row is a progression tier. Core's highest melee and ranged gear
// occupies the DLC-free end of the progression.
constexpr std::array<Choices, 5> kMelee{{
    {"MeleeWeapon_Club", "MeleeWeapon_Knife", "MeleeWeapon_Spear"},
    {"MeleeWeapon_Mace", "MeleeWeapon_Gladius", "MeleeWeapon_LongSword"},
    {"MeleeWeapon_Mace", "MeleeWeapon_LongSword", "MeleeWeapon_Gladius"},
    {"MeleeWeapon_LongSword", "MeleeWeapon_Mace", "MeleeWeapon_LongSword"},
    {"MeleeWeapon_MonoSword", "MeleeWeapon_Zeushammer", "MeleeWeapon_PlasmaSword"},
}};
constexpr std::array<Choices, 5> kRanged{{
    {"Bow_Short", "Bow_Short", "Bow_Short"},
    {"Bow_Recurve", "Bow_Great", "Bow_Recurve"},
    {"Gun_Revolver", "Gun_PumpShotgun", "Gun_AssaultRifle"},
    {"Gun_ChargeRifle", "Gun_ChargeLance", "Gun_ChargeRifle"},
    {"Gun_Incinerator", "Gun_ChargeLance", "Gun_HellcatRifle"},
}};

template <class T, std::size_t N>
const T& sample(const std::array<T, N>& entries, Rand& random) {
  return entries[static_cast<std::size_t>(random.range(0, static_cast<int>(N)))];
}

void add_ammo(const ThingDef& weapon, PawnSpec& kit, Rand& random) {
  const auto* comp = weapon.comp_properties<CompProperties_AmmoUser>();
  if (comp == nullptr || comp->ammo_set == nullptr) return;
  std::vector<const ThingDef*> choices;
  for (const AmmoLink& link : comp->ammo_set->ammo_types) {
    if (link.ammo == nullptr || link.projectile == nullptr) continue;
    const auto& projectile = link.projectile->projectile;
    if (!projectile || projectile->post_explosion_gas_type == GasType::ToxGas ||
        !combat::ce::projectile_refusal(*link.projectile).empty()) {
      continue;
    }
    choices.push_back(link.ammo);
  }
  const int count = comp->magazine_size > 0 ? std::max(2 * comp->magazine_size, 6) : 40;
  if (choices.empty()) return;
  kit.ammo.emplace();
  while (!choices.empty() && kit.ammo->size() < 3) {
    const auto pick = choices.begin() + random.range(0, static_cast<int>(choices.size()));
    kit.ammo->push_back({(*pick)->def_name, count});
    choices.erase(pick);
  }
  kit.loaded_ammo = kit.ammo->front().def;
}

PawnSpec make_kit(const DataPack& pack, const std::string& kind, bool dlc, Rand& random) {
  PawnSpec kit;
  kit.kind = kind;
  kit.xenotype = "Baseliner";
  const bool ce = pack.ruleset() == Ruleset::CombatExtended;
  const bool melee = random.chance(0.35f);
  const auto weapon_tier = static_cast<std::size_t>(random.range(0, 5));
  const int armor_tier = random.range(0, dlc ? 5 : 4);
  const int weapon_index = weapon_tier == 4 && !dlc ? 3 : static_cast<int>(weapon_tier);
  std::string_view weapon = sample((melee ? kMelee : kRanged)[static_cast<std::size_t>(weapon_index)], random);
  if (!melee && weapon_tier == 2 && random.chance(0.35f)) {
    constexpr Choices core{"Weapon_GrenadeEMP", "Gun_SmokeLauncher", "Weapon_GrenadeMolotov"};
    constexpr Choices ce_core{"Weapon_GrenadeEMP", "Gun_PumpShotgun", "Weapon_GrenadeMolotov"};
    constexpr Choices ce_full{"CE_GrenadeLauncher", "CE_Weapon_GrenadeSmoke", "Weapon_GrenadeMolotov"};
    // CE removes the Core smoke launcher. Smokepop belts are available
    // through the utility draw even when only Core equipment is enabled.
    weapon = sample(ce ? (dlc ? ce_full : ce_core) : core, random);
  }
  const auto& def = pack.get<ThingDef>(weapon);
  kit.weapon = def.def_name;
  if (def.made_from_stuff()) kit.weapon_stuff = weapon == "MeleeWeapon_Club" ? "WoodLog" : "Steel";
  if (ce) add_ammo(def, kit, random);

  switch (armor_tier) {
    case 1:
      kit.apparel = {{"Apparel_FlakVest", ce ? "Steel" : ""}, {"Apparel_SimpleHelmet", "Steel"}};
      break;
    case 2: kit.apparel = {{"Apparel_ArmorRecon", ""}, {"Apparel_ArmorHelmetRecon", ""}}; break;
    case 3: kit.apparel = {{"Apparel_PowerArmor", ""}, {"Apparel_PowerArmorHelmet", ""}}; break;
    case 4: kit.apparel = {{"Apparel_ArmorCataphract", ""}, {"Apparel_ArmorHelmetCataphract", ""}}; break;
    default: break;
  }
  switch (random.range(0, dlc ? 6 : 3)) {
    case 1: kit.apparel.push_back({"Apparel_SmokepopBelt", ""}); break;
    case 2:
      if (melee) kit.apparel.push_back({"Apparel_ShieldBelt", ""});
      break;
    case 3: {
      const auto* ammo = def.comp_properties<CompProperties_AmmoUser>();
      // CE queues a null reload job when recovering rounds for a weapon without
      // a magazine. The native jump landing path cannot restore that queue.
      if (ammo == nullptr || ammo->magazine_size > 0) kit.apparel.push_back({"Apparel_PackJump", ""});
      else kit.apparel.push_back({"Apparel_PackBroadshield", ""});
      break;
    }
    case 4: kit.apparel.push_back({"Apparel_PackBroadshield", ""}); break;
    case 5: kit.psycasts = PsycastsSpec{2, 1.0f, std::vector<std::string>{"Stun", "VertigoPulse"}}; break;
    default: break;
  }
  if (dlc && random.chance(0.5f)) {
    constexpr std::array<std::string_view, 11> combat_xenotypes{
        "Baseliner", "Hussar", "Neanderthal", "Impid", "Sanguophage", "Yttakin",
        "Dirtmole", "Waster", "Genie", "Pigskin", "Starjack"};
    const auto xenotype = sample(combat_xenotypes, random);
    if (pack.find<XenotypeDef>(xenotype) != nullptr) kit.xenotype = xenotype;
    if (kit.xenotype == "Baseliner" && random.chance(0.5f)) {
      constexpr std::array<Choices, 5> gene_kits{{
          {"FireSpew", "Robust", "MoveSpeed_Slow"},
          {"Delicate", "MoveSpeed_VeryQuick", "Superclotting"},
          {"MeleeDamage_Strong", "FireResistant", "Unstoppable"},
          {"VacuumResistance_Partial", "Pain_Reduced", "MoveSpeed_Quick"},
          {"FireWeakness", "MeleeDamage_Strong", "MoveSpeed_Slow"},
      }};
      for (const auto gene : sample(gene_kits, random)) {
        if (pack.find<GeneDef>(gene) != nullptr) kit.genes.emplace_back(gene);
      }
    }
  }
  return kit;
}

}  // namespace

void populate_chaos_kits(World& world, ScenarioSpec& spec) {
  Rand random = world.rand(rng_purpose::kChaosKits, ThingId{0});
  auto& west = spec.teams[0].squads.front().pawns;
  const std::string kind = west.front().kind;
  west.clear();
  const int size = random.range(4, 9);
  for (int i = 0; i < size; ++i) west.push_back(make_kit(world.pack(), kind, *spec.chaos_kits, random));
  spec.teams[1].squads.front().pawns = west;
}

void apply_chaos_training(World& world, Pawn& pawn, int slot, bool melee) {
  while (!pawn.apparel.empty()) destroy(world, *pawn.apparel.back());
  while (!pawn.inventory.empty()) destroy(world, *pawn.inventory.back());
  Rand random = world.rand(rng_purpose::kChaosKits, ThingId{slot + 1});
  const int level = random.range(2, 19);
  const int secondary = random.range(0, 11);
  for (SkillRecord& skill : pawn.skills) {
    if (skill.def->def_name == "Melee") skill.level = melee ? level : secondary;
    if (skill.def->def_name == "Shooting") skill.level = melee ? secondary : level;
  }
}

}  // namespace rwsim::scenario
