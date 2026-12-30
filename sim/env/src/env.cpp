#include "rwsim/env/env.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

#include "rwsim/ai/ai.hpp"
#include "rwsim/ai/gear.hpp"
#include "rwsim/ai/mannable_jobs.hpp"
#include "rwsim/combat/turret.hpp"
#include "rwsim/world/lister_things.hpp"
#include "rwsim/world/thing_utility.hpp"
#include "rwsim/ai/tend.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/core/unity_math.hpp"
#include "rwsim/combat/explosive.hpp"
#include "rwsim/data/damage_defs.hpp"
#include "rwsim/data/data_pack.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/data/misc_defs.hpp"
#include "rwsim/data/pack_set.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/env/candidates.hpp"
#include "rwsim/env/usable.hpp"
#include "rwsim/game/simulation.hpp"
#include "rwsim/stats/skills.hpp"
#include "rwsim/world/damage_info.hpp"
#include "rwsim/world/faction.hpp"
#include "rwsim/world/game_null_reference.hpp"
#include "rwsim/world/hostility.hpp"
#include "rwsim/world/invisibility.hpp"
#include "rwsim/world/listener.hpp"
#include "rwsim/world/map.hpp"
#include "rwsim/world/pawn.hpp"
#include "rwsim/world/thing.hpp"

namespace rwsim::env {

namespace {

TierSettings pawn_tier(const DataPack& pack, const Pawn& pawn, TierSettings tier, bool scale_human_skill) {
  if (race_props(pawn).is_mechanoid()) return TierSettings::unshackled();
  if (!scale_human_skill || !race_props(pawn).humanlike() || tier == TierSettings::unshackled()) return tier;

  const int shooting = stats::skill_level(pack, pawn, pack.get<SkillDef>("Shooting"));
  const int melee = stats::skill_level(pack, pawn, pack.get<SkillDef>("Melee"));
  float proficiency = static_cast<float>(std::max(shooting, melee)) / 20.0f;
  for (const TraitRecord& trait : pawn.traits) {
    if (trait.suppressed) continue;
    const std::string_view name = trait.def->def_name;
    if (name == "ShootingAccuracy" && shooting >= melee) proficiency += 0.02f * static_cast<float>(trait.degree);
    if (name == "Brawler") proficiency += melee >= shooting ? 0.03f : -0.03f;
    if (name == "Nimble" || name == "Tough") proficiency += 0.03f;
    if (name == "Wimp") proficiency -= 0.06f;
  }
  proficiency = std::clamp(proficiency, 0.0f, 1.0f);
  const float novice = std::max(0.0f, 1.0f - proficiency / 0.25f);
  const float veteran = std::max(0.0f, (proficiency - 0.55f) / 0.45f);
  // A custom reaction or decision floor may already be at the tick limit.
  const double max_ticks = std::numeric_limits<int>::max();
  const float reaction = static_cast<float>(tier.reaction_ticks) * (1.0f - veteran) + novice * 18.0f;
  const float floor = static_cast<float>(tier.decision_floor_ticks) -
                      veteran * static_cast<float>(std::max(0, tier.decision_floor_ticks - kDecisionFloorTicks)) +
                      novice * 24.0f;
  tier.reaction_ticks = static_cast<int>(std::min(max_ticks, std::nearbyint(static_cast<double>(reaction))));
  tier.decision_floor_ticks = static_cast<int>(std::min(max_ticks, std::nearbyint(static_cast<double>(floor))));
  tier.execution_noise = std::min(1.0f, tier.execution_noise * (1.0f - veteran) + novice * 0.1f);
  return tier;
}

bool same_intent(const PawnIntent& a, const PawnIntent& b) {
  return a.kind == b.kind && a.target == b.target && a.verb == b.verb;
}

const TeamConfig& team_config(const EnvConfig& config, std::size_t team) {
  static const TeamConfig kDefault;
  return team < config.teams.size() ? config.teams[team] : kDefault;
}

// The hediffs' identity, which changes when one is added or removed.
std::size_t effect_signature(const Pawn& pawn) {
  std::size_t sum = pawn.health.hediffs.size() * 1000003u;
  for (const HediffRecord& hediff : pawn.health.hediffs) sum += static_cast<std::size_t>(hediff.load_id);
  return sum;
}

// Whether each covered ability of the schema's set (one the brain sees,
// usable.hpp) is cooling down, by AbilityState::id.
void cooling_abilities(const Pawn& pawn, UsableSet set, std::vector<std::pair<int, bool>>& out) {
  out.clear();
  for (const AbilityState* ability : covered_abilities(pawn, set)) out.emplace_back(ability->id, ability->in_cooldown);
}

// The candidate row a Move picked, as the replay names it (resolve checked
// the row against the mask).
ReplayCandidate picked_candidate(const ObservationBuilder& builder, int row) {
  const Candidate& candidate = builder.candidates()[static_cast<std::size_t>(row)];
  ReplayCandidate out;
  out.cell = candidate.cell;
  out.generator = std::string(generator_name(candidate.generator));
  for (int g = 0; g < kCandidateGenerators; ++g) {
    const Generator generator = static_cast<Generator>(g);
    if ((candidate.generators & generator_bit(generator)) != 0) out.generators.emplace_back(generator_name(generator));
  }
  return out;
}

std::optional<BotChoice> defend_with_turret(World& world, Pawn& pawn, const Participant& participant) {
  if (pawn.ai.intent.kind == IntentKind::ManTurret) {
    Building& turret = *as_building(*pawn.ai.intent.target.thing);
    if (turret_crew_threatened(world, pawn, turret)) return std::nullopt;
    return BotChoice{};
  }
  Building* nearest = nullptr;
  int best_distance = 50 * 50;
  const Usable order{.kind = UsableKind::ManTurret};
  for (Building* turret : pawn.map->lister_things().mannable_turrets()) {
    if (turret == nullptr || turret->faction != pawn.faction) continue;
    const Cell seat = interaction_cell(*turret);
    const int distance = pawn.position.distance_to_squared(seat);
    if (distance >= best_distance || (participant.allowed_area && !participant.allowed_area->contains(seat)) ||
        turret_crew_threatened(world, pawn, *turret) ||
        !usable_legal(world, pawn, order, LocalTarget(turret->position))) continue;
    nearest = turret;
    best_distance = distance;
  }
  if (nearest == nullptr) return std::nullopt;
  BotChoice choice;
  choice.use = BotUse{order, LocalTarget(nearest->position)};
  return choice;
}

// A use as the replay names it: the usable's kind and def (a field tend's
// the medicine its plan for the target uses), its effect families and the
// target and destination it was ordered at.
ReplayUse use_record(World& world, const Pawn& pawn, const Usable& usable, std::uint16_t effects,
                     const LocalTarget& target, const LocalTarget& destination) {
  const auto target_of = [](const LocalTarget& t) {
    if (t.thing != nullptr) return ReplayTarget{t.thing->id, Cell::invalid()};
    return t.cell.is_valid() ? ReplayTarget{kNoThing, t.cell} : ReplayTarget{};
  };
  ReplayUse out;
  out.usable = std::string(usable_kind_name(usable.kind));
  out.def = usable_def_name(world, pawn, usable, target);
  for (int k = 0; k < kEffectFamilies; ++k) {
    if ((effects & effect_bit(static_cast<EffectFamily>(k))) != 0) {
      out.effects.emplace_back(effect_family_name(static_cast<EffectFamily>(k)));
    }
  }
  out.target = target_of(target);
  out.destination = target_of(destination);
  return out;
}

// What a policy's Use ability ordered (resolve checked the row and targets
// against the mask).
ReplayUse picked_use(const ObservationBuilder& builder, const Pawn& pawn, int row, const ResolvedAction& resolved) {
  const AbilityRow& ability = builder.abilities().rows[static_cast<std::size_t>(row)];
  return use_record(*builder.context().world, pawn, ability.usable, ability.mechanics.effects, resolved.target,
                    resolved.destination);
}

// What a bot's Use ability ordered (BotSenses::use checked it against the
// usable's own query).
ReplayUse bot_use(World& world, Pawn& pawn, const BotUse& use) {
  return use_record(world, pawn, use.usable, usable_mechanics(world, pawn, use.usable).effects, use.target,
                    use.destination);
}

float hazard_radius(const Thing& thing) {
  if (as_projectile(thing) != nullptr || thing.projectile_ce.has_value()) {
    return thing.def->projectile ? thing.def->projectile->explosion_radius : 0.0f;
  }
  return thing.explosive ? combat::explosive_radius(thing) : 0.0f;
}

bool is_active_tactical_job(const Pawn& pawn) {
  if (on_gear_job(pawn)) return true;
  if (!pawn.ai.cur_job || pawn.ai.cur_job->def == nullptr) return false;
  const std::string_view name = pawn.ai.cur_job->def->def_name;
  return name == "TendPatient" || name == "Stabilize" || name == "Ingest" || name == "ReloadWeapon" ||
         name == "ReloadTurret" || name == "Equip" || name == "EquipFromInventory" || name == "TakeInventory" ||
         name == "BeatFire" || name == "Rescue" || name == "TakeToBed" || name == "CarryToCell" ||
         name == "CarryDownedPawnDrafted";
}

}  // namespace

struct Env::Member {
  int index = -1;
  int team = -1;
  int participant = -1;
  Pawn* pawn = nullptr;
  ControllerKind controller = ControllerKind::Vanilla;
  TierSettings tier;
  Bot* bot = nullptr;
  bool active = true;
  bool stunned = false;
  StanceKind last_stance = StanceKind::Mobile;
  ThingId last_melee_threat = kNoThing;
  std::size_t effects = 0;
  ThingId mount = kNoThing;
  int mount_hp = 0;
  bool mount_reloading = false;
  bool mount_threatened = false;
  // The pawn ran a gear job (ai/gear.hpp) at the last check, or was just
  // ordered one.
  bool gear = false;
  // Each covered ability's cooldown state at the last check.
  std::vector<std::pair<int, bool>> cooling;

  bool external() const { return controller != ControllerKind::Vanilla; }
};

struct Env::Pending {
  int member = -1;
  // The buffer slot of a policy decision; -1 for a bot's.
  int slot = -1;
  BotChoice bot_choice;
  // The decision's record in the observation log, -1 for none.
  int record = -1;
};

// The env's observer of the game's events (Simulation::set_tap): rewards and
// decision events while a tick runs.
class Env::Tap final : public WorldListener {
 public:
  explicit Tap(Env& env) : env_(env) {}

  // A new episode: no pawn is in flight.
  void clear() { flying_.clear(); }

  void lord_pawn_damaged(World& world, Pawn& pawn, const DamageInfo& dinfo) override {
    env_.rewards_.pre_damage(world, pawn, dinfo);
  }
  void damage_applied(World& world, Thing& victim, const DamageInfo& dinfo, float total) override {
    changed();
    if (total > 0.0f) env_.note_activity(world.tick());
    env_.rewards_.damage_applied(world, victim, dinfo, total);
    if (env_.replay_ != nullptr) env_.replay_->damage_applied(world, victim, dinfo, total);
    env_.count_damage(world, victim, dinfo, total);
    if (total > 0.0f && dinfo.def != nullptr && dinfo.def->harms_health) {
      if (const int m = env_.member_of(victim.id); m >= 0) env_.notify(m, DecisionEvent::Hit);
    }
  }
  void stun_damage_applied(World& world, Pawn&, const DamageInfo&) override {
    changed();
    env_.note_activity(world.tick());
  }
  void pawn_downed(World& world, Pawn& pawn, const DamageInfo* dinfo) override {
    changed();
    env_.note_activity(world.tick());
    env_.rewards_.pawn_downed(world, pawn, dinfo);
  }
  void pawn_undowned(World& world, Pawn&) override {
    changed();
    env_.note_activity(world.tick());
  }
  void pawn_resurrected(World& world, Pawn& pawn) override {
    changed();
    env_.note_activity(world.tick());
    if (const int m = env_.member_of(pawn.id); m >= 0 && pawn.ai.lord != kNoLord) {
      const auto team = static_cast<std::size_t>(env_.members_[static_cast<std::size_t>(m)].team);
      if (team < env_.team_lords_.size() &&
          std::ranges::find(env_.team_lords_[team], pawn.ai.lord) == env_.team_lords_[team].end()) {
        env_.team_lords_[team].push_back(pawn.ai.lord);
      }
    }
  }
  void pawn_died(World& world, Pawn& pawn, const DamageInfo* dinfo) override {
    changed();
    env_.note_activity(world.tick());
    std::erase(flying_, pawn.id);
    env_.rewards_.pawn_died(world, pawn, dinfo);
  }
  void lost_body_part(World&, Pawn&) override { changed(); }
  void dissolve_gear(World&, Pawn&) override { changed(); }
  void hediff_mental_state(World&, Pawn&, const MentalStateDef&) override { changed(); }
  void hediff_mental_break(World&, Pawn&, const HediffStage&) override { changed(); }
  void pawn_post_death(World& world, Pawn& pawn, const DamageInfo* dinfo, bool was_spawned) override {
    if (env_.replay_ != nullptr) env_.replay_->pawn_died(world, pawn, dinfo, was_spawned);
  }
  void melee_blow(World& world, Pawn& attacker, Thing& target, MeleeBlowResult result) override {
    env_.note_activity(world.tick());
    if (env_.replay_ != nullptr) env_.replay_->melee_blow(world, attacker, target, result);
  }
  void beam_shot(World& world, Thing& caster, const LocalTarget& target, Cell source, Cell hit) override {
    env_.note_activity(world.tick());
    if (env_.replay_ != nullptr) env_.replay_->beam_shot(world, caster, target, source, hit);
  }
  void ability_activated(World& world, Pawn& caster, const AbilityDef& def, const LocalTarget& target,
                         const LocalTarget& destination) override {
    env_.note_activity(world.tick());
    if (env_.replay_ != nullptr) env_.replay_->ability_activated(world, caster, def, target, destination);
  }
  void explosion_cell_affected(World& world, Explosion& explosion, Cell cell) override {
    env_.note_activity(world.tick());
    if (env_.replay_ != nullptr) env_.replay_->explosion_cell(world, explosion, cell);
  }
  void thing_despawned(World& world, Thing& thing) override {
    changed();
    if (env_.replay_ != nullptr) env_.replay_->thing_despawned(world, thing);
    if (thing.kind == ThingKind::Pawn && !flying(thing.id)) env_.notify_enemies_of(thing, DecisionEvent::EnemyLeft);
  }
  // A jump despawns its pawn at the take-off and spawns it at the landing:
  // it neither leaves nor enters the map.
  void pawn_flyer_take_off(World& world, Pawn& pawn) override {
    env_.note_activity(world.tick());
    flying_.push_back(pawn.id);
  }
  void pawn_flyer_landed(World& world, Pawn& pawn, bool, bool) override {
    env_.note_activity(world.tick());
    std::erase(flying_, pawn.id);
  }
  void thing_spawned(World& world, Thing& thing) override {
    changed();
    if (env_.replay_ != nullptr) env_.replay_->thing_spawned(world, thing);
    if (as_projectile(thing) != nullptr || thing.projectile_ce.has_value()) {
      env_.note_activity(world.tick());
      env_.launched_.push_back(thing.id);
    }
    if (const Fire* fire = as_fire(thing)) {
      env_.note_activity(world.tick());
      env_.rewards_.fire_spawned(world, *fire);
      for (Member& member : env_.members_) {
        if (member.external() && member.active &&
            member.pawn->position.in_hor_dist_of(fire->position, static_cast<float>(kHazardNearCells))) {
          env_.notify(member.index, DecisionEvent::Hazard);
        }
      }
    } else if (thing.kind == ThingKind::Pawn && !flying(thing.id)) {
      env_.notify_enemies_of(thing, DecisionEvent::EnemyEntered);
    }
  }
  void pather_arrived(World&, Pawn& pawn) override {
    // A gear job's walk is part of the job, which wakes the pawn when it ends.
    if (const int m = env_.member_of(pawn.id); m >= 0 && !on_gear_job(pawn)) env_.notify(m, DecisionEvent::Arrived);
  }
  void pather_failed(World&, Pawn& pawn) override {
    if (const int m = env_.member_of(pawn.id); m >= 0) {
      env_.notify(m, DecisionEvent::PathFailed);
      env_.path_failures_.push_back(m);
    }
  }
  void stance_changed(World&, Pawn& pawn) override {
    const int m = env_.member_of(pawn.id);
    if (m < 0) return;
    Member& member = env_.members_[static_cast<std::size_t>(m)];
    const StanceKind now = pawn.combat.stance.kind;
    if (member.last_stance == StanceKind::Cooldown && now == StanceKind::Mobile) {
      env_.notify(m, DecisionEvent::BurstEnded);
    }
    member.last_stance = now;
  }
  void attacked_target(World& world, Pawn& pawn, const LocalTarget&) override {
    const int m = env_.member_of(pawn.id);
    if (m < 0) return;
    TeamStats& team = env_.stats_.teams[static_cast<std::size_t>(env_.members_[static_cast<std::size_t>(m)].team)];
    ++team.shots;
    if (team.first_shot_tick < 0) team.first_shot_tick = world.tick();
  }
  void melee_threat(World&, Pawn& target, Pawn& attacker) override {
    const int m = env_.member_of(target.id);
    if (m < 0) return;
    Member& member = env_.members_[static_cast<std::size_t>(m)];
    if (member.last_melee_threat != attacker.id) env_.notify(m, DecisionEvent::MeleeThreat);
    member.last_melee_threat = attacker.id;
  }
  void dangerous_exploder_about_to_explode(World&, Pawn& pawn, Thing& exploder) override {
    auto hazard = std::ranges::find_if(env_.hazards_, [&](const auto& h) { return h.first == exploder.id; });
    if (hazard == env_.hazards_.end()) {
      env_.hazards_.emplace_back(exploder.id, std::vector<int>{});
      hazard = env_.hazards_.end() - 1;
    }
    const int m = env_.member_of(pawn.id);
    if (m < 0) return;
    env_.notify(m, DecisionEvent::Hazard);
    if (std::ranges::find(hazard->second, m) == hazard->second.end()) hazard->second.push_back(m);
  }

 private:
  // A thing's state or the map's things changed: the observation cache's
  // per-state partition no longer holds (observation_cache.hpp). A change
  // inside a tick is dropped by the tick anyway; this catches the ones the
  // Env's own intents cause between two decisions of a tick.
  void changed() { env_.cache_.invalidate(); }
  bool flying(ThingId id) const { return std::ranges::find(flying_, id) != flying_.end(); }

  Env& env_;
  // The pawns in a jump's flight, from the take-off to the landing.
  std::vector<ThingId> flying_;
};

Env::Env(std::shared_ptr<const DataPack> pack, EnvConfig config)
    : pack_(std::move(pack)), config_(std::move(config)), controller_(*pack_, table_), tap_(std::make_unique<Tap>(*this)) {
  // The pack set is the config's to name and the caller's to load: a
  // mismatch is the caller's error, never a reload.
  if (config_.pack_set != pack_->pack_set()) {
    throw std::invalid_argument(std::string(kEnvConfigFormat) + ": the config runs on the pack set " +
                                describe_pack_set(config_.pack_set) + ", not the env's " +
                                describe_pack_set(pack_->pack_set()));
  }
  if (!config_.scenario_file.empty()) {
    std::filesystem::path file = config_.scenario_file;
    if (file.is_relative()) file = config_.data_dir / file;
    config_.scenario = scenario::load_scenario_file(file, *pack_);
  }
  if (config_.scenario.pack_set != config_.pack_set) {
    throw std::invalid_argument(std::string(kEnvConfigFormat) + ": scenario: the scenario runs on the pack set " +
                                describe_pack_set(config_.scenario.pack_set) + ", not the config's " +
                                describe_pack_set(config_.pack_set));
  }
  schema_ = config_.observation_schema.empty() ? &ObservationSchema::of(pack_->ruleset())
                                               : ObservationSchema::named(config_.observation_schema);
  if (schema_ == nullptr || schema_->ruleset != pack_->ruleset()) {
    throw std::invalid_argument(std::string(kEnvConfigFormat) + ": observation_schema: \"" +
                                config_.observation_schema + "\" is no schema of the " +
                                std::string(ruleset_name(pack_->ruleset())) + " ruleset");
  }
  const std::vector<scenario::TeamSpec>& teams = config_.scenario.teams;
  if (config_.teams.size() > teams.size()) throw std::invalid_argument("more team configs than teams");
  team_slot_.assign(teams.size(), -1);
  for (std::size_t t = 0; t < teams.size(); ++t) {
    bool policy = false;
    for (std::size_t s = 0; s < teams[t].squads.size(); ++s) {
      const SquadControl control = parse_squad_control(squad_control(config_, t, s));
      policy = control.kind == ControllerKind::Policy || policy;
      if (control.kind == ControllerKind::Bot && bot_needs_combat_extended(control.bot) &&
          pack_->ruleset() != Ruleset::CombatExtended) {
        throw std::invalid_argument("bot:" + control.bot + " plays the Combat Extended ruleset, not the pack set " +
                                    describe_pack_set(pack_->pack_set()));
      }
    }
    if (policy) {
      team_slot_[t] = static_cast<int>(slot_team_.size());
      slot_team_.push_back(static_cast<int>(t));
    }
  }
  slots_ = std::max<int>(1, static_cast<int>(slot_team_.size()));
  builders_.resize(static_cast<std::size_t>(slots_));
}

Env::~Env() {
  if (sim_ != nullptr) sim_->set_tap(nullptr);
}

game::Simulation& Env::simulation() {
  cache_.clear();
  return *sim_;
}

int Env::member_of(ThingId id) const {
  if (id < 0 || static_cast<std::size_t>(id) >= member_index_.size()) return -1;
  return member_index_[static_cast<std::size_t>(id)];
}

void Env::check_buffers(const DecisionBuffers& out) const {
  const ObservationSchema& s = schema();
  const auto need = [&](std::size_t size, int per_slot) { return size >= static_cast<std::size_t>(per_slot) * slots_; };
  if (!need(out.features.size(), s.feature_size) || !need(out.token_mask.size(), s.token_mask_size) ||
      !need(out.action_mask.size(), s.action_mask_size)) {
    throw std::invalid_argument("decision buffers hold fewer than " + std::to_string(slots_) + " slots");
  }
}

void Env::build_episode() {
  World& world = sim_->world();
  episode_ = EpisodeView{};
  episode_.start_tick = world.tick();
  episode_.timeout_ticks = instance_.timeout_ticks;
  episode_.high_value_things = instance_.high_value_things();
  members_.clear();
  member_index_.clear();
  team_factions_.clear();
  team_lords_.clear();
  bots_.clear();
  bots_.resize(instance_.teams.size());
  for (std::size_t t = 0; t < instance_.teams.size(); ++t) {
    const scenario::TeamInstance& source = instance_.teams[t];
    const TeamConfig& tc = team_config(config_, t);
    Team team;
    team.name = source.faction_def;
    team.role = static_cast<TeamRole>(source.role);
    team.seat = static_cast<Seat>(source.seat);
    team.objectives = source.objectives;
    team.value_of_lives = tc.value_of_lives;
    team.base_protection_weight = tc.base_protection_weight;
    team.spite_weight = tc.spite_weight;
    team.tier = tc.tier;
    team_factions_.push_back(source.faction);
    std::vector<LordId> lords;
    for (std::size_t s = 0; s < source.squads.size(); ++s) {
      const scenario::SquadInstance& squad = source.squads[s];
      for (const LordId lord : squad.lords) {
        if (std::ranges::find(lords, lord) == lords.end()) lords.push_back(lord);
      }
      const SquadControl control = parse_squad_control(squad_control(config_, t, s));
      for (const scenario::PawnInstance& pawn_instance : squad.pawns) {
        Pawn* pawn = as_pawn(*world.find(pawn_instance.pawn));
        Participant participant;
        participant.pawn = pawn_instance.pawn;
        participant.controller = control.kind;
        participant.bot = control.bot;
        participant.vip_value = pawn_instance.vip_value;
        Member member;
        member.index = static_cast<int>(members_.size());
        member.team = static_cast<int>(t);
        member.participant = static_cast<int>(team.participants.size());
        member.pawn = pawn;
        member.controller = control.kind;
        member.tier = pawn_tier(world.pack(), *pawn, tc.tier,
                                config_.scale_human_skill_with_stats && schema().usables() == UsableSet::V4);
        participant.tactical_tier = member.tier;
        member.active = participant_active(*pawn);
        member.stunned = member.active && pawn->spawned && pawn->combat.stunner.stunned();
        member.last_stance = pawn->combat.stance.kind;
        member.effects = effect_signature(*pawn);
        cooling_abilities(*pawn, schema().usables(), member.cooling);
        if (control.kind == ControllerKind::Bot) {
          auto& team_bots = bots_[t];
          auto found = std::ranges::find_if(team_bots, [&](const auto& b) { return b.first == control.bot; });
          if (found == team_bots.end()) {
            team_bots.emplace_back(control.bot, make_bot(control.bot));
            found = team_bots.end() - 1;
          }
          member.bot = found->second.get();
        }
        const std::size_t id = static_cast<std::size_t>(pawn_instance.pawn);
        if (id >= member_index_.size()) member_index_.resize(id + 1, -1);
        member_index_[id] = member.index;
        members_.push_back(member);
        team.participants.push_back(std::move(participant));
      }
    }
    team_lords_.push_back(std::move(lords));
    episode_.teams.push_back(std::move(team));
  }
}

void Env::fill_control_table(const World& world, const scenario::ScenarioInstance& instance) {
  table_.clear();
  for (std::size_t t = 0; t < instance.teams.size(); ++t) {
    const TeamConfig& tc = team_config(config_, t);
    for (std::size_t s = 0; s < instance.teams[t].squads.size(); ++s) {
      const SquadControl control = parse_squad_control(squad_control(config_, t, s));
      for (const scenario::PawnInstance& pawn_instance : instance.teams[t].squads[s].pawns) {
        ControlEntry entry;
        entry.pawn = pawn_instance.pawn;
        entry.team = static_cast<int>(t);
        entry.controller = control.kind;
        entry.bot = control.bot;
        entry.leash_anchor = world.find(pawn_instance.pawn)->position;
        entry.leash_radius = tc.leash_radius;
        entry.supports_manning = schema().holds(10);
        table_.add(entry);
      }
    }
  }
}

// The raid's progress from its lords' triggers: the give-up timer
// (Trigger_TicksPassed into a leaving toil) and the colony damage
// (Trigger_FractionColonyDamageTaken), each the most advanced lord's. The
// defenders see the same numbers: how close the raid is to leaving.
void Env::refresh_episode() {
  const World& world = sim_->world();
  AiContext& ai = sim_->ai();
  float give_up = 0.0f;
  float damage = 0.0f;
  for (std::size_t t = 0; t < episode_.teams.size(); ++t) {
    if (episode_.teams[t].role != TeamRole::Attacker) continue;
    for (const LordId id : team_lords_[t]) {
      const Lord* lord = find_lord(ai, id);
      if (lord == nullptr || lord->cur_lord_toil() == nullptr) continue;
      for (const auto& transition : lord->graph().transitions) {
        if (!transition->has_source(lord->cur_lord_toil())) continue;
        for (const auto& trigger : transition->triggers) {
          if (const auto* ticks = dynamic_cast<const Trigger_TicksPassed*>(trigger.get())) {
            if (leaving_toil(transition->target->class_name()) && ticks->duration() > 0) {
              give_up = std::max(give_up, static_cast<float>(ticks->ticks_passed()) / static_cast<float>(ticks->duration()));
            }
          } else if (const auto* colony = dynamic_cast<const Trigger_FractionColonyDamageTaken*>(trigger.get())) {
            const float needed = colony->damage_needed(*lord);
            if (needed > 0.0f) {
              damage = std::max(damage, (world.damage_taken_ever() - colony->start_colony_damage()) / needed);
            }
          }
        }
      }
    }
  }
  for (Team& team : episode_.teams) {
    const bool raid_side = team.role != TeamRole::Skirmisher;
    team.give_up_progress = raid_side ? mathf::clamp01(give_up) : 0.0f;
    team.colony_damage_progress = raid_side ? mathf::clamp01(damage) : 0.0f;
  }
}

void Env::notify(int member, DecisionEvent event) {
  Member& m = members_[static_cast<std::size_t>(member)];
  if (!m.external() || !m.active) return;
  const World& world = sim_->world();
  // A lost mount and a finished gear job leave the pawn idle: it decides at
  // once.
  const bool at_once = event == DecisionEvent::TurretLost || event == DecisionEvent::GearDone;
  scheduler_.notify(member, world.tick(), at_once ? 0 : m.tier.reaction_ticks);
  result_.decision_events.push_back(DecisionEventRecord{world.tick(), m.pawn->id, event});
}

void Env::notify_enemies_of(const Thing& pawn, DecisionEvent event) {
  const World& world = sim_->world();
  const Pawn* subject = as_pawn(pawn);
  for (Member& member : members_) {
    if (!member.external() || !member.active || member.pawn == &pawn || !hostile_to(world, *member.pawn, pawn)) {
      continue;
    }
    if (event == DecisionEvent::EnemyEntered && subject != nullptr &&
        hidden_by_invisibility(world, *member.pawn, *subject)) {
      continue;
    }
    notify(member.index, event);
  }
}

void Env::note_incoming_fire() {
  const World& world = sim_->world();
  for (const ThingId id : launched_) {
    const Thing* thing = world.find(id);
    if (thing == nullptr) continue;
    // Verse.Projectile, or Combat Extended's ProjectileCE (its Launch keeps
    // the intended target, the launcher and the origin cell, OriginIV3).
    const Thing* target = nullptr;
    const Thing* launcher = nullptr;
    Cell origin = Cell::invalid();
    if (const Projectile* projectile = as_projectile(*thing)) {
      target = projectile->projectile.intended_target.thing;
      launcher = projectile->projectile.launcher;
      origin = projectile->projectile.origin.to_cell();
    } else if (thing->projectile_ce.has_value()) {
      target = thing->projectile_ce->intended_target.thing;
      launcher = thing->projectile_ce->launcher;
      origin = thing->projectile_ce->origin_iv3;
    } else {
      continue;
    }
    const int m = target != nullptr ? member_of(target->id) : -1;
    if (m < 0 || launcher == nullptr || !hostile_to(world, *launcher, *target)) continue;
    const Member& member = members_[static_cast<std::size_t>(m)];
    Participant& participant = episode_.teams[static_cast<std::size_t>(member.team)]
                                   .participants[static_cast<std::size_t>(member.participant)];
    participant.incoming_fire_tick = world.tick();
    participant.incoming_fire_from = origin;
  }
  launched_.clear();
}

bool Env::can_decide(const Member& member) const {
  // A pawn in flight is active but acts again only once it lands. A gear job
  // is a player's order, yet its pawn still decides on events (decision.hpp).
  const World& world = sim_->world();
  const Pawn& pawn = *member.pawn;
  if (!member.external() || !participant_active(pawn) || !pawn.spawned) return false;
  if (member.gear && on_gear_job(pawn)) return table_.controlled_but_for_current_job(world, pawn);
  return table_.externally_controlled(world, pawn);
}

const StepResult& Env::reset(std::optional<std::uint64_t> seed, const DecisionBuffers& out) {
  check_buffers(out);
  if (sim_ != nullptr) sim_->set_tap(nullptr);
  sim_.reset();
  tap_->clear();
  // The control table holds the participants before the lords give them
  // their first jobs, so the insert takes them from the start: a policy
  // pawn's first job is never the vanilla duty's (whose drug step would take
  // its carried drug out of its inventory).
  ThinkTreeInsert mech_insert = controller_.insert();
  mech_insert.insert_tag = kMechControlTag;
  mech_insert.drives_pawns = false;  // Its shared condition is already registered by the humanlike insert.
  scenario::BuiltScenario built = scenario::make_simulation(
      pack_, config_.scenario, seed.value_or(config_.seed.value_or(config_.scenario.options.seed)), config_.data_dir,
      {controller_.insert(), std::move(mech_insert)},
      [this](game::Simulation& sim, const scenario::ScenarioInstance& instance) {
        fill_control_table(sim.world(), instance);
      });
  sim_ = std::move(built.sim);
  instance_ = std::move(built.instance);
  cache_.clear();
  build_episode();
  World& world = sim_->world();
  AiContext& ai = sim_->ai();
  // Controlled colonists are drafted, as a player would draft them. A pawn
  // the policy or a bot controls is the player's, with
  // Pawn_PlayerSettings.selfTend on: the field tend's order may tend it
  // (ai/tend.hpp). Nothing else reads it, so every schema's bytes stay.
  const Faction* player = world.player_faction();
  for (Member& member : members_) {
    Pawn& pawn = *member.pawn;
    if (member.external() && player != nullptr && pawn.faction == player->id && pawn.ai.lord == kNoLord &&
        !pawn.drafted && member.active) {
      set_drafted(world, ai, pawn, true);
    }
    if (member.external()) set_self_tend(pawn, true);
  }
  // A controlled pawn without a job yet (no lord gave it one) or with one
  // from outside the insert (the drafting's) thinks now
  // (Pawn_JobTracker.CheckForJobOverride), as when a controller takes over,
  // so it starts under the insert. One whose job the insert gave already (its
  // intent's, or its duty's drug step's Ingest) keeps it, as the game's
  // tracker keeps a job its tree gave until a cause re-thinks it: the
  // Ingest's first toil has taken the dose out of the inventory, so a re-think
  // would find no drug, and ShouldStartJobFromThinkTree would start the
  // intent's wait over the Ingest, whose cleanup drops the dose.
  for (Member& member : members_) {
    if (can_decide(member) && !controller_.runs_insert_job(*member.pawn)) {
      check_for_job_override(world, ai, *member.pawn);
    }
  }
  rewards_.reset(world, episode_, team_factions_, config_.commitment_ticks);
  stats_ = EpisodeStats{};
  stats_.teams.resize(episode_.teams.size());
  for (const Member& member : members_) ++stats_.teams[static_cast<std::size_t>(member.team)].pawns;
  replay_.reset();
  observation_log_.reset();
  if (config_.record_replay) {
    replay_ = std::make_unique<ReplayRecorder>();
    replay_->begin(world, ai, *pack_, config_.scenario, instance_, episode_, schema().version);
  }
  if (config_.record_observations) {
    observation_log_ = std::make_unique<ObservationLog>();
    observation_log_->schema = schema_json(schema());
  }
  scheduler_.reset(static_cast<int>(members_.size()));
  hazards_.clear();
  path_failures_.clear();
  launched_.clear();
  pending_.clear();
  outcome_ = Outcome{};
  outcome_.teams.assign(episode_.teams.size(), TeamResult::Undecided);
  last_activity_tick_ = episode_.start_tick;
  result_ = StepResult{};
  sim_->set_tap(tap_.get());
  refresh_episode();
  collect_due();
  run(out, 0);
  return result_;
}

const StepResult& Env::step(std::span<const Action> actions, const DecisionBuffers& out, int max_ticks) {
  if (sim_ == nullptr) throw std::logic_error("Env::step before reset");
  if (outcome_.state != EpisodeState::Running) throw std::logic_error("Env::step after the episode ended");
  check_buffers(out);
  std::size_t requests = 0;
  for (const Pending& p : pending_) requests += p.slot >= 0 ? 1 : 0;
  if (actions.size() != requests) {
    throw std::invalid_argument("Env::step got " + std::to_string(actions.size()) + " actions for " +
                                std::to_string(requests) + " decisions");
  }
  // Every action is checked against its mask before anything changes, so a
  // refused step leaves the pending decisions and the last result as they
  // were.
  std::size_t next = 0;
  for (const Pending& p : pending_) {
    if (p.slot >= 0) static_cast<void>(builders_[static_cast<std::size_t>(p.slot)].resolve(actions[next++]));
  }
  result_.decisions.clear();
  result_.rewards.clear();
  result_.became_inactive.clear();
  result_.became_active.clear();
  result_.decision_events.clear();
  result_.command_errors.clear();
  result_.ticks_run = 0;
  apply_round(actions);
  run(out, max_ticks);
  return result_;
}

void Env::run(const DecisionBuffers& out, int max_ticks) {
  World& world = sim_->world();
  while (true) {
    bool waiting = false;
    while (outcome_.state == EpisodeState::Running && next_round(out)) {
      if (!result_.decisions.empty()) {
        waiting = true;
        break;
      }
      apply_round({});
    }
    if (waiting || outcome_.state != EpisodeState::Running || result_.ticks_run >= max_ticks) break;
    sim_->tick();
    ++result_.ticks_run;
    after_tick();
    if (outcome_.state != EpisodeState::Running) break;
    collect_due();
  }
  result_.tick = world.tick();
  result_.outcome = outcome_;
  if (replay_ != nullptr) {
    replay_->rewards(rewards_.events());
    replay_->finish(outcome_);
  }
  result_.rewards.insert(result_.rewards.end(), rewards_.events().begin(), rewards_.events().end());
  rewards_.events().clear();
}

void Env::refresh_manning(Member& member) {
  Pawn& pawn = *member.pawn;
  if (pawn.ai.intent.kind != IntentKind::ManTurret) {
    member.mount = kNoThing;
    return;
  }
  World& world = sim_->world();
  Building& turret = *as_building(*pawn.ai.intent.target.thing);
  const ControlEntry& entry = *table_.find(pawn.id);
  const bool reloading = turret_crew_reloading(world, pawn, turret);
  if (turret.turret->last_shot_tick == world.tick()) notify(member.index, DecisionEvent::TurretFired);
  if (entry.intent_failed || !can_crew_turret(world, pawn, turret) ||
      (!reloading && !turret_has_supply(world, pawn, turret))) {
    controller_.set_intent(world, sim_->ai(), pawn, {IntentKind::Idle, {}, {}});
    episode_.teams[static_cast<std::size_t>(member.team)].participants[static_cast<std::size_t>(member.participant)]
        .intent_tick = entry.intent_tick;
    notify(member.index, DecisionEvent::TurretLost);
    member.mount = kNoThing;
    return;
  }
  const bool same_mount = member.mount == turret.id;
  const bool threatened = turret_crew_threatened(world, pawn, turret);
  if (reloading && (!same_mount || !member.mount_reloading)) notify(member.index, DecisionEvent::TurretReloading);
  if (threatened && (!same_mount || !member.mount_threatened)) notify(member.index, DecisionEvent::TurretThreat);
  if (same_mount && turret.hit_points < member.mount_hp) notify(member.index, DecisionEvent::TurretDamaged);
  member.mount = turret.id;
  member.mount_hp = turret.hit_points;
  member.mount_reloading = reloading;
  member.mount_threatened = threatened;
}

void Env::after_tick() {
  World& world = sim_->world();
  AiContext& ai = sim_->ai();
  const int tick = world.tick();
  for (const int m : path_failures_) {
    Member& member = members_[static_cast<std::size_t>(m)];
    const ControlEntry* entry = table_.find(member.pawn->id);
    const PawnIntent& intent = member.pawn->ai.intent;
    const bool walks = intent.kind == IntentKind::Move ||
                       (intent.kind == IntentKind::Attack && combat::verb_is_melee(*member.pawn, intent.verb));
    if (entry != nullptr && ((entry->intent_job >= 0 && walks) || intent.kind == IntentKind::ManTurret)) {
      controller_.fail_intent(world, ai, *member.pawn);
    }
  }
  path_failures_.clear();
  note_incoming_fire();

  std::vector<std::pair<int, bool>> cooling;
  for (Member& member : members_) {
    Pawn& pawn = *member.pawn;
    const bool active = participant_active(pawn);
    const bool now_stunned = pawn.combat.stunner.stunned();
    if (active != member.active) {
      member.active = active;
      (active ? result_.became_active : result_.became_inactive).push_back(pawn.id);
      if (active) {
        if (pawn.spawned && !now_stunned) notify(member.index, DecisionEvent::GotUp);
      } else {
        scheduler_.drop_events(member.index);
      }
    } else if (active && pawn.spawned && member.stunned && !now_stunned) {
      notify(member.index, DecisionEvent::GotUp);
    }
    member.stunned = active && pawn.spawned && now_stunned;
    if (!member.external()) continue;
    if (!active) {
      if (pawn.ai.intent.kind == IntentKind::ManTurret) controller_.release(world, ai, pawn);
      continue;
    }
    ControlEntry& entry = *table_.find(pawn.id);
    if (!duty_control(world, pawn, entry).controlled) {
      if (pawn.ai.intent.kind != IntentKind::Native) controller_.release(world, ai, pawn);
      scheduler_.drop_events(member.index);
      continue;
    }
    const PawnIntent& intent = pawn.ai.intent;
    if (intent.kind == IntentKind::Attack && !entry.intent_failed) {
      const Thing* target = intent.target.thing;
      if (target && !attack_target_available(world, *target)) {
        controller_.fail_intent(world, ai, pawn);
        notify(member.index, DecisionEvent::TargetDown);
      }
    }
    if (entry.supports_manning) refresh_manning(member);
    if (schema().holds(12)) {
      const bool gear = on_gear_job(pawn);
      if (member.gear && !gear) notify(member.index, DecisionEvent::GearDone);
      member.gear = gear;
    }
    if (entry.intent_failed && !entry.failure_noticed) {
      entry.failure_noticed = true;
      notify(member.index, DecisionEvent::IntentFailed);
    }
    const std::size_t effects = effect_signature(pawn);
    if (effects != member.effects) {
      member.effects = effects;
      notify(member.index, DecisionEvent::EffectChanged);
    }
    {
      cooling_abilities(pawn, schema().usables(), cooling);
      bool ready = false;
      for (const auto& [id, cools] : cooling) {
        const auto was = std::ranges::find(member.cooling, id, &std::pair<int, bool>::first);
        ready = ready || (!cools && was != member.cooling.end() && was->second);
      }
      member.cooling.swap(cooling);
      if (ready) notify(member.index, DecisionEvent::AbilityReady);
    }
    entry.intent_job = controller_.runs_intent_job(pawn) ? pawn.ai.cur_job->load_id : -1;
  }

  for (auto it = hazards_.begin(); it != hazards_.end();) {
    const Thing* exploder = world.find(it->first);
    if (exploder == nullptr || exploder->destroyed || !exploder->spawned) {
      it = hazards_.erase(it);
      continue;
    }
    const float reach = hazard_radius(*exploder) + static_cast<float>(kHazardNearCells);
    for (Member& member : members_) {
      if (!member.external() || !member.active || std::ranges::find(it->second, member.index) != it->second.end()) {
        continue;
      }
      if (member.pawn->position.in_hor_dist_of(exploder->position, reach)) {
        it->second.push_back(member.index);
        notify(member.index, DecisionEvent::Hazard);
      }
    }
    ++it;
  }

  for (const auto& lord : ai.lords) {
    if (const LordToil* toil = lord->cur_lord_toil(); toil != nullptr && toil->class_name() == "LordToil_Stage") {
      note_activity(tick);
    }
    if (lord->last_transition.tick != tick) continue;
    for (const Pawn* pawn : lord->owned_pawns) {
      if (const int m = member_of(pawn->id); m >= 0) notify(m, DecisionEvent::PlanChanged);
    }
  }

  for (const Member& member : members_) {
    stats_.teams[static_cast<std::size_t>(member.team)].active_pawn_ticks += member.active ? 1 : 0;
    if (member.active && is_active_tactical_job(*member.pawn)) note_activity(tick);
  }
  if (replay_ != nullptr) replay_->after_tick(world, ai);

  refresh_episode();
  const bool inactive_timeout =
      config_.inactivity_timeout_ticks > 0 && tick - last_activity_tick_ >= config_.inactivity_timeout_ticks;
  Outcome outcome = judge_outcome(world, ai, episode_, team_lords_, inactive_timeout);
  if (outcome.state == EpisodeState::Running && config_.truncate_after_ticks > 0 &&
      tick - episode_.start_tick >= config_.truncate_after_ticks) {
    outcome.state = EpisodeState::Truncated;
    outcome.reason = EndReason::Truncated;
    outcome.end_tick = tick;
  }
  if (outcome.state != EpisodeState::Running) end_episode(outcome);
}

void Env::end_episode(const Outcome& outcome) {
  outcome_ = outcome;
  if (outcome.state == EpisodeState::Terminated) rewards_.outcome(outcome);
  pending_.clear();
  for (std::vector<int>& due : due_) due.clear();
}

void Env::note_activity(int tick) {
  if (tick > last_activity_tick_) last_activity_tick_ = tick;
}

void Env::collect_due() {
  const World& world = sim_->world();
  const int tick = world.tick();
  due_.assign(episode_.teams.size(), {});
  due_pos_.assign(episode_.teams.size(), 0);
  for (const Member& member : members_) {
    // A pawn suiting up decides on events alone (decision.hpp).
    const int floor = member.gear ? std::numeric_limits<int>::max() : member.tier.decision_floor_ticks;
    if (can_decide(member) && scheduler_.due(member.index, tick, floor)) {
      due_[static_cast<std::size_t>(member.team)].push_back(member.index);
    }
  }
  for (std::size_t t = 0; t < due_.size(); ++t) shuffle_turn_order(world, static_cast<int>(t), due_[t]);
}

bool Env::next_round(const DecisionBuffers& out) {
  World& world = sim_->world();
  const int tick = world.tick();
  const ObservationSchema& s = schema();
  pending_.clear();
  // The round's observations and bot choices read one world state, as an
  // observer.
  const ObservationCache::StatScope stats(cache(), world);
  const World::ObserverReads observer(world);
  for (std::size_t t = 0; t < due_.size(); ++t) {
    while (due_pos_[t] < due_[t].size()) {
      Member& member = members_[static_cast<std::size_t>(due_[t][due_pos_[t]++])];
      if (!can_decide(member)) continue;
      if (const int event_tick = scheduler_.decided(member.index, tick); event_tick >= 0) {
        TeamStats& team = stats_.teams[t];
        ++team.reactions;
        team.reaction_ticks += tick - event_tick;
      }
      Participant& participant =
          episode_.teams[t].participants[static_cast<std::size_t>(member.participant)];
      const ControlEntry& entry = *table_.find(member.pawn->id);
      participant.allowed_area = duty_control(world, *member.pawn, entry).allowed_area;
      Pending pending;
      pending.member = member.index;
      if (member.controller == ControllerKind::Bot) {
        BotSenses senses(world, episode_, instance_, entry, *member.pawn, cache());
        const auto mount = s.holds(10) && episode_.teams[t].role == TeamRole::Defender
                               ? defend_with_turret(world, *member.pawn, participant) : std::nullopt;
        pending.bot_choice = mount ? *mount : member.bot->decide(senses);
      } else {
        const int slot = team_slot_[t];
        const auto at = [slot](std::size_t per_slot) { return static_cast<std::size_t>(slot) * per_slot; };
        const std::size_t fs = static_cast<std::size_t>(s.feature_size);
        const std::size_t ts = static_cast<std::size_t>(s.token_mask_size);
        const std::size_t as = static_cast<std::size_t>(s.action_mask_size);
        const ObservationBuffers buffers{out.features.subspan(at(fs), fs), out.token_mask.subspan(at(ts), ts),
                                         out.action_mask.subspan(at(as), as)};
        builders_[static_cast<std::size_t>(slot)].build(world, episode_, *member.pawn, buffers, cache(), &s);
        if (observation_log_ != nullptr) {
          pending.record = static_cast<int>(observation_log_->records.size());
          observation_log_->records.push_back(
              observation_record(s, tick, member.pawn->id, static_cast<int>(t), buffers));
        }
        pending.slot = slot;
        result_.decisions.push_back(DecisionRequest{member.pawn->id, static_cast<int>(t), slot});
      }
      pending_.push_back(std::move(pending));
      break;
    }
  }
  return !pending_.empty();
}

void Env::set_recording(bool replay, bool observations) {
  config_.record_replay = replay;
  config_.record_observations = observations;
}

void Env::count_damage(const World& world, const Thing& victim, const DamageInfo& dinfo, float total) {
  // Hostility between the teams' factions, so damage from a fallen pawn's
  // fire or grenade still counts.
  const int v = member_of(victim.id);
  const int i = dinfo.instigator != nullptr ? member_of(dinfo.instigator->id) : -1;
  if (v < 0 || i < 0) return;
  const std::size_t from = static_cast<std::size_t>(members_[static_cast<std::size_t>(i)].team);
  const std::size_t to = static_cast<std::size_t>(members_[static_cast<std::size_t>(v)].team);
  const bool hostile =
      hostile_to(world.find_faction(team_factions_[from]), world.find_faction(team_factions_[to])) ||
      (dinfo.instigator != nullptr && hostile_to(world, *dinfo.instigator, victim));
  if (from == to || !hostile) {
    return;
  }
  stats_.teams[from].damage_dealt += total;
  stats_.teams[to].damage_taken += total;
}

ResolvedAction Env::resolve(int slot, const Action& action) const {
  if (slot < 0 || slot >= slots_) {
    throw std::invalid_argument("Env::resolve: slot " + std::to_string(slot) + " outside the " +
                                std::to_string(slots_) + " decision slots");
  }
  return builders_[static_cast<std::size_t>(slot)].resolve(action);
}

void Env::observe(ThingId pawn, const ObservationBuffers& out) {
  if (sim_ == nullptr) throw std::logic_error("Env::observe before reset");
  const int m = member_of(pawn);
  if (m < 0) throw std::invalid_argument("pawn " + std::to_string(pawn) + " takes no part in the episode");
  Member& member = members_[static_cast<std::size_t>(m)];
  if (!member.pawn->spawned) throw std::invalid_argument("pawn " + std::to_string(pawn) + " is not on the map");
  World& world = sim_->world();
  episode_.teams[static_cast<std::size_t>(member.team)].participants[static_cast<std::size_t>(member.participant)]
      .allowed_area = duty_control(world, *member.pawn, *table_.find(pawn)).allowed_area;
  const ObservationCache::StatScope stats(cache(), world);
  const World::ObserverReads observer(world);
  observer_.build(world, episode_, *member.pawn, out, cache(), &schema());
}

void Env::apply_round(std::span<const Action> actions) {
  World& world = sim_->world();
  // step checked every policy action against its mask.
  std::vector<std::optional<PawnIntent>> intents;
  // The aim mode a policy's Attack sets under Combat Extended.
  std::vector<std::optional<AimMode>> aim_modes;
  std::vector<std::optional<ResolvedAction>> uses;
  std::vector<bool> continued;
  std::vector<std::optional<Action>> given;
  std::vector<std::optional<ReplayCandidate>> picked;
  std::vector<std::optional<ReplayUse>> picked_uses;
  picked_uses.reserve(pending_.size());
  intents.reserve(pending_.size());
  aim_modes.reserve(pending_.size());
  uses.reserve(pending_.size());
  continued.reserve(pending_.size());
  given.reserve(pending_.size());
  picked.reserve(pending_.size());
  std::size_t next = 0;
  for (const Pending& p : pending_) {
    if (p.slot < 0) {
      const BotChoice& choice = p.bot_choice;
      intents.push_back(choice.intent);
      aim_modes.push_back(choice.aim_mode);
      if (choice.use) {
        ResolvedAction use;
        use.kind = ActionKind::UseAbility;
        use.usable = choice.use->usable;
        use.target = choice.use->target;
        use.destination = choice.use->destination;
        uses.emplace_back(use);
      } else {
        uses.emplace_back();
      }
      continued.push_back(!choice.intent && !choice.use);
      given.emplace_back();
      picked.emplace_back();
      picked_uses.push_back(replay_ != nullptr && choice.use
                                ? std::optional<ReplayUse>(bot_use(
                                      world, *members_[static_cast<std::size_t>(p.member)].pawn, *choice.use))
                                : std::nullopt);
      continue;
    }
    const ObservationBuilder& builder = builders_[static_cast<std::size_t>(p.slot)];
    const Action action = actions[next++];
    picked.push_back(replay_ != nullptr && action.kind == ActionKind::Move
                         ? std::optional<ReplayCandidate>(picked_candidate(builder, action.argument))
                         : std::nullopt);
    const Member& member = members_[static_cast<std::size_t>(p.member)];
    const float noise = member.tier.execution_noise;
    const Action chosen = apply_execution_noise(world, member.pawn->id, noise, builder.mask(), action);
    given.emplace_back(action);
    if (p.record >= 0) {
      ObservationRecord& record = observation_log_->records[static_cast<std::size_t>(p.record)];
      record.action = action;
      record.executed = chosen;
    }
    const ResolvedAction resolved = builder.resolve(chosen);
    uses.push_back(resolved.kind == ActionKind::UseAbility ? std::optional<ResolvedAction>(resolved) : std::nullopt);
    picked_uses.push_back(replay_ != nullptr && resolved.kind == ActionKind::UseAbility
                              ? std::optional<ReplayUse>(picked_use(builder, *member.pawn, chosen.argument, resolved))
                              : std::nullopt);
    continued.push_back(resolved.kind == ActionKind::Continue);
    aim_modes.push_back(resolved.aim_mode);
    switch (resolved.kind) {
      case ActionKind::Continue:
      case ActionKind::UseAbility:
        intents.emplace_back();
        break;
      case ActionKind::Idle:
        if (member.pawn->ai.intent.kind == IntentKind::ManTurret) intents.emplace_back();
        else intents.push_back(PawnIntent{IntentKind::Idle, LocalTarget::invalid(), VerbRef{}});
        break;
      case ActionKind::Move:
        intents.push_back(PawnIntent{IntentKind::Move, LocalTarget(resolved.cell), VerbRef{}});
        break;
      case ActionKind::Attack:
        intents.push_back(PawnIntent{IntentKind::Attack, resolved.target, resolved.verb});
        break;
    }
  }
  for (std::size_t i = 0; i < pending_.size(); ++i) {
    Member& member = members_[static_cast<std::size_t>(pending_[i].member)];
    TeamStats& team = stats_.teams[static_cast<std::size_t>(member.team)];
    ++team.decisions;
    team.continues += continued[i] ? 1 : 0;
    if (replay_ != nullptr) {
      replay_->decision(world, *member.pawn, pending_[i].slot >= 0, given[i], std::move(picked[i]),
                        std::move(picked_uses[i]), intents[i]);
    }
    if (intents[i]) {
      run_command(member, intent_kind_name(intents[i]->kind),
                  [&] { apply_intent(member, *intents[i], pending_[i].slot >= 0, aim_modes[i]); });
    }
    if (uses[i]) {
      note_activity(world.tick());
      // The use may act at once (a cast without warmup), outside any tick:
      // the observation cache's per-state partition no longer holds.
      const PawnIntent before = member.pawn->ai.intent;
      const ControlEntry& entry = *table_.find(member.pawn->id);
      const int last_change = entry.intent_tick;
      run_command(member, usable_kind_name(uses[i]->usable.kind), [&] {
        const ResolvedAction& use = *uses[i];
        use_usable(world, sim_->ai(), *member.pawn, use.usable, use.target, use.destination, &controller_);
      });
      // A gear job that ends before the next tick's check still wakes it.
      const UsableKind kind = uses[i]->usable.kind;
      member.gear = member.gear || kind == UsableKind::WearApparel || kind == UsableKind::UseOutfitStand;
      if (entry.supports_manning && !same_intent(before, member.pawn->ai.intent)) {
        ++team.intent_changes;
        rewards_.intent_changed(world.tick(), member.pawn->id, last_change);
        episode_.teams[static_cast<std::size_t>(member.team)].participants[static_cast<std::size_t>(member.participant)]
            .intent_tick = entry.intent_tick;
      }
      cache_.invalidate();
    }
  }
  pending_.clear();
  // Under Combat Extended a cast that starts between two rounds of a tick may
  // unload, reload or switch the caster's gear and set its gun's modes
  // (Harmony_Verb_TryStartCastOn and the tactical checks), which no event the
  // tap hears reports: the next round's reads start afresh.
  if (world.ruleset() == Ruleset::CombatExtended) cache_.invalidate();
  if (replay_ != nullptr) replay_->after_decisions(world);
}

void Env::run_command(const Member& member, std::string_view command, const std::function<void()>& apply) {
  // A command that raises the game's NullReferenceException is what the
  // game's UI logs when it escapes a player's command: what the command did
  // stays, and the game goes on. The sim's own exceptions propagate.
  try {
    apply();
  } catch (const GameNullReference& error) {
    World& world = sim_->world();
    CommandError record{world.tick(), member.pawn->id, std::string(command), error.what()};
    if (replay_ != nullptr) replay_->command_error(world, record.pawn, record.command, record.exception);
    result_.command_errors.push_back(std::move(record));
    // It can have changed the world outside a tick (a pawn killed as its
    // stance was cancelled).
    cache_.invalidate();
  }
}

void Env::apply_intent(Member& member, const PawnIntent& intent, bool policy, std::optional<AimMode> aim_mode) {
  World& world = sim_->world();
  Pawn& pawn = *member.pawn;
  ControlEntry& entry = *table_.find(pawn.id);
  if (pawn.ai.intent.kind == IntentKind::ManTurret && intent.kind == IntentKind::Idle) return;
  const bool changed = !same_intent(pawn.ai.intent, intent) || entry.intent_failed;
  if (policy && changed && pawn.ai.intent.kind != IntentKind::ManTurret) {
    const int min_switch = member.tier.min_switch_ticks;
    if (switch_refused(min_switch, entry.intent_tick, world.tick())) return;
  }
  // The Attack's aim mode, set on the gun as the player's CompFireModes gizmo
  // sets it (AI_Utility.TrySetAimMode): the attack job reads it at its next
  // shot, so a mode changed on the same target keeps the job. A gun without
  // the comp fires snapshots and has no mode to set.
  if (aim_mode) {
    Thing* gun = world.find(intent.verb.owner);
    if (gun != nullptr && gun->fire_modes.has_value()) combat::ce::try_set_aim_mode(*gun, *aim_mode);
  }
  const int last_change = entry.intent_tick;
  const bool changed_intent = controller_.set_intent(world, sim_->ai(), pawn, intent);
  // A new order ends a gear job, as a player's order ends a Wear or a swap
  // (Pawn_JobTracker.TryTakeOrderedJob); only Continue keeps it.
  if (on_gear_job(pawn)) {
    end_current_job(world, sim_->ai(), pawn, JobCondition::InterruptForced);
    entry.intent_job = controller_.runs_intent_job(pawn) ? pawn.ai.cur_job->load_id : -1;
  }
  if (!changed_intent) return;
  ++stats_.teams[static_cast<std::size_t>(member.team)].intent_changes;
  rewards_.intent_changed(world.tick(), pawn.id, last_change);
  episode_.teams[static_cast<std::size_t>(member.team)].participants[static_cast<std::size_t>(member.participant)]
      .intent_tick = entry.intent_tick;
  entry.intent_job = controller_.runs_intent_job(pawn) ? pawn.ai.cur_job->load_id : -1;
}

}  // namespace rwsim::env
