// Behavior tree sample (AI-2): does the tree's "Taunt" task from C#. BDG_BTREE_TEST uses it.
using Bidulgi;

namespace Bidulgi.Samples;

public class BtProbe : Behaviour {
  [Edit] public int taunts;

  async void Taunt() {
    await Wait(0.1f);
    ++taunts;
    BT.Finish(gameObject);
  }
}
