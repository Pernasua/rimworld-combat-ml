#pragma once

// The observation (DESIGN.md "Inputs"; SIM-BUILD-PLAYBOOK Overrides 1 and 3;
// ML-ALGORITHM-SPEC section 2; SIM-FULL-SUITE-PLAYBOOK Milestone D):
// fixed-width float rows per token family, each family with a hard row cap,
// written into caller-provided flat buffers. The schema names every column so
// the trainer builds its encoder from it (schema_json). Absent rows are zero
// and masked out by the token mask; a family with no rows is masked whole,
// never fed as zeros.
//
// Encodings, each a field's transform of its raw value v:
//   linear   v * scale
//   log1p    log1p(max(v, 0) * scale)
//   flag     1 or 0
//   one_hot  1 in the column of the index (labels name the columns), all 0
//            for none
//   multi_hot one column per label, 1 where the bit is set
//   ticks    two columns: log1p(max(t, 0) / 60), and 1 when t > 0
//   rel_pos  five columns for an offset (dx, dz) from the deciding pawn:
//            dx / 40, dz / 40, log1p(distance), dx / distance, dz / distance
//            (the last two 0 at distance 0)
//
// One producer writes every schema a world needs: schema v2 on the vanilla
// ruleset, schema v3_ce (rwsim-obs-schema-3) on the Combat Extended ruleset,
// and on request (rwsim-env-config-1's observation_schema) schema v4
// (rwsim-obs-schema-4) and v4_ce (rwsim-obs-schema-5), which add the healing
// fields and usables to v2 and to v3_ce. Later layouts add power, space,
// turret, gear and DLC features in pairs. Each projects to its parent.
// Families (rows, nearest or most relevant first; the trainer shuffles rows):
//   self 1, context 1, verb 2 (kVerbSlotPrimary, kVerbSlotMelee; v3_ce 4,
//   kCeVerbSlotAimedShot to kCeVerbSlotMelee), teammate 15, enemy 16 (with
//   the pawn-pair features), structure 16, hazard 8, cell_target 8,
//   candidate 32, ability 8 (the usable things, usable.hpp), ability_cell 32
//   (ability_cells.hpp).
// Every family of v1 keeps its v1 fields first, in v1 order, and v2 appends
// its fields at the end of the family (FeatureField::since_version), so v1 is
// a projection of v2: ObservationSchema::v1() is v2 without the v2 fields
// and families (the ability family reserved with no rows), and
// project_observation maps a v2 observation onto it for a frozen v1 policy.
// v3_ce appends Combat Extended's fields to v2's families the same way (no
// family of its own), so a v3_ce row holds its v2 row at v2's columns and
// project_observation maps a v3_ce observation onto v2. v4 appends the
// healing fields (since_version 4) to v2's families, v4_ce to v3_ce's, so
// each projects onto the schema it extends.
// The action mask follows the token mask: action kinds (Continue, Idle,
// Move, Attack, Use ability), one Move entry per candidate row, one Attack
// entry per attack option (target slot * verb slots + verb slot), then (v2)
// one entry per ability row, its first targets and its second targets
// (mask.hpp).

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/core/json.hpp"
#include "rwsim/core/rng.hpp"
#include "rwsim/data/ruleset.hpp"
#include "rwsim/env/ability_cells.hpp"
#include "rwsim/env/candidates.hpp"
#include "rwsim/env/context.hpp"
#include "rwsim/env/mask.hpp"
#include "rwsim/env/targets.hpp"
#include "rwsim/env/usable.hpp"

namespace rwsim::env {

enum class FieldTransform : std::uint8_t { Linear, Log1p, Flag, OneHot, MultiHot, Ticks, RelPos };
std::string_view transform_name(FieldTransform transform);

struct FeatureField {
  std::string name;
  // Column offset within the row and number of columns.
  int offset = 0;
  int width = 1;
  FieldTransform transform = FieldTransform::Linear;
  float scale = 1.0f;
  // Column names of a one_hot or multi_hot field.
  std::vector<std::string> labels;
  // The schema version that added the field.
  int since_version = 1;
};

struct TokenFamily {
  std::string name;
  // The schema version that added the family.
  int since_version = 1;
  int max_rows = 0;
  // Floats per row.
  int width = 0;
  // Where the family's rows start in the feature buffer and its row flags in
  // the token mask buffer.
  int feature_offset = 0;
  int mask_offset = 0;
  std::vector<FeatureField> fields;

  // The field of the name; throws std::out_of_range.
  const FeatureField& field(std::string_view name) const;
};

// The caller's buffers, each at least the schema's size.
struct ObservationBuffers {
  std::span<float> features;
  std::span<std::uint8_t> token_mask;
  std::span<std::uint8_t> action_mask;
};

struct ObservationSchema {
  // Schema name as used by the environment configuration.
  std::string name;
  // The schema JSON's version, one per layout.
  int version = 0;
  // The field versions (FeatureField::since_version) the schema holds, a bit
  // each: v1 holds 1, v2 1 and 2, v3_ce 1 to 3, v4 1, 2 and 4, v4_ce 1 to 4.
  std::uint32_t field_versions = 0;
  // The ruleset of the worlds it observes.
  Ruleset ruleset = Ruleset::Vanilla;
  // The schema it extends, whose columns its JSON names for the trainer's
  // weight surgery: v1 for v2, v2 for v3_ce and v4, v3_ce for v4_ce; null for
  // v1.
  const ObservationSchema* base = nullptr;
  std::vector<TokenFamily> families;
  int feature_size = 0;
  int token_mask_size = 0;
  // The Attack's verb slots (limits.hpp): kMaxVerbSlots, kCeVerbSlots in
  // v3_ce; the melee attack is the last.
  int verb_slots = kMaxVerbSlots;
  // Offsets of the action mask's parts; the ability parts are -1 in v1.
  int kind_mask_offset = 0;
  int move_mask_offset = 0;
  int attack_mask_offset = 0;
  int ability_mask_offset = -1;
  int ability_target1_mask_offset = -1;
  int ability_target2_mask_offset = -1;
  int action_mask_size = 0;

  // The family of the name; throws std::out_of_range. find_family gives
  // null instead.
  const TokenFamily& family(std::string_view name) const;
  const TokenFamily* find_family(std::string_view name) const;
  bool has_abilities() const { return ability_mask_offset >= 0; }
  bool holds(int since_version) const { return ((field_versions >> since_version) & 1u) != 0; }
  // The usables its ability rows show (usable.hpp): V4 in v4 and v4_ce.
  UsableSet usables() const { return holds(4) ? UsableSet::V4 : UsableSet::Base; }
  // The attack options: kAttackTargetSlots times the verb slots.
  int attack_options() const { return kAttackTargetSlots * verb_slots; }
  // The schema of a world of the vanilla ruleset.
  static const ObservationSchema& v2();
  // v2 without the fields and families v2 added: the layout v1 policies and
  // rwsim-obs-1 logs were made with.
  static const ObservationSchema& v1();
  // The schema of a world of the Combat Extended ruleset: v2 with Combat
  // Extended's fields appended to its families, four verb rows and four
  // verb slots.
  static const ObservationSchema& v3_ce();
  // v2 with the healing fields appended to its families (since_version 4):
  // the opt-in schema of a world of the vanilla ruleset.
  static const ObservationSchema& v4();
  // v3_ce with the same healing fields appended after Combat Extended's: the
  // opt-in schema of a world of the Combat Extended ruleset.
  static const ObservationSchema& v4_ce();
  // v4 and v4_ce with the power sabotage fields appended to structures.
  static const ObservationSchema& v4_power();
  static const ObservationSchema& v4_ce_power();
  // Power schemas with room vacuum, protection, and life support fields.
  static const ObservationSchema& v4_space();
  static const ObservationSchema& v4_ce_space();
  static const ObservationSchema& v4_mount();
  static const ObservationSchema& v4_ce_mount();
  // Mount schemas with the gear orders: wearing apparel lying on the map and
  // swapping outfits at outfit stands.
  static const ObservationSchema& v4_gear();
  static const ObservationSchema& v4_ce_gear();
  // Native enemy attacks and mutant state, appended to the gear layouts.
  static const ObservationSchema& v4_dlc();
  static const ObservationSchema& v4_ce_dlc();
  // The schema a world of the ruleset observes unless its env asks for
  // another: v3_ce under Combat Extended, else v2.
  static const ObservationSchema& of(Ruleset ruleset);
  // The schema of the name an env may observe in, or null for an unknown name.
  static const ObservationSchema* named(std::string_view name);
};

// The schema JSON's format name, by schema version.
inline constexpr std::string_view kSchemaFormatV1 = "rwsim-obs-schema-1";
inline constexpr std::string_view kSchemaFormat = "rwsim-obs-schema-2";
inline constexpr std::string_view kSchemaFormatV3 = "rwsim-obs-schema-3";
inline constexpr std::string_view kSchemaFormatV4 = "rwsim-obs-schema-4";
inline constexpr std::string_view kSchemaFormatV4Ce = "rwsim-obs-schema-5";
inline constexpr std::string_view kSchemaFormatV4Power = "rwsim-obs-schema-6";
inline constexpr std::string_view kSchemaFormatV4CePower = "rwsim-obs-schema-7";
std::string_view schema_format(int version);
// The name of an Attack verb slot of the schema as its JSON's verb_slots list
// it ("primary" and "melee"; "aimed_shot", "snapshot", "suppress_fire" and
// "melee" with Combat Extended's four). Throws std::out_of_range for a slot
// the schema lacks.
std::string_view verb_slot_name(const ObservationSchema& schema, int verb_slot);

// The schema as JSON: format, version, sizes, every family (name,
// since_version, max_rows, width, offsets, fields with name, offset, width,
// transform, scale and labels), the action layout (kinds, the attack target
// slots and verb slots, from v2 the ability parts and their target slots) and
// the candidate generator names; from v2 also, per field, its since_version
// and its column in the schema it extends, the base (v2: v1_offset, v3_ce and
// v4: v2_offset, v4_ce: v3_ce_offset; -1 for a field the base lacks), per
// family the base's layout (null for a family it lacks), its sizes, and the
// ability cell generator, target mode and effect family names. The C API and
// the Python package hand it to the trainer, whose weight surgery reads the
// base's columns.
Json schema_json(const ObservationSchema& schema);

// Maps an observation of one schema onto another by family and field name:
// every field the target holds is copied from the source's field of the same
// name and width (zeros where the source lacks it), in each row the source's
// token mask marks up to the target's cap (at its index, as a verb row sits
// at its slot), the token mask with it, and the action mask's parts by name
// (the kinds, Move, Attack and the ability parts the target has; Use ability
// stays masked for a target without ability parts). Between verb slot layouts
// (v3_ce onto v2) a verb row and an Attack option go by the verb they use:
// the target's primary verb row is the first present ranged row of the
// source (v3_ce's three hold the same v2 columns) and its melee row the
// source's melee row, and an Attack option of the primary verb is legal when
// one of the source's ranged options at that target is. For fights without a
// v2 mechanic, the v2 observation projected onto v1 is the v1 observation
// byte for byte; a v3_ce observation projected onto v2 holds each field of
// v2 as v3_ce wrote it. Throws std::invalid_argument for buffers smaller than
// the schemas' sizes or a field of another width.
void project_observation(const ObservationSchema& from, const ObservationSchema& to, const ObservationBuffers& in,
                         const ObservationBuffers& out);

// A seeded random legal action from one decision's flat action mask of the
// schema: a legal kind uniformly, then a legal argument of it uniformly (for
// Use ability a legal row, then a legal first target, then a legal
// destination for a row that takes one), the draws python/rwsim's
// sample_legal_action makes with NumPy. The bench's policy side and the
// tests' random policies play with it.
Action sample_legal_action(SeededRand& rand, std::span<const std::uint8_t> mask, const ObservationSchema& schema);

// Builds observations for deciding pawns. Holds the scratch it reuses between
// calls and, after build, what each row stands for (the context's teammates
// and enemies, the targets, the candidates and the mask) until the next call:
// resolve_action turns the policy's answer into a destination or a target.
class ObservationBuilder {
 public:
  ObservationBuilder() = default;

  // The pawn's observation at the world's tick, in the schema (the world's
  // ruleset's, ObservationSchema::of, when null): the context, targets,
  // candidates, ability rows and cells and the mask, then every row, the
  // token mask and the action mask.
  // A cache shares work with the other builds of the same world state and
  // gives the same bytes (observation_cache.hpp). Throws
  // std::invalid_argument for buffers smaller than the schema's sizes or a
  // schema of another ruleset than the world's, and std::logic_error for a
  // feature that is not finite.
  void build(World& world, const EpisodeView& episode, Pawn& pawn, const ObservationBuffers& out,
             ObservationCache* cache = nullptr, const ObservationSchema* schema = nullptr,
             std::optional<std::span<const Cell>> override_random_candidates = std::nullopt);

  const DecisionContext& context() const { return ctx_; }
  const Targets& targets() const { return targets_; }
  const std::vector<Candidate>& candidates() const { return candidates_; }
  const AbilityRows& abilities() const { return abilities_; }
  const std::vector<AbilityCell>& ability_cells() const { return ability_cells_; }
  const ActionMask& mask() const { return mask_; }
  ResolvedAction resolve(Action action) const {
    return resolve_action(ctx_, candidates_, targets_, abilities_, ability_cells_, mask_, action);
  }

 private:
  DecisionContext ctx_;
  Targets targets_;
  CandidateScratch scratch_;
  std::vector<Candidate> candidates_;
  AbilityRows abilities_;
  std::vector<AbilityCell> ability_cells_;
  ActionMask mask_;
};

}  // namespace rwsim::env
