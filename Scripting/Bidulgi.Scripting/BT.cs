// Behavior trees from C# (AI-2, Docs/features/behavior-tree.md):
//
//   async void Attack() { await Wait(0.5f); BT.Finish(gameObject, true); }   // a "Script" task named Attack
//   void AttackAbort() { }                                                  // the tree gave it up
//   BT.Set(gameObject, "target", player);   float d = BT.Get<float>(gameObject, "distance");
using System.Numerics;
using System.Text.Json.Nodes;

namespace Bidulgi;

public static class BT {
  public static void Finish(GameObject who, bool success = true) =>
    Engine.Request(new JsonObject { ["op"] = "bt.finish", ["target"] = who.Id, ["success"] = success });

  static void Put(GameObject who, string key, JsonNode? value) =>
    Engine.Request(new JsonObject { ["op"] = "bt.set", ["target"] = who.Id, ["key"] = key, ["value"] = value });
  public static void Set(GameObject who, string key, bool value) => Put(who, key, JsonValue.Create(value));
  public static void Set(GameObject who, string key, float value) => Put(who, key, JsonValue.Create(value));
  public static void Set(GameObject who, string key, string value) => Put(who, key, JsonValue.Create(value));
  public static void Set(GameObject who, string key, Vector3 value) => Put(who, key, new JsonArray(value.X, value.Y, value.Z));
  public static void Set(GameObject who, string key, GameObject value) => Put(who, key, JsonValue.Create(value.Id));
  public static void Clear(GameObject who, string key) => Put(who, key, JsonValue.Create(""));

  /// <summary>The value as JSON (null: not set); the typed getters below are usually what you want.</summary>
  public static JsonNode? Get(GameObject who, string key) =>
    (Engine.Request(new JsonObject { ["op"] = "bt.get", ["target"] = who.Id, ["key"] = key }) as JsonObject)?["value"];
  public static float GetFloat(GameObject who, string key) => Get(who, key) is JsonValue v && v.TryGetValue(out float f) ? f : 0f;
  public static bool GetBool(GameObject who, string key) => Get(who, key) is JsonValue v && v.TryGetValue(out bool b) && b;
  /// <summary>Text, or the id of an object value.</summary>
  public static string GetString(GameObject who, string key) => Get(who, key) is JsonValue v && v.TryGetValue(out string? s) ? s ?? "" : "";
  public static Vector3 GetVector3(GameObject who, string key) =>
    Get(who, key) is JsonArray a ? new Vector3((float)a[0]!, (float)a[1]!, (float)a[2]!) : Vector3.Zero;
}
