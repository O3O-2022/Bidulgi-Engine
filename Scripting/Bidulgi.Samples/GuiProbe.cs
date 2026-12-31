// OnGUI sample (GUI-5): a C# window with a button. BDG_ONGUI_TEST uses it.
using Bidulgi;

namespace Bidulgi.Samples;

public class GuiProbe : Behaviour {
  [Edit] public int clicks;
  [Edit] public float volume = 0.5f;

  void OnGUI() {
    GUI.Window("c", "C#", 510, 40, () => {
      GUI.Label($"clicks {clicks}");
      if (GUI.Button("Sharp")) ++clicks;
      volume = GUI.Slider("volume", volume, 0, 1);
    }, width: 170);
  }
}
