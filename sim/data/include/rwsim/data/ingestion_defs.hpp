#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "rwsim/data/common_enums.hpp"
#include "rwsim/data/def.hpp"
#include "rwsim/data/def_fwd.hpp"

namespace rwsim {

// RimWorld.IngestionOutcomeDoer and its combat-relevant outcomes. Other
// subclasses retain their class name in the pack's unsupported-class report.
struct IngestionOutcomeDoer : PolyBase {
  static constexpr std::string_view kClassName = "IngestionOutcomeDoer";
  using PolyRoot = IngestionOutcomeDoer;
  float chance = 1.0f;
  bool do_to_generated_pawn_if_addicted = false;

  template <class B>
  void bind(B& b) {
    b.field("chance", chance);
    b.field("doToGeneratedPawnIfAddicted", do_to_generated_pawn_if_addicted);
  }
};

struct IngestionOutcomeDoer_GiveHediff final : IngestionOutcomeDoer {
  static constexpr std::string_view kClassName = "IngestionOutcomeDoer_GiveHediff";
  const HediffDef* hediff_def = nullptr;
  float severity = -1.0f;
  const ChemicalDef* tolerance_chemical = nullptr;
  bool divide_by_body_size = false;
  bool multiply_by_gene_tolerance_factors = false;

  template <class B>
  void bind(B& b) {
    IngestionOutcomeDoer::bind(b);
    b.field("hediffDef", hediff_def);
    b.field("severity", severity);
    b.field("toleranceChemical", tolerance_chemical);
    b.field("divideByBodySize", divide_by_body_size);
    b.field("multiplyByGeneToleranceFactors", multiply_by_gene_tolerance_factors);
  }
};

struct IngestionOutcomeDoer_OffsetNeed final : IngestionOutcomeDoer {
  static constexpr std::string_view kClassName = "IngestionOutcomeDoer_OffsetNeed";
  std::string need;
  float offset = 0.0f;
  const ChemicalDef* tolerance_chemical = nullptr;
  bool per_ingested = false;

  template <class B>
  void bind(B& b) {
    IngestionOutcomeDoer::bind(b);
    b.field("need", need);
    b.field("offset", offset);
    b.field("toleranceChemical", tolerance_chemical);
    b.field("perIngested", per_ingested);
  }
};

struct IngestionOutcomeDoer_OffsetPsyfocus final : IngestionOutcomeDoer {
  static constexpr std::string_view kClassName = "IngestionOutcomeDoer_OffsetPsyfocus";
  float offset = 0.0f;

  template <class B>
  void bind(B& b) {
    IngestionOutcomeDoer::bind(b);
    b.field("offset", offset);
  }
};

template <>
struct PolyClasses<IngestionOutcomeDoer> {
  using type = TypeList<IngestionOutcomeDoer, IngestionOutcomeDoer_GiveHediff,
                        IngestionOutcomeDoer_OffsetNeed, IngestionOutcomeDoer_OffsetPsyfocus>;
};

// RimWorld.IngestibleProperties. Food, needs, mood and presentation are
// outside combat; ingestion timing and drug effects are retained.
struct IngestibleProperties {
  int max_num_to_ingest_at_once = 0;
  int default_num_to_ingest_at_once = 20;
  std::vector<Poly<IngestionOutcomeDoer>> outcome_doers;
  int base_ingest_ticks = 500;
  float chair_search_radius = 32.0f;
  bool use_eating_speed_stat = true;
  bool babies_can_ingest = false;
  bool humanlike_only = false;
  DrugCategory drug_category = DrugCategory::None;

  template <class B>
  void bind(B& b) {
    b.field("maxNumToIngestAtOnce", max_num_to_ingest_at_once);
    b.field("defaultNumToIngestAtOnce", default_num_to_ingest_at_once);
    b.field("outcomeDoers", outcome_doers);
    b.field("baseIngestTicks", base_ingest_ticks);
    b.field("chairSearchRadius", chair_search_radius);
    b.field("useEatingSpeedStat", use_eating_speed_stat);
    b.field("babiesCanIngest", babies_can_ingest);
    b.field("humanlikeOnly", humanlike_only);
    b.field("drugCategory", drug_category);
    b.ignore({"nonDrugIngestibleWithoutFoodNeed", "tasteThought", "specialThoughtDirect",
              "specialThoughtAsIngredient", "ateEvent", "ingestEffect", "ingestEffectEat", "ingestSound",
              "ingestCommandString", "ingestReportString", "ingestReportStringEat", "ingestHoldOffsetStanding",
              "ingestHoldUsesTable", "tableDesired", "showIngestFloatOption", "foodType", "joy", "joyKind",
              "sourceDef", "preferability", "nurseable", "optimalityOffsetHumanlikes", "optimalityOffsetFeedingAnimals",
              "canAutoSelectAsFoodForCaravan", "lowPriorityCaravanFood"});
  }
};

}  // namespace rwsim
