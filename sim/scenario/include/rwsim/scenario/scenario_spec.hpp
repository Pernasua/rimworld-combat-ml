#pragma once

// ScenarioSpec: a fight described as data, the rwsim-scenario-1 format
// (docs/scenario.md). It names the map (a procedural arena or an rwsim-map-1
// file), the teams with their factions, sides and squads, an optional raid
// arrival, and the run options. from_json validates the document strictly
// against the pack (unknown keys, unknown def names and inconsistent fields
// throw std::invalid_argument naming the value); to_json writes the canonical
// form, which omits every field equal to its default, so to_json(from_json(x))
// reproduces a canonical document member for member.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rwsim/ai/ai_state.hpp"
#include "rwsim/core/json.hpp"
#include "rwsim/core/types.hpp"
#include "rwsim/data/pack_set.hpp"

namespace rwsim {

class DataPack;
struct BodyDef;
struct BodyPartRecord;
struct FactionDef;

namespace scenario {

inline constexpr std::string_view kScenarioFormat = "rwsim-scenario-1";

// The procedural map generators (arena.hpp).
enum class ArenaGenerator : std::uint8_t {
  Open,
  ScatteredCover,
  WallsAndDoors,
  Rooms,
  Chokepoint,
  Trees,
  Killbox,
  BunkerBreach,
  CenterDrop,
};
std::string_view generator_name(ArenaGenerator generator);
// The six skirmish generators lay out the west half and mirror or repeat it;
// killbox and bunker_breach build a defended base and never mirror.
bool is_raid_generator(ArenaGenerator generator);

// Map side sizes a procedural arena accepts.
inline constexpr int kMinArenaSize = 40;
inline constexpr int kMaxArenaSize = 100;

struct TerrainPatch {
  std::string def;
  // The share of the map's cells the patches cover, in (0, 1].
  float share = 0.0f;
  friend bool operator==(const TerrainPatch&, const TerrainPatch&) = default;
};

// The ground of a procedural arena: the base terrain with patches laid over it
// in order. The default is Soil with a gravel and a sand share.
struct TerrainSpec {
  std::string base = "Soil";
  std::vector<TerrainPatch> patches = {{"Gravel", 0.08f}, {"Sand", 0.04f}};
  friend bool operator==(const TerrainSpec&, const TerrainSpec&) = default;
};

// The map: either a generator with its parameters, or a map file with a
// dihedral transform. Parameters a generator does not read stay 0 and are
// rejected in the document.
struct MapSpec {
  std::optional<ArenaGenerator> generator;
  // The square side, 40 to 100 (generators only).
  int size = 0;
  // scattered_cover, walls_and_doors, chokepoint: the share of field cells covered.
  float cover_density = 0.0f;
  // rooms: rooms in each half.
  int room_count = 0;
  // walls_and_doors: doors in each wall line; rooms: doors in each room.
  int door_count = 0;
  // trees: the share of field cells with a tree.
  float tree_density = 0.0f;
  // walls_and_doors: the east wall line is the colony's defended line, with
  // sandbagged firing slits beside its doors and the defender zone behind
  // them (arena.hpp).
  bool defended = false;
  // killbox, bunker_breach: the ThingDef of the base's embrasures, an
  // impassable building with partial cover (a wall shots pass over, such as
  // Combat Extended's CE_Embrasure), built of granite blocks when made from
  // stuff; empty for none, the default (arena.hpp).
  std::string embrasure;
  // killbox, bunker_breach: the number of turrets, 0 to the generator's most
  // (arena.hpp max_turret_count); absent for the generator's own count
  // (default_turret_count).
  std::optional<int> turrets;
  // The east half reflects the west half (the six skirmish generators; true by default).
  bool mirror = false;
  TerrainSpec terrain;
  // A rwsim-map-1 file, relative to the repository's data directory or absolute.
  std::string map_file;
  // 0 to 7 (map_file.hpp).
  int dihedral_transform = 0;

  friend bool operator==(const MapSpec&, const MapSpec&) = default;
};

// Whether the map gives a team on the defender side its zone: a raid base, a
// defended walls_and_doors arena, or a map file.
bool has_defender_zone(const MapSpec& map);

// Where a team starts.
enum class TeamSide : std::uint8_t {
  // A zone six cells deep along the west or east edge (placement.hpp).
  West,
  East,
  // The map's defender zone: a killbox or bunker_breach base, or a map file's
  // defender cells.
  Defender,
  // The raid: the team walks in from the map edge (RaidSpec).
  Edge,
};
std::string_view side_name(TeamSide side);

// The Lord a squad gets (lords.hpp): none for drafted colonists.
enum class SquadLord : std::uint8_t { None, AssaultColony, StageThenAttack, DefendPoint, ExitMapBest, ManTurrets };
std::string_view lord_name(SquadLord lord);

// A worn apparel override: an apparel ThingDef and its stuff when it is made
// from one.
struct ApparelSpec {
  std::string def;
  std::string stuff;
  friend bool operator==(const ApparelSpec&, const ApparelSpec&) = default;
};

// A carried weapon (a sidearm): a weapon ThingDef and its stuff when it is
// made from one.
struct SidearmSpec {
  std::string def;
  std::string stuff;
  friend bool operator==(const SidearmSpec&, const SidearmSpec&) = default;
};

// A psylink override: the level (Hediff_Psylink, 1 to PsychicAmplifier's
// maxSeverity), the psyfocus the fight starts with, and the psycasts. Without
// a list the pawn keeps the random psycast the psylink gives for each level
// it gains (Hediff_Psylink.TryGiveAbilityOfLevel); a list, even an empty
// one, replaces every psycast the pawn holds.
struct PsycastsSpec {
  int psylink_level = 0;
  std::optional<float> psyfocus;
  std::optional<std::vector<std::string>> abilities;
  friend bool operator==(const PsycastsSpec&, const PsycastsSpec&) = default;
};

// A carried drug override: a drug ThingDef and its count, carried as
// stacks of at most its stack limit.
struct DrugSpec {
  std::string def;
  int count = 0;
  friend bool operator==(const DrugSpec&, const DrugSpec&) = default;
};

// Carried medicine: a medicine ThingDef (MedicineHerbal, MedicineIndustrial
// or MedicineUltratech) and its count, carried as stacks of at most its
// stack limit.
struct MedicineSpec {
  std::string def;
  int count = 0;
  friend bool operator==(const MedicineSpec&, const MedicineSpec&) = default;
};

// A round a pawn carries under the Combat Extended ruleset: an AmmoDef and
// its count, carried as stacks of at most its stack limit.
struct AmmoSpec {
  std::string def;
  int count = 0;
  friend bool operator==(const AmmoSpec&, const AmmoSpec&) = default;
};

// An implant or bionic/archotech body part installed on a pawn (Hediff_Implant
// or Hediff_AddedPart). part may be empty to pick the first matching
// defaultInstallPart (or recipe fixed body part) on the pawn's body.
struct ImplantSpec {
  std::string def;
  std::string part;
  friend bool operator==(const ImplantSpec&, const ImplantSpec&) = default;
};

// An injury a pawn starts the fight with: an injury HediffDef
// (Hediff_Injury), the body part it is on (a record's custom label, else its
// BodyPartDef's name: the first such record of the race's body) and its
// severity, above 0 and below the part's health.
struct InjurySpec {
  std::string def;
  std::string part;
  float severity = 0.0f;
  friend bool operator==(const InjurySpec&, const InjurySpec&) = default;
};

struct PawnSpec {
  // A PawnKindDef.
  std::string kind;
  // A weapon ThingDef that replaces the generated primary, and its stuff when
  // the weapon is made from one.
  std::string weapon;
  std::string weapon_stuff;
  // The pawn's VIP value for the env, at least 0.
  float vip_value = 0.0f;
  // The loadout overrides (loadout.hpp), each left out when empty: a
  // XenotypeDef and GeneDefs the generation request forces
  // (PawnGenerationRequest.ForcedXenotype and ForcedXenogenes), then after
  // generation the psylink and psycasts, the apparel worn in list order
  // (Pawn_ApparelTracker.Wear, which takes off what it cannot be worn
  // with), the weapon above, and the carried medicine, drugs and sidearms,
  // which replace the medicine, drugs and weapons the generator gave.
  std::string xenotype;
  std::vector<std::string> genes;
  std::optional<PsycastsSpec> psycasts;
  std::vector<ImplantSpec> implants;
  std::vector<ApparelSpec> apparel;
  // The pawn may wear a shield that blocks its ranged verbs with a ranged
  // primary, to test blocked shots (loadout_legality.hpp refuses the pair
  // otherwise).
  bool allow_blocked_shots = false;
  std::optional<std::vector<MedicineSpec>> medicine;
  std::optional<std::vector<DrugSpec>> drugs;
  // The weapons the pawn carries in its inventory, in order, which replace
  // the generated ones (every weapon its inventory holds; an empty list
  // carries none).
  std::optional<std::vector<SidearmSpec>> sidearms;
  // Under the Combat Extended ruleset: the rounds the pawn carries, which
  // replace the generated ones (every AmmoDef in its inventory), and the
  // round and count in its explicit weapon (a full magazine by default).
  std::optional<std::vector<AmmoSpec>> ammo;
  std::string loaded_ammo;
  std::optional<int> loaded_rounds;
  // A saved position in the final arena, instead of a draw in the side zone.
  std::optional<Cell> start_cell;
  // The fight's starting conditions, applied once every pawn stands on the
  // map with its lord and its draft: the injuries the pawn has (a pawn they
  // down starts downed), and a fire of the size burning on it (0 for none;
  // combat's kMinFireSize to kMaxFireSize).
  std::vector<InjurySpec> injuries;
  float fire_size = 0.0f;
  // The pawn's life outside the fight (its mood need, ai/needs.hpp): the
  // mood it starts the fight with (Need.CurLevel, 0 to 1; left out, the 0.5
  // Need.SetInitialLevel gives a freshly generated pawn) and the mood points
  // of the thoughts its life outside the fight gives it (expectations,
  // rooms, food, rest, relationships, ideoligion), which join its thoughts'
  // total through the fight (0: a freshly generated pawn's, none).
  std::optional<float> mood;
  float mood_offset = 0.0f;
  friend bool operator==(const PawnSpec&, const PawnSpec&) = default;
};

struct SquadSpec {
  // Either listed pawns, an explicit points budget, or points_from_wealth
  // (RimWorld StorytellerUtility.DefaultThreatPointsNow computed from the
  // player colony on the map).
  std::vector<PawnSpec> pawns;
  std::optional<float> points;
  bool points_from_wealth = false;
  std::optional<float> wealth_min_points;
  std::optional<float> wealth_max_points;
  SquadLord lord = SquadLord::None;
  // stage_then_attack only: LordJob_StageThenAttack's stageLoc.
  std::optional<Cell> stage_cell;
  // "vanilla", "policy" or "bot:<name>"; recorded for the env.
  std::string control = "vanilla";
  // Player factions only.
  bool drafted = false;
  // Pawn_PlayerSettings.hostilityResponse of the squad's pawns, what an
  // undrafted colonist does about a threat (player factions only); Flee is
  // the game's default.
  HostilityResponseMode hostility_response = HostilityResponseMode::Flee;
  // RimWorld AggressiveAnimalIncidentUtility manhunter pack: generates
  // factionless animals with Scaria and ManhunterPermanent (no lord).
  bool manhunter = false;
  // Optional pinned animal PawnKindDef for a manhunter squad; empty selects
  // by AggressiveAnimalIncidentUtility::AnimalWeight(kind, points).
  std::string manhunter_kind;
  // Optional cap on GetAnimalsCount(kind, points) for a manhunter points squad.
  std::optional<int> manhunter_max_count;
  // Optional ticks until manhunter animals time out and exit the map via
  // ThinkNode_ConditionalExitTimedOut (defaults to RimWorld's 60000..120000).
  std::optional<int> manhunter_exit_ticks;
  friend bool operator==(const SquadSpec&, const SquadSpec&) = default;
};

struct TeamSpec {
  // A FactionDef; empty for a factionless manhunter team.
  std::string faction;
  // The faction is hostile to the player though its FactionDef is on the
  // player's side (neither naturalEnemy nor permanently hostile to it): a
  // faction whose goodwill the player lost, such as a raiding Empire.
  bool hostile = false;
  TeamSide side = TeamSide::West;
  // One to four squads.
  std::vector<SquadSpec> squads;
  friend bool operator==(const TeamSpec&, const TeamSpec&) = default;
};

// Whether every squad on the team is a factionless manhunter pack.
bool is_manhunter_team(const TeamSpec& team);

// How the raid's pawns split into arrival groups: one group
// (PawnsArrivalModeWorker_EdgeWalkIn) or the game's random split
// (PawnsArrivalModeWorker_EdgeWalkInGroups).
enum class RaidGroups : std::uint8_t { One, Random };

struct RaidSpec {
  RaidGroups groups = RaidGroups::Random;
  // LordJob_AssaultColony's canTimeoutOrFlee, which
  // RaidStrategyWorker_ImmediateAttack passes from IncidentParms; an
  // assault_colony raid only (RaidStrategyWorker_StageThenAttack keeps the
  // lord job's default, true).
  bool can_timeout_or_flee = true;
  // IncidentParms.points, recorded for raid balancing; arrival and lords do not read it.
  std::optional<float> points;
  // The edges the raid may enter from; empty for the map's attacker edges.
  std::vector<Rot4> edges;
  friend bool operator==(const RaidSpec&, const RaidSpec&) = default;
};

struct OptionsSpec {
  // The seed the env and tools use when the caller gives none.
  std::uint64_t seed = 0;
  // Three minutes of game time.
  int timeout_ticks = 10800;
  // Thing.UpdateRateTicks, 1 to 15.
  int update_rate_ticks = 1;
  // A DifficultyDef; Rough is Page_SelectStoryteller's default.
  std::string difficulty = "Rough";
  // Multiplies the squads' points.
  float threat_scale = 1.0f;
  bool simple_sidearms = false;
  bool run_and_gun = false;
  friend bool operator==(const OptionsSpec&, const OptionsSpec&) = default;
};

struct ScenarioSpec {
  std::string name;
  // The pack set the fight runs on, whose defs the document names (its
  // "ruleset" and "mod_packs"); the vanilla pack alone by default.
  PackSet pack_set;
  MapSpec map;
  // Two or more.
  std::vector<TeamSpec> teams;
  std::optional<RaidSpec> raid;
  // When set, replace the matching single-pawn templates with seeded kits.
  // The value permits equipment and abilities from DLC.
  std::optional<bool> chaos_kits;
  OptionsSpec options;

  // Parses and validates an rwsim-scenario-1 document against the pack, which
  // must be the pack set the document names.
  static ScenarioSpec from_json(const Json& json, const DataPack& pack);
  Json to_json() const;

  friend bool operator==(const ScenarioSpec&, const ScenarioSpec&) = default;
};

// The committed scenario library in data/scenarios by file stem, on the vanilla pack set.
inline constexpr std::string_view kLibraryScenarios[] = {
    "duel_pistols",         "duel_cover",              "squad_2v2_walls",       "squad_4v4_rooms",
    "team_8v8_chokepoint",  "raid_6_vs_4_colonists",   "raid_killbox_8v5",      "raid_bunker_6v4",
    "squad_4v4_full_suite", "raid_killbox_full_suite", "raid_walls_outlanders", "raid_killbox_tribals",
    "raid_bunker_imperials", "mech_cluster_skirmish", "raid_mechanoids_killbox", "chaos_crucible_vanilla",
    "mixed_mechanitor_skirmish", "cqb_center_drop", "raid_power_grid_killbox", "raid_power_grid_killbox_hidden",
    "raid_manhunter_pack", "raid_manhunter_killbox", "raid_mortar_battery", "raid_firebase_mortars",
    "raid_orbital_ebon_hawk", "raid_orbital_breach", "raid_sunwheel_gardens", "raid_lantern_quay"};
// The Combat Extended library: the scenarios on the Combat Extended pack set
// ("ruleset": "combat_extended", "mod_packs": ["mods/combat_extended.json"]).
inline constexpr std::string_view kCeLibraryScenarios[] = {"ce_duel_cover", "ce_squad_4v4_fireteam",
                                                           "ce_raid_embrasure_bunker", "ce_raid_full_suite",
                                                           "ce_mech_skirmish", "chaos_crucible_ce",
                                                           "ce_mixed_mechanitor_skirmish", "ce_cqb_center_drop",
                                                           "ce_raid_power_grid_killbox",
                                                           "ce_raid_power_grid_killbox_hidden",
                                                           "ce_raid_manhunter_pack", "ce_raid_orbital_ebon_hawk",
                                                           "ce_raid_orbital_breach", "ce_raid_manned_battery",
                                                           "ce_raid_sunwheel_gardens", "ce_raid_lantern_quay"};
// Every library scenario, the vanilla library first: what the soak and
// balance runners run when not told otherwise.
std::vector<std::string_view> library_scenarios();

// Reads and parses a scenario file; errors name the path.
ScenarioSpec load_scenario_file(const std::filesystem::path& path, const DataPack& pack);

// The pack set a scenario file names, read without a pack, so a tool can load
// that pack set before it reads the scenario. Errors name the path.
PackSet scenario_file_pack_set(const std::filesystem::path& path);

// The player's FactionDef in a scenario without a player team: the game
// always has Faction.OfPlayer (PlayerColony is the default start's), so
// build_scenario makes it with no pawns and no structures.
inline constexpr std::string_view kPlayerFactionDef = "PlayerColony";

// The fight's player FactionDef: its player team's, else kPlayerFactionDef.
const FactionDef& player_faction_def(const ScenarioSpec& spec, const DataPack& pack);
// A FactionDef the player's side counts on: neither naturalEnemy nor
// permanently hostile to the player's FactionDef.
bool friendly_to_player(const FactionDef& def, const FactionDef& player);
// Whether the teams of the FactionDef make their faction hostile to the
// player (TeamSpec::hostile, which they all give alike).
bool made_hostile(const ScenarioSpec& spec, const FactionDef& def);

// The team whose faction owns the map's defender structures: the first team
// on the defender side; otherwise, in a raid, the first team of a player
// faction (the colony the raid targets); otherwise none (-1), and those
// structures are factionless.
int defending_team(const ScenarioSpec& spec, const DataPack& pack);
// The team whose faction owns a map's attacker things: the raid team, else
// the first team that is not the defending team; -1 when there is none.
int attacking_team(const ScenarioSpec& spec, const DataPack& pack);
// The team on the edge side, -1 without a raid.
int raid_team(const ScenarioSpec& spec);

// The body part an InjurySpec names: the first record of the body's
// AllParts whose custom label is the name, or that has none and whose
// BodyPartDef is; null for none.
const BodyPartRecord* find_body_part(const BodyDef& body, std::string_view name);

}  // namespace scenario
}  // namespace rwsim
