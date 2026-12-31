#pragma once
// The behavior trees of a playing scene (AI-2): reads the .btree files, runs one Runner per BehaviorTree component
// and does the tasks' work in the world (walking with NavAgent, turning, animations, script tasks).
#include "AI/BehaviorTree.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class Scene;
class AssetDatabase;

class BtWorld {
public:
  // What a built-in task remembers between frames.
  struct TaskMemory {
    float timer = 0;
    bool started = false;
    float keep = -1; // NavAgent.stoppingDistance to put back
    glm::vec3 goal{0};
  };

  // Calls a method of the object's scripts in every language ("Attack", "AttackAbort").
  std::function<void(const std::string& object, const std::string& method, const std::string& json)> send;

  void Begin(const AssetDatabase* assets);
  void Update(Scene& scene, float dt);
  void End();
  // Scripts: the blackboard of an object's tree; false = the object runs no tree.
  bool Get(const std::string& object, const std::string& key, bt::Value& out) const;
  bool Set(const std::string& object, const std::string& key, const bt::Value& value);
  // Ends the script task the object's tree is waiting for.
  bool Finish(const std::string& object, bool success);
  // Ids of the running branch (editor marks).
  std::vector<std::string> ActivePath(const std::string& object) const;
  // The tree an object runs (nullptr: none).
  // The running branch of the tree file (compared by name or path): the preferred object's if it runs it, else the first.
  std::vector<std::string> RunningIn(const std::string& file, const std::string& preferred) const;
  const bt::Tree* TreeOf(const std::string& object) const;
  std::string FileOf(const std::string& object) const;
  float UpdateMs() const { return updateMs_; }
  static BtWorld* Current();

private:
  struct Instance {
    std::shared_ptr<const bt::Tree> tree;
    std::string file;
    bt::Runner runner;
    int finished = 0; // script task result: 0 = still running, 1 = success, -1 = failure
    bool seen = false;
    TaskMemory memory;
  };
  std::map<std::string, Instance> instances_; // by object id: the same order every run
  std::map<std::string, std::shared_ptr<const bt::Tree>> trees_;
  const AssetDatabase* assets_ = nullptr;
  float updateMs_ = 0;

  std::shared_ptr<const bt::Tree> Load(const std::string& file);
};

} // namespace bdg
