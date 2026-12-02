// Custom anim notify states (lane C, Docs/features/animation.md "애니메이션 편집"): a class deriving from
// AnimNotifyState, named by an "event" notify state on a clip or montage timeline, gets one instance per state:
// NotifyBegin when the timeline enters it, NotifyTick(dt) every frame inside, NotifyEnd when it leaves — End also
// comes when the montage is interrupted, blended out or stopped, when a looping clip wraps, and when play stops.
//
//   public class SwordTrail : AnimNotifyState {
//     public override void NotifyBegin() { Debug.Log($"{gameObject.Name}: trail on for {Duration} s"); }
//     public override void NotifyEnd() { Debug.Log("trail off"); }
//   }
//
// Behaviours on the object hear OnAnimNotifyBegin(string name) / OnAnimNotifyEnd(string name) for every event notify
// state, and OnMontageBlendingOut(string montage, bool interrupted) / OnMontageEnded(string montage, bool interrupted).
using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.Loader;
using System.Text.Json.Nodes;

namespace Bidulgi;

public abstract class AnimNotifyState {
  public GameObject gameObject { get; internal set; } = null!;
  public string Name { get; internal set; } = "";
  public float Duration { get; internal set; } // seconds on the timeline
  public virtual void NotifyBegin() { }
  public virtual void NotifyTick(float dt) { }
  public virtual void NotifyEnd() { }
}

internal static class AnimNotifyStates {
  static readonly Dictionary<string, Type> s_types = new();
  static readonly Dictionary<string, AnimNotifyState> s_live = new(); // by state key (object|source|index)

  internal static void Register(Assembly asm) {
    foreach (Type t in asm.GetTypes())
      if (t.IsClass && !t.IsAbstract && t.IsSubclassOf(typeof(AnimNotifyState)) && t.GetConstructor(Type.EmptyTypes) != null) s_types[t.Name] = t;
  }
  internal static void Forget(AssemblyLoadContext ctx) {
    var gone = new List<string>();
    foreach (var kv in s_types)
      if (AssemblyLoadContext.GetLoadContext(kv.Value.Assembly) == ctx) gone.Add(kv.Key);
    foreach (string k in gone) s_types.Remove(k);
    var dead = new List<string>();
    foreach (var kv in s_live)
      if (AssemblyLoadContext.GetLoadContext(kv.Value.GetType().Assembly) == ctx) dead.Add(kv.Key);
    foreach (string k in dead) s_live.Remove(k);
  }
  internal static int Live => s_live.Count;

  // method: "ns:begin" / "ns:tick" / "ns:end"; json: {"cls","object","key","dt","duration"}
  internal static void Dispatch(string method, string json) {
    JsonNode? j = JsonNode.Parse(json);
    string cls = j?["cls"]?.GetValue<string>() ?? "", key = j?["key"]?.GetValue<string>() ?? "";
    string phase = method.Length > 3 ? method[3..] : "";
    try {
      if (phase == "begin") {
        if (!s_types.TryGetValue(cls, out Type? t)) return; // a plain named state: Behaviours hear OnAnimNotifyBegin
        var s = (AnimNotifyState)Activator.CreateInstance(t)!;
        s.gameObject = new GameObject(j?["object"]?.GetValue<string>() ?? "");
        s.Name = cls;
        s.Duration = j?["duration"]?.GetValue<float>() ?? 0f;
        s_live[key] = s;
        s.NotifyBegin();
      } else if (phase == "tick") {
        if (s_live.TryGetValue(key, out var s)) s.NotifyTick(j?["dt"]?.GetValue<float>() ?? 0f);
      } else if (phase == "end") {
        if (s_live.Remove(key, out var s)) s.NotifyEnd();
      }
    } catch (Exception e) {
      Debug.LogError($"C#: {cls}.Notify{phase}: {(e is TargetInvocationException { InnerException: { } inner } ? inner.Message : e.Message)}");
    }
  }
}
