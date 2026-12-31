// The player settings from C# (BDG_SETTINGSAPI_TEST): set, apply, read back, ask what this PC can show.
using Bidulgi;

namespace Bidulgi.Samples;

public class SettingsProbe : Behaviour {
  void Start() {
    Settings.Set("graphics.rayShadows", "On");
    Settings.Apply();
    bool set = Settings.Get<string>("graphics.rayShadows") == "On";
    bool rays = Settings.IsSupported("graphics.rayShadows"), other = Settings.IsSupported("graphics.vsync"), unknown = Settings.IsSupported("graphics.nothing");
    Settings.Set("graphics.rayShadows", "Default");
    Debug.Log($"settings probe: set={(set ? 1 : 0)} rays={(rays ? 1 : 0)} other={(other ? 1 : 0)} unknown={(unknown ? 1 : 0)}");
  }
}
