// N-5 "멀티플레이 기본" (BDG_MPPROJECT_TEST=1, run with a project made by `bdg new <dir> --multiplayer` as the working
// folder and BDG_ASSETS=<dir>/Assets). The project's option alone sets up Play: a listen server with a client window
// (nothing in this check touches the Play options but the port and the timeout). The editor hosts and gets
// "Player 0"; once "Player 1" (the client) is in, W is held in the editor: the template's NetPlayer moves Player 0,
// and the client's [ClientOnly] PlayerView logs "view: Player 0 moved". The [ServerOnly] GameRules logs joins on the
// host and never runs in the client. BDG_MPPROJECT_TEST=plain: a project without the option - Play stays standalone.
// The editor quits when done (at most 300 s). Run with --frames 100000.
void InjectMpProjectTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  namespace fs = std::filesystem;
  using clock = std::chrono::steady_clock;
  using T = bdg::InputEvent::Type;
  static std::vector<std::string> lines; // the editor's (server's) own log
  static clock::time_point started, pressed, released;
  static std::string clientLog;
  static int stage = 0;
  static bool optionOn = false;
  static float z0 = 0, z1 = 0;
  bdg::PlaySession& ps = bdg::PlaySession::Instance();
  const char* which = std::getenv("BDG_MPPROJECT_TEST");
  const bool plain = which && std::string(which) == "plain";
  auto seconds = [](clock::time_point t) { return std::chrono::duration<double>(clock::now() - t).count(); };
  auto byName = [&](const char* name) -> std::string {
    std::vector<std::string> stack(m->scene.Roots().begin(), m->scene.Roots().end());
    while (!stack.empty()) {
      const bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == name) return o->id;
      stack.insert(stack.end(), o->children.begin(), o->children.end());
    }
    return {};
  };
  auto z = [&](const std::string& id) {
    bdg::SceneObject* o = m->scene.Find(id);
    const bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<const bdg::Transform*>(c->data)->position.z : -999.f;
  };
  auto key = [&](bool down) {
    bdg::InputEvent ev{down ? T::KeyDown : T::KeyUp};
    ev.key = bdg::Key::W;
    e->window.InjectEvent(ev);
  };
  const fs::path logPath = fs::current_path() / ".cache" / "net" / "Client 1.log";
  auto clientHas = [&](const char* s) { // read again every 10 frames (small file)
    if (frame % 10 == 0) bdg::ReadTextU8(logPath.string(), clientLog);
    return clientLog.find(s) != std::string::npos;
  };
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(10)); // game time passes
  if (frame == 2) {
    optionOn = ps.options.mode == bdg::NetMode::ListenServer && ps.options.players == 2; // from ProjectSettings only
    if (plain) {
      const bool standalone = ps.options.mode == bdg::NetMode::Standalone && ps.options.players == 1 && !e->project.multiplayer.enabled;
      bdg::LogInfo("mp project test: plain={} (mode {}, {} player(s))", standalone ? 1 : 0, bdg::NetModeName(ps.options.mode), ps.options.players);
      stage = 9;
      e->quitNow = true;
      return;
    }
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.find("rules: ") != std::string_view::npos || l.find("view: ") != std::string_view::npos) lines.emplace_back(l); });
    std::error_code ec;
    fs::remove(logPath, ec);
    ps.options.port = 0; // any free port (CI machines run other checks)
    // a starved frame on software GL (two processes on a small CI machine) must not drop the client: 30 s, not 5 s
    ps.options.timeoutMs = 30000;
    TogglePlay(e);
    started = clock::now();
    stage = 1;
  }
  if (stage == 1 && ((byName("Player 0").size() && byName("Player 1").size() && clientHas("net: joined as player 1")) || seconds(started) > 150)) {
    z0 = z(byName("Player 0"));
    key(true); // the host walks (W: forward, -Z)
    pressed = clock::now();
    stage = 2;
  }
  if (stage == 2 && (std::fabs(z(byName("Player 0")) - z0) > 2.5f || seconds(pressed) > 10)) {
    key(false);
    z1 = z(byName("Player 0"));
    released = clock::now();
    stage = 3;
  }
  if (stage == 3 && (clientHas("view: Player 0 moved") || seconds(released) > 60)) stage = 4;
  if (stage >= 1 && stage < 4 && seconds(started) > 300) {
    bdg::LogError("mp project test: stage {} still waiting after {:.0f} s", stage, seconds(started));
    stage = 4;
  }
  if (stage == 4) {
    TogglePlay(e); // closes the client
    bdg::SetLogHook({});
    bdg::ReadTextU8(logPath.string(), clientLog);
    auto has = [&](const std::string& s) { return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; }); };
    const bool spawn = clientLog.find("net: joined as player 1") != std::string::npos;
    const bool moved = std::fabs(z1 - z0) > 1.5f;
    const bool seen = clientLog.find("view: Player 0 moved (seen by player 1 on Client)") != std::string::npos;
    const bool serverOnly = has("rules: running on Listen Server") && has("rules: player 1 joined") && clientLog.find("rules: ") == std::string::npos;
    bdg::LogInfo("mp project test: option={} spawn={} moved={} seen={} serveronly={} (player 0 z {:.2f} -> {:.2f}, {:.1f} s)", optionOn ? 1 : 0,
                 spawn ? 1 : 0, moved ? 1 : 0, seen ? 1 : 0, serverOnly ? 1 : 0, z0, z1, seconds(started));
    stage = 5;
    e->quitNow = true; // done: no need to wait for --frames
  }
}
BDG_EDITOR_TEST("BDG_MPPROJECT_TEST", InjectMpProjectTest, nullptr)
