// Behavior tree sample (AI-2): does the tree's "Taunt" task and counts what an AIPerception sees. BDG_BTREE_TEST and
// BDG_SENSE_TEST use it.
using Bidulgi;

namespace Bidulgi.Samples;

public class BtProbe : Behaviour {
  [Edit] public int taunts;
  [Edit] public int sights;

  void OnTargetSeen() => ++sights; // AI-3

  async void Taunt() {
    await Wait(0.1f);
    ++taunts;
    BT.Finish(gameObject);
  }
}
