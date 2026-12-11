// AbilityDef and its comp properties: the C# field initializers, and the
// vanilla psycasts and gene abilities of the combat suite as the Royalty and
// Biotech XML gives them after inheritance (PsycastBase, PsycastBaseSkip).

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include "rwsim/data/ability_defs.hpp"
#include "rwsim/data/bind.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pawn_kind_defs.hpp"
#include "rwsim/data/stat_defs.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;

namespace {

struct Loaded {
  BindReport report;
  std::shared_ptr<const DataPack> pack;
};

const Loaded& vanilla() {
  static const Loaded loaded = [] {
    const std::string path = test::source_path("data/packs/vanilla.json");
    if (!std::filesystem::exists(path)) throw std::runtime_error(path + " is missing: run scripts/check.sh");
    Loaded result;
    result.pack = DataPack::load_file(path, &result.report);
    return result;
  }();
  return loaded;
}

template <class T>
const T& comp_of(const AbilityDef& def, std::size_t index) {
  REQUIRE(index < def.comps.size());
  const T* comp = def.comps[index]->as<T>();
  REQUIRE(comp != nullptr);
  return *comp;
}

}  // namespace

TEST_CASE("AbilityDef and its comp properties default to the C# field initializers") {
  AbilityDef def;
  CHECK_EQ(def.ability_class, "Ability");
  CHECK(def.comps.empty());
  CHECK(def.category == nullptr);
  CHECK(!def.verb_properties.has_value());
  CHECK(def.can_use_aoe_to_get_targets);
  CHECK(def.target_required);
  CHECK(!def.ai_can_use);
  CHECK(def.ai_is_offensive);
  CHECK(def.ai_is_incendiary);
  CHECK_EQ(def.level, 0);
  CHECK((def.cooldown_ticks_range == IntRange{0, 0}));
  CHECK_EQ(def.charges, -1);
  CHECK(def.disable_gizmo_while_undrafted);
  CHECK_EQ(def.detection_chance_override, -1.0f);
  CHECK(def.show_when_drafted);
  CHECK(def.hostile);
  CHECK(def.caster_must_be_capable_of_violence);
  CHECK(!def.is_psycast());
  CHECK(!def.has_area_of_effect());
  CHECK_THROWS_AS(def.verb(), std::logic_error);

  CompProperties_AbilityEffect effect;
  CHECK(effect.comp_class.empty());
  CHECK(effect.applicable_to_mechs);
  CHECK(effect.apply_goodwill_impact_to_lodgers);
  CHECK(effect.can_target_bosses);
  CHECK_EQ(effect.weight, 1.0f);
  CHECK(effect.available_when_target_is_wounded);
  CHECK(effect.can_target_baby);

  CompProperties_AbilityGiveHediff give_hediff;
  CHECK(give_hediff.apply_to_target);
  CHECK_EQ(give_hediff.severity, -1.0f);
  CHECK((give_hediff.duration_seconds_override == FloatRange{0.0f, 0.0f}));

  // The constructors that name their comp class.
  CHECK_EQ(CompProperties_AbilityFireSpew().comp_class, "CompAbilityEffect_FireSpew");
  CHECK_EQ(CompProperties_AbilityFireSpew().dam_amount, -1);
  CHECK_EQ(CompProperties_AbilityFireBurst().radius, 6.0f);
  CHECK_EQ(CompProperties_AbilityTeleport().max_body_size, 3.5f);
  CHECK(CompProperties_AbilitySpawn().allow_on_buildings);
  CHECK(CompProperties_AbilityTeleport().comp_class.empty());
}

TEST_CASE("the Stun psycast binds its stat bases, verb and comps from PsycastBase and Royalty Abilities.xml") {
  const DataPack& pack = *vanilla().pack;
  const AbilityDef& stun = pack.get<AbilityDef>("Stun");
  CHECK(stun.is_psycast());
  CHECK_EQ(stun.level, 1);
  REQUIRE(stun.category != nullptr);
  CHECK_EQ(stun.category->def_name, "Psychic");
  CHECK_EQ(stun.category->display_order, 1);
  CHECK_EQ(stun.entropy_gain(), 12.0f);
  CHECK_EQ(stun.psyfocus_cost(), 0.01f);
  CHECK_EQ(stun.stat_base("Ability_Duration", -1.0f), 3.0f);
  CHECK(!stun.has_area_of_effect());
  CHECK(!stun.caster_must_be_capable_of_violence);
  CHECK(stun.hostile);
  CHECK(!stun.ai_can_use);
  const VerbProperties& verb = stun.verb();
  CHECK_EQ(verb.verb_class, "Verb_CastPsycast");
  CHECK_EQ(verb.range, 24.9f);
  CHECK_EQ(verb.warmup_time, 0.25f);
  CHECK(verb.require_line_of_sight);
  CHECK(!verb.target_params.can_target_buildings);
  CHECK(verb.target_params.can_target_animals);
  CHECK(verb.target_params.thing_category == ThingCategory::Item);
  CHECK(!verb.target_params.map_object_targets_must_be_auto_attackable);
  REQUIRE(stun.comps.size() == 2u);
  const auto& duration = comp_of<CompProperties_AbilityEffectWithDuration>(stun, 0);
  CHECK(duration.comp == AbilityCompClass::Stun);
  REQUIRE(duration.duration_multiplier != nullptr);
  CHECK_EQ(duration.duration_multiplier->def_name, "PsychicSensitivity");
  CHECK(duration.psychic);
  CHECK_EQ(duration.goodwill_impact, -15);
  CHECK(comp_of<CompProperties_AbilityFleckOnTarget>(stun, 1).comp == AbilityCompClass::FleckOnTarget);
}

TEST_CASE("the suite's psycasts bind hediffs, mental states, teleports and spawns") {
  const DataPack& pack = *vanilla().pack;
  const auto& burden = comp_of<CompProperties_AbilityGiveHediff>(pack.get<AbilityDef>("Burden"), 0);
  CHECK(burden.comp == AbilityCompClass::GiveHediff);
  REQUIRE(burden.hediff_def != nullptr);
  CHECK_EQ(burden.hediff_def->def_name, "PsychicBurden");
  CHECK(burden.duration_multiplier == nullptr);
  const AbilityDef& blinding = pack.get<AbilityDef>("BlindingPulse");
  CHECK_EQ(blinding.effect_radius(), 3.9f);
  CHECK(blinding.has_area_of_effect());
  CHECK(comp_of<CompProperties_AbilityGiveHediff>(blinding, 0).only_brain);

  const auto& berserk = comp_of<CompProperties_AbilityGiveMentalState>(pack.get<AbilityDef>("Berserk"), 0);
  CHECK(berserk.comp == AbilityCompClass::GiveMentalState);
  REQUIRE(berserk.state_def != nullptr);
  CHECK_EQ(berserk.state_def->def_name, "Berserk");
  CHECK(!berserk.can_target_bosses);

  const AbilityDef& skip = pack.get<AbilityDef>("Skip");
  REQUIRE(skip.category != nullptr);
  CHECK_EQ(skip.category->def_name, "Skip");
  const auto& teleport = comp_of<CompProperties_AbilityTeleport>(skip, 0);
  CHECK(teleport.comp == AbilityCompClass::Teleport);
  CHECK(teleport.destination == AbilityEffectDestination::Selected);
  CHECK(teleport.requires_line_of_sight);
  CHECK_EQ(teleport.range, 27.9f);

  CHECK(comp_of<CompProperties_AbilityForceJob>(pack.get<AbilityDef>("Beckon"), 0).comp == AbilityCompClass::ForceJob);
  CHECK(comp_of<CompProperties_AbilityWallraise>(pack.get<AbilityDef>("Wallraise"), 0).pattern.size() > 1u);
  CHECK(comp_of<CompProperties_AbilitySmokepop>(pack.get<AbilityDef>("Smokepop"), 0).comp == AbilityCompClass::Smokepop);
  const auto& shield = comp_of<CompProperties_AbilitySpawn>(pack.get<AbilityDef>("BulletShield"), 0);
  REQUIRE(shield.thing_def != nullptr);
  CHECK(comp_of<CompProperties_AbilityFlashstorm>(pack.get<AbilityDef>("Flashstorm"), 0).comp ==
        AbilityCompClass::Flashstorm);
}

TEST_CASE("the suite's gene abilities bind their comps and genes resolve their AbilityDefs") {
  const DataPack& pack = *vanilla().pack;
  const AbilityDef& fire_spew = pack.get<AbilityDef>("FireSpew");
  CHECK(fire_spew.ai_can_use);
  CHECK(!fire_spew.is_psycast());
  CHECK((fire_spew.cooldown_ticks_range == IntRange{300000, 300000}));
  CHECK_EQ(fire_spew.verb().verb_class, "Verb_CastAbility");
  CHECK_EQ(fire_spew.verb().range, 7.9f);
  CHECK(fire_spew.verb().target_params.can_target_locations);
  const auto& spew = comp_of<CompProperties_AbilityFireSpew>(fire_spew, 0);
  CHECK(spew.comp == AbilityCompClass::FireSpew);
  CHECK_EQ(spew.range, 7.9f);
  CHECK_EQ(spew.line_width_end, 3.0f);
  CHECK(spew.can_hit_filled_cells);
  REQUIRE(spew.filth_def != nullptr);
  CHECK_EQ(spew.filth_def->def_name, "Filth_FlammableBile");

  const AbilityDef& spine = pack.get<AbilityDef>("PiercingSpine");
  CHECK(comp_of<CompProperties_AbilityHemogenCost>(spine, 0).comp == AbilityCompClass::HemogenCost);
  CHECK(comp_of<CompProperties_AbilityLaunchProjectile>(spine, 1).projectile_def != nullptr);
  CHECK(comp_of<CompProperties_AbilitySprayLiquid>(pack.get<AbilityDef>("AcidSpray"), 0).num_cells_to_hit > 0);
  CHECK(comp_of<CompProperties_AbilitySprayLiquid>(pack.get<AbilityDef>("FoamSpray"), 0).comp ==
        AbilityCompClass::SprayLiquid);
  CHECK(comp_of<CompProperties_AbilityFireBurst>(pack.get<AbilityDef>("FireBurst"), 0).comp ==
        AbilityCompClass::FireBurst);
  CHECK_EQ(pack.get<AbilityDef>("Longjump").verb().verb_class, "Verb_CastAbilityJump");

  const GeneDef& gene = pack.get<GeneDef>("FireSpew");
  REQUIRE(gene.abilities.size() == 1u);
  CHECK(gene.abilities[0] == &fire_spew);
  CHECK(pack.get<GeneDef>("LongjumpLegs").abilities.at(0) == &pack.get<AbilityDef>("Longjump"));
  CHECK(pack.get<PawnKindDef>("Mech_Diabolus").abilities.at(0) == &pack.get<AbilityDef>("FireBurst"));
  CHECK(pack.get<HediffDef>("CorrosiveHeart").abilities.at(0) == &pack.get<AbilityDef>("CorrosiveSpray"));

  // Every comp class of the suite binds as itself, not as the base.
  for (const char* known : {"CompProperties_AbilityEffectWithDuration", "CompProperties_AbilityGiveHediff",
                            "CompProperties_AbilityGiveMentalState", "CompProperties_AbilityTeleport",
                            "CompProperties_AbilityForceJob", "CompProperties_AbilityWallraise",
                            "CompProperties_AbilitySmokepop", "CompProperties_AbilitySpawn",
                            "CompProperties_AbilityFlashstorm", "CompProperties_AbilityFleckOnTarget",
                            "CompProperties_AbilityEffecterOnTarget", "CompProperties_AbilityLaunchProjectile",
                            "CompProperties_AbilitySprayLiquid", "CompProperties_AbilityFireSpew",
                            "CompProperties_AbilityFireBurst", "CompProperties_AbilityHemogenCost"}) {
    CHECK(!vanilla().report.unknown_classes.contains("AbilityDef.comps[](" + std::string(known) + ")"));
  }
}

TEST_CASE("Coagulate binds its touch verb, its melee cast job and its hemogen, tend and capacity comps") {
  const DataPack& pack = *vanilla().pack;
  // Biotech Abilities.xml, Coagulate under AbilityTouchBase (Core
  // AbilityDefs.xml: stunTargetWhileCasting, the gizmo shown undrafted, the
  // CastAbilityOnThingMelee job).
  const AbilityDef& coagulate = pack.get<AbilityDef>("Coagulate");
  CHECK(!coagulate.is_psycast());
  CHECK(!coagulate.hostile);
  CHECK(!coagulate.caster_must_be_capable_of_violence);
  CHECK(!coagulate.ai_can_use);
  CHECK(coagulate.stun_target_while_casting);
  CHECK(coagulate.display_gizmo_while_undrafted);
  CHECK(!coagulate.disable_gizmo_while_undrafted);
  CHECK((coagulate.cooldown_ticks_range == IntRange{0, 0}));
  REQUIRE(coagulate.job_def != nullptr);
  CHECK_EQ(coagulate.job_def->def_name, "CastAbilityOnThingMelee");
  CHECK_EQ(coagulate.job_def->driver_class, "JobDriver_CastAbilityMelee");
  const VerbProperties& verb = coagulate.verb();
  CHECK_EQ(verb.verb_class, "Verb_CastAbilityTouch");
  CHECK_EQ(verb.range, -1.0f);
  CHECK_EQ(verb.warmup_time, 1.0f);
  CHECK(!verb.target_params.can_target_self);
  CHECK(verb.target_params.can_target_animals);
  CHECK(!verb.target_params.can_target_buildings);
  CHECK(!verb.target_params.can_target_mechs);
  CHECK(verb.target_params.can_target_bloodfeeders);
  REQUIRE(coagulate.comps.size() == 3u);
  const auto& cost = comp_of<CompProperties_AbilityHemogenCost>(coagulate, 0);
  CHECK(cost.comp == AbilityCompClass::HemogenCost);
  CHECK_EQ(cost.hemogen_cost, 0.2f);
  const auto& tend = comp_of<CompProperties_AbilityCoagulate>(coagulate, 1);
  CHECK(tend.comp == AbilityCompClass::Coagulate);
  CHECK((tend.tend_quality_range == FloatRange{0.4f, 0.8f}));
  // CompAbility_RequiresCapacity is an AbilityComp, no CompAbilityEffect.
  const auto& capacity = comp_of<CompProperties_AbilityRequiresCapacity>(coagulate, 2);
  CHECK(capacity.comp == AbilityCompClass::RequiresCapacity);
  CHECK(capacity.as<CompProperties_AbilityEffect>() == nullptr);
  REQUIRE(capacity.capacity != nullptr);
  CHECK_EQ(capacity.capacity->def_name, "Manipulation");
  // The Coagulate gene gives it.
  const GeneDef& gene = pack.get<GeneDef>("Coagulate");
  REQUIRE(gene.abilities.size() == 1u);
  CHECK(gene.abilities[0] == &coagulate);
  for (const char* known : {"CompProperties_AbilityCoagulate", "CompProperties_AbilityRequiresCapacity"}) {
    CHECK(!vanilla().report.unknown_classes.contains("AbilityDef.comps[](" + std::string(known) + ")"));
  }
  CHECK_EQ(CompProperties_AbilityCoagulate().comp_class, "CompAbilityEffect_Coagulate");
  CHECK((CompProperties_AbilityCoagulate().tend_quality_range == FloatRange{0.0f, 0.0f}));
  CHECK_EQ(CompProperties_AbilityRequiresCapacity().comp_class, "CompAbility_RequiresCapacity");
  CHECK(CompProperties_AbilityRequiresCapacity().capacity == nullptr);
}
