#include "rwsim/combat/sidearms.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/combat/equipment.hpp"
#include "rwsim/combat/projectile.hpp"
#include "rwsim/combat/rng_purposes.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/health/health.hpp"
#include "rwsim/sight/shot_report.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/stats/stat_def_of.hpp"
#include "rwsim/stats/verb_stats.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/stat_source.hpp"
#include "rwsim/world/thing_lifecycle.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::combat {
namespace {

bool can_auto_switch(const World& world, const Pawn& pawn) {
  if (!uses_sidearms(world, pawn) || pawn.inventory.empty() || !pawn.spawned || pawn.dead() || pawn.downed() ||
      work_tag_is_disabled(pawn, WorkTags::Violent)) return false;
  const Thing* current = primary(pawn);
  const SidearmSelection& forced = pawn.combat.drafted_sidearm;
  if (current && (current->def->destroy_on_drop ||
                  (pawn.drafted && current->def == forced.weapon && current->stuff == forced.stuff))) return false;
  return health::capable_of(world, pawn, world.pack().get<PawnCapacityDef>("Manipulation"));
}

// SimpleSidearms.StatCalculator.getMeleeDPSBiased. The default melee
// speed bias is 1, so only the weighted damage, penetration and cooldown matter.
float melee_score(const World& world, const Pawn& pawn, Thing& weapon) {
  const stats::VerbStats stats(*world.stats, stats::StatDefOf::of(world.pack()));
  float weights = 0.0f;
  float damage = 0.0f;
  float penetration = 0.0f;
  float seconds = 0.0f;
  for (const auto& attack : detail::equipment_definitions(world, weapon)) {
    const auto& verb = *attack.properties;
    if (!verb.is_melee_attack()) continue;
    const float weight = stats.melee_selection_weight(verb, attack.tool, &pawn, &weapon, nullptr, false);
    weights += weight;
    damage += weight * stats.melee_damage_amount(verb, attack.tool, &pawn, &weapon, nullptr);
    penetration += weight * stats.armor_penetration(verb, attack.tool, &pawn, &weapon, nullptr);
    seconds += weight * stats.cooldown(verb, attack.tool, &pawn, &weapon);
  }
  // CE's linked tool groups can have zero efficiency until the weapon
  // is equipped. MaxBy keeps the first option when none can be scored.
  if (weights == 0.0f) return -1.0f;
  if (seconds == 0.0f) return 0.0f;
  return damage * (1.0f + penetration / weights) / seconds;
}

Thing* best_melee_weapon(const World& world, Pawn& pawn) {
  // GetCarriedWeapons visits the primary first and the inventory in reverse.
  // Keep the primary on a tie. Gun bashes do not compete with melee weapons.
  Thing* current = primary(pawn);
  Thing* selected = current && current->def->is_melee_weapon() ? current : nullptr;
  float best = selected ? melee_score(world, pawn, *selected) : 0.0f;
  for (auto it = pawn.inventory.rbegin(); it != pawn.inventory.rend(); ++it) {
    Thing& item = **it;
    if (!item.def->is_melee_weapon() || !has_comp_equippable(*item.def) || !can_equip(item, pawn)) continue;
    const float score = melee_score(world, pawn, item);
    if (!selected || score > best) {
      best = score;
      selected = &item;
    }
  }
  return selected;
}

bool fumbles(World& world, Pawn& pawn) {
  // SimpleSidearms_Settings.defaultFumbleRecoveryChancePoints.
  static const SimpleCurve recovery({{0, 0}, {2, 0.15f}, {5, 0.85f}, {7, 1}, {20, 1}});
  const auto level = [&](const char* name) {
    return stats::skill_level(world.pack(), pawn, world.pack().get<SkillDef>(name));
  };
  const int best = std::max(level("Shooting"), level("Melee"));
  return !detail::open_stream(world, pawn, rng::kSidearmFumble).chance(recovery.evaluate(static_cast<float>(best)));
}

// SimpleSidearms.StatCalculator.RangedSpeed and RangedDPS. The speed bias
// uses all eligible weapons, including those outside the target's range.
struct RangedOption {
  detail::VerbDefinition gun;
  float cycle;
};

float ranged_cycle(const World& world, const detail::VerbDefinition& gun) {
  const auto& verb = *gun.properties;
  const auto& cooldown = stats::StatDefOf::of(world.pack()).ranged_weapon_cooldown;
  return verb.warmup_time + world.stats->stat_value(*gun.equipment, cooldown, true) +
         (verb.burst_shot_count - 1) * ticks::ticks_to_seconds(verb.ticks_between_burst_shots);
}

float ranged_score(const World& world, const RangedOption& option, float average,
                   std::optional<float> distance) {
  const auto& verb = *option.gun.properties;
  // RangedDPS applies this second check to the linear distance after
  // GettersFilters has checked the actual effective min/max ranges.
  if (distance && (verb.range * verb.range < *distance || verb.min_range * verb.min_range > *distance)) return -1.0f;
  if (!verb.default_projectile || !verb.default_projectile->projectile) return 0.0f;
  constexpr float kSpeedBias = 1.1f;
  const float seconds = option.cycle + (option.cycle - average) * (kSpeedBias - 1.0f);
  if (seconds <= 0.0f) return 0.0f;
  Thing* weapon = option.gun.equipment;
  const float damage = projectile_damage_amount(world, *verb.default_projectile, weapon);
  const float dps = damage * verb.burst_shot_count / seconds;
  if (distance) return dps * weapon_accuracy(world, verb, weapon, *distance);

  // RangedDPSAverage uses the three non-touch range categories.
  float score = 0.0f;
  for (float range : {12.0f, 25.0f, 40.0f}) score += dps * weapon_accuracy(world, verb, weapon, range);
  return score / 3.0f;
}

bool automatic_gun(const World& world, const Pawn& pawn, const detail::VerbDefinition& gun, bool allow_emp) {
  const auto& verb = *gun.properties;
  if (verb.only_manual_cast || !can_equip(*gun.equipment, pawn)) return false;
  if (is_colonist_player_controlled(world, pawn) &&
      (verb.ai_is_building_destroyer || equipment_is_incendiary(world, *gun.equipment))) return false;
  const ThingDef* projectile = verb.default_projectile;
  return allow_emp || !projectile || !projectile->projectile || !projectile->projectile->damage_def ||
         projectile->projectile->damage_def->def_name != "EMP";
}

Thing* best_gun(const World& world, Pawn& pawn, LocalTarget target = {}) {
  if (work_tag_is_disabled(pawn, WorkTags::Shooting)) return nullptr;
  const Pawn* enemy = target.thing ? as_pawn(*target.thing) : nullptr;
  const bool allow_emp = enemy && race_props(*enemy).is_mechanoid();
  std::vector<RangedOption> options;
  const auto consider = [&](Thing& weapon) {
    if (!weapon.def->is_ranged_weapon() || !has_comp_equippable(*weapon.def)) return;
    const auto gun = detail::equipment_primary_verb(world, weapon);
    if (gun && automatic_gun(world, pawn, *gun, allow_emp)) {
      options.push_back({*gun, ranged_cycle(world, *gun)});
    }
  };
  Thing* current = primary(pawn);
  if (current) consider(*current);
  for (auto it = pawn.inventory.rbegin(); it != pawn.inventory.rend(); ++it) consider(**it);
  if (options.empty()) return nullptr;
  if (options.size() == 1 && options.front().gun.equipment == current) return current;

  float sum = 0.0f;
  for (const auto& option : options) sum += option.cycle;
  const float average = sum / static_cast<float>(options.size());
  std::optional<float> distance;
  if (target.is_valid()) distance = pawn.position.distance_to(target.cell_of());

  float best = -1.0f;
  Thing* selected = nullptr;
  for (const auto& option : options) {
    if (distance && (*distance < detail::effective_min_range(world, pawn, option.gun, target) ||
                     *distance > detail::effective_range(world, pawn, option.gun))) continue;
    const float score = ranged_score(world, option, average, distance);
    if (score > best) {
      best = score;
      selected = option.gun.equipment;
    }
  }
  // During warmup the current gun is the baseline even when automatic
  // selection excludes it (e.g. a manually ordered one-use launcher).
  if (distance && selected && selected != current && current) {
    const auto held = detail::equipment_primary_verb(world, *current);
    if (!held) return selected;
    const RangedOption equipped{*held, ranged_cycle(world, *held)};
    // MiscUtils.ANTI_OSCILLATION_FACTOR.
    if (best < ranged_score(world, equipped, average, distance) + 0.1f) return current;
  }
  return selected;
}

bool prefers_melee(const World& world, const Pawn& pawn) {
  // Extensions.getSkillWeaponPreference: passion first, level second.
  const auto preference = [&](const char* name) {
    const auto& skill = world.pack().get<SkillDef>(name);
    auto it = std::ranges::find(pawn.skills, &skill, &SkillRecord::def);
    const Passion passion = it == pawn.skills.end() ? Passion::None : it->passion;
    return std::pair{passion, stats::skill_level(world.pack(), pawn, skill)};
  };
  return preference("Melee") > preference("Shooting");
}

// WeaponAssingment.equipSpecificWeapon: stow the actual primary, take one
// item from the selected stack and let the game notify both equipment verbs.
bool draw(World& world, Pawn& pawn, Thing& weapon, bool drop_current = false) {
  if (Thing* current = primary(pawn)) {
    if (drop_current) {
      if (!try_drop_equipment(world, pawn, *current, pawn.position, nullptr, false)) return false;
    } else {
      pawn.combat.drawing_ranged_sidearm = weapon.def->is_ranged_weapon();
      stow_equipment(world, pawn, *current);
      pawn.combat.drawing_ranged_sidearm = false;
    }
  }
  add_equipment(world, pawn, split_off(world, weapon, 1));
  return true;
}

}  // namespace

bool uses_sidearms(const World& world, const Pawn& pawn) {
  return world.simple_sidearms && humanlike(pawn);
}

void select_sidearm(World& world, Pawn& pawn, Thing& weapon) {
  // Gizmo_SidearmsList treats an explicit choice while drafted as forced.
  if (pawn.drafted) pawn.combat.drafted_sidearm = {weapon.def, weapon.stuff};
  draw(world, pawn, weapon);
}

void clear_sidearm_selection(Pawn& pawn) { pawn.combat.drafted_sidearm = {}; }

bool draw_melee_sidearm(World& world, Pawn& pawn, const Pawn& opponent, bool under_attack) {
  if (!can_auto_switch(world, pawn)) return false;
  const auto social_fight = [](const Pawn& p) {
    return p.in_mental_state() && p.mental_state_def()->def_name == "SocialFighting";
  };
  if (social_fight(pawn) && social_fight(opponent)) return false;
  const Thing* attacker = primary(opponent);
  if (under_attack && attacker != nullptr && attacker->def->is_ranged_weapon()) return false;

  Thing* current = primary(pawn);
  Thing* selected = best_melee_weapon(world, pawn);
  if (!selected || selected == current) return false;
  return draw(world, pawn, *selected, under_attack && current && fumbles(world, pawn));
}

void check_ranged_sidearms(World& world, Pawn& pawn) {
  // Stance_Warmup_StanceTick_Postfix handles Verb_Shoot and its one-use
  // subclass. Combat Extended's Verb_ShootCE is a different verb family.
  const Stance& stance = pawn.combat.stance;
  Thing* current = primary(pawn);
  if (!current || stance.verb.source != VerbSource::Equipment || stance.verb.owner != current->id ||
      pawn.combat.stunner.stunned() || pawn.inventory.empty()) return;
  if (std::ranges::none_of(pawn.inventory, [](const Thing* item) { return item->def->is_ranged_weapon(); })) return;
  if (const auto& job = pawn.ai.cur_job; job && job->def &&
      (job->def->def_name == "Hunt" || job->def->def_name == "PredatorHunt")) return;
  const auto held = detail::equipment_primary_verb(world, *current);
  if (!held || held->ref != stance.verb) return;
  const auto& verb = *held->properties;
  if (verb.verb_class != "Verb_Shoot" && verb.verb_class != "Verb_ShootOneUse") return;
  if (!can_auto_switch(world, pawn)) return;
  const auto& delay = stats::StatDefOf::of(world.pack()).aiming_delay_factor;
  const int warmup = ticks::seconds_to_ticks(verb.warmup_time * world.stats->stat_value(pawn, delay, true));
  if (stance.ticks_left * 4 < warmup) return;

  Thing* selected = best_gun(world, pawn, stance.focus);
  if (selected && selected != current) draw(world, pawn, *selected);
}

void draw_preferred_sidearm(World& world, Pawn& pawn) {
  if (!can_auto_switch(world, pawn)) return;
  Thing* selected = prefers_melee(world, pawn) ? nullptr : best_gun(world, pawn);
  if (!selected) selected = best_melee_weapon(world, pawn);
  if (selected && selected != primary(pawn)) draw(world, pawn, *selected);
}

void replace_spent_sidearm(World& world, Pawn& pawn, const Thing& spent) {
  // Verb_ShootOneUse.SelfConsume first looks for the same weapon and
  // material, including manual-only launchers.
  if (!can_auto_switch(world, pawn)) return;
  for (Thing* item : pawn.inventory) {
    if (item->def == spent.def && item->stuff == spent.stuff && can_equip(*item, pawn)) {
      draw(world, pawn, *item);
      return;
    }
  }
  draw_preferred_sidearm(world, pawn);
}

}  // namespace rwsim::combat
