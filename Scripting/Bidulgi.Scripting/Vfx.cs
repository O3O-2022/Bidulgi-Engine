// Particle effects from C# (queue 6-VFX P-1), the easy-API way (Docs/features/easy-api.md):
//
//   Vfx.Play("Spark", hit.point);                       // a .vfx under Assets, by name or Assets-relative path
//   Effect smoke = Vfx.Play("Effects/Smoke.vfx", transform.Position);  smoke.Stop();
//
// One-shot effects remove themselves when their particles are gone. A ParticleSystem component plays an effect at its
// object instead (Get<ParticleSystem>().Play()). A missing effect is a warning and an empty Effect, not an exception.
using System.Numerics;
using System.Text.Json.Nodes;

namespace Bidulgi;

// A playing effect. Stop() ends emitting (the live particles finish); Stop(clear: true) removes them at once.
public sealed class Effect {
  public static readonly Effect None = new(0);
  public int Id { get; }
  internal Effect(int id) => Id = id;
  public bool Playing => Id != 0 && Engine.Request(new JsonObject { ["op"] = "vfx.playing", ["id"] = Id })!.GetValue<bool>();
  public int Particles => Id == 0 ? 0 : Engine.Request(new JsonObject { ["op"] = "vfx.alive", ["id"] = Id })!.GetValue<int>();
  // Sets a system parameter of this playing effect ("params" in the .vfx): a number, a vector, a colour (RGB or RGBA).
  public Effect Set(string name, float value) => Vfx.Set(Id, name, JsonValue.Create(value)!, this);
  public Effect Set(string name, Vector3 value) => Vfx.Set(Id, name, Engine.ToNode(value)!, this);
  public Effect Set(string name, Vector4 rgba) => Vfx.Set(Id, name, new JsonArray(rgba.X, rgba.Y, rgba.Z, rgba.W), this);
  public void Stop(bool clear = false) { if (Id != 0) Engine.Request(new JsonObject { ["op"] = "vfx.stop", ["id"] = Id, ["clear"] = clear }); }
}

public static class Vfx {
  // rotation: degrees (the effect's up / cone axis turned by it); seed 0 = a new one each time.
  public static Effect Play(string effect, Vector3 position, Vector3? rotation = null, int seed = 0) {
    var r = new JsonObject { ["op"] = "vfx.play", ["effect"] = effect, ["at"] = Engine.ToNode(position), ["seed"] = seed };
    if (rotation is Vector3 rot) r["rotation"] = Engine.ToNode(rot);
    try { return new Effect(Engine.Request(r)!.GetValue<int>()); }
    catch (EngineException e) { Debug.LogWarning("Vfx.Play: " + e.Message); return Effect.None; }
  }
  // The same on an object's ParticleSystem; the value stays when the effect plays again.
  public static void Set(GameObject target, string name, float value) => Set(target.Id, name, JsonValue.Create(value)!);
  public static void Set(GameObject target, string name, Vector3 value) => Set(target.Id, name, Engine.ToNode(value)!);
  public static void Set(GameObject target, string name, Vector4 rgba) => Set(target.Id, name, new JsonArray(rgba.X, rgba.Y, rgba.Z, rgba.W));
  internal static Effect Set(JsonNode target, string name, JsonNode value, Effect? effect = null) {
    if (effect is { Id: 0 }) return effect; // the effect never started (already warned)
    try { Engine.Request(new JsonObject { ["op"] = "vfx.set", ["effect"] = target, ["name"] = name, ["value"] = value }); }
    catch (EngineException e) { Debug.LogWarning("Vfx.Set: " + e.Message); }
    return effect ?? Effect.None;
  }
  // Particles alive in the whole game now.
  public static int Particles => Engine.Request(new JsonObject { ["op"] = "vfx.alive" })!.GetValue<int>();
}
