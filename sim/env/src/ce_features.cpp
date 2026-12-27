// Schema v3_ce's Combat Extended features (docs/formats.md, "rwsim-obs-schema-3"):
// what a pawn's, a verb's, a structure's and a cell's row shows of Combat
// Extended's state, read from the combat area's CE rules without changing the
// world or drawing a number.

#include <algorithm>
#include <stdexcept>

#include "ce_features.hpp"
#include "rwsim/ai/job_driver.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ce_comp_properties.hpp"
#include "rwsim/data/ce_defs.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/stats/ce_stat_def_of.hpp"
#include "rwsim/world/gen_adj.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::env::detail {

namespace {

// The defs the features compare against: CE_JobDefOf.ReloadWeapon,
// DamageDefOf.EMP and CE_DamageArmorCategoryDefOf.Heat, resolved once per
// pack. Only a pack set with the Combat Extended overlay has them all.
struct CeFeatureDefs {
  explicit CeFeatureDefs(const DataPack& pack)
      : reload_weapon(pack.get<JobDef>("ReloadWeapon")),
        emp(pack.get<DamageDef>("EMP")),
        heat(pack.get<DamageArmorCategoryDef>("Heat")) {}
  const JobDef& reload_weapon;
  const DamageDef& emp;
  const DamageArmorCategoryDef& heat;

  static const CeFeatureDefs& of(const DataPack& pack) { return pack.derived<CeFeatureDefs>(); }
};

// A ratio above any a fight reaches (maxSuppression over the threshold of a
// plain human is about 14.6) for a pawn whose threshold is 0.
constexpr float kMaxSuppressionRatio = 20.0f;

// The primary gun with CompAmmoUser, else null.
const Thing* ammo_gun(const Pawn& pawn) {
  const Thing* gun = primary(pawn);
  return gun != nullptr && combat::ce::has_ammo_user(*gun) ? gun : nullptr;
}

}  // namespace

bool is_embrasure(const ThingDef& def) {
  return def.passability == Traversability::Impassable && def.fillage() == FillCategory::Partial;
}

CePawnFeatures ce_pawn_features(const World& world, const Pawn& pawn) {
  CePawnFeatures out;
  if (world.ruleset() != Ruleset::CombatExtended) return out;
  if (combat::ce::suppressable(pawn)) {
    const CompSuppressableState& comp = combat::ce::suppressable_state(pawn);
    const float threshold = combat::ce::observed_suppression_threshold(world, pawn);
    out.suppression = threshold > 0.0f ? mathf::min(comp.current_suppression / threshold, kMaxSuppressionRatio)
                      : comp.current_suppression > 0.0f ? kMaxSuppressionRatio
                                                       : 0.0f;
    out.hunkered = combat::ce::observed_hunkering(world, pawn);
  }
  out.crouching = combat::ce::observed_crouching(pawn);
  if (const Thing* gun = ammo_gun(pawn)) {
    const int mag_size = combat::ce::mag_size(world, *gun);
    if (mag_size > 0) {
      out.magazine = static_cast<float>(combat::ce::cur_mag_count(*gun)) / static_cast<float>(mag_size);
    }
    out.reserve = static_cast<float>(combat::ce::carried_rounds(*gun)) / static_cast<float>(std::max(mag_size, 1));
  }
  const JobDef* job = cur_job_def(pawn);
  out.reloading = job != nullptr && job == &CeFeatureDefs::of(world.pack()).reload_weapon;
  // JobDriver_Reload's first toil is the reload's wait (a gun loading one
  // round at a time jumps back to it).
  if (out.reloading && pawn.ai.cur_driver != nullptr && pawn.ai.cur_driver->current() &&
      pawn.ai.cur_driver->state().cur_toil_index == 0) {
    out.reload_ticks_left = mathf::max(pawn.ai.cur_driver->state().ticks_left_this_toil, 0);
  }
  if (combat::ce::has_inventory(pawn)) {
    const float capacity = combat::ce::capacity_bulk(world, pawn);
    if (capacity > 0.0f) out.bulk = pawn.combat.ce.inventory_bulk / capacity;
  }
  return out;
}

CeVerbFeatures ce_verb_features(const DecisionContext& ctx, int ce_verb_slot) {
  World& world = *ctx.world;
  const Pawn& pawn = *ctx.pawn;
  const CeVerbSlot& slot = ctx.ce_verbs[static_cast<std::size_t>(ce_verb_slot)];
  const VerbSlot& verb = ctx.verbs[static_cast<std::size_t>(slot.verb)];
  CeVerbFeatures out;
  out.aim_mode = ce_verb_slot;
  if (slot.verb == kVerbSlotMelee) {
    out.penetration = combat::ce::melee_penetration(world, pawn, verb.ref);
    out.has_ammo_for_burst = true;
    return out;
  }
  if (!slot.aim_mode) {
    out.has_ammo_for_burst = true;
    out.pellets = 1;
    return out;
  }
  const Thing* gun = verb.info.equipment_source;
  const ThingDef* projectile = verb.info.projectile;
  const int shots = combat::ce::shots_per_burst(world, pawn, verb.ref);
  out.recoil = combat::ce::recoil_amount(world, pawn, verb.ref);
  if (projectile != nullptr && projectile->projectile) {
    const ProjectileProperties& props = *projectile->projectile;
    out.penetration = combat::ce::round_penetration(world, *projectile, gun);
    if (const ProjectilePropertiesCE* ce = props.ce.get()) {
      out.pellets = std::max(ce->pellet_count, 1);
      // ProjectileCE.ApplySuppression's amount for a pawn it flies past
      // (damageAmountBase, suppressionFactor, airborneSuppressionFactor; a
      // CompExplosiveCE's own damageAmountBase for a blast without
      // explosionRadius), times AddSuppression's SuppressionMultiplier.
      float amount = static_cast<float>(props.damage_amount_base) * ce->suppression_factor *
                     ce->airborne_suppression_factor;
      if (props.explosion_radius == 0.0f) {
        if (const auto* explosive = projectile->comp_properties<CompProperties_ExplosiveCE>()) {
          amount = explosive->damage_amount_base;
        }
      }
      out.suppression_power = mathf::max(0.0f, amount) * combat::ce::kSuppressionMultiplier *
                              static_cast<float>(out.pellets * shots);
    }
    const CeFeatureDefs& defs = CeFeatureDefs::of(world.pack());
    const auto mark = [&](const DamageDef* damage) {
      if (damage == nullptr) return;
      out.emp = out.emp || damage == &defs.emp;
      out.incendiary = out.incendiary || damage->armor_category == &defs.heat;
    };
    mark(props.damage_def);
    if (props.ce != nullptr) {
      for (const SecondaryDamage& secondary : props.ce->secondary_damage) mark(secondary.def);
    }
    out.shrapnel = projectile->comp_properties<CompProperties_Fragments>() != nullptr;
  }
  // The rounds one burst spends (Verb_ShootCE.OnCastSuccessful: the set's
  // ammoConsumedPerShot times the verb's ammoConsumedPerShotCount a shot, a
  // round a shot without a magazine) against what the gun holds.
  if (gun == nullptr || !combat::ce::has_ammo_user(*gun) || !combat::ce::use_ammo(*gun)) {
    out.has_ammo_for_burst = true;
    return out;
  }
  if (combat::ce::has_magazine(world, *gun)) {
    const CompProperties_AmmoUser& props = *combat::ce::ammo_user_props(*gun);
    const VerbPropertiesCE* verb_ce = verb.info.properties->ce.get();
    const int per_shot = std::max((props.ammo_set != nullptr ? props.ammo_set->ammo_consumed_per_shot : 1) *
                                      (verb_ce != nullptr ? verb_ce->ammo_consumed_per_shot_count : 1),
                                  1);
    out.ammo_cost = shots * per_shot;
    out.has_ammo_for_burst = combat::ce::cur_mag_count(*gun) >= out.ammo_cost;
  } else {
    out.ammo_cost = shots;
    out.has_ammo_for_burst = combat::ce::carried_rounds(*gun) >= shots;
  }
  return out;
}

CeModeNumbers ce_mode_numbers(const World& world, const Pawn& pawn, const combat::VerbInfo& info, AimMode mode,
                              int burst_shots, float damage) {
  CeModeNumbers out;
  const int aim = combat::ce::should_aim_for(world, pawn, info.ref, mode)
                      ? combat::ce::aim_ticks(info.effective_range / 2.0f)
                      : 0;
  out.warmup_ticks = info.warmup_ticks + aim;
  // Verb_ShootCE.RecalculateWarmupTicks scales the warmup stance's ticks
  // left, then the aim's, each truncated.
  const float share = combat::ce::repeat_warmup_share(world, pawn, info.ref, mode);
  const int repeated = static_cast<int>(static_cast<float>(info.warmup_ticks) * share) +
                       (aim > 0 ? static_cast<int>(static_cast<float>(aim) * share) : 0);
  const int cycle = repeated + info.cooldown_ticks + (burst_shots - 1) * info.ticks_between_burst_shots;
  out.dps = cycle > 0 ? damage * static_cast<float>(burst_shots) * 60.0f / static_cast<float>(cycle) : 0.0f;
  constexpr std::array<float, 4> kBands{3.0f, 12.0f, 25.0f, 40.0f};
  for (std::size_t i = 0; i < kBands.size(); ++i) {
    out.accuracy[i] = combat::ce::mechanical_hit_chance(world, pawn, info.ref, mode, kBands[i]);
  }
  return out;
}

AimMode current_aim_mode(const World& world, VerbRef verb) {
  const Thing* gun = world.find(verb.owner);
  return gun != nullptr && gun->fire_modes.has_value() ? gun->fire_modes->current_aim_mode : AimMode::Snapshot;
}

CeStructureFeatures ce_structure_features(const DecisionContext& ctx, const Building& building) {
  CeStructureFeatures out;
  out.cover_height = combat::ce::collision_vertical(*ctx.world, &building).max();
  out.embrasure = is_embrasure(*building.def);
  // A standing pawn's shot height: CollisionVertical's top of its standing
  // body less the offset to its middle height.
  const float standing_shot_height =
      combat::ce::collision_body_factors(*ctx.world, *ctx.pawn).y * combat::ce::kBodyRegionMiddleHeight;
  out.blocks_standing_only = building.def->fillage() == FillCategory::Partial && !combat::ce::is_plant(building) &&
                             out.cover_height < standing_shot_height;
  return out;
}

bool beside_embrasure(const Map& map, Cell cell) {
  for (const Cell offset : gen_adj::kAdjacentCells) {
    const Cell c = cell + offset;
    if (!c.in_bounds(map.size())) continue;
    const Thing* edifice = map.edifice_grid()[c];
    if (edifice != nullptr && is_embrasure(*edifice->def)) return true;
  }
  return false;
}

}  // namespace rwsim::env::detail
