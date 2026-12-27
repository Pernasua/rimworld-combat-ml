// Verse.Hediff, HediffWithComps, the modelled subclasses and comps, and
// HediffMaker: what one hediff does when it is made, added, ticked, merged,
// healed, tended or removed, and when its pawn is hurt or dies.

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

#include "health_internal.hpp"
#include "rwsim/core/gen_hash.hpp"
#include "rwsim/core/simple_curve.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/body_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/health/hemogen.hpp"
#include "rwsim/health/psychic_entropy.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/gas_grid.hpp"
#include "rwsim/world/glow_grid.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/vacuum_grid.hpp"
#include "rwsim/world/world.hpp"

namespace rwsim::health {

// ---- Hediff classes ----------------------------------------------------------

namespace {

std::optional<HediffClass> modelled_hediff_class(const HediffDef& def) {
  struct Entry {
    std::string_view name;
    HediffClass hediff_class;
  };
  static constexpr Entry kClasses[] = {
      {"Hediff", HediffClass::Hediff},
      {"HediffWithComps", HediffClass::HediffWithComps},
      {"Hediff_DeathRefusal", HediffClass::HediffWithComps},
      {"Hediff_DeathRefusal_CreepJoiner", HediffClass::HediffWithComps},
      {"Hediff_Injury", HediffClass::Injury},
      {"Hediff_MissingPart", HediffClass::MissingPart},
      {"Hediff_Implant", HediffClass::Implant},
      {"Hediff_AddedPart", HediffClass::AddedPart},
      {"Hediff_Alcohol", HediffClass::Alcohol},
      {"Hediff_Hangover", HediffClass::Hangover},
      {"Hediff_Addiction", HediffClass::Addiction},
      // Hediff_High and Hediff_CoveredInFirefoam add only labels and rendering
      // to HediffWithComps, and Hediff_Inhumanized only labels to Hediff.
      // Hediff_Inhumanized adds only labels to Hediff; Hediff_Scaria adds
      // 5-day exhaustion death and animal-bite transmission (outside a fight).
      {"Hediff_High", HediffClass::HediffWithComps},
      {"Hediff_CoveredInFirefoam", HediffClass::HediffWithComps},
      {"Hediff_Inhumanized", HediffClass::Hediff},
      {"Hediff_Scaria", HediffClass::Hediff},
      // Hediff_HemogenCraving adds only its severity label to HediffWithComps.
      {"Hediff_HemogenCraving", HediffClass::HediffWithComps},
      // Hediff_Mechlink adds the mechanitor's tracker and letter on PostAdd,
      // its notification on PostRemoved and a tutorial on its tick. Mech
      // control is outside the model, so what remains is HediffWithComps.
      {"Hediff_Mechlink", HediffClass::HediffWithComps},
      // Hediff_PorcupineQuill removes itself in PostAdd on non-flesh pawns.
      {"Hediff_PorcupineQuill", HediffClass::HediffWithComps},
      {"Hediff_Psylink", HediffClass::Psylink},
      {"Hediff_DisruptorFlash", HediffClass::DisruptorFlash},
      {"Hediff_Shambler", HediffClass::HediffWithComps},
      {"Hediff_LightExposure", HediffClass::Hediff},
      {"Hediff_RapidRegeneration", HediffClass::Hediff},
  };
  for (const Entry& entry : kClasses) {
    if (def.hediff_class == entry.name) return entry.hediff_class;
  }
  return std::nullopt;
}

}  // namespace

HediffClass hediff_class(const HediffDef& def) {
  if (const std::optional<HediffClass> modelled = modelled_hediff_class(def)) return *modelled;
  throw std::invalid_argument("hediff class " + def.hediff_class + " of " + def.def_name + " is outside the model");
}

bool hediff_def_modelled(const HediffDef& def) {
  const std::optional<HediffClass> modelled = modelled_hediff_class(def);
  if (!modelled.has_value()) return false;
  if (*modelled == HediffClass::Hediff) return true;
  return std::ranges::all_of(def.comps, [](const Poly<HediffCompProperties>& props) {
    return detail::modelled_comp_kind(*props).has_value();
  });
}

namespace detail {
namespace {

// Hediff.Severity's setter up to its notification: true when the stage
// changed, the lethal severity capped the value, or an injury's rounded
// severity rose. The caller notifies when the hediff is in the set.
bool apply_severity(HediffRecord& hediff, float value) {
  const HediffDef& def = *hediff.def;
  bool capped = false;
  if (is_lethal(hediff) && value >= def.lethal_severity) {
    value = def.lethal_severity;
    capped = true;
  }
  const bool injury_rose = is_injury(hediff) && value > hediff.severity &&
                           mathf::round_to_int(value) != mathf::round_to_int(hediff.severity);
  const int stage_before = hediff_stage_index(hediff);
  hediff.severity = mathf::clamp(value, def.min_severity, def.max_severity);
  return hediff_stage_index(hediff) != stage_before || capped || injury_rose;
}

// Hediff.Severity's setter's notification of a hediff in the set:
// Pawn_HealthTracker.Notify_HediffChanged, then, for a pawn not dead, the
// mood's situational thoughts are dirty.
void notify_severity_changed(World& world, Pawn& pawn, Rand& rand, const HediffDef* def) {
  notify_hediff_changed(world, pawn, rand, def);
  if (!pawn.dead()) listener(world).situational_thoughts_dirty(world, pawn);
}

// The hediff a running member belongs to. C# runs a member to its end on the
// hediff object even when a call it makes drops the hediff from the set; the
// copy stands in for that object then. get() is the record in the set while
// it is there, and sync() refreshes the copy before each call that can change
// the set. A reference from get() is good until the next such call.
class Self {
 public:
  // index is where to look for the record first (find_hediff_at).
  Self(Pawn& pawn, int load_id, std::size_t index = 0)
      : pawn_(pawn), index_(index), copy_(*find_hediff_at(pawn, load_id, index_)) {}

  HediffRecord& get() {
    HediffRecord* in_set = find_hediff_at(pawn_, copy_.load_id, index_);
    return in_set != nullptr ? *in_set : copy_;
  }

  void sync() {
    if (const HediffRecord* in_set = find_hediff_at(pawn_, copy_.load_id, index_)) copy_ = *in_set;
  }

  // The Severity setter on this hediff.
  void set_severity(World& world, Rand& rand, float value) {
    HediffRecord* in_set = find_hediff_at(pawn_, copy_.load_id, index_);
    if (in_set == nullptr) {
      apply_severity(copy_, value);
      return;
    }
    const bool changed = apply_severity(*in_set, value);
    copy_ = *in_set;
    if (changed) notify_severity_changed(world, pawn_, rand, copy_.def);
  }

 private:
  Pawn& pawn_;
  // Where the set held the record when last looked up.
  std::size_t index_;
  HediffRecord copy_;
};

// HediffComp_GetsPermanent.IsPermanent's pain category, drawn by
// GenCollection.RandomElementByWeight.
PainCategory random_pain_category(Rand& rand) {
  struct Weighted {
    PainCategory category;
    float weight;
  };
  static constexpr std::array<Weighted, 4> kWeights = {{
      {PainCategory::Painless, 0.5f},
      {PainCategory::LowPain, 0.2f},
      {PainCategory::MediumPain, 0.2f},
      {PainCategory::HighPain, 0.1f},
  }};
  const Weighted* pick = rand.random_element_by_weight(kWeights, [](const Weighted& w) { return w.weight; });
  // RandomElementByWeight returns default(T) when rounding leaves no pick.
  return pick != nullptr ? pick->category : PainCategory::Painless;
}

// HediffComp_GetsPermanent.IsPermanent's setter up to SetPainCategory, which
// notifies the tracker whether or not the hediff is in the set; returns
// whether it ran.
bool apply_is_permanent(Rand& rand, HediffRecord& hediff, bool value) {
  if (value == hediff.is_permanent) return false;
  hediff.is_permanent = value;
  if (!value) return false;
  hediff.permanent_damage_threshold = 9999.0f;
  hediff.pain_category = random_pain_category(rand);
  return true;
}

// The comp's properties as the class its comp kind reads; std::bad_cast for
// properties of another class, as the reference dynamic_cast throws.
template <class Props>
const Props& props_as(const HediffCompProperties& props) {
  const Props* typed = props.as<Props>();
  if (typed == nullptr) throw std::bad_cast();
  return *typed;
}

// HediffComp_Disappears.CompPostMake.
void disappears_post_make(Rand& rand, HediffRecord& hediff, const HediffCompProperties& props) {
  hediff.disappears_after_ticks = props_as<HediffCompProperties_Disappears>(props).disappears_after_ticks.random_in_range(rand);
  hediff.disappears_seed = rand.next_int();
  hediff.ticks_to_disappear = hediff.disappears_after_ticks;
}

// HediffComp_TendDuration.SeverityChangePerDay.
float tend_severity_change_per_day(const HediffRecord& hediff, const HediffCompProperties_TendDuration& props) {
  return is_tended(hediff) ? props.severity_per_day_tended * hediff.tend_quality : 0.0f;
}

// HediffComp_HealPermanentWounds.CompPostTickInterval with
// TryHealRandomPermanentWound.
void heal_permanent_wounds_interval(World& world, Pawn& pawn, Rand& rand, Self& self, int delta) {
  self.get().ticks_to_heal -= delta;
  if (self.get().ticks_to_heal > 0) return;
  std::vector<int> wounds;
  for (const HediffRecord& hediff : pawn.health.hediffs) {
    if (is_permanent(hediff) || hediff.def->chronic) wounds.push_back(hediff.load_id);
  }
  if (!wounds.empty()) {
    const int wound = wounds[static_cast<std::size_t>(rand.range(0, static_cast<int>(wounds.size())))];
    self.sync();
    cure(world, pawn, rand, wound);
  }
  self.get().ticks_to_heal = rand.range(15, 30) * 60000;
}

// Hediff.DoMTBDeath.
void do_mtb_death(World& world, Pawn& pawn, Rand& rand, Self& self, const HediffStage& stage) {
  if (!stage.mtb_death_destroys_brain && deathless_active(pawn)) return;
  self.sync();
  kill(world, pawn, rand, nullptr);
  const HediffStage* now = hediff_stage(self.get());
  if (now == nullptr || !now->mtb_death_destroys_brain) return;
  const BodyPartRecord* brain_part = brain(pawn);
  if (brain_part == nullptr) return;
  HediffRecord missing = make_hediff(pawn, rand, hediff_def(world, "MissingBodyPart"), brain_part);
  add_hediff(world, pawn, rand, std::move(missing), brain_part, nullptr, nullptr);
}

// Hediff.TickInterval.
void hediff_tick_interval(World& world, Pawn& pawn, Rand& rand, Self& self, int delta) {
  const HediffDef& def = *self.get().def;
  self.get().age_ticks += delta;
  const bool every_60 = gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta);
  // Hediff_LightExposure.TickInterval reads the actual light at the pawn or its holder.
  if (every_60 && def.hediff_class == "Hediff_LightExposure" && pawn.spawned_or_any_parent_spawned() && !pawn.dead()) {
    const bool dark = world.map().glow_grid().psych_glow_at(pawn.position_held()) == PsychGlow::Dark;
    self.set_severity(world, rand, self.get().severity + (dark ? -0.25f : 0.4f));
  }
  if (!def.hediff_givers.empty() && every_60) {
    self.sync();
    givers_on_interval_passed(world, pawn, rand, def.hediff_givers);
  }
  if (HediffRecord& hediff = self.get(); visible(pawn, hediff) && !hediff.visible) hediff.visible = true;

  const HediffStage* stage = hediff_stage(self.get());
  if (stage == nullptr) return;
  if (!stage->hediff_givers.empty() && every_60) {
    self.sync();
    givers_on_interval_passed(world, pawn, rand, stage->hediff_givers);
  }
  if (!stage->mental_state_givers.empty() && every_60 && !pawn.in_mental_state()) {
    for (const MentalStateGiver& giver : stage->mental_state_givers) {
      if (rand.mtb_event_occurs(giver.mtb_days, 60000.0f, 60.0f)) {
        self.sync();
        listener(world).hediff_mental_state(world, pawn, *giver.mental_state);
      }
    }
  }
  if (stage->mental_break_mtb_days > 0.0f && every_60 && !pawn.in_mental_state() && !pawn.downed() &&
      rand.mtb_event_occurs(stage->mental_break_mtb_days, 60000.0f, 60.0f)) {
    self.sync();
    listener(world).hediff_mental_break(world, pawn, *stage);
  }
  // RestUtility.Awake is can_be_awake: the model has no sleep.
  if (stage->vomit_mtb_days > 0.0f && gen::is_hash_interval_tick(world.tick(), pawn.id, 600, delta) &&
      rand.mtb_event_occurs(stage->vomit_mtb_days, 60000.0f, 600.0f) && pawn.spawned && can_be_awake(world, pawn) &&
      is_flesh(pawn)) {
    self.sync();
    listener(world).vomit(world, pawn);
  }
  // The forgetMemory branch needs a mood need, which the model lacks, and
  // draws nothing.
  if (const BodyPartRecord* part = part_of(pawn, self.get());
      stage->destroy_part && part != nullptr && !part->is_core_part()) {
    self.sync();
    add_hediff(world, pawn, rand, hediff_def(world, "MissingBodyPart"), part, nullptr, nullptr);
  }
  if (stage->death_mtb_days > 0.0f && gen::is_hash_interval_tick(world.tick(), pawn.id, 200, delta) &&
      rand.mtb_event_occurs(stage->death_mtb_days, 60000.0f, 200.0f)) {
    do_mtb_death(world, pawn, rand, self, *stage);
  }
}

// Hediff_Alcohol.TickInterval after the base: the hangover.
void alcohol_tick_interval(World& world, Pawn& pawn, Rand& rand, Self& self, int delta) {
  if (hediff_stage_index(self.get()) < 3 || !gen::is_hash_interval_tick(world.tick(), pawn.id, 300, delta)) return;
  const HediffDef& hangover_def = hediff_def(world, "Hangover");
  self.sync();
  if (HediffRecord* hangover = first_hediff_of_def(pawn, hangover_def, false)) {
    severity_set(world, pawn, rand, *hangover, 1.0f);
    return;
  }
  HediffRecord hangover = make_hediff(pawn, rand, hangover_def, nullptr);
  apply_severity(hangover, 1.0f);
  add_hediff(world, pawn, rand, std::move(hangover), nullptr, nullptr, nullptr);
}

// HediffComp_Disorientation.CompPostTickInterval: the conditions and the MTB
// roll; the listener picks the cell and starts the wander job (ai).
void disorientation_tick_interval(World& world, Pawn& pawn, Rand& rand, const HediffCompProperties_Disorientation& props,
                                  int delta) {
  if (!(props.wander_mtb_hours > 0.0f) || !pawn.spawned || pawn.downed() || !can_be_awake(world, pawn)) return;
  // Pawn.CurJobDef.suspendable: if curJob is null or cleared (e.g. CE reload
  // error recovery or pre-first-think tick), RimWorld throws a NullReferenceException.
  if (!pawn.ai.cur_job.has_value() || cur_job_cleared(pawn)) {
    throw GameNullReference("HediffComp_Disorientation.CompPostTickInterval of the missing job of " + describe(pawn));
  }
  const JobDef& job = *pawn.ai.cur_job->def;
  if (!job.suspendable || !gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) return;
  if (!rand.mtb_event_occurs(props.wander_mtb_hours, 2500.0f, 60.0f)) return;
  if (job.def_name == "GotoMindControlled") return;
  listener(world).disoriented(world, pawn, props.wander_radius, props.single_wander_duration_ticks);
}

// HediffComp_Invisibility.BecomeInvisible(instant: true): the pawn becomes
// invisible this tick, its fade already done. Pawn.Notify_BecameInvisible
// reaches only Anomaly's revenant comp; the graphics are drawing.
void become_invisible_instantly(World& world, Pawn& pawn, const HediffCompProperties_Invisibility& props) {
  if (!invisibility_should_be_visible(pawn)) return;
  pawn.health.invisibility.last_became_invisible_tick = world.tick() - props.fade_duration_ticks;
}

// HediffComp_Invisibility.CompPostTick. The forced visible effecter is
// drawing, and Pawn.Notify_ForcedVisible and Notify_BecameInvisible reach
// only Anomaly's revenant comp; everVisible marks the codex.
void invisibility_post_tick(World& world, Pawn& pawn, HediffRecord& hediff,
                            const HediffCompProperties_Invisibility& props) {
  const bool forced = invisibility_forced_visible(world, pawn, hediff, props);
  if (!invisibility_should_be_visible(pawn)) {
    if (!hediff.invisibility_was_forced_visible_last_tick && forced && invisibility_fade_pct(world, pawn, props) == 0.0f) {
      pawn.health.invisibility.last_forced_visible_tick = world.tick();
    }
    if (hediff.invisibility_was_forced_visible_last_tick && !forced) {
      pawn.health.invisibility.last_became_invisible_tick = world.tick();
    }
  }
  hediff.invisibility_was_forced_visible_last_tick = forced;
}

// HediffWithComps.PostTickInterval.
void comps_post_tick_interval(World& world, Pawn& pawn, Rand& rand, Self& self, int delta) {
  if (!has_comps(self.get())) return;
  float adjustment = 0.0f;
  for (const Poly<HediffCompProperties>& props : self.get().def->comps) {
    switch (comp_kind(*props)) {
      // HediffComp_SeverityModifierBase.CompPostTickInterval.
      case CompKind::TendDuration:
        if (gen::is_hash_interval_tick(world.tick(), pawn.id, 200, delta)) {
          float change = tend_severity_change_per_day(self.get(), props_as<HediffCompProperties_TendDuration>(*props));
          change *= 0.0033333334f;
          adjustment += change;
        }
        break;
      case CompKind::SeverityPerDay:
        if (gen::is_hash_interval_tick(world.tick(), pawn.id, 200, delta)) {
          float change =
              severity_change_per_day(world, pawn, self.get(), props_as<HediffCompProperties_SeverityPerDay>(*props));
          change *= 0.0033333334f;
          adjustment += change;
        }
        break;
      case CompKind::VacuumExposure:
        if (gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta) &&
            (!pawn.spawned || vacuum_at(*pawn.map, pawn.position) < kVacuumExposureThreshold ||
             vacuum_resistance(pawn) >= 1.0f)) {
          adjustment += props_as<HediffCompProperties_VacuumExposure>(*props).severity_per_second_unexposed;
        }
        break;
      case CompKind::HealPermanentWounds:
        heal_permanent_wounds_interval(world, pawn, rand, self, delta);
        break;
      case CompKind::Disorientation:
        disorientation_tick_interval(world, pawn, rand, props_as<HediffCompProperties_Disorientation>(*props), delta);
        break;
      case CompKind::Stabilize: {
        // CombatExtended.HediffComp_Stabilize.CompPostTickInterval: a
        // stabilized wound's bleeding returns by 0.01 a second. The game's
        // cached bleed total is not dirtied, so neither is the sim's.
        HediffRecord& hediff = self.get();
        if (hediff.stabilized && hediff.bleed_modifier < 1.0f &&
            gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) {
          hediff.bleed_modifier += 0.01f;
          if (hediff.bleed_modifier >= 1.0f) hediff.bleed_modifier = 1.0f;
        }
        break;
      }
      case CompKind::Venom: {
        // CombatExtended.HediffComp_Venom.CompPostTickInterval: the wound adds
        // venom while it is younger than its lifetime and not permanent.
        HediffRecord& hediff = self.get();
        if (!hediff.venom_is_permanent.has_value()) hediff.venom_is_permanent = is_permanent(hediff);
        if (hediff.age_ticks < hediff.venom_lifetime && !*hediff.venom_is_permanent) {
          const float offset = hediff.venom_per_tick * static_cast<float>(delta);
          self.sync();
          adjust_severity(world, pawn, rand, hediff_def(world, "VenomBuildup"), offset);
        }
        break;
      }
      case CompKind::Prometheum:
        // CombatExtended.HediffComp_Prometheum.CompPostTickInterval: once a
        // second a spawned pawn soaked in prometheum burns (combat, through
        // the listener: a fire of half the severity attached, or the one it
        // carries grown, and a mechanoid's inside parts burnt). Filth_FireFoam
        // on its cell would wash the prometheum off first; the sim makes no
        // foam filth (docs/ARCHITECTURE.md, Deferred (combat)).
        if (pawn.spawned && gen::is_hash_interval_tick(world.tick(), pawn.id, 60, delta)) {
          const float severity = self.get().severity;
          listener(world).prometheum_burn(world, pawn, severity);
          self.sync();
        }
        break;
      default:
        break;
    }
  }
  if (adjustment != 0.0f) self.set_severity(world, rand, self.get().severity + adjustment);
}

// HediffComp_DissolveGearOnDeath.Notify_PawnDied.
void dissolve_gear_on_death_died(World& world, Pawn& pawn, Rand& rand,
                                 const HediffCompProperties_DissolveGearOnDeath& props) {
  if (props.injury_created_on_death == nullptr) return;
  std::vector<const BodyPartRecord*> parts;
  for (const BodyPartRecord* part : not_missing_parts(pawn)) {
    if (part->coverage_abs > 0.0f) parts.push_back(part);
  }
  const int count = std::min(props.injury_count.random_in_range(rand), static_cast<int>(parts.size()));
  for (int i = 0; i < count; ++i) {
    const auto index = static_cast<std::ptrdiff_t>(rand.range(0, static_cast<int>(parts.size())));
    const BodyPartRecord* part = parts[static_cast<std::size_t>(index)];
    parts.erase(parts.begin() + index);
    const std::vector<const BodyPartRecord*> present = not_missing_parts(pawn);
    if (std::ranges::find(present, part) != present.end()) {
      add_hediff(world, pawn, rand, *props.injury_created_on_death, part, nullptr, nullptr);
    }
  }
}

void mark_missing_parts_not_fresh(Pawn& pawn, const BodyPartRecord& part) {
  for (HediffRecord& hediff : pawn.health.hediffs) {
    if (is_missing_part(hediff) && hediff.part_index == part.index) {
      hediff.is_fresh = false;
      break;
    }
  }
  for (const BodyPartRecord& child : part.parts) mark_missing_parts_not_fresh(pawn, child);
}

}  // namespace

void try_give_ability_of_level(World& world, Pawn& pawn, Rand& rand, int level) {
  // Hediff_Psylink.TryGiveAbilityOfLevel; the letter is presentation.
  const bool has_psycast_of_level =
      std::ranges::any_of(pawn.combat.abilities.abilities, [level](const AbilityState& ability) {
        return ability.def->is_psycast() && ability.def->level == level;
      });
  if (has_psycast_of_level) return;
  // DefDatabase<AbilityDef>.AllDefs.Where(...).RandomElement().
  std::vector<const AbilityDef*> psycasts;
  for (const AbilityDef& ability : world.pack().defs<AbilityDef>()) {
    if (ability.is_psycast() && ability.level == level) psycasts.push_back(&ability);
  }
  if (psycasts.empty()) throw std::logic_error("no psycast of level " + std::to_string(level) + " to give");
  const AbilityDef& picked = *psycasts[static_cast<std::size_t>(rand.range(0, static_cast<int>(psycasts.size())))];
  listener(world).gain_ability(world, pawn, picked);
}

// HediffComp_SeverityPerDay.SeverityChangePerDay.
float severity_change_per_day(const World& world, const Pawn& pawn, const HediffRecord& hediff,
                              const HediffCompProperties_SeverityPerDay& props) {
  if (age_biological_years_float(pawn) < props.min_age) return 0.0f;
  const HediffStage* stage = hediff_stage(hediff);
  float change = hediff.severity_per_day * (stage != nullptr ? stage->severity_gain_factor : 1.0f);
  if (is_mechanitor(world, pawn)) change *= props.mechanitor_factor;
  return change;
}

// HediffComp_SeverityFromEntropy.EntropyAmount: the tracker's
// EntropyRelativeValue, 0 for a pawn without the tracker.
float severity_from_entropy(const World& world, const Pawn& pawn) {
  return has_psychic_entropy_tracker(pawn) ? entropy_relative_value(world, pawn) : 0.0f;
}

// ---- HediffMaker and the Severity setter ----------------------------------------

HediffRecord make_hediff(Pawn& pawn, Rand& rand, const HediffDef& def, const BodyPartRecord* part) {
  // HediffMaker.MakeHediff. Activator.CreateInstance stands for the class
  // check and HediffWithComps.InitializeComps for the comp check, both before
  // any draw.
  HediffRecord hediff;
  hediff.def = &def;
  hediff.hediff_class = health::hediff_class(def);
  if (def.hediff_class == "Hediff_DeathRefusal") hediff.death_refusal_uses = 1;
  if (def.hediff_class == "Hediff_DeathRefusal_CreepJoiner") hediff.death_refusal_uses = 4;
  if (has_comps(hediff)) {
    for (const Poly<HediffCompProperties>& props : def.comps) {
      if (comp_kind(*props) == CompKind::Stabilize) hediff.has_stabilize_comp = true;
    }
  }
  hediff.part_index = part_index(part);
  hediff.load_id = pawn.health.next_hediff_load_id++;

  // Hediff.PostMake. The hediff is detached, so the setter cannot notify.
  apply_severity(hediff, mathf::max(hediff.severity, def.initial_severity));
  hediff.causes_no_pain = rand.value() < def.chance_to_cause_no_pain;
  if (!def.only_life_threatening_to.empty() &&
      (part == nullptr || std::ranges::find(def.only_life_threatening_to, part->def) == def.only_life_threatening_to.end())) {
    hediff.can_be_threatening_to_part = false;
  }

  // HediffWithComps.PostMake: CompPostMake from the last comp to the first.
  if (has_comps(hediff)) {
    for (auto it = def.comps.rbegin(); it != def.comps.rend(); ++it) {
      const HediffCompProperties& props = **it;
      switch (comp_kind(props)) {
        case CompKind::Disappears:
        case CompKind::DisappearsPausableLethalInjuries:
          disappears_post_make(rand, hediff, props);
          break;
        case CompKind::DisappearsDisableable:
          disappears_post_make(rand, hediff, props);
          hediff.disappears_disabled = props_as<HediffCompProperties_DisappearsDisableable>(props).initially_disabled;
          break;
        case CompKind::HealPermanentWounds:
          hediff.ticks_to_heal = rand.range(15, 30) * 60000;
          break;
        default:
          break;
      }
    }
  }
  return hediff;
}

void severity_set(World& world, Pawn& pawn, Rand& rand, HediffRecord& hediff, float value) {
  // Contains(this) compares references.
  const bool in_set =
      std::ranges::any_of(pawn.health.hediffs, [&](const HediffRecord& other) { return &other == &hediff; });
  if (apply_severity(hediff, value) && in_set) notify_severity_changed(world, pawn, rand, hediff.def);
}

void set_is_permanent(World& world, Pawn& pawn, Rand& rand, HediffRecord& hediff, bool value) {
  if (!has_comp(hediff, CompKind::GetsPermanent)) return;
  if (apply_is_permanent(rand, hediff, value)) notify_hediff_changed(world, pawn, rand, hediff.def);
}

// ---- Hediff virtuals ---------------------------------------------------------------

void post_add(World& world, Pawn& pawn, Rand& rand, int load_id, const DamageInfo* dinfo) {
  Self self(pawn, load_id);
  const HediffDef& def = *self.get().def;

  // Hediff.PostAdd. Abilities and aptitudes are outside the model.
  self.get().tick_added = world.tick();
  if (!def.remove_with_tags.empty()) {
    for (int i = static_cast<int>(pawn.health.hediffs.size()) - 1; i >= 0; --i) {
      // C# would index past the end if a removal took several hediffs.
      if (static_cast<std::size_t>(i) >= pawn.health.hediffs.size()) continue;
      const HediffRecord& other = pawn.health.hediffs[static_cast<std::size_t>(i)];
      if (other.load_id == load_id || other.def->tags.empty()) continue;
      const bool tagged = std::ranges::any_of(def.remove_with_tags, [&](const std::string& tag) {
        return std::ranges::find(other.def->tags, tag) != other.def->tags.end();
      });
      if (tagged) {
        self.sync();
        remove_hediff(world, pawn, rand, other.load_id);
      }
    }
  }

  // HediffWithComps.PostAdd: CompPostPostAdd in comp order.
  if (has_comps(self.get())) {
    for (const Poly<HediffCompProperties>& props : def.comps) {
      const CompKind kind = comp_kind(*props);
      if (kind == CompKind::SeverityPerSecond) {
        const auto& props_per_second = props_as<HediffCompProperties_SeverityPerSecond>(*props);
        self.get().severity_per_second = props_per_second.severity_per_second_range.random_in_range(rand);
      } else if (kind == CompKind::SeverityPerDay) {
        const auto& per_day = props_as<HediffCompProperties_SeverityPerDay>(*props);
        HediffRecord& hediff = self.get();
        hediff.severity_per_day = per_day.severity_per_day + per_day.severity_per_day_range.random_in_range(rand);
        if (rand.chance(per_day.reverse_severity_change_chance)) hediff.severity_per_day *= -1.0f;
      } else if (kind == CompKind::Invisibility) {
        // HediffComp_Invisibility.CompPostPostAdd: BecomeInvisible(instant),
        // then UpdateTarget.
        become_invisible_instantly(world, pawn, props_as<HediffCompProperties_Invisibility>(*props));
        self.sync();
        listener(world).invisibility_changed(world, pawn);
      } else if (kind == CompKind::Beanbag) {
        // CombatExtended.HediffComp_Beanbag.CompPostPostAdd: the hit cramps a
        // non-mechanoid's muscles by BaseSeverityPerDamage per point of the
        // wound over the health scale squared.
        if (race(pawn).is_mechanoid()) continue;
        const float scale = health_scale(pawn);
        const float severity =
            props_as<HediffCompProperties_Beanbag>(*props).base_severity_per_damage * self.get().severity /
            mathf::pow(scale, 2.0f);
        self.sync();
        adjust_severity(world, pawn, rand, hediff_def(world, "MuscleSpasms"), severity);
      } else if (kind == CompKind::Venom) {
        // CombatExtended.HediffComp_Venom.CompPostPostAdd: the venom per tick
        // from the wound, the body size and the toxic sensitivity, and how long
        // it lasts.
        const auto& venom = props_as<HediffCompProperties_Venom>(*props);
        const float sensitivity = mathf::max(1.0f - pawn_stat(world, pawn, "ToxicResistance"), 0.0f);
        HediffRecord& hediff = self.get();
        hediff.venom_per_tick = venom.venom_per_severity * hediff.severity / body_size(pawn) * sensitivity;
        hediff.venom_lifetime = rand.range(venom.min_ticks, venom.max_ticks);
      } else if (kind == CompKind::FleshOnly) {
        // CombatExtended.HediffComp_FleshOnly.CompPostPostAdd.
        if (!race(pawn).is_flesh()) self.set_severity(world, rand, 0.0f);
      } else if (kind == CompKind::SeverityFromGasDensityDirect) {
        const auto& gas_props = props_as<HediffCompProperties_SeverityFromGasDensityDirect>(*props);
        if (pawn.spawned && pawn.map != nullptr) {
          const float density = pawn.map->gas_grid().density_percent_at(pawn.position, gas_props.gas_type);
          for (std::size_t i = 0; i < gas_props.density_stages.size(); ++i) {
            if (density <= gas_props.density_stages[i]) {
              self.set_severity(world, rand, static_cast<float>(i + 1));
              break;
            }
          }
        }
      }
    }
  }

  // Verse.Hediff_PorcupineQuill.PostAdd: removes itself on non-flesh pawns.
  if (def.hediff_class == "Hediff_PorcupineQuill" && !race(pawn).is_flesh()) {
    self.sync();
    remove_hediff(world, pawn, rand, load_id);
    return;
  }

  switch (self.get().hediff_class) {
    case HediffClass::MissingPart: {
      // Hediff_MissingPart.PostAdd. PawnGenerator.IsBeingGenerated is the
      // generating flag; the game is always Playing.
      if (pawn.health.generating) self.get().is_fresh = false;
      self.sync();
      const BodyPartRecord& part = *part_of(pawn, self.get());
      restore_part(world, pawn, rand, part, load_id, false);
      for (const BodyPartRecord& child : part.parts) {
        HediffRecord missing = make_hediff(pawn, rand, def, nullptr);
        missing.is_fresh = false;
        missing.last_injury = self.get().last_injury;
        missing.part_index = child.index;
        add_direct(world, pawn, rand, std::move(missing), nullptr, nullptr);
      }
      break;
    }
    case HediffClass::Psylink: {
      // Hediff_Psylink.PostAdd after Hediff_Level's (which only logs a
      // missing part): TryGiveAbilityOfLevel, then
      // Pawn_PsychicEntropyTracker.Notify_GainedPsylink. The letter is
      // presentation.
      const int level = self.get().level;
      self.sync();
      try_give_ability_of_level(world, pawn, rand, level);
      if (has_psychic_entropy_tracker(pawn)) notify_gained_psylink(pawn);
      break;
    }
    case HediffClass::DisruptorFlash: {
      // Hediff_DisruptorFlash.PostAdd after its base: SetupStage, a stage of
      // its own whose capacity factors read the pawn's PsychicSensitivity now:
      // Consciousness times 1 - 0.1 s, Moving times 1 - 0.2 s.
      const float sensitivity = pawn_stat(world, pawn, "PsychicSensitivity");
      auto stage = std::make_shared<HediffStage>();
      PawnCapacityModifier consciousness;
      consciousness.capacity = &world.pack().get<PawnCapacityDef>("Consciousness");
      consciousness.post_factor = 1.0f - sensitivity * 0.1f;
      PawnCapacityModifier moving;
      moving.capacity = &world.pack().get<PawnCapacityDef>("Moving");
      moving.post_factor = 1.0f - sensitivity * 0.2f;
      stage->cap_mods = {consciousness, moving};
      self.get().computed_stage = std::move(stage);
      break;
    }
    case HediffClass::AddedPart: {
      // Hediff_AddedPart.PostAdd.
      self.sync();
      const BodyPartRecord& part = *part_of(pawn, self.get());
      restore_part(world, pawn, rand, part, load_id, false);
      for (const BodyPartRecord& child : part.parts) {
        HediffRecord missing = make_hediff(pawn, rand, hediff_def(world, "MissingBodyPart"), nullptr);
        missing.is_fresh = true;
        missing.last_injury = &hediff_def(world, "SurgicalCut");
        missing.part_index = child.index;
        add_direct(world, pawn, rand, std::move(missing), nullptr, nullptr);
      }
      break;
    }
    default:
      break;
  }
}

void post_removed(World& world, Pawn& pawn, const HediffRecord& removed) {
  // HediffWithComps.PostRemoved: CompPostPostRemoved in comp order:
  // HediffComp_Disappears' and HediffComp_Invisibility's (UpdateTarget).
  if (!has_comps(removed)) return;
  for (const Poly<HediffCompProperties>& props : removed.def->comps) {
    const CompKind kind = comp_kind(*props);
    if (kind == CompKind::Invisibility) {
      listener(world).invisibility_changed(world, pawn);
      continue;
    }
    if (!is_disappears_kind(kind)) continue;
    // HediffComp_DisappearsAndKills_Shambler also kills on early removal.
    if (props->as<HediffCompProperties_DisappearsAndKills>() != nullptr && !removed.disappears_disabled &&
        !pawn.dead() &&
        (removed.ticks_to_disappear <= 0 || props->comp_class == "HediffComp_DisappearsAndKills_Shambler")) {
      health::kill(world, pawn, nullptr);
    }
    if (props_as<HediffCompProperties_Disappears>(*props).leave_fresh_wounds) continue;
    if (const BodyPartRecord* part = part_of(pawn, removed)) mark_missing_parts_not_fresh(pawn, *part);
  }
}

void post_tick(World& world, Pawn& pawn, Rand& rand, int load_id, std::size_t index) {
  // HediffWithComps.PostTick: CompPostTick in comp order, then the severity
  // adjustment the comps gathered. A plain Hediff's PostTick does nothing.
  if (!has_comps(pawn.health.hediffs.at(index))) return;
  Self self(pawn, load_id, index);
  float adjustment = 0.0f;
  for (const Poly<HediffCompProperties>& props : self.get().def->comps) {
    HediffRecord& hediff = self.get();
    switch (comp_kind(*props)) {
      case CompKind::TendDuration:
        if (hediff.tend_ticks_left > 0 && !props_as<HediffCompProperties_TendDuration>(*props).tend_is_permanent()) {
          --hediff.tend_ticks_left;
        }
        break;
      case CompKind::SeverityPerSecond: {
        const HediffStage* stage = hediff_stage(hediff);
        adjustment += hediff.severity_per_second / 60.0f * (stage == nullptr ? 1.0f : stage->severity_gain_factor);
        break;
      }
      case CompKind::Disappears:
        --hediff.ticks_to_disappear;
        break;
      // HediffComp_DisappearsPausable.CompPostTick, paused while disabled.
      case CompKind::DisappearsDisableable:
        if (!hediff.disappears_disabled) --hediff.ticks_to_disappear;
        break;
      // HediffComp_DisappearsPausable_LethalInjuries.CompPostTick.
      case CompKind::DisappearsPausableLethalInjuries:
        if (gen::is_hash_interval_tick(world.tick(), pawn.id, 120) && !should_be_deathresting_or_in_coma(world, pawn)) {
          hediff.ticks_to_disappear -= 120;
        }
        break;
      // HediffComp_SeverityFromEntropy.CompPostTick: the Severity setter, with
      // its notification, to the neural heat's relative value.
      case CompKind::SeverityFromEntropy:
        self.set_severity(world, rand, severity_from_entropy(world, pawn));
        break;
      case CompKind::Invisibility:
        invisibility_post_tick(world, pawn, hediff, props_as<HediffCompProperties_Invisibility>(*props));
        break;
      // HediffComp_SeverityFromHemogen.CompPostTick: the hourly rate for a
      // pawn with hemogen left, else the empty one, over 2500 ticks.
      case CompKind::SeverityFromHemogen:
        if (const GeneRecord* hemogen = hemogen_gene(pawn)) {
          const auto& from_hemogen = props_as<HediffCompProperties_SeverityFromHemogen>(*props);
          adjustment += (hemogen->resource_cur > 0.0f ? from_hemogen.severity_per_hour_hemogen
                                                      : from_hemogen.severity_per_hour_empty) /
                        2500.0f;
        }
        break;
      case CompKind::SeverityFromGasDensityDirect: {
        const auto& gas_props = props_as<HediffCompProperties_SeverityFromGasDensityDirect>(*props);
        if (pawn.spawned && pawn.map != nullptr &&
            gen::is_hash_interval_tick(world.tick(), pawn.id, gas_props.interval_ticks)) {
          const float density = pawn.map->gas_grid().density_percent_at(pawn.position, gas_props.gas_type);
          for (std::size_t i = 0; i < gas_props.density_stages.size(); ++i) {
            if (density <= gas_props.density_stages[i]) {
              self.set_severity(world, rand, static_cast<float>(i + 1));
              break;
            }
          }
        }
        break;
      }
      default:
        break;
    }
  }
  if (adjustment != 0.0f) self.set_severity(world, rand, self.get().severity + adjustment);
}

void tick_interval(World& world, Pawn& pawn, Rand& rand, int load_id, std::size_t index, int delta) {
  Self self(pawn, load_id, index);
  const HediffClass hediff_class = self.get().hediff_class;
  // Hediff_Injury and Hediff_MissingPart notify when bleeding or freshness
  // ends with age during the base TickInterval.
  const bool bleeding_stopped = bleeding_stopped_due_to_age(self.get());
  const bool fresh = missing_part_is_fresh(self.get());
  hediff_tick_interval(world, pawn, rand, self, delta);
  switch (hediff_class) {
    case HediffClass::Injury:
      if (bleeding_stopped_due_to_age(self.get()) != bleeding_stopped) {
        self.sync();
        notify_hediff_changed(world, pawn, rand, self.get().def);
      }
      break;
    case HediffClass::MissingPart:
      if (missing_part_is_fresh(self.get()) != fresh) {
        self.sync();
        notify_hediff_changed(world, pawn, rand, self.get().def);
      }
      break;
    case HediffClass::Alcohol:
      alcohol_tick_interval(world, pawn, rand, self, delta);
      break;
    case HediffClass::Psylink:
      // Hediff_Level.TickInterval after the base: Severity = level.
      self.set_severity(world, rand, static_cast<float>(self.get().level));
      break;
    default:
      break;
  }
  comps_post_tick_interval(world, pawn, rand, self, delta);
}

bool should_remove(const World& world, const Pawn& pawn, const HediffRecord& hediff) {
  // Hediff_MissingPart.ShouldRemove is false and skips the comps;
  // Hediff_Level.ShouldRemove is level == 0 alone.
  if (is_missing_part(hediff) || hediff.def->hediff_class == "Hediff_LightExposure") return false;
  if (hediff.def->hediff_class == "Hediff_RapidRegeneration") return hediff.regeneration_hp <= 0.0f;
  if (hediff.hediff_class == HediffClass::Psylink) return hediff.level == 0;
  // HediffWithComps.ShouldRemove: any CompShouldRemove, then the base.
  if (has_comps(hediff)) {
    for (const Poly<HediffCompProperties>& props : hediff.def->comps) {
      const CompKind kind = comp_kind(*props);
      if (kind == CompKind::TendDuration) {
        const int at_quality = props_as<HediffCompProperties_TendDuration>(*props).disappears_at_total_tend_quality;
        if (at_quality >= 0 && hediff.total_tend_quality >= static_cast<float>(at_quality)) return true;
      } else if (is_disappears_kind(kind)) {
        const MentalStateDef* required = props_as<HediffCompProperties_Disappears>(*props).required_mental_state;
        if (hediff.ticks_to_disappear <= 0 || (required != nullptr && pawn.mental_state_def() != required)) return true;
      } else if (kind == CompKind::SeverityFromEntropy) {
        // HediffComp_SeverityFromEntropy.CompShouldRemove.
        if (severity_from_entropy(world, pawn) < std::numeric_limits<float>::denorm_min()) return true;
      } else if (kind == CompKind::SeverityFromHemogen) {
        // HediffComp_SeverityFromHemogen.CompShouldRemove: no hemogen gene.
        if (hemogen_gene(pawn) == nullptr) return true;
      } else if (kind == CompKind::SeverityFromGasDensityDirect) {
        const auto& gas_props = props_as<HediffCompProperties_SeverityFromGasDensityDirect>(*props);
        if (pawn.dead() || (!pawn.spawned && pawn.holder == nullptr) || !world.has_map()) return true;
        const Cell pos = pawn.position_held();
        if (!pos.in_bounds(world.map().size()) || !world.map().gas_grid().any_gas(pos, gas_props.gas_type)) return true;
      }
    }
  }
  return hediff.severity <= 0.0f;
}

bool try_merge_with(World& world, Pawn& pawn, Rand& rand, int load_id, const HediffRecord& other) {
  Self self(pawn, load_id);
  const HediffDef* def = self.get().def;
  const int part = self.get().part_index;
  // Hediff_Injury.TryMergeWith.
  if (is_injury(self.get()) &&
      (!is_injury(other) || other.def != def || other.part_index != part || is_tended(other) || is_permanent(other) ||
       is_tended(self.get()) || is_permanent(self.get()) || !def->injury_props.value().can_merge)) {
    return false;
  }
  // Hediff.TryMergeWith.
  if (other.def != def || other.part_index != part) return false;
  self.set_severity(world, rand, self.get().severity + other.severity);
  self.get().age_ticks = 0;
  // HediffWithComps.TryMergeWith: CompPostMerged in comp order. Only
  // HediffComp_Disappears has one; other has the same def and so the same
  // comps.
  if (has_comps(self.get())) {
    for (const Poly<HediffCompProperties>& props : def->comps) {
      if (!is_disappears_kind(comp_kind(*props))) continue;
      HediffRecord& hediff = self.get();
      if (other.ticks_to_disappear > hediff.ticks_to_disappear) hediff.ticks_to_disappear = other.ticks_to_disappear;
    }
  }
  return true;
}

void notify_pawn_killed(World& world, Pawn& pawn, Rand& rand, int load_id) {
  // HediffWithComps.Notify_PawnKilled: comps in order.
  const HediffRecord& hediff = *find_hediff(pawn, load_id);
  if (!has_comps(hediff)) return;
  for (const Poly<HediffCompProperties>& props : hediff.def->comps) {
    if (comp_kind(*props) != CompKind::DissolveGearOnDeath) continue;
    // HediffComp_DissolveGearOnDeath.Notify_PawnKilled. The motes, the filth
    // and the sound are outside the model; the mote offsets' draws are kept.
    const auto& dissolve = props_as<HediffCompProperties_DissolveGearOnDeath>(*props);
    listener(world).dissolve_gear(world, pawn);
    if (!pawn.spawned) continue;
    if (!dissolve.mote.empty() || !dissolve.fleck.empty()) {
      for (int i = 0; i < dissolve.mote_count; ++i) {
        inside_unit_circle(rand);
        dissolve.mote_offset_range.random_in_range(rand);
        sign(rand);
      }
    }
  }
}

void notify_pawn_died(World& world, Pawn& pawn, Rand& rand, int load_id) {
  // HediffWithComps.Notify_PawnDied: comps from the last to the first.
  const HediffRecord& hediff = *find_hediff(pawn, load_id);
  if (!has_comps(hediff)) return;
  const std::vector<Poly<HediffCompProperties>>& comps = hediff.def->comps;
  for (auto it = comps.rbegin(); it != comps.rend(); ++it) {
    switch (comp_kind(**it)) {
      // HediffComp_DisappearsOnDeath.Notify_PawnDied.
      case CompKind::DisappearsOnDeath:
        remove_hediff(world, pawn, rand, load_id);
        break;
      case CompKind::DissolveGearOnDeath:
        dissolve_gear_on_death_died(world, pawn, rand, props_as<HediffCompProperties_DissolveGearOnDeath>(**it));
        break;
      default:
        break;
    }
  }
}

void notify_pawn_post_apply_damage(World& world, Pawn& pawn, Rand& rand, int load_id, const DamageInfo& dinfo) {
  // HediffWithComps.Notify_PawnPostApplyDamage: comps in order.
  const HediffRecord& hediff = *find_hediff(pawn, load_id);
  if (!has_comps(hediff)) return;
  const HediffDef& def = *hediff.def;
  const int part_index = hediff.part_index;
  for (const Poly<HediffCompProperties>& props : def.comps) {
    if (comp_kind(*props) == CompKind::Invisibility) {
      // HediffComp_Invisibility.Notify_PawnPostApplyDamage:
      // DisruptInvisibility, which forces the pawn visible for
      // recoverFromDisruptedTicks (0 for the psycast's hediff).
      if (HediffRecord* in_set = find_hediff(pawn, load_id)) in_set->invisibility_last_disrupted = world.tick();
      continue;
    }
    if (comp_kind(*props) != CompKind::ReactOnDamage) continue;
    // HediffComp_ReactOnDamage.Notify_PawnPostApplyDamage.
    const auto& react = props_as<HediffCompProperties_ReactOnDamage>(*props);
    if (react.damage_def_incoming != dinfo.def) continue;
    if (react.create_hediff != nullptr) {
      const BodyPartRecord* part = part_index < 0 ? nullptr : &part_at(pawn, part_index);
      if (react.create_hediff_on != nullptr) {
        const std::vector<const BodyPartRecord*>& all_parts = body(pawn).all_parts;
        const auto found = std::ranges::find_if(
            all_parts, [&](const BodyPartRecord* candidate) { return candidate->def == react.create_hediff_on; });
        part = found != all_parts.end() ? *found : nullptr;
      }
      add_hediff(world, pawn, rand, *react.create_hediff, part, nullptr, nullptr);
    }
    if (react.vomit) listener(world).vomit(world, pawn);
  }
}

// ---- Heal, tend, permanence ----------------------------------------------------------

void heal(World& world, Pawn& pawn, Rand& rand, int load_id, float amount) {
  Self self(pawn, load_id);
  if (!is_injury(self.get())) {
    // Hediff.Heal.
    if (amount <= 0.0f) return;
    self.set_severity(world, rand, self.get().severity - amount);
    notify_hediff_changed(world, pawn, rand, self.get().def);
    return;
  }
  // Hediff_Injury.Heal, with HediffComp_GetsPermanent.CompPostInjuryHeal.
  self.set_severity(world, rand, self.get().severity - amount);
  if (has_comp(self.get(), CompKind::GetsPermanent)) {
    const HediffRecord& hediff = self.get();
    const float threshold = hediff.permanent_damage_threshold;
    if (threshold < 9999.0f && !hediff.is_permanent && hediff.severity <= threshold &&
        hediff.severity >= threshold - amount) {
      self.set_severity(world, rand, threshold);
      if (apply_is_permanent(rand, self.get(), true)) {
        self.sync();
        notify_hediff_changed(world, pawn, rand, self.get().def);
      }
      notify_hediff_changed(world, pawn, rand, self.get().def);
    }
  }
  notify_hediff_changed(world, pawn, rand, self.get().def);
}

void tended(World& world, Pawn& pawn, Rand& rand, int load_id, float quality, float max_quality) {
  Self self(pawn, load_id);
  // HediffWithComps.Tended: CompTended in comp order.
  if (has_comps(self.get())) {
    for (const Poly<HediffCompProperties>& props : self.get().def->comps) {
      const CompKind kind = comp_kind(*props);
      if (kind == CompKind::Venom) {
        // CombatExtended.HediffComp_Venom.CompTended.
        self.get().venom_per_tick *= 1.0f - quality;
        continue;
      }
      if (kind != CompKind::TendDuration) continue;
      // HediffComp_TendDuration.CompTended. The tend mote is outside the
      // model. Combat Extended's transpiler narrows the quality's variance
      // from 0.25 to 0.15 (HediffComp_TendDuration_CompTended).
      const float variance = world.ruleset() == Ruleset::CombatExtended ? 0.15f : 0.25f;
      const auto& tend = props_as<HediffCompProperties_TendDuration>(*props);
      HediffRecord& hediff = self.get();
      hediff.tend_quality = mathf::clamp(quality + rand.range(-variance, variance), 0.0f, max_quality);
      hediff.total_tend_quality += hediff.tend_quality;
      hediff.tend_ticks_left =
          tend.tend_is_permanent() ? 1 : std::max(0, hediff.tend_ticks_left) + tend.tend_ticks_full();
      self.sync();
      notify_hediff_changed(world, pawn, rand, self.get().def);
    }
  }
  // Hediff_MissingPart.Tended.
  if (self.get().hediff_class == HediffClass::MissingPart) {
    self.get().is_fresh = false;
    self.sync();
    notify_hediff_changed(world, pawn, rand, self.get().def);
  }
}

void require_hediff(const Pawn& pawn, int load_id) {
  if (find_hediff(pawn, load_id) == nullptr) {
    throw std::invalid_argument("pawn has no hediff with load id " + std::to_string(load_id));
  }
}

}  // namespace detail

// ---- Public entry points -----------------------------------------------------------------

HediffRecord make_hediff(World& world, Pawn& pawn, const HediffDef& def, const BodyPartRecord* part) {
  Rand rand = detail::open_rand(world, pawn, rng::kMakeHediff);
  return detail::make_hediff(pawn, rand, def, part);
}

bool has_disappears_comp(const HediffRecord& hediff) {
  return detail::has_comps(hediff) && std::ranges::any_of(hediff.def->comps, [](const Poly<HediffCompProperties>& props) {
           return detail::is_disappears_kind(detail::comp_kind(*props));
         });
}

void pre_finalize_injury(World& world, Pawn& pawn, HediffRecord& injury) {
  // HediffComp_GetsPermanent.PreFinalizeInjury; the callers skip an injury
  // without the comp.
  Rand rand = detail::open_rand(world, pawn, rng::kMakeHediff);
  if (!detail::has_comp(injury, detail::CompKind::GetsPermanent)) return;
  const BodyPartRecord* part = part_of(pawn, injury);
  if (part == nullptr) throw std::invalid_argument("pre_finalize_injury needs an injury on a part");
  if (part_or_any_ancestor_has_directly_added_parts(pawn, *part)) return;
  if (std::ranges::any_of(pawn.genes, [](const GeneRecord& gene) { return gene.def->prevent_permanent_wounds; })) {
    return;
  }
  const auto& props = *detail::comp_props<HediffCompProperties_GetsPermanent>(injury);
  float chance = 0.02f * part->def->permanent_injury_chance_factor * props.become_permanent_chance_factor;
  if (!part->def->delicate) {
    // HealthTuning.BecomePermanentChanceFactorBySeverityCurve.
    static const SimpleCurve kBySeverity({{4.0f, 0.0f}, {14.0f, 1.0f}});
    chance *= kBySeverity.evaluate(injury.severity);
  }
  if (!rand.chance(chance)) return;
  if (part->def->delicate) {
    detail::set_is_permanent(world, pawn, rand, injury, true);
  } else {
    injury.permanent_damage_threshold = rand.range(1.0f, injury.severity / 2.0f);
  }
}

void set_is_permanent(World& world, Pawn& pawn, HediffRecord& hediff, bool value) {
  Rand rand = detail::open_rand(world, pawn, rng::kMakeHediff);
  detail::set_is_permanent(world, pawn, rand, hediff, value);
}

void set_pain_category(World& world, Pawn& pawn, HediffRecord& hediff, PainCategory category) {
  if (!detail::has_comp(hediff, detail::CompKind::GetsPermanent)) return;
  hediff.pain_category = category;
  Rand rand = detail::open_rand(world, pawn, rng::kMakeHediff);
  detail::notify_hediff_changed(world, pawn, rand, hediff.def);
}

void hediff_severity_set(World& world, Pawn& pawn, HediffRecord& hediff, float value) {
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  detail::severity_set(world, pawn, rand, hediff, value);
}

void heal(World& world, Pawn& pawn, int load_id, float amount) {
  detail::require_hediff(pawn, load_id);
  Rand rand = detail::open_rand(world, pawn, rng::kStateChange);
  detail::heal(world, pawn, rand, load_id, amount);
}

void tended(World& world, Pawn& pawn, int load_id, float quality, float max_quality) {
  detail::require_hediff(pawn, load_id);
  Rand rand = detail::open_rand(world, pawn, rng::kTended);
  detail::tended(world, pawn, rand, load_id, quality, max_quality);
}

}  // namespace rwsim::health
