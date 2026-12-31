// Senses from C# (AI-3, Docs/features/perception.md):
//
//   AI.MakeNoise(transform.Position, 1.5f, gameObject);   // enemies within 1.5 x their hearing range notice
//   if (AI.CanSee(gameObject, player)) ...
//   void OnTargetSeen() { ... }   void OnTargetLost() { ... }   void OnNoiseHeard() { ... }
using System.Numerics;
using System.Text.Json.Nodes;

namespace Bidulgi;

public static class AI {
  public static void MakeNoise(Vector3 position, float loudness = 1f, GameObject? source = null) =>
    Engine.Request(new JsonObject { ["op"] = "ai.noise", ["position"] = new JsonArray(position.X, position.Y, position.Z),
                                    ["loudness"] = loudness, ["source"] = source?.Id ?? "" });
  /// <summary>The watcher's perception sees the object right now.</summary>
  public static bool CanSee(GameObject watcher, GameObject other) =>
    (Engine.Request(new JsonObject { ["op"] = "ai.cansee", ["target"] = watcher.Id, ["other"] = other.Id }) as JsonObject)?["value"]?.GetValue<bool>() ?? false;
  /// <summary>Id of the watcher's current target ("" = none).</summary>
  public static string Target(GameObject watcher) =>
    (Engine.Request(new JsonObject { ["op"] = "ai.target", ["target"] = watcher.Id }) as JsonObject)?["value"]?.GetValue<string>() ?? "";
}
