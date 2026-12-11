// Combat Extended's scripted anchors (bots.hpp; SIM-COMBAT-EXTENDED-PLAYBOOK
// Milestone C item 4): ce_embrasure_defender and ce_suppress_flanker. They act
// through the action law a schema v3_ce policy has, each action checked by
// BotSenses: an Attack in one of the four verb slots (which sets the gun's aim
// mode), a Move, and Use ability's Reload, SwitchAmmo and packs. They read
// Combat Extended's state the observation shows (the magazine, suppression
// and hunkering, the cover around a cell, embrasures) through the env's CE
// reads, which change nothing.

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "bot_moves.hpp"
#include "ce_features.hpp"
#include "rwsim/combat/ce_ammo.hpp"
#include "rwsim/combat/ce_collision.hpp"
#include "rwsim/combat/ce_fire_modes.hpp"
#include "rwsim/combat/ce_shooting.hpp"
#include "rwsim/combat/ce_suppression.hpp"
#include "rwsim/combat/combat.hpp"
#include "rwsim/data/thing_defs.hpp"
#include "rwsim/scenario/scenario.hpp"
#include "rwsim/world/gen_grid.hpp"
#include "rwsim/world/map.hpp"

namespace rwsim::env::bot_moves {

namespace {

// ---- Combat Extended reads ---------------------------------------------------------

// The pawn's primary gun with CompAmmoUser and a magazine (the ammunition
// system on), else null.
const Thing* magazine_gun(const World& world, const Pawn& pawn) {
  const Thing* gun = primary(pawn);
  if (gun == nullptr || !combat::ce::has_ammo_user(*gun) || !combat::ce::use_ammo(*gun)) return nullptr;
  return combat::ce::has_magazine(world, *gun) ? gun : nullptr;
}

// CompAmmoUser.CurMagCount over MagSize; 1 for a pawn without a magazine.
float magazine_share(const World& world, const Pawn& pawn) {
  const Thing* gun = magazine_gun(world, pawn);
  if (gun == nullptr) return 1.0f;
  const int size = combat::ce::mag_size(world, *gun);
  return size > 0 ? static_cast<float>(combat::ce::cur_mag_count(*gun)) / static_cast<float>(size) : 1.0f;
}

// The pawn's first usable of the kind, in usable_things order; null for none.
const Usable* usable_of(BotSenses& s, UsableKind kind) {
  for (const Usable& usable : s.usables()) {
    if (usable.kind == kind) return &usable;
  }
  return nullptr;
}

// The suppression the observation shows (currentSuppression over
// SuppressionThreshold) and whether the pawn hunkers.
detail::CePawnFeatures ce_state(const World& world, const Pawn& pawn) { return detail::ce_pawn_features(world, pawn); }

// The primary verb's round leaves blind smoke where it bursts (a smoke
// grenade): its projectile's postExplosionGasType.
bool throws_smoke(const BotSenses& s) {
  const VerbSlot& verb = s.context().verbs[kVerbSlotPrimary];
  const ThingDef* projectile = verb.present ? verb.info.projectile : nullptr;
  return projectile != nullptr && projectile->projectile &&
         projectile->projectile->post_explosion_gas_type == GasType::BlindSmoke;
}

// The pawn's primary verb throws blind smoke (a smoke grenade).
bool smoke_thrower(World& world, const Pawn& pawn) {
  const std::optional<VerbRef> verb = primary_weapon_verb(world, pawn);
  if (!verb) return false;
  const std::optional<combat::VerbInfo> info = combat::verb_info(world, pawn, *verb, LocalTarget::invalid());
  return info && info->projectile != nullptr && info->projectile->projectile &&
         info->projectile->projectile->post_explosion_gas_type == GasType::BlindSmoke;
}

// The primary verb throws a blast that harms (a frag grenade, a launcher):
// an explosion radius and no smoke.
bool throws_blast(const BotSenses& s) {
  const VerbSlot& verb = s.context().verbs[kVerbSlotPrimary];
  const ThingDef* projectile = verb.present ? verb.info.projectile : nullptr;
  return projectile != nullptr && projectile->projectile && projectile->projectile->explosion_radius > 0.0f &&
         !throws_smoke(s);
}

// Blind smoke lies on the cell (GasGrid).
bool smoked(const BotSenses& s, Cell cell) { return s.context().map().gas_grid().any_gas(cell, GasType::BlindSmoke); }

// The ways a pawn fires at a target, in the order it tries them: an aimed
// shot first, or within kSnapRange a snapshot first (the aim
// Verb_ShootCE.WarmupComplete adds, Lerp(30, 240, distance / 100) ticks,
// outlasts a close enemy's shot); then the gun's other modes.
constexpr std::array<int, 3> kAimedFirst = {kCeVerbSlotAimedShot, kCeVerbSlotSnapshot, kCeVerbSlotSuppressFire};
constexpr std::array<int, 3> kSnapFirst = {kCeVerbSlotSnapshot, kCeVerbSlotAimedShot, kCeVerbSlotSuppressFire};
constexpr std::array<int, 3> kSuppressFirst = {kCeVerbSlotSuppressFire, kCeVerbSlotSnapshot, kCeVerbSlotAimedShot};
constexpr float kSnapRange = 10.0f;

// The pawn's attack on the target in the first of the slots that is legal.
std::optional<BotChoice> ce_shoot(BotSenses& s, LocalTarget target, std::span<const int> slots) {
  for (const int slot : slots) {
    if (std::optional<BotChoice> attack = s.ce_attack(target, slot)) return attack;
  }
  return std::nullopt;
}

// An aimed shot at the target, or a snapshot when it stands close.
std::optional<BotChoice> aimed_or_snap(BotSenses& s, Thing& target) {
  const bool close = distance(s.pawn().position, target.position) <= kSnapRange;
  const std::span<const int> slots = close ? std::span<const int>(kSnapFirst) : std::span<const int>(kAimedFirst);
  return ce_shoot(s, LocalTarget(&target), slots);
}

// A thrown blast at the cell row with the most enemies in its blast and no
// ally, else none.
std::optional<BotChoice> throw_blast(BotSenses& s) {
  const CellTarget* best = nullptr;
  for (const CellTarget& row : s.targets().cells) {
    if (row.allies_in_blast > 0 || row.enemies_in_blast == 0) continue;
    if (best == nullptr || row.enemies_in_blast > best->enemies_in_blast) best = &row;
  }
  if (best == nullptr) return std::nullopt;
  return s.ce_attack(LocalTarget(best->cell), kCeVerbSlotSnapshot);
}

// A carried round must pass this much more of the target's armor than the
// selected one to be worth its reload.
constexpr float kBetterRound = 0.1f;

// The SwitchAmmo to the carried round that penetrates the target's sharp
// armor best (ArmorUtilityCE.TryPenetrateArmor's share over its armor cache,
// detail::ce_damage_share), when it beats the selected round's share by
// kBetterRound; none otherwise. Against soft targets every round passes
// whole and the selected one stays.
std::optional<BotChoice> better_round(BotSenses& s, const Pawn& target) {
  const Usable* reload = usable_of(s, UsableKind::Reload);
  World& world = s.world();
  Pawn& pawn = s.pawn();
  if (reload == nullptr) return std::nullopt;
  const detail::Armor armor = detail::armor_of(world, target);
  const auto share = [&](const Usable& usable) {
    const float penetration = usable_mechanics(world, pawn, usable).round_penetration.sharp;
    return detail::ce_damage_share(armor.ce_sharp, penetration, true, false);
  };
  const float current = share(*reload);
  const Usable* best = nullptr;
  float best_share = current + kBetterRound;
  for (const Usable& usable : s.usables()) {
    if (usable.kind != UsableKind::SwitchAmmo) continue;
    const float candidate = share(usable);
    if (candidate > best_share) {
      best = &usable;
      best_share = candidate;
    }
  }
  return best != nullptr ? s.use(*best, LocalTarget(&pawn)) : std::nullopt;
}

// The cover a crouch on the cell rises behind (CollisionVertical's highest
// partial cover among its eight neighbours), with an embrasure counted as
// the best.
float crouch_cover(const BotSenses& s, Cell cell) {
  const Map& map = s.context().map();
  if (detail::beside_embrasure(map, cell)) return 1.0f;
  return combat::ce::highest_partial_cover_around(*s.context().world, map, cell);
}

// No standing enemy sees the cell and CE's DangerTracker marks no danger on
// it (the candidate row's safe_reload_cell_flag).
bool hidden(const Candidate& row, const BotSenses& s) {
  return row.enemy_los == 0 && combat::ce::danger_at(*s.context().world, row.cell) <= 0.0f;
}

// Holds the cell: a Move to it, and on it Wait_Combat, which fires at
// targets of opportunity (JobDriver_Wait.CheckForAutoAttack) as a drafted
// pawn's wait does.
std::optional<PawnIntent> hold(BotSenses& s, Cell cell) { return s.move(cell); }

// The standing enemies of the context, nearest first.
std::vector<Pawn*> standing_enemies(const BotSenses& s) {
  std::vector<Pawn*> out;
  for (Pawn* enemy : s.context().enemies) {
    if (!standing(enemy)) break;
    out.push_back(enemy);
  }
  return out;
}

// ce_embrasure_defender.
class CeEmbrasureDefenderBot final : public Bot {
 public:
  std::string_view name() const override { return "ce_embrasure_defender"; }
  BotChoice decide(BotSenses& s) override {
    if (!assigned_) assign_posts(s);
    if (s.keeps_aiming()) return std::nullopt;
    if (s.nearest_enemy() == nullptr) return std::nullopt;
    Entry& e = entry_of(s);
    if (melee_only(s)) return guard(s, e);
    if (std::optional<BotChoice> reload = dip_and_reload(s, e)) return *reload;
    return defending_ ? hold_post(s, e) : siege(s, e);
  }

 private:
  // A magazine below this share dips into hard cover to reload.
  static constexpr float kLowMagazine = 0.34f;
  // The longest walk to a hidden cell for a reload.
  static constexpr int kDipTicks = 120;
  // A besieging pawn in the open seeks a covered firing cell within this walk.
  static constexpr int kCoverWalkTicks = 150;
  // A pawn of a siege that has had no target for this long advances.
  static constexpr int kPatienceTicks = 900;

  struct Entry {
    ThingId pawn = kNoThing;
    Cell post = Cell::invalid();
    // The hidden cell a reload dip walks to.
    Cell dip = Cell::invalid();
    // The last tick the pawn had a shot from where it stood.
    int engaged_tick = 0;
  };

  Entry& entry_of(BotSenses& s) {
    const Pawn& pawn = s.pawn();
    const auto found = std::ranges::find_if(entries_, [&](const Entry& e) { return e.pawn == pawn.id; });
    if (found != entries_.end()) return *found;
    const scenario::PawnInstance* instance = s.instance().pawn(pawn.id);
    entries_.push_back({pawn.id, instance != nullptr ? instance->start.cell : pawn.position, Cell::invalid(),
                        s.world().tick()});
    return entries_.back();
  }

  bool inside(Cell c) const { return std::ranges::find(zone_, c) != zone_.end(); }

  // Defending a base (a defender team whose layout names its cells): each
  // ranged pawn's post is the free post nearest its start cell, the zone's
  // cells beside an embrasure first, then those beside other partial cover
  // (sandbags, barricades), else its start cell.
  void assign_posts(BotSenses& s) {
    assigned_ = true;
    const scenario::ArenaLayout& layout = s.instance().layout;
    defending_ = s.context().team->role == TeamRole::Defender && !layout.defender_zone.empty();
    if (!defending_) return;
    zone_ = layout.defender_zone;
    const Map& map = s.context().map();
    std::vector<Cell> embrasure_posts;
    std::vector<Cell> cover_posts;
    for (const Cell c : zone_) {
      if (!gen_grid::standable(c, map)) continue;
      if (detail::beside_embrasure(map, c)) {
        embrasure_posts.push_back(c);
      } else if (combat::ce::highest_partial_cover_around(s.world(), map, c) > 0.0f) {
        cover_posts.push_back(c);
      }
    }
    const Team& team = s.episode().teams[static_cast<std::size_t>(s.entry().team)];
    std::vector<Cell> taken;
    for (const Participant& participant : team.participants) {
      const scenario::PawnInstance* instance = s.instance().pawn(participant.pawn);
      const Thing* thing = s.world().find(participant.pawn);
      const Pawn* mate = thing != nullptr ? as_pawn(*thing) : nullptr;
      if (instance == nullptr || mate == nullptr) continue;
      const Thing* weapon = primary(*mate);
      Cell post = instance->start.cell;
      if (weapon != nullptr && weapon->def->is_ranged_weapon()) {
        for (const std::vector<Cell>* list : {&embrasure_posts, &cover_posts}) {
          const Cell* best = nullptr;
          for (const Cell& c : *list) {
            if (std::ranges::find(taken, c) != taken.end()) continue;
            if (best == nullptr || c.distance_to_squared(post) < best->distance_to_squared(post)) best = &c;
          }
          if (best != nullptr) {
            post = *best;
            break;
          }
        }
      }
      taken.push_back(post);
      entries_.push_back({participant.pawn, post, Cell::invalid(), s.world().tick()});
    }
  }

  // Dips into hard cover to reload: a magazine below kLowMagazine reloads
  // where the pawn stands when no enemy sees it or it crouches behind cover
  // (an embrasure, sandbags: CE's ReloadWeapon is a crouch job), else walks to
  // the nearest such candidate cell within kDipTicks, hidden ones first, and
  // reloads there; with none it fights on and reloads where it stands once
  // the magazine is empty.
  std::optional<BotChoice> dip_and_reload(BotSenses& s, Entry& e) {
    World& world = s.world();
    Pawn& pawn = s.pawn();
    const float share = magazine_share(world, pawn);
    if (share >= kLowMagazine) {
      e.dip = Cell::invalid();
      return std::nullopt;
    }
    const Usable* reload = usable_of(s, UsableKind::Reload);
    if (reload == nullptr) return std::nullopt;
    const std::vector<Candidate>& rows = s.candidates();
    const bool safe_here = (!rows.empty() && hidden(rows.front(), s)) || crouch_cover(s, pawn.position) > 0.0f;
    if (share <= 0.0f || safe_here) {
      e.dip = Cell::invalid();
      return s.use(*reload, LocalTarget(&pawn));
    }
    if (e.dip.is_valid() && e.dip != pawn.position && pawn.ai.intent.kind == IntentKind::Move &&
        pawn.ai.intent.target.cell_of() == e.dip) {
      return std::nullopt;
    }
    const Candidate* best = nullptr;
    bool best_hidden = false;
    for (std::size_t i = 1; i < rows.size(); ++i) {
      const Candidate& row = rows[i];
      if (row.reserved || row.travel_ticks > kDipTicks) continue;
      const bool unseen = hidden(row, s);
      if (!unseen && crouch_cover(s, row.cell) <= 0.0f) continue;
      if (best == nullptr || (unseen && !best_hidden) ||
          (unseen == best_hidden && row.travel_ticks < best->travel_ticks)) {
        best = &row;
        best_hidden = unseen;
      }
    }
    if (best == nullptr) return std::nullopt;
    std::optional<PawnIntent> move = s.move(best->cell);
    if (!move) return std::nullopt;
    e.dip = best->cell;
    return move;
  }

  // The enemy to fire at from where the pawn stands: of those its gun may
  // hit, the ones that can hit back first (ShotReport's threat), nearest
  // first; aimed, or snapped within kSnapRange.
  std::optional<BotChoice> fire(BotSenses& s) {
    if (throws_blast(s)) {
      if (std::optional<BotChoice> blast = throw_blast(s)) return blast;
    }
    std::optional<BotChoice> fallback;
    for (Pawn* enemy : standing_enemies(s)) {
      std::optional<BotChoice> shot = aimed_or_snap(s, *enemy);
      if (!shot) continue;
      if (threatens(s, *enemy)) return shot;
      if (!fallback) fallback = shot;
    }
    return fallback;
  }

  // On its post (or anywhere inside the base) the defender fires at what it
  // can hit, else holds the post, where Wait_Combat fires at targets of
  // opportunity in the aim mode its last Attack set. It does not leave the
  // post for one that sees the enemy: the walk along the base's inner walls
  // passes the embrasures the raid fires through, and the post it held is
  // the one the raid must cross.
  BotChoice hold_post(BotSenses& s, Entry& e) {
    Pawn& pawn = s.pawn();
    if (pawn.position == e.post || inside(pawn.position)) {
      if (std::optional<BotChoice> shot = fire(s)) {
        e.engaged_tick = s.world().tick();
        return *shot;
      }
    }
    return hold(s, e.post);
  }

  // Away from a base (a skirmish, a raid): a pawn standing behind cover (a
  // crouch there rises behind partial cover or an embrasure) fires from it;
  // one in the open takes the candidate cell within kCoverWalkTicks whose
  // crouch is covered and from which its gun hits a threat, best by the hit
  // chances both ways (CE's, the pawn crouched there), then fires; with no
  // such cell it fires from where it stands, else advances on the nearest
  // enemy (at once after kPatienceTicks without a shot).
  BotChoice siege(BotSenses& s, Entry& e) {
    Pawn& pawn = s.pawn();
    const int tick = s.world().tick();
    Pawn* nearest = s.nearest_enemy();
    const bool covered = crouch_cover(s, pawn.position) > 0.0f;
    std::optional<BotChoice> shot = fire(s);
    if (shot && covered) {
      e.engaged_tick = tick;
      return *shot;
    }
    if (FiringCells::heading(s, *nearest)) return std::nullopt;
    const auto score = [&](const Candidate& row) -> std::optional<float> {
      if (row.travel_ticks > kCoverWalkTicks || crouch_cover(s, row.cell) <= 0.0f) return std::nullopt;
      return row.my_hit_chance - 1.5f * row.their_hit_chance - static_cast<float>(row.travel_ticks) / 600.0f;
    };
    if (std::optional<PawnIntent> cell = firing_cells_.find(s, *nearest, score)) return cell;
    if (shot) {
      e.engaged_tick = tick;
      return *shot;
    }
    if (tick - e.engaged_tick < kPatienceTicks && covered) return hold(s, pawn.position);
    return advances_.advance(s, *nearest, 0.8f * s.main_range());
  }

  // A pawn without a gun guards: it strikes an enemy beside it, else holds
  // its post (its start cell), and away from a base it charges.
  BotChoice guard(BotSenses& s, const Entry& e) {
    Pawn& pawn = s.pawn();
    for (Pawn* enemy : standing_enemies(s)) {
      if (enemy->position.adjacent_to_8way(pawn.position)) {
        if (std::optional<BotChoice> blow = s.ce_attack(LocalTarget(enemy), kCeVerbSlotMelee)) return *blow;
      }
    }
    if (!defending_) return strike(s, *s.nearest_enemy());
    return hold(s, e.post);
  }

  bool assigned_ = false;
  bool defending_ = false;
  std::vector<Cell> zone_;
  std::vector<Entry> entries_;
  FiringCells firing_cells_;
  Advances advances_;
};

// ce_suppress_flanker.
class CeSuppressFlankerBot final : public Bot {
 public:
  std::string_view name() const override { return "ce_suppress_flanker"; }
  BotChoice decide(BotSenses& s) override {
    if (!assigned_) assign_roles(s);
    World& world = s.world();
    if (plan_tick_ < 0 || world.tick() - plan_tick_ >= kReplanTicks || live_pawn(world, focus_) == nullptr) plan(s);
    if (s.keeps_aiming()) return std::nullopt;
    Pawn* focus = live_pawn(world, focus_);
    if (focus == nullptr) return std::nullopt;
    if (melee_only(s)) return strike(s, *focus);
    const Role role = role_of(s.pawn().id);
    const Senses me = sense(s);
    // A pawn on its duty's Ingest holds the dose in its hands: a use would
    // start its job over the Ingest, whose cleanup drops the dose.
    if (s.pawn().carried == nullptr) {
      if (std::optional<BotChoice> reload = reload_now(s, me)) return *reload;
      if (std::optional<BotChoice> pop = pop_smoke(s, me)) return *pop;
      if (std::optional<BotChoice> use = use_ability(s, me, *focus)) return *use;
      if (role == Role::Flanker) {
        if (std::optional<BotChoice> round = better_round(s, *focus); round && me.quiet) return *round;
      }
    }
    if (role == Role::Smoke && throws_smoke(s)) return smoke(s, *focus);
    if (role == Role::Suppressor) return suppress(s, *focus);
    return flank(s, *focus);
  }

 private:
  enum class Role : std::uint8_t { Suppressor, Flanker, Smoke };

  // The team re-picks its focus at most this often while it stands.
  static constexpr int kReplanTicks = 30;
  // A new focus must score this much above the held one.
  static constexpr float kSwitchFactor = 1.5f;
  // A gun whose suppressive burst fires at least this many rounds lays down
  // suppressive fire (a machine gun).
  static constexpr int kSuppressorBurst = 8;
  // A burst expected to land fewer than this share of its rounds wastes them.
  static constexpr float kMinHit = 0.05f;
  // A cell where the threats' best burst hits under this share is cover.
  static constexpr float kExposed = 0.15f;
  // A covered firing cell is at most this walk away.
  static constexpr int kCoverWalkTicks = 120;
  // A flank cell is at most this walk away.
  static constexpr int kFlankWalkTicks = 240;
  // Below this share of its magazine a pawn reloads while no enemy can hit it.
  static constexpr float kLowMagazine = 0.4f;
  // A pawn this many cells nearer the focus than the team's median waits for
  // the others.
  static constexpr float kBallLead = 6.0f;
  // A smoke thrower out of the fight keeps this near a suppressor.
  static constexpr float kEscortRadius = 3.9f;
  // A bound in contact gains at least this many cells on the focus.
  static constexpr float kBoundGain = 2.0f;
  // A sprayed ability (a cone at a cell) waits while a teammate stands this
  // near the cell.
  static constexpr float kSprayAllyRadius = 4.9f;

  // What a pawn weighs for one decision: the enemies that can hit it where it
  // stands, with their bursts' hit chance at it (CE's estimate in their
  // guns' aim modes), and whether any aims at it.
  struct Senses {
    float worst_hit = 0.0f;
    bool aimed_at = false;
    // No enemy can hit the pawn and none aims at it.
    bool quiet = true;
  };

  Role role_of(ThingId pawn) const {
    for (const auto& [id, role] : roles_) {
      if (id == pawn) return role;
    }
    return Role::Flanker;
  }

  // The roles, once: a pawn whose gun's suppressive burst is a machine gun's
  // suppresses, one whose primary throws smoke smokes, the rest flank. A
  // team with no machine gun gives the role to its pawn with the largest
  // suppressive burst of at least two rounds, when it has a flanker besides.
  void assign_roles(BotSenses& s) {
    assigned_ = true;
    const scenario::ArenaLayout& layout = s.instance().layout;
    if (s.context().team->role == TeamRole::Defender) zone_ = layout.defender_zone;
    const Team& team = s.episode().teams[static_cast<std::size_t>(s.entry().team)];
    ThingId widest = kNoThing;
    int widest_burst = 1;
    for (const Participant& participant : team.participants) {
      Thing* thing = s.world().find(participant.pawn);
      Pawn* mate = thing != nullptr ? as_pawn(*thing) : nullptr;
      if (mate == nullptr) continue;
      const int burst = suppressive_burst(s.world(), *mate);
      Role role = Role::Flanker;
      if (burst >= kSuppressorBurst) {
        role = Role::Suppressor;
      } else if (smoke_thrower(s.world(), *mate)) {
        role = Role::Smoke;
      } else if (burst > widest_burst) {
        widest = mate->id;
        widest_burst = burst;
      }
      roles_.emplace_back(mate->id, role);
    }
    const bool any = std::ranges::any_of(roles_, [](const auto& r) { return r.second == Role::Suppressor; });
    if (!any && widest != kNoThing && roles_.size() >= 2) {
      for (auto& [id, role] : roles_) {
        if (id == widest) role = Role::Suppressor;
      }
    }
  }

  // The rounds a suppressive burst of the pawn's primary gun fires
  // (Verb_ShootCE.ShotsPerBurst in its fire mode); 0 without suppressive fire.
  static int suppressive_burst(World& world, const Pawn& pawn) {
    const std::optional<VerbRef> verb = primary_weapon_verb(world, pawn);
    const Thing* gun = primary(pawn);
    if (!verb || gun == nullptr || !gun->fire_modes.has_value()) return 0;
    const std::vector<AimMode> modes = combat::ce::available_aim_modes(*gun);
    if (std::ranges::find(modes, AimMode::SuppressFire) == modes.end()) return 0;
    return combat::ce::shots_per_burst(world, pawn, *verb);
  }

  // The share of a burst of the shooter's primary gun in the mode that hits
  // the target where both stand (combat::ce::burst_hit_chance); 0 without a
  // CE gun or a line.
  static float burst_hit(World& world, Pawn& shooter, Pawn& target, std::optional<AimMode> mode = std::nullopt) {
    const std::optional<combat::VerbInfo> verb = ranged_verb(world, shooter, LocalTarget(&target));
    if (!verb || !verb->properties->is_ce_launch_verb() ||
        !combat::can_hit_target_from(world, shooter, verb->ref, shooter.position, LocalTarget(&target))) {
      return 0.0f;
    }
    const AimMode aim = mode ? *mode : detail::current_aim_mode(world, verb->ref);
    return combat::ce::burst_hit_chance(world, shooter, verb->ref, aim, shooter.position, target, target.position,
                                        combat::ce::bounds_for(world, &target),
                                        combat::ce::collision_vertical(world, &target));
  }

  // The aim mode the pawn fires at a target at the distance: a snapshot
  // within kSnapRange (the aim Verb_ShootCE.WarmupComplete adds outlasts a
  // close enemy's shot), else an aimed shot; suppressive fire for the
  // suppressor.
  static AimMode mode_for(Role role, float d) {
    if (role == Role::Suppressor) return AimMode::SuppressFire;
    return d <= kSnapRange ? AimMode::Snapshot : AimMode::AimedShot;
  }

  // The enemy's damage per second with its primary ranged verb, else its
  // melee DPS.
  static float threat_of(World& world, const Pawn& enemy) {
    if (const std::optional<combat::VerbInfo> verb = ranged_verb(world, enemy, LocalTarget::invalid())) {
      return ranged_dps(*verb);
    }
    return detail::stat_value(world, enemy, "MeleeDPS");
  }

  Senses sense(BotSenses& s) const {
    Senses me;
    World& world = s.world();
    Pawn& pawn = s.pawn();
    for (Pawn* enemy : standing_enemies(s)) {
      const float hit = burst_hit(world, *enemy, pawn);
      me.worst_hit = std::max(me.worst_hit, hit);
      if (aiming_at(*enemy) == &pawn) me.aimed_at = true;
    }
    me.quiet = !me.aimed_at && me.worst_hit < kMinHit;
    return me;
  }

  // The team's focus: of the standing enemies, the one whose danger to the
  // team (its damage per second times its best burst at a teammate) times
  // the team's bursts at it, each over the hits of that teammate's attack
  // that down it (the env's down model, detail::shots_to_down: a pawn high
  // on go-juice takes ten times the hits), is highest; held until another
  // scores kSwitchFactor more. With nothing hit either way, the enemy
  // nearest the team (summed distance). The menace is the most dangerous.
  void plan(BotSenses& s) {
    World& world = s.world();
    plan_tick_ = world.tick();
    const std::vector<Pawn*> mates = standing_team(s);
    float best_score = 0.0f;
    float held_score = -1.0f;
    ThingId best = kNoThing;
    Pawn* nearest = nullptr;
    float nearest_gap = 0.0f;
    float worst_danger = 0.0f;
    menace_ = kNoThing;
    contact_ = false;
    danger_.clear();
    std::vector<detail::WeaponSummary> weapons;
    for (const Pawn* mate : mates) weapons.push_back(detail::weapon_summary(world, *mate));
    for (Pawn* enemy : standing_enemies(s)) {
      float reach = 0.0f;
      float fire = 0.0f;
      const detail::Armor armor = detail::armor_of(world, *enemy);
      for (std::size_t m = 0; m < mates.size(); ++m) {
        Pawn& mate = *mates[m];
        reach = std::max(reach, burst_hit(world, *enemy, mate));
        const Role role = role_of(mate.id);
        if (role == Role::Smoke) continue;
        const float hit = burst_hit(world, mate, *enemy, mode_for(role, distance(mate.position, enemy->position)));
        if (hit >= kMinHit) contact_ = true;
        if (hit <= 0.0f) continue;
        fire += hit / static_cast<float>(std::max(1, detail::shots_to_down(world, weapons[m], *enemy, armor)));
      }
      const float danger = threat_of(world, *enemy) * (reach + 0.05f);
      danger_.emplace_back(enemy->id, danger);
      if (danger > worst_danger) {
        worst_danger = danger;
        menace_ = enemy->id;
      }
      const float score = danger * fire;
      if (enemy->id == focus_) held_score = score;
      if (score > best_score) {
        best_score = score;
        best = enemy->id;
      }
      float gap = 0.0f;
      for (const Pawn* mate : mates) gap += distance(mate->position, enemy->position);
      if (nearest == nullptr || gap < nearest_gap) {
        nearest = enemy;
        nearest_gap = gap;
      }
    }
    if (nearest == nullptr) {
      focus_ = kNoThing;
      return;
    }
    if (best == kNoThing) {
      if (live_pawn(world, focus_) == nullptr) focus_ = nearest->id;
      return;
    }
    if (held_score <= 0.0f || held_score * kSwitchFactor < best_score) focus_ = best;
  }

  float danger_of(ThingId id) const {
    for (const auto& [enemy, danger] : danger_) {
      if (enemy == id) return danger;
    }
    return 0.0f;
  }

  // The reload: an empty magazine reloads at once; one below kLowMagazine
  // while no enemy can hit the pawn or aims at it and no teammate reloads.
  std::optional<BotChoice> reload_now(BotSenses& s, const Senses& me) const {
    const float share = magazine_share(s.world(), s.pawn());
    if (share >= kLowMagazine || (share > 0.0f && !me.quiet)) return std::nullopt;
    if (share > 0.0f) {
      for (const Pawn* mate : standing_team(s)) {
        if (mate != &s.pawn() && ce_state(s.world(), *mate).reloading) return std::nullopt;
      }
    }
    const Usable* reload = usable_of(s, UsableKind::Reload);
    return reload != nullptr ? s.use(*reload, LocalTarget(&s.pawn())) : std::nullopt;
  }

  // The pawn's abilities and packs that the fight calls for now, in its
  // usables' order: one that stuns, turns berserk, weakens or harms an enemy
  // (a psycast, a gene's spine or spray) on the menace, else the focus, the
  // spray at its cell while no teammate stands within kSprayAllyRadius of it;
  // a shield bubble or invisibility on the pawn while an enemy aims at it or
  // can hit it well where it stands and no bubble covers it yet. Smoke pops
  // are pop_smoke's; jumps, skips, wallraise, turrets and firefoam need plans
  // this anchor does not make.
  std::optional<BotChoice> use_ability(BotSenses& s, const Senses& me, Pawn& focus) {
    World& world = s.world();
    Pawn& pawn = s.pawn();
    Pawn* menace = live_pawn(world, menace_);
    const std::array<Pawn*, 2> targets = {menace, &focus};
    for (const Usable& usable : s.usables()) {
      if (usable.kind != UsableKind::Ability && usable.kind != UsableKind::Pack) continue;
      const UsableMechanics m = usable_mechanics(world, pawn, usable);
      if (!m.ready) continue;
      const auto has = [&](EffectFamily family) { return (m.effects & effect_bit(family)) != 0; };
      const bool harms = has(EffectFamily::Stun) || has(EffectFamily::Berserk) || has(EffectFamily::Debuff) ||
                         has(EffectFamily::Damage);
      if (harms && m.target_mode == TargetMode::PawnEnemy) {
        for (Pawn* target : targets) {
          if (target == nullptr) continue;
          if (std::optional<BotChoice> use = s.use(usable, LocalTarget(target))) return use;
        }
      } else if (harms && m.target_mode == TargetMode::Cell) {
        for (Pawn* target : targets) {
          if (target == nullptr || ally_near(s, target->position)) continue;
          if (std::optional<BotChoice> use = s.use(usable, LocalTarget(target->position))) return use;
        }
      } else if ((has(EffectFamily::ShieldBubble) || has(EffectFamily::Invisibility)) &&
                 m.target_mode != TargetMode::PawnEnemy && m.target_mode != TargetMode::Cell &&
                 m.target_mode != TargetMode::DualPawnToCell) {
        if ((!me.aimed_at && me.worst_hit < kExposed) || detail::shield_cover(world, pawn).friendly) continue;
        if (std::optional<BotChoice> use = s.use(usable, LocalTarget(&pawn))) return use;
      }
    }
    return std::nullopt;
  }

  // A standing teammate of the pawn's stands within kSprayAllyRadius of the
  // cell.
  static bool ally_near(BotSenses& s, Cell cell) {
    for (const Pawn* mate : standing_team(s)) {
      if (mate->position.in_hor_dist_of(cell, kSprayAllyRadius)) return true;
    }
    return false;
  }

  // A pawn with a smoke pop (a smokepop pack, the Smokepop psycast) pops it
  // when an enemy aims at it or can hit it well where it stands and no smoke
  // covers it yet: the cloud blinds the shots through it (ShiftVecReport's
  // smoke).
  std::optional<BotChoice> pop_smoke(BotSenses& s, const Senses& me) {
    Pawn& pawn = s.pawn();
    if (smoked(s, pawn.position) || (!me.aimed_at && me.worst_hit < kExposed)) return std::nullopt;
    for (const Usable& usable : s.usables()) {
      if (usable.kind != UsableKind::Pack && usable.kind != UsableKind::Ability) continue;
      if ((usable_mechanics(s.world(), pawn, usable).effects & effect_bit(EffectFamily::Smoke)) == 0) continue;
      if (std::optional<BotChoice> pop = s.use(usable, LocalTarget(&pawn))) return pop;
    }
    return std::nullopt;
  }

  // A team defending a base (its layout names the defender cells) keeps
  // inside it: the raid comes to the base, and a flank out of it crosses the
  // open the raid covers.
  bool defending() const { return !zone_.empty(); }
  bool inside(Cell c) const { return std::ranges::find(zone_, c) != zone_.end(); }

  // The cell covers a pawn crouching there: an embrasure or partial cover
  // among its neighbours, or the threats' best burst at it (CE's estimate,
  // the pawn crouched there) hits under kExposed.
  static bool covered(const BotSenses& s, const Candidate& row) {
    return crouch_cover(s, row.cell) > 0.0f || row.their_hit_chance < kExposed;
  }

  // A covered candidate cell within kCoverWalkTicks (inside the base when
  // defending one), best by the hit chances both ways (the threats' weighed
  // twice) and the walk.
  auto in_cover(const BotSenses& s) const {
    return [this, &s](const Candidate& row) -> std::optional<float> {
      if (row.travel_ticks > kCoverWalkTicks || !covered(s, row)) return std::nullopt;
      if (defending() && !inside(row.cell)) return std::nullopt;
      return row.my_hit_chance - 2.0f * row.their_hit_chance - static_cast<float>(row.travel_ticks) / 600.0f;
    };
  }

  // The best attack the pawn has from where it stands: of the enemies its
  // gun may hit in the role's mode, the one whose expected hits over the hits
  // that down it weigh most, weighed up for the focus, for an enemy aiming at
  // the pawn and for one that can hit it; none below kMinHit.
  std::optional<BotChoice> best_shot(BotSenses& s, Role role, Pawn& focus) {
    World& world = s.world();
    Pawn& pawn = s.pawn();
    std::optional<BotChoice> best;
    float best_value = 0.0f;
    const detail::WeaponSummary weapon = detail::weapon_summary(world, pawn);
    for (Pawn* enemy : standing_enemies(s)) {
      const float d = distance(pawn.position, enemy->position);
      const AimMode mode = mode_for(role, d);
      const float hit = burst_hit(world, pawn, *enemy, mode);
      if (hit < kMinHit) continue;
      float weight = 1.0f;
      if (enemy == &focus) weight += 1.5f;
      if (aiming_at(*enemy) == &pawn) weight += 1.5f;
      if (burst_hit(world, *enemy, pawn) >= kMinHit) weight += 1.0f;
      const int shots = std::max(1, detail::shots_to_down(world, weapon, *enemy, detail::armor_of(world, *enemy)));
      const float value = hit * weight / static_cast<float>(shots);
      if (value <= best_value) continue;
      const std::span<const int> slots = mode == AimMode::SuppressFire
                                             ? std::span<const int>(kSuppressFirst)
                                             : (mode == AimMode::Snapshot ? std::span<const int>(kSnapFirst)
                                                                          : std::span<const int>(kAimedFirst));
      if (std::optional<BotChoice> shot = ce_shoot(s, LocalTarget(enemy), slots)) {
        best = shot;
        best_value = value;
      }
    }
    return best;
  }

  // The pawn is more than kBallLead cells nearer the focus than the team's
  // median.
  bool ahead_of_ball(BotSenses& s, const Pawn& focus) const {
    std::vector<float> gaps;
    for (const Pawn* mate : standing_team(s)) gaps.push_back(distance(mate->position, focus.position));
    std::ranges::sort(gaps);
    const float median = gaps[gaps.size() / 2];
    return distance(s.pawn().position, focus.position) < median - kBallLead;
  }

  // Where a pawn with no shot goes: when defending, it holds its cell inside
  // the base or walks back into it; else it advances on the focus with the
  // team, waiting when ahead of it, and in contact bounds from cover to
  // cover.
  BotChoice close_in(BotSenses& s, Pawn& focus, float range) {
    Pawn& pawn = s.pawn();
    if (!defending()) {
      if (ahead_of_ball(s, focus)) return hold(s, pawn.position);
      if (contact_) {
        // In contact, it bounds from cover to cover: the covered candidate
        // cell within kCoverWalkTicks that gains the most ground on the
        // focus, else it holds a covered cell.
        const std::vector<Candidate>& rows = s.candidates();
        const float here = distance(pawn.position, focus.position);
        const Candidate* best = nullptr;
        float best_value = 0.0f;
        for (std::size_t i = 1; i < rows.size(); ++i) {
          const Candidate& row = rows[i];
          if (row.reserved || row.travel_ticks > kCoverWalkTicks || !covered(s, row)) continue;
          const float gain = here - distance(row.cell, focus.position);
          if (gain < kBoundGain) continue;
          const float value = gain - 10.0f * row.their_hit_chance - static_cast<float>(row.travel_ticks) / 60.0f;
          if (best != nullptr && value <= best_value) continue;
          if (!move_target_legal(s.context(), row.cell)) continue;
          best = &row;
          best_value = value;
        }
        if (best != nullptr) return s.move(best->cell);
        if (!rows.empty() && covered(s, rows.front())) return hold(s, pawn.position);
      }
      return advances_.advance(s, focus, range);
    }
    if (inside(pawn.position)) return hold(s, pawn.position);
    const Cell* nearest = nullptr;
    for (const Cell& c : zone_) {
      if (!move_target_legal(s.context(), c)) continue;
      if (nearest == nullptr || c.distance_to_squared(pawn.position) < nearest->distance_to_squared(pawn.position)) {
        nearest = &c;
      }
    }
    return nearest != nullptr ? BotChoice(s.move(*nearest)) : BotChoice(hold(s, pawn.position));
  }

  // The suppressor lays suppressive fire on the enemy most dangerous to the
  // team that it may hit (its danger, weighed up for the menace, the focus
  // and an enemy not yet suppressed; never a hunkering one, which cannot
  // shoot anyway) from where it stands: a walk to cover under fire cost more
  // pawns than it saved. With no line while the team is in contact it holds
  // a covered cell; else it takes a covered firing cell on the focus, else
  // closes in with the team.
  BotChoice suppress(BotSenses& s, Pawn& focus) {
    World& world = s.world();
    Pawn& pawn = s.pawn();
    std::optional<BotChoice> fire;
    float best = 0.0f;
    for (Pawn* enemy : standing_enemies(s)) {
      if (burst_hit(world, pawn, *enemy, AimMode::SuppressFire) < kMinHit) continue;
      const detail::CePawnFeatures state = ce_state(world, *enemy);
      if (state.hunkered) continue;
      const float value = (danger_of(enemy->id) + 0.01f) * (state.suppression < 1.0f ? 1.5f : 1.0f) *
                          (enemy->id == menace_ ? 1.5f : 1.0f) * (enemy == &focus ? 1.25f : 1.0f);
      if (value <= best) continue;
      if (std::optional<BotChoice> shot = ce_shoot(s, LocalTarget(enemy), kSuppressFirst)) {
        fire = shot;
        best = value;
      }
    }
    if (fire) return *fire;
    // In contact, a suppressor with no line holds its cover rather than walk
    // the open for one: its teammates fight, and its wait fires at whoever
    // shows itself.
    const std::vector<Candidate>& rows = s.candidates();
    if (contact_ && !rows.empty() && covered(s, rows.front())) return hold(s, pawn.position);
    if (FiringCells::heading(s, focus)) return std::nullopt;
    if (std::optional<PawnIntent> cell = firing_cells_.find(s, focus, in_cover(s))) return cell;
    return close_in(s, focus, 0.7f * s.main_range());
  }

  // A smoke thrower lobs its smoke on the enemy most dangerous to the team
  // within its throw that no smoke covers yet (one of the targets' cell
  // rows): the cloud blinds that enemy's own shots (ShiftVecReport's smoke on
  // the near half of a line). In contact it bounds from cover to cover toward
  // the menace until its throw reaches it; out of contact it stays beside a
  // suppressor.
  BotChoice smoke(BotSenses& s, Pawn& focus) {
    std::optional<BotChoice> lob;
    float best = -1.0f;
    for (Pawn* enemy : standing_enemies(s)) {
      if (smoked(s, enemy->position)) continue;
      const float value = danger_of(enemy->id);
      if (value <= best) continue;
      if (std::optional<BotChoice> throw_at = s.ce_attack(LocalTarget(enemy->position), kCeVerbSlotSnapshot)) {
        lob = throw_at;
        best = value;
      }
    }
    if (lob) return *lob;
    Pawn& pawn = s.pawn();
    Pawn* menace = live_pawn(s.world(), menace_);
    if (contact_ && menace != nullptr && !smoked(s, menace->position)) {
      return close_in(s, *menace, 0.9f * s.main_range());
    }
    for (const auto& [id, role] : roles_) {
      Pawn* mate = role == Role::Suppressor ? live_pawn(s.world(), id) : nullptr;
      if (mate == nullptr) continue;
      if (pawn.position.in_hor_dist_of(mate->position, kEscortRadius)) return hold(s, pawn.position);
      if (std::optional<PawnIntent> close = s.move_near(mate->position, kEscortRadius)) return close;
    }
    return flank(s, focus);
  }

  // A flanker fires its best shot (best_shot) from where it stands. With no
  // shot, once the focus is suppressed (past its threshold: CE takes its
  // aimed shot away and widens its sway), hunkers or stands blinded in
  // smoke, it takes the candidate cell within kFlankWalkTicks that hits the
  // focus at the widest angle from the teammates firing on it (the Crossfire
  // generator's angle), covered best; else a covered firing cell; else it
  // closes in with the team. A thrower lobs its blast at the cell row with
  // the most enemies first.
  BotChoice flank(BotSenses& s, Pawn& focus) {
    if (throws_blast(s)) {
      if (std::optional<BotChoice> blast = throw_blast(s)) return *blast;
    }
    const Role role = role_of(s.pawn().id);
    std::optional<BotChoice> shot;
    if (!throws_smoke(s)) shot = best_shot(s, role, focus);
    if (shot) return *shot;
    if (FiringCells::heading(s, focus)) return std::nullopt;
    const detail::CePawnFeatures state = ce_state(s.world(), focus);
    const bool pinned = state.suppression >= 1.0f || state.hunkered || smoked(s, focus.position);
    if (pinned && !defending()) {
      const auto side = [&](const Candidate& row) -> std::optional<float> {
        if (row.travel_ticks > kFlankWalkTicks) return std::nullopt;
        return row.crossfire_angle / 90.0f + row.my_hit_chance - 1.5f * row.their_hit_chance -
               static_cast<float>(row.travel_ticks) / 600.0f;
      };
      if (std::optional<PawnIntent> cell = firing_cells_.find(s, focus, side)) return cell;
    }
    if (std::optional<PawnIntent> cell = firing_cells_.find(s, focus, in_cover(s))) return cell;
    return close_in(s, focus, role == Role::Flanker ? 0.8f * s.main_range() : kSnapRange);
  }

  bool assigned_ = false;
  std::vector<Cell> zone_;
  int plan_tick_ = -1;
  ThingId focus_ = kNoThing;
  // The standing enemy most dangerous to the team at the last plan.
  ThingId menace_ = kNoThing;
  // At the last plan a teammate's burst could hit an enemy.
  bool contact_ = false;
  std::vector<std::pair<ThingId, float>> danger_;
  std::vector<std::pair<ThingId, Role>> roles_;
  FiringCells firing_cells_;
  Advances advances_;
};

}  // namespace

std::unique_ptr<Bot> make_ce_bot(std::string_view name) {
  if (name == "ce_embrasure_defender") return std::make_unique<CeEmbrasureDefenderBot>();
  if (name == "ce_suppress_flanker") return std::make_unique<CeSuppressFlankerBot>();
  throw std::invalid_argument("unknown bot: " + std::string(name));
}

}  // namespace rwsim::env::bot_moves
