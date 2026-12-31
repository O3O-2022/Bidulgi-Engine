#pragma once
// Navigation components (AI-1, Docs/features/navigation.md).
//  - NavSurface: how the level's navigation mesh is baked and whether the Scene view shows it (one per scene;
//    without one the defaults are used).
//  - NavAgent: walks the mesh to a point or after an object; agents keep out of each other's way.
//  - NavObstacle: something that moves or appears while the game runs (a door, a crate): it closes the cells under
//    it and opens them again when it goes, without a new bake. Its own collider is left out of the bake.
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BCLASS(Component)
struct NavSurface {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "0.05,2", Tooltip = "Grid size of the mesh (metres): smaller follows walls more closely and bakes slower") float cellSize = 0.25f;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Agents' centres stay this far from walls and drops") float agentRadius = 0.4f;
  BPROPERTY(Edit, Range = "0.2,10", Tooltip = "Room needed above the floor") float agentHeight = 1.8f;
  BPROPERTY(Edit, Range = "0,89", Tooltip = "Steepest floor that can be walked (degrees)") float maxSlope = 45.f;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Highest step that can be climbed (metres)") float stepHeight = 0.4f;
  BPROPERTY(Edit, Header = "View", Tooltip = "Draw the mesh in the Scene view") bool showMesh = true;
  BPROPERTY(Edit, Tooltip = "Draw the agents' paths while playing") bool showPaths = true;
};

BENUM()
enum class NavStatus { Idle, Moving, Arrived, Failed };

BCLASS(Component)
struct NavAgent {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "0,100", Tooltip = "Metres per second") float speed = 3.5f;
  BPROPERTY(Edit, Range = "0.1,1000", Tooltip = "Metres per second, per second") float acceleration = 12.f;
  BPROPERTY(Edit, Range = "0.05,20", Tooltip = "Arrived when this near the target (metres)") float stoppingDistance = 0.2f;
  BPROPERTY(Edit, Range = "0.05,5", Tooltip = "Room it keeps from other agents (walls: NavSurface's agent radius)") float radius = 0.4f;
  BPROPERTY(Edit, Tooltip = "Goes around other agents") bool avoidance = true;
  BPROPERTY(Edit, Tooltip = "Turns to where it walks") bool faceMovement = true;
  BPROPERTY(Edit, Range = "1,3600", Tooltip = "Degrees per second when turning") float turnSpeed = 540.f;
  BPROPERTY(ReadOnly, Transient, Header = "While playing") NavStatus status = NavStatus::Idle;
  BPROPERTY(ReadOnly, Transient, Tooltip = "Metres left along the path") float remaining = 0.f;
  BPROPERTY(ReadOnly, Transient, Tooltip = "Metres per second") Vec3 velocity;

  // Orders, carried out on the next update; the result reaches the object's scripts as OnNavArrived / OnNavFailed.
  BFUNCTION(Callable) void MoveTo(Vec3 position) { order = Order::Move, orderPoint = position, orderTarget.clear(), status = NavStatus::Moving; }
  BFUNCTION(Callable) void Follow(std::string target) { order = Order::Follow, orderTarget = target, status = NavStatus::Moving; }
  BFUNCTION(Callable) void Stop() { order = Order::Stop, status = NavStatus::Idle; }

  enum class Order { None, Move, Follow, Stop };
  Order order = Order::None; // not saved
  Vec3 orderPoint;
  std::string orderTarget;
};

BENUM()
enum class NavObstacleShape { Box, Cylinder };

BCLASS(Component)
struct NavObstacle {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) NavObstacleShape shape = NavObstacleShape::Box;
  BPROPERTY(Edit, Tooltip = "Offset from the object's origin (local, metres)") Vec3 center;
  BPROPERTY(Edit, ShowIf = "shape == Box", Tooltip = "Box size (local, metres; times the object's scale)") Vec3 size{1, 1, 1};
  BPROPERTY(Edit, ShowIf = "shape == Cylinder", Range = "0.01,100") float radius = 0.5f;
  BPROPERTY(Edit, ShowIf = "shape == Cylinder", Range = "0.01,100") float height = 2.f;
};

} // namespace bdg
