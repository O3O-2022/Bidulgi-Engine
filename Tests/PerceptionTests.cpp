// AI-3: sight, hearing and forgetting (Docs/features/perception.md).
#include "AI/Perception.h"
#include "bdg_test.h"
#include <glm/glm.hpp>

using namespace bdg::ai;

namespace {
const Clear kOpen = [](const glm::vec3&, const glm::vec3&, const std::string&) { return true; };
Eyes Looking() { // at the origin, looking along -Z
  Eyes e;
  e.position = {0, 1.6f, 0};
  e.forward = {0, 0, -1};
  e.range = 10;
  e.angle = 90;
  return e;
}
}

TEST_CASE("perception: sight needs distance, angle and a free line") {
  const Eyes e = Looking();
  CHECK(Sees(e, {0, 1, -5}, "a", kOpen));
  CHECK(Sees(e, {4, 1, -5}, "a", kOpen));      // 39 degrees to the side
  CHECK(!Sees(e, {6, 1, -5}, "a", kOpen));     // 50: outside the 90 degree cone
  CHECK(!Sees(e, {0, 1, 5}, "a", kOpen));      // behind
  CHECK(!Sees(e, {0, 1, -11}, "a", kOpen));    // too far
  CHECK(!Sees(e, {0, 1, -5}, "a", [](const glm::vec3&, const glm::vec3&, const std::string&) { return false; }));
  Eyes close = e;
  close.nearRange = 2;
  CHECK(Sees(close, {1.5f, 1, 0.5f}, "a", kOpen)); // right beside it: noticed without looking
  CHECK(!Sees(close, {0, 1, 5}, "a", kOpen));
}

TEST_CASE("perception: a target out of sight is remembered for a while, then forgotten") {
  Memory m;
  std::vector<Change> changes;
  m.Update(0.1f, Looking(), {{"p", {0, 1, -5}}}, kOpen, 2.f, changes);
  CHECK_EQ(changes.size(), size_t(1));
  CHECK(changes[0].kind == Change::Seen);
  CHECK(m.Find("p") && m.Find("p")->visible);
  changes.clear();
  for (int i = 0; i < 15; ++i) m.Update(0.1f, Looking(), {{"p", {0, 1, 5}}}, kOpen, 2.f, changes); // walked behind
  CHECK(changes.empty());
  CHECK(m.Find("p") && !m.Find("p")->visible);
  CHECK(m.Find("p")->position.z < 0); // where it was last seen, not where it is
  for (int i = 0; i < 10; ++i) m.Update(0.1f, Looking(), {{"p", {0, 1, 5}}}, kOpen, 2.f, changes);
  CHECK_EQ(changes.size(), size_t(1));
  CHECK(changes[0].kind == Change::Lost);
  CHECK(!m.Find("p"));
}

TEST_CASE("perception: the visible target is preferred, the nearest one first") {
  Memory m;
  std::vector<Change> changes;
  m.Update(0.1f, Looking(), {{"far", {0, 1, -8}}, {"near", {1, 1, -3}}}, kOpen, 5.f, changes);
  CHECK_EQ(m.Best({0, 0, 0}), std::string("near"));
  m.Update(0.1f, Looking(), {{"far", {0, 1, -8}}, {"near", {1, 1, 3}}}, kOpen, 5.f, changes);
  CHECK_EQ(m.Best({0, 0, 0}), std::string("far"));
}

TEST_CASE("perception: a noise is heard within its reach and remembered where it was made") {
  Memory m;
  std::vector<Change> changes;
  CHECK(Hears({0, 0, 0}, 10, {6, 0, 0}, 1.f));
  CHECK(!Hears({0, 0, 0}, 10, {12, 0, 0}, 1.f));
  CHECK(Hears({0, 0, 0}, 10, {12, 0, 0}, 2.f));  // loud
  CHECK(!Hears({0, 0, 0}, 10, {6, 0, 0}, 0.5f)); // quiet
  CHECK(!Hears({0, 0, 0}, 0, {0.1f, 0, 0}, 1.f)); // deaf
  m.Heard("p", {6, 0, 0}, changes);
  CHECK(m.Find("p") && !m.Find("p")->visible && m.Find("p")->position.x == 6);
  CHECK(changes.size() == 1 && changes[0].kind == Change::Heard);
  for (int i = 0; i < 40; ++i) m.Update(0.1f, Looking(), {}, kOpen, 3.f, changes);
  CHECK(!m.Find("p"));
}
