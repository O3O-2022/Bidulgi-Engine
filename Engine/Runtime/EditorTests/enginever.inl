// Engine versions side by side (BDG_ENGINEVER_TEST=1 with BDG_HUB=1, BDG_HUB_NOLAUNCH=1, BDG_RECENTS=<file>, BDG_ENGINES=<folder>,
// BDG_ENGINE_VERSION=1.2.3, no project, BDG_ASSETS unset): four projects that record an engine version, opened from the hub:
//   "VerSame"  1.2.3: opens here (nothing asked);  "VerOther" 7.1.0 (an engine of that version is installed): the hub starts
//   that editor (logged: relaunchExe) and does not open it here;  "VerNew" 9.0.0 (not installed): refused with a message that
//   says nothing is downloaded;  "VerOld" 1.1.0 (not installed): asks, and "열고 프로젝트 버전도 바꾸기" opens it and writes
//   1.2.3 into its .bdgproject. The recent list shows each project's engine version.
namespace engineverttest {
std::string same = "-", launch = "-", blocked = "-", ask = "-", record = "-", badge = "-", legacy = "-";
int phase = 0, phaseFrame = 0;
std::string root;
} // namespace engineverttest
void InjectEngineVerTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  using namespace engineverttest;
  bdg::UIContext& hub = *e->hub;
  auto next = [&] { ++phase; phaseFrame = frame; };
  const int since = frame - phaseFrame;
  if (since < 3) return;
  auto proj = [&](const char* name, const char* engine) {
    const fs::path d = bdg::PathU8(root) / name;
    std::error_code ec;
    fs::create_directories(d / "Assets", ec);
    fs::create_directories(d / "Scenes", ec);
    if (engine) bdg::WriteProjectFile(bdg::PathToU8(d), name, engine);
    return bdg::PathToU8(d);
  };
  switch (phase) {
    case 0: {
      root = bdg::PathToU8(fs::temp_directory_path() / "bdg-enginever-check");
      std::error_code ec;
      fs::remove_all(bdg::PathU8(root), ec);
      const std::string base = bdg::EngineRegistry::DefaultRoot(); // BDG_ENGINES: a fake engine 7.1.0 (the file only has to exist)
      fs::create_directories(bdg::PathU8(base) / "7.1.0", ec);
      std::ofstream(bdg::PathU8(base) / "7.1.0" / "BidulgiEditor.exe", std::ios::binary) << "x";
      bdg::RecentProjects r;
      r.Load();
      for (auto [n, v] : {std::pair<const char*, const char*>{"VerSame", "1.2.3"}, {"VerOther", "7.1.0"}, {"VerNew", "9.0.0"}, {"VerOld", "1.1.0"}, {"Legacy", nullptr}})
        r.Touch(proj(n, v), n, "basic3d", bdg::RecentProjects::Now());
      r.Save();
      e->hubScreen.Refresh();
      badge = e->hubScreen.ProjectVersion(bdg::PathToU8(bdg::PathU8(root) / "VerNew")) == "9.0.0" && e->hubScreen.ProjectVersion(bdg::PathToU8(bdg::PathU8(root) / "Legacy")).empty() &&
                      e->hubScreen.Engines().size() >= 2
                  ? "1" : "0";
      // the two that need nothing asked and the engine launch
      e->hubScreen.onOpen(bdg::PathToU8(bdg::PathU8(root) / "VerOther"));
      launch = e->relaunchPath.find("VerOther") != std::string::npos && e->relaunchExe.find("7.1.0") != std::string::npos && !e->assetsOpen ? "1" : "0";
      e->relaunchPath.clear();
      e->relaunchExe.clear();
      e->hubScreen.onOpen(bdg::PathToU8(bdg::PathU8(root) / "VerNew"));
      const bdg::UIContext::Dialog* d = hub.CurrentDialog();
      blocked = d && d->buttons.size() == 1 && d->message.find("서버") != std::string::npos && !e->assetsOpen && e->relaunchPath.empty() ? "1" : "0";
      hub.CloseDialog();
      e->hubScreen.onOpen(bdg::PathToU8(bdg::PathU8(root) / "VerOld"));
      d = hub.CurrentDialog();
      ask = d && d->buttons.size() == 3 && !e->assetsOpen ? "1" : "0";
      next();
      break;
    }
    case 1: { // 열고 프로젝트 버전도 바꾸기
      const bdg::UIContext::Dialog* d = hub.CurrentDialog();
      if (d && d->buttons.size() == 3) {
        const std::vector<bdg::UIContext::DialogButton> buttons = d->buttons;
        hub.CloseDialog();
        buttons[1].run(*d);
      }
      bdg::ProjectFile pf;
      record = bdg::ReadProjectFile(bdg::PathToU8(bdg::PathU8(root) / "VerOld"), pf) && pf.engine == "1.2.3" && e->assetsOpen ? "1" : "0";
      next();
      break;
    }
    case 2: {
      bdg::LogInfo("enginever test: badge={} launch={} blocked={} ask={} record={}", badge, launch, blocked, ask, record);
      next();
      break;
    }
    default: break;
  }
}
BDG_EDITOR_TEST("BDG_ENGINEVER_TEST", InjectEngineVerTest, nullptr)
