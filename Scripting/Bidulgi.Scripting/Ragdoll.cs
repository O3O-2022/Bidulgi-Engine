// Ragdolls from scripts (7-1b), the easy-API way: the same names as Lua and the graph's Api.Ragdoll nodes.
//
//   Ragdoll.Enable(gameObject);              // death: blend from the animation into physics
//   Ragdoll.BlendTo(gameObject, 0.5f, 0.3f); // half limp over 0.3 s; 0 = back to the Animator
//   Ragdoll.Disable(gameObject);             // back to the animation
//   Ragdoll.Hit(enemy, "Spine2", hitDir * 40f); // hit reaction: the bones under hitRoot go limp for a moment
//
// The component's own methods do the same: GetComponent<Ragdoll>().Enable().
using System.Numerics;

namespace Bidulgi;

public sealed partial class Ragdoll {
  public static void Enable(GameObject target) => target.GetComponent<Ragdoll>()?.Enable();
  public static void Disable(GameObject target) => target.GetComponent<Ragdoll>()?.Disable();
  public static void BlendTo(GameObject target, float weight, float seconds = 0.2f) => target.GetComponent<Ragdoll>()?.BlendTo(weight, seconds);
  public static void Hit(GameObject target, string bone, Vector3 impulse) => target.GetComponent<Ragdoll>()?.Hit(bone, impulse);
}
