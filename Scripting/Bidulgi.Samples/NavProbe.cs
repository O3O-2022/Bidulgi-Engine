// Navigation sample (AI-1): walks to a point when play starts and counts what it is told. BDG_NAV_TEST uses it.
using System.Numerics;
using Bidulgi;

namespace Bidulgi.Samples;

public class NavProbe : Behaviour {
  [Edit] public float goalX;
  [Edit] public float goalZ;
  [Edit] public int arrived;
  [Edit] public int failed;

  void Start() => Nav.MoveTo(gameObject, new Vector3(goalX, 0, goalZ));
  void OnNavArrived() => ++arrived;
  void OnNavFailed() => ++failed;
}
