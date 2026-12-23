// BDG_AI_TEST=1 (an empty project folder as BDG_ASSETS): the AI panel (QUEUE 6-6) with a FAKE agent program (BDG_AI_AGENT, a
// .cmd the test writes): never the real `claude`, a real call would spend the user's quota. The fake appends proposal lines
// (what `bdg mcp --propose` records) to the file the engine names. Checked:
//   off      AI is off by default; a request is refused; switching on first needs the consent click
//   proposed the proposal is listed as object / property / before -> after, and NOTHING changed yet
//   refused  a path outside the project, --project / --scene options and other commands are refused
//   applied  적용 runs the accepted ones through the command bus, the text file is written
//   undo     ONE Ctrl+Z reverts every command of that request
//   dropped  버리기 on a second proposal changes nothing
//   log      .cache/ai-usage.jsonl has the request / apply lines
//   conflict the scene changed after the review: 적용 marks the stale command and keeps it, applies the rest
//   stop     중단 ends the agent and its child programs; timeout: the time limit does the same
//   explain  "AI에게 설명" sends the error text and the source lines to the agent
namespace aitest {
std::string off = "-", proposed = "-", refused = "-", applied = "-", undo = "-", dropped = "-", explain = "-", panel = "-", usage = "-", conflict = "-", stop = "-", timeout = "-";
int stage = 0, since = 0;
std::chrono::steady_clock::time_point stopWatch;
bool stopBtn = false;
std::string beforeName;
}
void InjectAiTest(bdg_engine* e, int frame, float) {
  using namespace aitest;
  namespace fs = std::filesystem;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !e->assetsOpen) return;
  const fs::path root = bdg::PathU8(e->assets.Root()).parent_path();
  const fs::path script = root / "Assets" / "Scripts" / "AiMade.cs";
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("ai test: {} {}: {}", name, target, err);
  };
  auto nameOf = [&](const char* id) { const bdg::SceneObject* o = m->scene.Find(id); return o ? o->name : std::string("(none)"); };
  auto waitFor = [&](int minFrames) { // the agent is a child process: give it wall-clock time, not only frames
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return frame > since + minFrames;
  };
  if (e->ai.Busy()) std::this_thread::sleep_for(std::chrono::milliseconds(10)); // the agent is a child process
  if (frame == 1) {
    std::error_code ec;
    fs::create_directories(root / ".cache", ec);
    const fs::path cmd = root / ".cache" / "fake-agent.cmd";
    std::ofstream f(cmd, std::ios::binary);
    f << "@echo off\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"cli\":[\"set\",\"d1\",\"name=Renamed by AI\"]}\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"cli\":[\"add\",\"d2\",\"--name\",\"FromAI\"]}\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"file\":\"Assets/Scripts/AiMade.cs\",\"content\":\"class AiMade {}\"}\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"file\":\"../outside.txt\",\"content\":\"x\"}\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"cli\":[\"set\",\"d1\",\"name=x\",\"--project\",\"C:/other\"]}\r\n"
         ">>\"%BDG_AI_PROPOSAL%\" echo {\"cli\":[\"shell\",\"rm\"]}\r\n"
         "echo Renamed d1 and added d2.\r\n";
    f.close();
    _putenv_s("BDG_AI_AGENT", bdg::PathToU8(cmd).c_str());
    run("add", "", R"({"id":"d1","name":"Player"})");
    beforeName = "Player";
  }
  const char* hold = std::getenv("BDG_AI_HOLD"); // screenshots: "consent" stops before the switch-on, "proposal" before 적용
  if (frame == 3 && hold && std::string(hold) == "consent") {
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("ai");
    return;
  }
  if (hold && std::string(hold) == "consent") return;
  if (frame == 3) {
    const bool askedOff = e->ai.Ask(*m, "x"); // off by default
    off = !e->ai.Enabled() && !askedOff ? "1" : "0(enabled by default)";
    const bool noConsent = !e->ai.SetEnabled(true, false); // the first switch-on needs the consent click
    off = off == "1" && noConsent && !e->ai.Enabled() && e->ai.SetEnabled(true, true) && e->ai.Enabled() ? "1" : "0(consent flow)";
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("ai");
  }
  if (frame == 5) {
    panel = e->editor->Find("ai.send") && e->editor->Find("ai.toggle") ? "1" : "0";
    if (e->ai.Ask(*m, "d1 이름을 바꾸고 d2를 추가해 줘")) { stage = 1; since = frame; }
    else bdg::LogError("ai test: Ask refused: {}", e->ai.Status());
  }
  if (stage == 1 && !e->ai.Busy() && waitFor(1)) {
    const auto& ch = e->ai.Changes();
    const bool listed = ch.size() == 6 && e->ai.Applicable() == 3;
    const bool lines = !ch.empty() && !ch[0].lines.empty() && ch[0].lines[0].find("Player") != std::string::npos &&
                       ch[0].lines[0].find("name") != std::string::npos && ch[0].lines[0].find("Renamed by AI") != std::string::npos && ch[0].lines[0].find("→") != std::string::npos;
    const bool untouched = nameOf("d1") == "Player" && !m->scene.Find("d2") && !fs::exists(script);
    proposed = listed && lines && untouched ? "1" : std::format("0(changes {} ok {} lines {} untouched {} first '{}')", ch.size(), e->ai.Applicable(), lines, untouched,
                                                                  ch.empty() || ch[0].lines.empty() ? "" : ch[0].lines[0]);
    bool r = ch.size() == 6;
    for (size_t i : {3u, 4u, 5u}) r = r && i < ch.size() && !ch[i].refused.empty();
    refused = r && !fs::exists(root.parent_path() / "outside.txt") ? "1" : "0";
    if (hold) { stage = 9; return; }
    stage = 2;
    since = frame;
    e->ai.Apply(*m);
    return;
  }
  if (stage == 2 && frame > since + 1) {
    applied = nameOf("d1") == "Renamed by AI" && m->scene.Find("d2") && nameOf("d2") == "FromAI" && fs::exists(script) ? "1" : "0";
    std::string err;
    m->bus.Undo(&err); // ONE step for the whole request
    undo = nameOf("d1") == "Player" && !m->scene.Find("d2") ? "1" : std::format("0(d1 '{}' d2 {})", nameOf("d1"), m->scene.Find("d2") != nullptr);
    std::error_code ec;
    fs::remove(script, ec);
    stage = 3;
    since = frame;
    if (!e->ai.Ask(*m, "once more")) bdg::LogError("ai test: second Ask refused: {}", e->ai.Status());
    return;
  }
  if (stage == 3 && !e->ai.Busy() && waitFor(1)) {
    const size_t n = e->ai.Changes().size();
    e->ai.Discard();
    dropped = n == 6 && e->ai.Changes().empty() && nameOf("d1") == "Player" && !m->scene.Find("d2") && !fs::exists(script) ? "1" : std::format("0(n {} name {})", n, nameOf("d1"));
    stage = 4;
    since = frame;
    e->ai.Explain(*m, "Scripts/Boom.cs:3: NullReferenceException in Boom", "   3| var x = target.name;");
    return;
  }
  if (stage == 4 && !e->ai.Busy() && waitFor(1)) {
    std::ifstream in(root / ".cache" / "ai-prompt.txt", std::ios::binary);
    const std::string prompt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    explain = prompt.find("NullReferenceException in Boom") != std::string::npos && prompt.find("var x = target.name;") != std::string::npos ? "1" : "0";
    e->ai.Discard();
    stage = 5;
    since = frame;
    e->ai.Ask(*m, "conflict test"); // the user changes d1 while the agent's proposal waits
    return;
  }
  if (stage == 5 && !e->ai.Busy() && waitFor(1)) { // 4: the scene changed after the review
    { std::string o, er; bdg::RunCliLive({"set", "d1", "name=ChangedByUser"}, m->scene, m->bus, m->sceneName, m->scenePath, o, er, root); } // the user edits meanwhile
    e->ai.Apply(*m);
    size_t kept = 0;
    for (const auto& c : e->ai.Changes()) kept += c.conflict;
    conflict = nameOf("d1") == "ChangedByUser" && nameOf("d2") == "FromAI" && kept == 1 && e->ai.Changes().size() == 4 ? "1"
               : std::format("0(d1 '{}' d2 '{}' kept {} left {})", nameOf("d1"), nameOf("d2"), kept, e->ai.Changes().size());
    std::error_code ec;
    fs::remove(script, ec);
    e->ai.Discard();
    _putenv_s("BDG_AI_AGENT", bdg::PathToU8(root / ".cache" / "slow-agent.cmd").c_str());
    std::ofstream f(root / ".cache" / "slow-agent.cmd", std::ios::binary);
    f << "@echo off\r\nping -n 40 127.0.0.1 >nul\r\n";
    f.close();
    stage = 6;
    since = frame;
    if (!e->ai.Ask(*m, "slow one")) bdg::LogError("ai test: slow Ask refused");
    return;
  }
  if (stage == 6 && frame == since + 6) { // 3: 중단 ends the agent and its children
    stopWatch = std::chrono::steady_clock::now();
    if (const bdg::Widget* b = e->editor->Find("ai.stop")) stopBtn = b->onClick != nullptr;
    e->ai.Stop();
  }
  if (stage == 6 && frame > since + 6 && !e->ai.Busy()) {
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - stopWatch).count();
    stop = secs < 5.0 && stopBtn && e->ai.Changes().empty() && e->ai.Status().find("중단") != std::string::npos ? "1" : std::format("0({:.1f}s btn {} '{}')", secs, stopBtn, e->ai.Status());
    _putenv_s("BDG_AI_TIMEOUT_MS", "700"); // the time limit
    stopWatch = std::chrono::steady_clock::now();
    stage = 7;
    since = frame;
    if (!e->ai.Ask(*m, "slow two")) bdg::LogError("ai test: timeout Ask refused");
    return;
  }
  if (stage == 7 && frame > since + 1 && !e->ai.Busy()) {
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - stopWatch).count();
    timeout = secs < 8.0 && e->ai.Status().find("시간 제한") != std::string::npos ? "1" : std::format("0({:.1f}s '{}')", secs, e->ai.Status());
    _putenv_s("BDG_AI_TIMEOUT_MS", "");
    std::ifstream lg(e->ai.UsageLog(), std::ios::binary);
    const std::string logText((std::istreambuf_iterator<char>(lg)), std::istreambuf_iterator<char>());
    usage = logText.find("\"event\":\"request\"") != std::string::npos && logText.find("\"event\":\"apply\"") != std::string::npos &&
                    logText.find("\"event\":\"discard\"") != std::string::npos && logText.find("sk-") == std::string::npos ? "1" : "0";
    e->ai.SetEnabled(false);
    stage = 8;
  }
  if (stage == 6 || stage == 7) std::this_thread::sleep_for(std::chrono::milliseconds(15));
}
void ReportAiTest(bdg_engine*) {
  using namespace aitest;
  bdg::LogInfo("ai test: off={} panel={} proposed={} refused={} applied={} undo={} dropped={} explain={} log={} conflict={} stop={} timeout={}", off, panel, proposed, refused, applied, undo, dropped, explain, usage, conflict, stop, timeout);
}
BDG_EDITOR_TEST("BDG_AI_TEST", InjectAiTest, ReportAiTest)
