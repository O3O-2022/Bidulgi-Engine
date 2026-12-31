// BDG_SETTINGSAPI_TEST=1 (BDG_SCRIPT_ASSEMBLIES = the samples, --frames 24): a C# behaviour sets and applies player settings
// in Play and asks what this PC can show; the answer must match the renderer's.
namespace settingsapitest {
std::string probe;
}
void InjectSettingsApiTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.rfind("settings probe: ", 0) == 0) settingsapitest::probe = l; });
    gfxtest::Run(m, "add", "", R"({"id":"sdrv","name":"Driver"})");
    gfxtest::Run(m, "addcomp", "sdrv", R"({"type":"SettingsProbe"})");
  }
  if (frame == 4) TogglePlay(e);
  if (frame == 20) TogglePlay(e);
}
void ReportSettingsApiTest(bdg_engine* e) {
  bdg::SetLogHook({});
  bdg::LogInfo("settingsapi test: {} renderer={}", settingsapitest::probe.empty() ? std::string("(no probe line)") : settingsapitest::probe,
               e->r3d && e->r3d->RayTracingAvailable() ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_SETTINGSAPI_TEST", InjectSettingsApiTest, ReportSettingsApiTest)

// BDG_PSSEARCH=<text> (with BDG_SCREENSHOT): Project Settings with its search box filled, for a picture of the matching rows.
void InjectSettingsSearch(bdg_engine* e, int frame, float) {
  if (frame != 3) return;
  if (bdg::Widget* w = e->editor->Find("ps.search")) {
    w->text2 = std::getenv("BDG_PSSEARCH");
    if (w->onEdit) w->onEdit(*w);
  }
}
void ReportSettingsSearch(bdg_engine*) {}
BDG_EDITOR_TEST("BDG_PSSEARCH", InjectSettingsSearch, ReportSettingsSearch)
