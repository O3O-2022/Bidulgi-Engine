#include "AI/NavWorld.h"
#include "AI/NavComponents.h"
#include "Core/Log.h"
#include "Physics/PhysicsWorld.h"
#include "Render3D/MeshGen.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace bdg {
namespace {
NavWorld* g_current = nullptr;

template <class T> T* Comp(SceneObject* o, const char* name) {
  Component* c = o ? o->Find(name) : nullptr;
  return c ? static_cast<T*>(c->data) : nullptr;
}
glm::vec3 V(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 V(const glm::vec3& v) { return {v.x, v.y, v.z}; }

// What walks or opens is not part of the level.
bool Moves(SceneObject& o) { return o.Find("NavAgent") || o.Find("NavObstacle"); }

void AddShape(nav::Geometry& g, const PhysicsWorld::StaticShape& s) {
  using Kind = phys::ShapeKind;
  const phys::ShapeDesc& d = s.shape;
  const auto world = [&](const glm::vec3& local) { return s.position + s.rotation * (d.offset + local); };
  const auto solid = [&](const MeshData& m, const glm::vec3& shift) {
    std::vector<glm::vec3> points;
    points.reserve(m.vertices.size());
    for (const Vertex3D& v : m.vertices) points.push_back(world(glm::vec3(v.px, v.py, v.pz) + shift));
    g.AddSolid(std::move(points), m.indices);
  };
  switch (d.kind) {
    case Kind::Box: {
      const glm::vec3 size = d.halfExtents * 2.f;
      solid(MakeBox(size.x, size.y, size.z), glm::vec3(0));
      break;
    }
    case Kind::Sphere: solid(MakeSphere(d.radius, 16, 8), glm::vec3(0)); break;
    case Kind::Cylinder: solid(MakeCylinder(d.radius, d.halfHeight * 2, 16), {0, -d.halfHeight, 0}); break;
    case Kind::Capsule: solid(MakeCylinder(d.radius, (d.halfHeight + d.radius) * 2, 16), {0, -d.halfHeight - d.radius, 0}); break;
    case Kind::ConvexHull: {
      // the hull's own faces are not known here: its bounding box stands in (moving bodies never get here)
      if (d.points.empty()) break;
      glm::vec3 lo = d.points[0], hi = d.points[0];
      for (const glm::vec3& p : d.points) lo = glm::min(lo, p), hi = glm::max(hi, p);
      const glm::vec3 size = hi - lo;
      solid(MakeBox(size.x, size.y, size.z), (lo + hi) * 0.5f);
      break;
    }
    case Kind::Mesh:
      for (size_t i = 0; i + 2 < d.indices.size(); i += 3)
        g.AddTriangle(world(d.points[d.indices[i]]), world(d.points[d.indices[i + 1]]), world(d.points[d.indices[i + 2]]));
      break;
    case Kind::HeightField: {
      nav::Geometry::Field f;
      f.origin = s.position + d.offset;
      f.spacing = {d.fieldScale.x, d.fieldScale.z};
      f.samples = int(d.samples);
      f.heights = d.heights;
      for (float& h : f.heights) h *= d.fieldScale.y;
      g.fields.push_back(std::move(f));
      break;
    }
    default: break; // 2D shapes: the mesh is for the 3D world
  }
}

std::vector<std::string> Walk(Scene& scene) { // hierarchy order
  std::vector<std::string> out, stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    out.push_back(o->id);
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
  }
  return out;
}

nav::Obstacle ObstacleOf(Scene& scene, const std::string& id, const NavObstacle& c) {
  const glm::mat4 m = scene.WorldMatrix(id);
  const glm::vec3 scale(glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2])));
  nav::Obstacle o;
  o.center = glm::vec3(m * glm::vec4(V(c.center), 1));
  o.cylinder = c.shape == NavObstacleShape::Cylinder;
  o.halfExtents = o.cylinder ? glm::vec3(c.radius * std::max(scale.x, scale.z), c.height * 0.5f * scale.y, c.radius * std::max(scale.x, scale.z))
                             : V(c.size) * 0.5f * scale;
  o.yaw = glm::degrees(std::atan2(-m[0][2], m[0][0]));
  return o;
}
} // namespace

NavWorld* NavWorld::Current() { return g_current; }

const NavSurface* NavWorld::Surface(Scene& scene) {
  for (const std::string& id : Walk(scene))
    if (const NavSurface* s = Comp<NavSurface>(scene.Find(id), "NavSurface")) return s;
  return nullptr;
}

nav::Geometry NavWorld::Collect(Scene& scene, const AssetDatabase* assets) {
  nav::Geometry g;
  for (const PhysicsWorld::StaticShape& s : PhysicsWorld::StaticShapes(scene, assets, &Moves)) AddShape(g, s);
  return g;
}

bool NavWorld::Bake(Scene& scene, const AssetDatabase* assets) {
  nav::Settings settings;
  if (const NavSurface* s = Surface(scene)) settings = {s->cellSize, s->agentRadius, s->agentHeight, s->maxSlope, s->stepHeight};
  const bool ok = mesh_.Build(Collect(scene, assets), settings);
  obstacles_.clear(); // a new mesh knows none
  baked_ = true;
  if (ok) LogInfo("nav: baked {} cells ({} m) in {:.1f} ms", mesh_.Cells(), settings.cellSize, mesh_.BuildMs());
  else LogWarn("nav: nothing to walk on (static colliders or terrain make the mesh; at most {} grid columns)", nav::NavMesh::kMaxCells);
  return ok;
}

void NavWorld::Begin(Scene& scene, const AssetDatabase* assets) {
  End();
  g_current = this;
  assets_ = assets;
  if (Surface(scene)) Bake(scene, assets);
}

void NavWorld::End() {
  agents_.clear();
  obstacles_.clear();
  mesh_.Clear();
  baked_ = false;
  updateMs_ = 0;
  if (g_current == this) g_current = nullptr;
}

void NavWorld::Update(Scene& scene, float dt, std::vector<Event>& events) {
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> agents, obstacles;
  for (const std::string& id : Walk(scene)) {
    SceneObject* o = scene.Find(id);
    if (o->Find("NavAgent")) agents.push_back(id);
    if (o->Find("NavObstacle")) obstacles.push_back(id);
  }
  if (agents.empty() && !baked_) return;
  if (!baked_) Bake(scene, assets_);

  { // obstacles: new ones close cells, moved ones move them, gone ones open them
    std::map<std::string, int> now;
    for (const std::string& id : obstacles) {
      const nav::Obstacle o = ObstacleOf(scene, id, *Comp<NavObstacle>(scene.Find(id), "NavObstacle"));
      const auto it = obstacles_.find(id);
      if (it == obstacles_.end()) now[id] = mesh_.AddObstacle(o);
      else {
        mesh_.MoveObstacle(it->second, o);
        now[id] = it->second;
        obstacles_.erase(it);
      }
    }
    for (const auto& [id, handle] : obstacles_) mesh_.RemoveObstacle(handle);
    obstacles_ = std::move(now);
  }

  for (auto& [id, s] : agents_) s.seen = false;
  std::vector<nav::Agent*> list;
  for (const std::string& id : agents) {
    SceneObject* o = scene.Find(id);
    NavAgent& c = *Comp<NavAgent>(o, "NavAgent");
    State& s = agents_[id];
    s.seen = true;
    const glm::vec3 world = glm::vec3(scene.WorldMatrix(id)[3]);
    const Rigidbody* rb = Comp<Rigidbody>(o, "Rigidbody");
    const bool physics = rb && rb->type != RigidbodyType::Static && rb->type != RigidbodyType::Kinematic;
    nav::Agent& a = s.agent;
    if (!s.placed) {
      s.placed = true;
      float floor = 0;
      glm::vec3 near;
      if (mesh_.Height(world, floor)) s.feet = world.y - floor;
      else if (mesh_.Nearest(world, 2.f, near)) s.feet = world.y - near.y;
      if (std::abs(s.feet) > 3.f) s.feet = 0;
      a.position = world - glm::vec3(0, s.feet, 0);
    } else if (physics || glm::distance(world, s.written) > 0.01f) {
      a.position = world - glm::vec3(0, s.feet, 0); // physics or a script moved it
    }
    a.radius = c.radius;
    a.speed = c.speed;
    a.acceleration = c.acceleration;
    a.stoppingDistance = c.stoppingDistance;
    a.avoidance = c.avoidance;

    if (c.order == NavAgent::Order::Move) {
      s.follow.clear();
      a.MoveTo(V(c.orderPoint));
      s.reported = false;
    } else if (c.order == NavAgent::Order::Follow) {
      s.follow = c.orderTarget;
      a.MoveTo(a.position);
      a.status = nav::Status::Idle; // the first look at the target below starts it
      s.reported = false;
    } else if (c.order == NavAgent::Order::Stop) {
      s.follow.clear();
      a.Stop();
      s.reported = true;
    }
    c.order = NavAgent::Order::None;

    if (!s.follow.empty()) {
      const SceneObject* target = scene.Find(s.follow);
      if (!target)
        for (const std::string& other : Walk(scene))
          if (scene.Find(other)->name == s.follow) {
            target = scene.Find(other);
            break;
          }
      if (!target) {
        a.Stop();
        a.status = nav::Status::Failed;
      } else {
        const glm::vec3 to = glm::vec3(scene.WorldMatrix(target->id)[3]);
        const float away = glm::length(glm::vec2(to.x - a.position.x, to.z - a.position.z));
        const float moved = glm::distance(glm::vec2(to.x, to.z), glm::vec2(a.target.x, a.target.z));
        const bool start = a.status == nav::Status::Idle;
        // a new path when the target has walked on; the closer the agent, the sooner
        if (start || (a.status == nav::Status::Moving && moved > std::clamp(away * 0.1f, 0.25f, 3.f)) ||
            (a.status != nav::Status::Moving && moved > 0.5f)) {
          const glm::vec3 velocity = a.velocity;
          a.MoveTo(to);
          a.velocity = velocity;
        }
      }
    }
    list.push_back(&a);
  }
  for (auto it = agents_.begin(); it != agents_.end();) it = it->second.seen ? std::next(it) : agents_.erase(it);

  nav::UpdateAgents(mesh_, list, dt);

  for (const std::string& id : agents) {
    SceneObject* o = scene.Find(id);
    NavAgent& c = *Comp<NavAgent>(o, "NavAgent");
    State& s = agents_[id];
    nav::Agent& a = s.agent;
    c.status = NavStatus(int(a.status));
    c.remaining = a.status == nav::Status::Moving ? a.Remaining() : 0.f;
    c.velocity = V(a.velocity);
    if (!s.reported && (a.status == nav::Status::Arrived || a.status == nav::Status::Failed)) {
      s.reported = true;
      events.push_back({id, a.status == nav::Status::Arrived, a.target});
    }
    Transform* t = Comp<Transform>(o, "Transform");
    if (!t) continue;
    Rigidbody* rb = Comp<Rigidbody>(o, "Rigidbody");
    const bool physics = rb && rb->type != RigidbodyType::Static && rb->type != RigidbodyType::Kinematic;
    const glm::mat4 parent = o->parent.empty() ? glm::mat4(1) : scene.WorldMatrix(o->parent);
    if (physics) { // the body walks: physics keeps gravity and walls
      if (a.status != nav::Status::Idle) rb->velocity = {a.velocity.x, rb->velocity.y, a.velocity.z};
      s.written = glm::vec3(scene.WorldMatrix(id)[3]);
    } else {
      const glm::vec3 world = a.position + glm::vec3(0, s.feet, 0);
      t->position = V(glm::vec3(glm::inverse(parent) * glm::vec4(world, 1)));
      s.written = world;
    }
    if (c.faceMovement && glm::length(glm::vec2(a.velocity.x, a.velocity.z)) > 0.2f) {
      const float want = glm::degrees(std::atan2(-a.velocity.x, -a.velocity.z)); // forward is -Z
      float turn = want - t->rotation.y;
      turn -= 360.f * std::floor((turn + 180.f) / 360.f);
      t->rotation.y += std::clamp(turn, -c.turnSpeed * dt, c.turnSpeed * dt);
    }
  }
  updateMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::vector<std::vector<glm::vec3>> NavWorld::Paths() const {
  std::vector<std::vector<glm::vec3>> out;
  for (const auto& [id, s] : agents_) {
    const nav::Agent& a = s.agent;
    if (a.status != nav::Status::Moving || a.corner >= a.path.size()) continue;
    std::vector<glm::vec3> p{a.position};
    p.insert(p.end(), a.path.begin() + a.corner, a.path.end());
    out.push_back(std::move(p));
  }
  return out;
}

} // namespace bdg
