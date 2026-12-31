// Navigation from C# (AI-1, Docs/features/navigation.md):
//
//   Nav.MoveTo(gameObject, target);        // or Get<NavAgent>().MoveTo(target)
//   Nav.Follow(gameObject, player);
//   void OnNavArrived() { ... }            // OnNavFailed() when there is no way
//   if (Nav.TryPath(a, b, out var points)) ...
using System.Collections.Generic;
using System.Numerics;
using System.Text.Json.Nodes;

namespace Bidulgi;

public static class Nav {
  static JsonArray V(Vector3 v) => new(v.X, v.Y, v.Z);
  static JsonNode? Ask(string op, GameObject who) => Engine.Request(new JsonObject { ["op"] = op, ["target"] = who.Id });

  public static void MoveTo(GameObject who, Vector3 position) =>
    Engine.Request(new JsonObject { ["op"] = "nav.moveto", ["target"] = who.Id, ["position"] = V(position) });
  public static void Follow(GameObject who, GameObject other) =>
    Engine.Request(new JsonObject { ["op"] = "nav.follow", ["target"] = who.Id, ["other"] = other.Id });
  public static void Stop(GameObject who) => Ask("nav.stop", who);
  /// <summary>"Idle", "Moving", "Arrived" or "Failed".</summary>
  public static string Status(GameObject who) => (Ask("nav.status", who) as JsonObject)?["status"]?.GetValue<string>() ?? "Idle";
  /// <summary>Metres left along the path.</summary>
  public static float Remaining(GameObject who) => (Ask("nav.remaining", who) as JsonObject)?["remaining"]?.GetValue<float>() ?? 0f;

  public static bool TryPath(Vector3 from, Vector3 to, out List<Vector3> points) {
    points = new();
    var r = Engine.Request(new JsonObject { ["op"] = "nav.path", ["from"] = V(from), ["to"] = V(to) }) as JsonObject;
    if (r == null || !r["reachable"]!.GetValue<bool>()) return false;
    foreach (var p in (JsonArray)r["points"]!) {
      var a = (JsonArray)p!;
      points.Add(new Vector3((float)a[0]!, (float)a[1]!, (float)a[2]!));
    }
    return true;
  }
}
