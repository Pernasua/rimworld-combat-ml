// GenClamor.DoClamor: who hears a noise, through the regions an open door
// joins and within the radius scaled by the hearer's Hearing.

#include <algorithm>
#include <utility>
#include <vector>

#include "ai_fixture.hpp"
#include "rwsim/ai/clamor.hpp"
#include "rwsim/data/hediff_defs.hpp"
#include "rwsim/data/job_defs.hpp"
#include "rwsim/test/test.hpp"

using namespace rwsim;
using ai_test::Scene;

namespace {

// The game's listener with Pawn.HearClamor recorded.
struct ClamorRecorder : ai_test::AiListener {
  std::vector<ThingId> heard;
  void clamor_heard(World& world, Pawn& hearer, Thing& source, const ClamorDef& type) override {
    heard.push_back(hearer.id);
    ai_on_clamor_heard(world, *ctx, hearer, source, type);
  }
};

struct ClamorScene {
  Scene scene;
  ClamorRecorder recorder;
  const ClamorDef& movement = scene.pack->get<ClamorDef>("Movement");

  ClamorScene() : scene(IntVec2{30, 20}) {
    recorder.ctx = &scene.ctx;
    scene.world.listener = &recorder;
  }
  std::vector<ThingId> heard(Thing& source, float radius) {
    recorder.heard.clear();
    do_clamor(scene.world, source, radius, movement);
    std::vector<ThingId> result = recorder.heard;
    std::ranges::sort(result);
    return result;
  }
};

}  // namespace

TEST_CASE("a clamor reaches the pawns within its radius, the source among them") {
  ClamorScene s;
  Pawn& source = s.scene.spawn_human(s.scene.colony, Cell(5, 10));
  Pawn& near = s.scene.spawn_human(s.scene.colony, Cell(12, 10));
  Pawn& diagonal = s.scene.spawn_human(s.scene.pirates, Cell(10, 15));
  Pawn& far = s.scene.spawn_human(s.scene.colony, Cell(13, 10));
  // The open 30 x 20 map is six regions, one per 12 x 12 section. A pawn is
  // listed in its own region and in each region it can be touched from
  // (RegionListersUpdater.GetTouchableRegions): `near` at (12, 10) stands on
  // the section line x = 12, so the regions of x 0..11 and 12..23 both list
  // it and it hears the noise once for each; the others are listed once.
  // IntVec3.InHorDistOf: dx^2 + dz^2 <= r^2. With radius 7 and full Hearing,
  // (7, 0) is at 49 and heard, (5, 5) at 50 and (8, 0) at 64 are not.
  CHECK((s.heard(source, 7.0f) == std::vector<ThingId>{source.id, near.id, near.id}));
  // Radius 12 (Projectile.Impact's) reaches all four.
  CHECK((s.heard(source, 12.0f) == std::vector<ThingId>{source.id, near.id, near.id, diagonal.id, far.id}));
}

TEST_CASE("a clamor passes an open door and stops at a closed one or a wall") {
  ClamorScene s;
  // A wall across the map at x = 10 with a door at z = 10.
  for (int z = 0; z < 20; ++z) {
    if (z == 10) continue;
    s.scene.spawn_building("Wall", Cell(10, z), "Steel");
  }
  Building& door = s.scene.spawn_building("Door", Cell(10, 10), "Steel");
  Pawn& source = s.scene.spawn_human(s.scene.colony, Cell(8, 10));
  Pawn& beyond = s.scene.spawn_human(s.scene.colony, Cell(12, 10));
  s.scene.map->finalize_init();
  // RegionTraverser enters the door's portal region only while the door is
  // open (Building_Door.Open), so the pawn 4 cells away beyond it hears only
  // then: once in the column region x = 11 beyond the wall (it touches the
  // pawn at (12, 10)) and once in its own region of x 12..23.
  CHECK((s.heard(source, 7.0f) == std::vector<ThingId>{source.id}));
  door.door->open = true;
  CHECK((s.heard(source, 7.0f) == std::vector<ThingId>{source.id, beyond.id, beyond.id}));
}

TEST_CASE("a deaf pawn hears no clamor and a wall cell makes none") {
  ClamorScene s;
  Pawn& source = s.scene.spawn_human(s.scene.colony, Cell(5, 10));
  Pawn& deaf = s.scene.spawn_human(s.scene.colony, Cell(6, 10));
  // Both ears missing: Hearing 0 (PawnCapacityWorker_Hearing reads the ears'
  // efficiency), and GenClamor skips a hearer whose Hearing is not above 0.
  const HediffDef& missing = s.scene.pack->get<HediffDef>("MissingBodyPart");
  for (const BodyPartRecord* part : health::body(deaf).all_parts) {
    if (part->def->def_name == "Ear") health::add_hediff(s.scene.world, deaf, missing, part);
  }
  CHECK((s.heard(source, 7.0f) == std::vector<ThingId>{source.id}));
  // A clamor from a cell without a passable region (a wall's) reaches nobody.
  s.scene.spawn_building("Wall", Cell(5, 12), "Steel");
  s.recorder.heard.clear();
  do_clamor(s.scene.world, source, Cell(5, 12), 7.0f, s.movement);
  CHECK(s.recorder.heard.empty());
}
