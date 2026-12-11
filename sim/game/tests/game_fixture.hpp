#pragma once

// Shared setup for the game tests on the vanilla pack: a Simulation with the
// player colony, a pirate faction and an outlander faction (hostile to the
// pirates, neutral to the colony), a soil map, and helpers that make, equip
// and spawn humans through the Simulation, make the lords and record the
// listener's events through a tap.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../world/tests/world_fixture.hpp"
#include "rwsim/ai/ai.hpp"
#include "rwsim/combat/ability.hpp"
#include "rwsim/combat/apparel_verbs.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/ticks.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/test/test.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::game_test {

using game::Simulation;
using game::SimulationSettings;

// The vanilla pack with the Combat Extended overlay
// (data/packs/mods/combat_extended.json, built by scripts/check.sh), loaded
// once per test program; a World made with it runs the Combat Extended
// ruleset.
inline std::shared_ptr<const DataPack> ce_pack() {
  static const std::shared_ptr<const DataPack> pack = [] {
    const std::string vanilla = test::source_path("data/packs/vanilla.json");
    const std::string overlay = test::source_path("data/packs/mods/combat_extended.json");
    for (const std::string& path : {vanilla, overlay}) {
      if (!std::filesystem::exists(path)) {
        throw std::runtime_error(path + " is missing: run RWSIM_JOBS=2 scripts/check.sh, which builds the packs "
                                        "before the tests");
      }
    }
    const std::vector<std::string> mods{"mods/combat_extended.json"};
    return DataPack::load_set(vanilla, mods);
  }();
  return pack;
}

struct Fight {
  std::shared_ptr<const DataPack> pack = world_test::vanilla_pack();
  Simulation sim;
  World& world;
  Faction* colony = nullptr;
  Faction* pirates = nullptr;
  Faction* outlanders = nullptr;
  Map* map = nullptr;
  std::vector<Pawn*> raiders;
  std::vector<Pawn*> defenders;

  explicit Fight(IntVec2 size = {40, 21}, std::uint64_t seed = 7, SimulationSettings settings = {})
      : sim(pack, seed, std::move(settings)), world(sim.world()) {
    init(size);
  }
  // The same on another pack set (ce_pack()).
  Fight(std::shared_ptr<const DataPack> pack_set, IntVec2 size, std::uint64_t seed, SimulationSettings settings = {})
      : pack(std::move(pack_set)), sim(pack, seed, std::move(settings)), world(sim.world()) {
    init(size);
  }

  void init(IntVec2 size) {
    colony = &world.make_faction(&pack->get<FactionDef>("PlayerColony"), "Colony");
    pirates = &world.make_faction(&pack->get<FactionDef>("Pirate"), "Pirates");
    outlanders = &world.make_faction(&pack->get<FactionDef>("OutlanderCivil"), "Outlanders");
    set_relation(*colony, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *pirates, -100, FactionRelationKind::Hostile);
    set_relation(*outlanders, *colony, 0, FactionRelationKind::Neutral);
    map = &world.create_map(size);
  }

  const ThingDef& def(std::string_view name) const { return pack->get<ThingDef>(name); }
  const JobDef& job(std::string_view name) const { return pack->get<JobDef>(name); }

  // An unspawned 30-year-old human of the faction's usual kind with Shooting
  // and Melee at the given levels and no traits, backstories, gear or genes.
  Pawn& make_human(const Faction* faction, int shooting = 8, int melee = 8) {
    const char* kind_name = faction == colony ? "Colonist" : faction == pirates ? "Pirate" : "Town_Guard";
    const PawnKindDef& kind = pack->get<PawnKindDef>(kind_name);
    Pawn& pawn = *as_pawn(make_thing(world, kind.race));
    pawn.kind_def = &kind;
    pawn.faction = faction->id;
    pawn.age_biological_ticks = static_cast<std::int64_t>(30.0 * ticks::kPerYear);
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Shooting"), shooting});
    pawn.skills.push_back(SkillRecord{&pack->get<SkillDef>("Melee"), melee});
    return pawn;
  }

  // Pawn_EquipmentTracker.AddEquipment and Pawn_ApparelTracker.Wear as the
  // scenario's gear rules do them: of the notifications only
  // CompEquippableAbility.Notify_Equipped (a weapon's ability joins the pawn)
  // and Notify_ApparelAdded's verb step (a pack's verbs take the wearer).
  Thing& equip(Pawn& pawn, std::string_view weapon, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(weapon), stuff.empty() ? nullptr : &def(stuff));
    pawn.equipment.push_back(&thing);
    thing.holder = &pawn;
    combat::notify_equipped(pawn, thing);
    return thing;
  }
  Thing& wear(Pawn& pawn, std::string_view apparel, std::string_view stuff = {}) {
    Thing& thing = make_thing(world, &def(apparel), stuff.empty() ? nullptr : &def(stuff));
    pawn.apparel.push_back(&thing);
    thing.holder = &pawn;
    combat::notify_apparel_added(pawn, thing);
    return thing;
  }

  Pawn& spawn_human(const Faction* faction, Cell cell, std::string_view weapon = {}, std::string_view stuff = {}) {
    Pawn& pawn = make_human(faction);
    if (!weapon.empty()) equip(pawn, weapon, stuff);
    sim.spawn(pawn, cell);
    return pawn;
  }
  Pawn& raider(Cell cell, std::string_view weapon, std::string_view stuff = {}) {
    Pawn& pawn = spawn_human(pirates, cell, weapon, stuff);
    raiders.push_back(&pawn);
    return pawn;
  }
  Pawn& defender(Cell cell, std::string_view weapon, std::string_view stuff = {}) {
    Pawn& pawn = spawn_human(outlanders, cell, weapon, stuff);
    defenders.push_back(&pawn);
    return pawn;
  }

  // LordJob_AssaultColony for the raiders (kidnapping and stealing are
  // deferred, so a humanlike raid passes false) and LordJob_DefendPoint for
  // the defenders. After start(): their duties start jobs, and Map.FinalizeInit
  // runs before any pawn moves.
  void make_lords(Cell defend_point) {
    make_lord(world, sim.ai(), *pirates,
              std::make_unique<LordJob_AssaultColony>(pirates, false, true, false, false, false), raiders);
    make_lord(world, sim.ai(), *outlanders, std::make_unique<LordJob_DefendPoint>(defend_point), defenders);
  }

  static bool out_of_fight(const Pawn* pawn) { return pawn->dead() || pawn->downed() || !pawn->spawned; }
  bool decided() const {
    return std::ranges::all_of(raiders, out_of_fight) || std::ranges::all_of(defenders, out_of_fight);
  }

  static std::string job_name(const Pawn& pawn) {
    return pawn.ai.cur_job.has_value() ? pawn.ai.cur_job->def->def_name : std::string("none");
  }
};

// The listener events in arrival order, each as "<hook> <thing id>", with
// what a hook needs to show about the moment it arrived.
struct RecordingTap : WorldListener {
  std::vector<std::string> events;
  // The victim's hediff count when lord_pawn_damaged and mind_damage_taken arrive.
  std::vector<std::size_t> hediffs_at_lord_damage;
  std::vector<std::size_t> hediffs_at_mind_damage;

  void add(std::string_view hook, const Thing& thing) {
    events.push_back(std::string(hook) + ' ' + std::to_string(thing.id));
  }

  void lord_pawn_damaged(World&, Pawn& pawn, const DamageInfo&) override {
    add("lord_pawn_damaged", pawn);
    hediffs_at_lord_damage.push_back(pawn.health.hediffs.size());
  }
  bool apparel_pre_absorb_damage(World&, Pawn& pawn, DamageInfo&) override {
    add("apparel_pre_absorb_damage", pawn);
    return false;
  }
  void stun_damage_applied(World&, Pawn& pawn, const DamageInfo&) override { add("stun_damage_applied", pawn); }
  void jobs_damage_taken(World&, Pawn& pawn, const DamageInfo&) override { add("jobs_damage_taken", pawn); }
  void mind_damage_taken(World&, Pawn& pawn, const DamageInfo&) override {
    add("mind_damage_taken", pawn);
    hediffs_at_mind_damage.push_back(pawn.health.hediffs.size());
  }
  void pawn_downed(World&, Pawn& pawn, const DamageInfo*) override { add("pawn_downed", pawn); }
  void harm_clamor(World&, Pawn& pawn) override { add("harm_clamor", pawn); }
  void pawn_pre_death(World&, Pawn& pawn, const DamageInfo*) override { add("pawn_pre_death", pawn); }
  void pawn_post_death(World&, Pawn& pawn, const DamageInfo*, bool) override { add("pawn_post_death", pawn); }
  void pawn_died(World&, Pawn& pawn, const DamageInfo*) override { add("pawn_died", pawn); }
  void thing_despawned(World&, Thing& thing) override { add("thing_despawned", thing); }
  void pather_arrived(World&, Pawn& pawn) override { add("pather_arrived", pawn); }
  void pawn_made_movement_clamor(World&, Pawn& pawn) override { add("pawn_made_movement_clamor", pawn); }
  void clamor_heard(World&, Pawn& hearer, Thing& source, const ClamorDef& type) override {
    events.push_back("clamor_heard " + std::to_string(hearer.id) + ' ' + std::to_string(source.id) + ' ' +
                     type.def_name);
  }
  void pawn_spawned(World&, Pawn& pawn) override { add("pawn_spawned", pawn); }
  void pawn_despawning(World&, Pawn& pawn) override { add("pawn_despawning", pawn); }
  void pawn_despawned(World&, Pawn& pawn) override { add("pawn_despawned", pawn); }
  void thing_spawned(World&, Thing& thing) override { add("thing_spawned", thing); }
  void impact_clamor(World&, Thing& projectile) override { add("impact_clamor", projectile); }
  void thing_comps_post_despawn(World&, Thing& thing, DestroyMode) override { add("thing_comps_post_despawn", thing); }
  void thing_comps_post_destroy(World&, Thing& thing, DestroyMode) override { add("thing_comps_post_destroy", thing); }
  void jobs_stop_all(World&, Pawn& pawn) override { add("jobs_stop_all", pawn); }

  std::size_t count(std::string_view event) const {
    return static_cast<std::size_t>(std::ranges::count(events, std::string(event)));
  }
  // The index of the first event equal to the text at or after `from`, or
  // events.size().
  std::size_t find(std::string_view event, std::size_t from = 0) const {
    for (std::size_t i = from; i < events.size(); ++i) {
      if (events[i] == event) return i;
    }
    return events.size();
  }
};

}  // namespace rwsim::game_test
