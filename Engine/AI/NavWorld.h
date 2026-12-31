#pragma once
// Navigation in a scene (AI-1): bakes the mesh from the static level, moves NavAgent objects along it, keeps the
// cells under NavObstacle objects closed, and reports arrivals. PlayMode owns one; the Scene view bakes its own for
// the preview.
#include "AI/NavCrowd.h"
#include "AI/NavMesh.h"
#include <map>
#include <string>
#include <vector>

namespace bdg {
class Scene;
class AssetDatabase;
struct NavSurface;

class NavWorld {
public:
  struct Event {
    std::string object;
    bool arrived = false; // false: failed
    glm::vec3 point{0};   // the target
  };
  // Settings from the scene's NavSurface (the first one in hierarchy order), else the defaults.
  static const NavSurface* Surface(Scene& scene);
  static nav::Geometry Collect(Scene& scene, const AssetDatabase* assets);

  void Begin(Scene& scene, const AssetDatabase* assets); // bakes at once when the scene has a NavSurface
  void Update(Scene& scene, float dt, std::vector<Event>& events); // bakes when the first agent appears
  void End();
  bool Bake(Scene& scene, const AssetDatabase* assets);
  nav::NavMesh& Mesh() { return mesh_; }
  const nav::NavMesh& Mesh() const { return mesh_; }
  bool Baked() const { return baked_; }
  // The paths the agents are on (from where they are), for drawing.
  std::vector<std::vector<glm::vec3>> Paths() const;
  size_t Agents() const { return agents_.size(); }
  float UpdateMs() const { return updateMs_; } // of the last Update
  // The world of the running game (set by Begin, cleared by End): scripts' Nav.* go through it. Null when stopped.
  static NavWorld* Current();

private:
  struct State {
    nav::Agent agent;
    float feet = 0;             // height of the object's origin above the floor
    glm::vec3 written{0};       // the world position this class last wrote (anything else: somebody moved it)
    bool placed = false;
    std::string follow;
    bool reported = true;       // the current order's result has been sent
    bool seen = false;
  };
  std::map<std::string, State> agents_; // by object id: the same order every run
  std::map<std::string, int> obstacles_;
  nav::NavMesh mesh_;
  const AssetDatabase* assets_ = nullptr;
  bool baked_ = false;
  float updateMs_ = 0;
};

} // namespace bdg
