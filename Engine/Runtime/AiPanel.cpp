#include "Runtime/AiPanel.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Runtime/EditorModel.h"
#include "Scene/SceneFile.h"
#include "Tools/Cli.h"
#include "Tools/Mcp.h"
#include "UI/Dock.h"
#include "UI/UI.h"
#include <yyjson.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace bdg {
namespace fs = std::filesystem;
namespace {
using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
Doc Parse(std::string_view s) { return Doc(yyjson_read(s.data(), s.size(), 0), yyjson_doc_free); }
std::string Str(yyjson_val* o, const char* k) {
  const char* s = yyjson_get_str(yyjson_obj_get(o, k));
  return s ? s : "";
}
std::string Q(std::string_view s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else if (c == '\t') o += "\\t";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
std::string ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
void WriteAll(const fs::path& p, const std::string& text) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << text;
}
std::vector<std::string> Lines(const std::string& t) {
  std::vector<std::string> v;
  size_t p = 0;
  while (p < t.size()) {
    size_t e = t.find('\n', p);
    if (e == std::string::npos) e = t.size();
    std::string l = t.substr(p, e - p);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    v.push_back(std::move(l));
    p = e + 1;
  }
  return v;
}

// ---- readable changes -----------------------------------------------------------------------------------------------
// A scene object line flattened to "path -> value text" (Transform.position[0] -> 3).
void Flatten(yyjson_val* v, const std::string& path, std::map<std::string, std::string>& out) {
  if (yyjson_is_obj(v)) {
    size_t i, n;
    yyjson_val *k, *x;
    yyjson_obj_foreach(v, i, n, k, x) Flatten(x, path.empty() ? yyjson_get_str(k) : path + "." + yyjson_get_str(k), out);
  } else if (yyjson_is_arr(v)) {
    size_t i, n;
    yyjson_val* x;
    yyjson_arr_foreach(v, i, n, x) Flatten(x, std::format("{}[{}]", path, i), out);
  } else {
    size_t len = 0;
    char* s = yyjson_val_write(v, 0, &len);
    std::string t = s ? std::string(s, len) : "";
    std::free(s);
    if (t.size() >= 2 && t.front() == '"') t = t.substr(1, t.size() - 2);
    out[path] = t;
  }
}
struct ObjLine { std::string name; std::map<std::string, std::string> fields; };
std::map<std::string, ObjLine> ObjectsOf(const std::string& sceneText) {
  std::map<std::string, ObjLine> m;
  for (const std::string& l : Lines(sceneText)) {
    Doc d = Parse(l);
    yyjson_val* r = d ? yyjson_doc_get_root(d.get()) : nullptr;
    const std::string id = Str(r, "id");
    if (id.empty()) continue;
    ObjLine o;
    o.name = Str(r, "name");
    Flatten(r, "", o.fields);
    m[id] = std::move(o);
  }
  return m;
}
// object, property, before -> after.
std::vector<std::string> DescribeSceneChange(const std::string& before, const std::string& after) {
  const auto a = ObjectsOf(before), b = ObjectsOf(after);
  std::vector<std::string> out;
  for (const auto& [id, o] : b) {
    const std::string who = o.name.empty() ? id : o.name + " (" + id + ")";
    auto it = a.find(id);
    if (it == a.end()) { out.push_back(std::format("+ 새 오브젝트 {}", who)); continue; }
    for (const auto& [path, val] : o.fields) {
      if (path == "id") continue;
      auto f = it->second.fields.find(path);
      if (f == it->second.fields.end()) out.push_back(std::format("{} · {}: (없음) → {}", who, path, val));
      else if (f->second != val) out.push_back(std::format("{} · {}: {} → {}", it->second.name.empty() ? id : it->second.name, path, f->second, val));
    }
    for (const auto& [path, val] : it->second.fields)
      if (!o.fields.count(path)) out.push_back(std::format("{} · {}: {} → (없음)", who, path, val));
  }
  for (const auto& [id, o] : a)
    if (!b.count(id)) out.push_back(std::format("- 삭제 {}", o.name.empty() ? id : o.name + " (" + id + ")"));
  return out;
}
std::vector<std::string> DescribeTextDiff(const std::string& before, const std::string& after, bool existed) {
  std::vector<std::string> out;
  if (!existed) out.push_back("(새 파일)");
  const auto a = Lines(before), b = Lines(after);
  const std::set<std::string> sa(a.begin(), a.end()), sb(b.begin(), b.end());
  for (const std::string& l : a)
    if (!sb.count(l)) out.push_back("- " + l);
  for (const std::string& l : b)
    if (!sa.count(l)) out.push_back("+ " + l);
  if (out.size() > 40) { const size_t n = out.size(); out.resize(40); out.push_back(std::format("… ({}줄 더)", n - 40)); }
  return out;
}
// What the proposal expects to find (the "before" values it was reviewed against), only for values the proposal itself
// does not change earlier: a later command of the same request builds on the earlier ones.
std::vector<AiCheck> MakeChecks(const std::map<std::string, ObjLine>& base, const std::map<std::string, ObjLine>& before, const std::map<std::string, ObjLine>& after) {
  std::vector<AiCheck> out;
  for (const auto& [id, o] : after) {
    auto b = before.find(id);
    if (b == before.end()) { // added by this command
      if (!base.count(id)) out.push_back({id, "", "", true, false});
      continue;
    }
    auto base_it = base.find(id);
    if (base_it == base.end()) continue; // made by an earlier command of this request
    for (const auto& [path, val] : o.fields) {
      auto f = b->second.fields.find(path);
      if (f != b->second.fields.end() && f->second != val) {
        auto bf = base_it->second.fields.find(path);
        if (bf != base_it->second.fields.end() && bf->second == f->second) out.push_back({id, path, f->second});
      }
    }
  }
  for (const auto& [id, o] : before) {
    if (after.count(id) || !base.count(id)) continue;
    out.push_back({id, "", "", false, true}); // deleted: it must still be there ...
    for (const auto& [path, val] : o.fields) {
      auto bf = base.at(id).fields.find(path);
      if (bf != base.at(id).fields.end() && bf->second == val) out.push_back({id, path, val}); // ... and unchanged
    }
  }
  return out;
}
std::string CheckNow(const AiCheck& c, const std::map<std::string, ObjLine>& now) {
  auto it = now.find(c.object);
  if (c.expectMissing) return it == now.end() ? "" : std::format("{}: 그 id의 오브젝트가 이미 생겼습니다", c.object);
  if (it == now.end()) return std::format("{}: 오브젝트가 없어졌습니다", c.object);
  if (c.path.empty()) return "";
  auto f = it->second.fields.find(c.path);
  const std::string cur = f == it->second.fields.end() ? "(없음)" : f->second;
  if (cur != c.expected) return std::format("{} · {}: 검토할 때 {}, 지금은 {}", it->second.name.empty() ? c.object : it->second.name, c.path, c.expected, cur);
  return "";
}
bool AllowedVerb(const std::string& v) { return v == "set" || v == "add" || v == "del" || v == "addcomp" || v == "rmcomp"; }

// ---- running a program (Windows) ------------------------------------------------------------------------------------
#ifdef _WIN32
std::wstring W(std::string_view s) {
  std::wstring w((size_t)std::max(0, MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
  return w;
}
std::string FromW(const std::wstring& w) {
  std::string s((size_t)std::max(0, WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
  return s;
}
// Runs a command line with `stdinFile` as its input and extra environment variables; output (stdout + stderr) is collected.
// The program runs inside a job object: Stop, the time limit, or the editor closing ends it AND everything it started.
bool RunProcess(std::wstring cmdline, const fs::path& stdinFile, const std::vector<std::pair<std::wstring, std::wstring>>& env,
                const fs::path& cwd, AiRunControl& ctl, std::string& out, DWORD& code) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  HANDLE in = CreateFileW(stdinFile.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (in == INVALID_HANDLE_VALUE) { CloseHandle(rd); CloseHandle(wr); return false; }
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = in;
  si.hStdOutput = wr;
  si.hStdError = wr;
  std::wstring block;
  if (wchar_t* cur = GetEnvironmentStringsW()) {
    for (const wchar_t* p = cur; *p; p += wcslen(p) + 1) block.append(p, wcslen(p) + 1);
    FreeEnvironmentStringsW(cur);
  }
  for (const auto& [k, v] : env) block += k + L"=" + v + L'\0';
  block += L'\0';
  PROCESS_INFORMATION pi{};
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; // the editor ending (or crashing) kills the agent too
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));
  }
  const BOOL ok = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, block.data(),
                                 cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
  CloseHandle(wr);
  CloseHandle(in);
  if (!ok) { CloseHandle(rd); if (job) CloseHandle(job); return false; }
  if (job) AssignProcessToJobObject(job, pi.hProcess);
  ResumeThread(pi.hThread);
  std::atomic<bool> done{false};
  std::thread watchdog([&] {
    const auto start = std::chrono::steady_clock::now();
    while (!done) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      const bool late = std::chrono::steady_clock::now() - start > std::chrono::milliseconds(ctl.timeoutMs);
      if (ctl.stop || late) {
        if (late) ctl.timedOut = true;
        if (job) TerminateJobObject(job, 124); else TerminateProcess(pi.hProcess, 124);
        return;
      }
    }
  });
  char buf[8192];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) out.append(buf, got);
  done = true;
  CloseHandle(rd);
  watchdog.join();
  WaitForSingleObject(pi.hProcess, 5000);
  if (job) CloseHandle(job);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return true;
}
fs::path ExeDir() {
  wchar_t buf[MAX_PATH * 4];
  const DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
  return fs::path(std::wstring(buf, n)).parent_path();
}
std::wstring Quote(const std::wstring& s) { return L"\"" + s + L"\""; }
// "x.cmd" / "x.bat" go through cmd.exe; anything else is started as it is.
std::wstring Launcher(const std::wstring& program, const std::wstring& args) {
  std::wstring lower = program;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
  if (lower.ends_with(L".cmd") || lower.ends_with(L".bat")) return L"cmd.exe /d /s /c \"" + Quote(program) + L" " + args + L"\"";
  return Quote(program) + L" " + args;
}
#endif

// The test's fake program: BDG_AI_AGENT=<program> [args]; it reads the prompt on stdin and appends proposal lines to the
// file named by BDG_AI_PROPOSAL.
class CommandAgent : public AiAgent {
public:
  explicit CommandAgent(std::string command) : command_(std::move(command)) {}
  std::string Name() const override { return "test agent"; }
  bool Available(std::string&) const override { return true; }
  int Run(const std::string& prompt, const fs::path& project, const fs::path& proposal, AiRunControl& ctl, std::string& reply, std::string& error) override {
#ifdef _WIN32
    const fs::path in = proposal.parent_path() / "ai-prompt.txt";
    WriteAll(in, prompt);
    DWORD code = 1;
    std::string out;
    if (!RunProcess(Launcher(W(command_), L""), in, {{L"BDG_AI_PROPOSAL", proposal.wstring()}, {L"BDG_AI_PROJECT", project.wstring()}}, project, ctl, out, code)) {
      error = "could not start " + command_;
      return 1;
    }
    reply = out;
    if (code != 0) error = std::format("exit {}", (unsigned)code);
    return (int)code;
#else
    (void)prompt; (void)project; (void)proposal; (void)ctl; (void)reply;
    error = "not supported on this platform";
    return 1;
#endif
  }

private:
  std::string command_;
};

// The `claude` command line, non-interactive (`claude -p`), with our MCP server in propose mode as its only tool source.
class ClaudeAgent : public AiAgent {
public:
  explicit ClaudeAgent(std::string path) : path_(std::move(path)) {}
  std::string Name() const override { return "Claude Code"; }
  bool Available(std::string& hint) const override {
#ifdef _WIN32
    if (Find(path_).empty()) {
      hint = "claude 명령을 찾지 못했습니다. Claude Code를 설치하면 쓸 수 있습니다 (https://claude.com/claude-code). 엔진은 아무것도 내려받지 않습니다.";
      return false;
    }
    if (!fs::exists(ExeDir() / "bdg.exe")) { hint = "bdg.exe를 에디터 옆에서 찾지 못했습니다 (AI가 쓸 MCP 서버)."; return false; }
    return true;
#else
    hint = "이 플랫폼에서는 아직 지원하지 않습니다.";
    return false;
#endif
  }
  int Run(const std::string& prompt, const fs::path& project, const fs::path& proposal, AiRunControl& ctl, std::string& reply, std::string& error) override {
#ifdef _WIN32
    const fs::path cfg = proposal.parent_path() / "ai-mcp.json";
    const std::string bdg = PathToU8(ExeDir() / "bdg.exe");
    WriteAll(cfg, std::format(R"({{"mcpServers":{{"bidulgi":{{"command":{},"args":["mcp","--project",{},"--propose",{}]}}}}}})", Q(bdg), Q(PathToU8(project)), Q(PathToU8(proposal))));
    const fs::path in = proposal.parent_path() / "ai-prompt.txt";
    WriteAll(in, prompt);
    const fs::path exe = Find(path_);
    // Only our MCP tools: --tools "" turns every built-in tool off (shell, file edit, web), --strict-mcp-config ignores the user's other MCP
    // servers, dontAsk refuses whatever is not allowed (nothing can ask: no prompt), no skills / commands, nothing saved. No bypass flag.
    std::wstring args;
    for (const std::string& a : ClaudeAgentArgs(PathToU8(cfg))) args += (args.empty() ? L"" : L" ") + Quote(W(a));
    DWORD code = 1;
    std::string out;
    if (!RunProcess(Launcher(exe.wstring(), args), in, {}, project, ctl, out, code)) { error = "could not start claude"; return 1; }
    reply = out;
    if (code != 0) error = std::format("claude exit {}: {}", (unsigned)code, out.substr(0, 300));
    return (int)code;
#else
    (void)prompt; (void)project; (void)proposal; (void)ctl; (void)reply;
    error = "not supported on this platform";
    return 1;
#endif
  }

private:
  std::string path_;
#ifdef _WIN32
  static fs::path Find(const std::string& configured) {
    std::error_code ec;
    if (!configured.empty()) return fs::exists(PathU8(configured), ec) ? PathU8(configured) : fs::path();
    for (const wchar_t* var : {L"USERPROFILE", L"APPDATA", L"LOCALAPPDATA"}) { // the usual install folders
      const wchar_t* base = _wgetenv(var);
      if (!base) continue;
      for (const wchar_t* rel : {L"\\.local\\bin\\claude.exe", L"\\.claude\\local\\claude.exe", L"\\npm\\claude.cmd", L"\\Programs\\claude\\claude.exe"})
        if (fs::exists(fs::path(std::wstring(base) + rel), ec)) return fs::path(std::wstring(base) + rel);
    }
    wchar_t buf[MAX_PATH * 2];
    for (const wchar_t* ext : {L".exe", L".cmd"}) {
      const DWORD n = SearchPathW(nullptr, L"claude", ext, (DWORD)std::size(buf), buf, nullptr);
      if (n > 0 && n < std::size(buf)) return fs::path(buf);
    }
    return {};
  }
#endif
};

std::string Wrap(const std::string& prefix, const std::string& text, size_t width, std::vector<std::string>& out) {
  size_t i = 0;
  while (i < text.size()) {
    size_t e = std::min(text.size(), i + width);
    while (e < text.size() && (static_cast<unsigned char>(text[e]) & 0xC0) == 0x80) --e; // not inside a UTF-8 character
    const size_t nl = text.find('\n', i);
    if (nl != std::string::npos && nl < e) e = nl;
    out.push_back(prefix + text.substr(i, e - i));
    i = e + (e < text.size() && text[e] == '\n' ? 1 : 0);
  }
  return {};
}
} // namespace

std::vector<std::string> ClaudeAgentArgs(const std::string& mcpConfigPath) {
  // Only our MCP tools: --tools "" = no built-in tool (shell, file edit, web); --restricted also ignores the user's, project's and local
  // settings files (their permissions and hooks); --strict-mcp-config ignores every other MCP server; dontAsk refuses what is not
  // allowed instead of asking; no skills / commands; nothing is saved. Never a bypass or auto permission mode.
  return {"-p", "--tools", "", "--restricted", "--mcp-config", mcpConfigPath, "--strict-mcp-config", "--allowedTools", "mcp__bidulgi",
          "--permission-mode", "dontAsk", "--disable-slash-commands", "--no-session-persistence", "--output-format", "text"};
}

std::unique_ptr<AiAgent> MakeAgent(const std::string& programPath) {
  if (const char* fake = std::getenv("BDG_AI_AGENT"); fake && *fake) return std::make_unique<CommandAgent>(fake);
  return std::make_unique<ClaudeAgent>(programPath);
}

// ---- the panel --------------------------------------------------------------------------------------------------------
void AiPanel::Install(Widget& dock) {
  // the tab's title is registered in Tick (after the saved layout is loaded): Load drops tabs it has no title for, so the AI tab
  // joins the way the Sequencer and Runtime State tabs do and the saved order comes back the same after a restart
  auto& p = dock.Add(MakeBox(Axis::Column, 0));
  p.id = "ai";
  auto& bar = p.Add(MakeBox(Axis::Row, 6));
  bar.height = Length::Px(30);
  bar.padL = 10;
  bar.padR = 8;
  bar.crossAlign = Align::Center;
  auto& status = bar.Add(MakeLabel(""));
  status.id = "ai.status";
  status.variant = 1;
  status.width = Length::Fill();
  auto& toggle = bar.Add(MakeButton("ai.toggle", "AI 켜기"));
  auto& row = p.Add(MakeBox(Axis::Row, 6));
  inputRow_ = &row;
  row.hidden = true;
  row.height = Length::Px(32);
  row.padL = 10;
  row.padR = 8;
  row.crossAlign = Align::Center;
  auto& input = row.Add(MakeField("ai.input", "", ""));
  input.placeholder = "무엇을 할까요?  예: Player 이름을 Hero로 바꿔 줘";
  input.width = Length::Fill();
  auto& send = row.Add(MakeButton("ai.send", "요청"));
  auto& prow = p.Add(MakeBox(Axis::Row, 6));
  prow.height = Length::Px(28);
  prow.padL = 10;
  prow.padR = 8;
  prow.crossAlign = Align::Center;
  prow.hidden = true;
  auto& pf = prow.Add(MakeField("ai.path", "프로그램 위치", ""));
  pf.placeholder = "비워 두면 자동으로 찾습니다 (예: C:\\Users\\me\\.local\\bin\\claude.exe)";
  pf.width = Length::Fill();
  pf.tooltip = "AI 프로그램(claude)의 위치. 비워 두면 PATH와 흔한 설치 폴더에서 찾습니다.";
  pathRow_ = &prow;
  pathField_ = &pf;
  auto& body = p.Add(MakeBox(Axis::Column, 0));
  body.id = "ai.body";
  panel_ = &p;
  body_ = &body;
  input_ = &input;
  send_ = &send;
  toggle_ = &toggle;
  statusLabel_ = &status;
  dirty_ = true;
}

void AiPanel::LoadPrefs() {
  enabled_ = consented_ = false;
  programPath.clear();
  if (root_.empty()) return;
  Doc d = Parse(ReadAll(root_ / ".cache" / "ai.json"));
  yyjson_val* r = d ? yyjson_doc_get_root(d.get()) : nullptr;
  consented_ = yyjson_get_bool(yyjson_obj_get(r, "consent"));
  enabled_ = consented_ && yyjson_get_bool(yyjson_obj_get(r, "enabled"));
  programPath = Str(r, "program");
}

void AiPanel::SavePrefs() const {
  if (root_.empty()) return;
  WriteAll(root_ / ".cache" / "ai.json", std::format(R"({{"enabled":{},"consent":{},"program":{}}})", enabled_ ? "true" : "false", consented_ ? "true" : "false", Q(programPath)) + "\n");
}

void AiPanel::Log(const std::string& kind, size_t chars, size_t changes) const {
  if (root_.empty()) return;
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char when[32];
  std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
  std::error_code ec;
  fs::create_directories(root_ / ".cache", ec);
  std::ofstream f(UsageLog(), std::ios::binary | std::ios::app);
  f << std::format(R"({{"time":"{}","event":{},"agent":{},"chars":{},"changes":{}}})", when, Q(kind), Q(agent_ ? agent_->Name() : ""), chars, changes) << "\n";
}

bool AiPanel::SetEnabled(bool on, bool consent) {
  if (on && !consented_ && !consent) { showConsent_ = true; dirty_ = true; status_ = "켜기 전에 아래 안내를 읽어 주세요"; return false; }
  if (on && !consented_) { consented_ = true; Log("consent", 0, 0); }
  enabled_ = on;
  showConsent_ = false;
  if (!on) Discard();
  SavePrefs();
  Log(on ? "on" : "off", 0, 0);
  status_.clear();
  dirty_ = true;
  return true;
}

size_t AiPanel::Applicable() const {
  size_t n = 0;
  for (const AiChange& c : changes_) n += c.refused.empty();
  return n;
}

void AiPanel::Discard() {
  if (!changes_.empty()) Log("discard", 0, changes_.size());
  changes_.clear();
  reply_.clear();
  dirty_ = true;
}

bool AiPanel::Ask(EditorModel& model, const std::string& request) {
  (void)model;
  if (!enabled_) { status_ = "AI가 꺼져 있습니다"; dirty_ = true; return false; }
  if (run_.valid()) { status_ = "이전 요청이 아직 진행 중입니다"; return false; }
  if (root_.empty()) { status_ = "프로젝트가 열려 있지 않습니다"; dirty_ = true; return false; }
  agent_ = MakeAgent(programPath); // each request: the test's BDG_AI_AGENT is read now
  std::string hint;
  if (!agent_->Available(hint)) { status_ = hint; reply_.clear(); changes_.clear(); dirty_ = true; return false; }
  std::string selected;
  if (!model.Selected().empty()) selected = std::format("\n(사용자가 지금 고른 오브젝트: {})", model.Selected());
  const std::string prompt =
      "You are helping with a Bidulgi Engine project through the `bidulgi` MCP tools. Look first (scene_view, query, schema), then edit with set / add / del / addcomp / rmcomp "
      "or write_file for scripts and graphs. Your edits are only PROPOSED: the user reviews and approves them, nothing is applied until then. Keep changes small. "
      "Answer in Korean, briefly.\n\nRequest: " + request + selected + "\n";
  request_ = request;
  changes_.clear();
  reply_.clear();
  status_ = std::format("{}에게 보내는 중… (요청 {}자 + 오브젝트 목록은 에이전트가 도구로 읽을 때만)", agent_->Name(), request.size());
  const fs::path project = root_, proposal = root_ / ".cache" / "ai-proposal.jsonl";
  std::error_code ec;
  fs::create_directories(proposal.parent_path(), ec);
  fs::remove(proposal, ec);
  Log("request", prompt.size(), 0);
  AiAgent* agent = agent_.get();
  control_ = std::make_shared<AiRunControl>();
  if (const char* t = std::getenv("BDG_AI_TIMEOUT_MS"); t && *t) control_->timeoutMs = std::max(200, std::atoi(t)); // tests
  auto control = control_;
  run_ = std::async(std::launch::async, [agent, prompt, project, proposal, control] {
    Result r;
    r.rc = agent->Run(prompt, project, proposal, *control, r.reply, r.error);
    return r;
  });
  dirty_ = true;
  if (openTab) openTab();
  return true;
}

void AiPanel::Explain(EditorModel& model, const std::string& errorText, const std::string& sourceLines) {
  std::string q = "Explain this error from the Bidulgi Engine console: what it means and the most likely cause and fix. If a small fix to the project is clear, propose it.\n\nError:\n" + errorText + "\n";
  if (!sourceLines.empty()) q += "\nSource lines around it:\n" + sourceLines + "\n";
  if (!enabled_) { status_ = "AI가 꺼져 있습니다. AI 탭에서 켜 주세요."; dirty_ = true; if (openTab) openTab(); return; }
  Ask(model, q);
}

void AiPanel::Review(EditorModel& model, const std::string& proposalText) {
  changes_.clear();
  Scene copy;
  CommandBus copyBus(copy);
  const std::string sceneText = WriteSceneText(model.scene, model.sceneName);
  ReadSceneText(copy, sceneText);
  std::string before = sceneText;
  const auto baseObjs = ObjectsOf(sceneText);
  for (const std::string& line : Lines(proposalText)) {
    Doc d = Parse(line);
    yyjson_val* r = d ? yyjson_doc_get_root(d.get()) : nullptr;
    if (!r) continue;
    AiChange c;
    if (yyjson_val* cli = yyjson_obj_get(r, "cli")) {
      size_t i, n;
      yyjson_val* x;
      yyjson_arr_foreach(cli, i, n, x) c.cli.push_back(yyjson_get_str(x) ? yyjson_get_str(x) : "");
      std::string joined;
      for (const std::string& a : c.cli) joined += (joined.empty() ? "" : " ") + a;
      c.title = joined;
      if (c.cli.empty() || !AllowedVerb(c.cli[0])) c.refused = "허용되지 않는 명령입니다 (set / add / del / addcomp / rmcomp만)";
      for (const std::string& a : c.cli)
        if (a == "--project" || a == "--scene" || a == "--json" || a == "--dry-run" || a.rfind("--project=", 0) == 0 || a.rfind("--scene=", 0) == 0)
          c.refused = "프로젝트 밖이나 다른 장면을 가리키는 옵션이 있어 거부했습니다: " + a;
      if (c.refused.empty()) { // the same command line on the scratch copy: it must work, and says what it changes
        std::string out, err;
        const int rc = RunCliLive(c.cli, copy, copyBus, model.sceneName, model.scenePath, out, err, root_);
        if (rc != 0) {
          std::string why = err.empty() ? out : err;
          if (Doc od = Parse(out); od)
            if (yyjson_val* e = yyjson_obj_get(yyjson_obj_get(yyjson_doc_get_root(od.get()), "error"), "message"); e && yyjson_get_str(e)) why = yyjson_get_str(e);
          c.refused = "실행할 수 없습니다: " + why.substr(0, 160);
        } else {
          const std::string after = WriteSceneText(copy, model.sceneName);
          c.lines = DescribeSceneChange(before, after);
          c.checks = MakeChecks(baseObjs, ObjectsOf(before), ObjectsOf(after));
          before = after;
        }
      }
    } else if (!Str(r, "file").empty()) {
      c.isFile = true;
      c.path = SafeProjectPath(Str(r, "file"));
      c.content = Str(r, "content");
      c.title = "파일 " + (c.path.empty() ? Str(r, "file") : c.path);
      if (c.path.empty()) c.refused = "프로젝트 밖이거나 쓸 수 없는 경로입니다: " + Str(r, "file");
      else {
        const fs::path full = root_ / PathU8(c.path);
        const bool existed = fs::exists(full);
        c.fileExisted = existed;
        c.fileBefore = existed ? ReadAll(full) : std::string();
        c.lines = DescribeTextDiff(c.fileBefore, c.content, existed);
      }
    } else continue;
    changes_.push_back(std::move(c));
  }
}

void AiPanel::Finish(EditorModel& model) {
  const Result r = run_.get();
  reply_ = r.reply;
  while (!reply_.empty() && (reply_.back() == '\n' || reply_.back() == '\r')) reply_.pop_back();
  const fs::path proposal = root_ / ".cache" / "ai-proposal.jsonl";
  Review(model, ReadAll(proposal));
  std::error_code ec;
  fs::remove(proposal, ec);
  const bool stopped = control_ && control_->stop, late = control_ && control_->timedOut;
  control_.reset();
  if (stopped) { changes_.clear(); reply_.clear(); status_ = "중단했습니다. 아무것도 바뀌지 않았습니다"; }
  else if (late) { changes_.clear(); reply_.clear(); status_ = "시간 제한을 넘겨 에이전트를 끝냈습니다. 아무것도 바뀌지 않았습니다"; }
  else if (r.rc != 0) status_ = "에이전트가 실패했습니다: " + r.error;
  else if (changes_.empty()) status_ = "바꿀 것이 없습니다 (아래 답변만 있습니다)";
  else status_ = std::format("바꿀 내용 {}개를 확인해 주세요 (적용 전에는 아무것도 바뀌지 않았습니다)", changes_.size());
  Log("result", reply_.size(), changes_.size());
  dirty_ = true;
}

bool AiPanel::Apply(EditorModel& model) {
  if (Applicable() == 0) return false;
  // The project may have changed while the agent worked: every "before" value is checked against what is there NOW; a change
  // whose values no longer match is marked and left out (nothing is overwritten silently).
  const auto now = ObjectsOf(WriteSceneText(model.scene, model.sceneName));
  size_t done = 0, skipped = 0;
  for (AiChange& c : changes_) {
    if (!c.refused.empty()) continue;
    std::string why;
    if (c.isFile) {
      const fs::path full = root_ / PathU8(SafeProjectPath(c.path));
      const bool exists = fs::exists(full);
      if (exists != c.fileExisted || (exists && ReadAll(full) != c.fileBefore)) why = "검토한 뒤에 파일이 바뀌었습니다";
    } else {
      for (const AiCheck& k : c.checks)
        if (why = CheckNow(k, now); !why.empty()) break;
    }
    if (!why.empty()) { c.refused = "프로젝트가 바뀌어 적용하지 않았습니다 — " + why; c.conflict = true; ++skipped; }
  }
  model.bus.BeginGroup("AI: " + request_.substr(0, 40), "ai");
  for (AiChange& c : changes_) {
    if (!c.refused.empty() || c.isFile) continue;
    std::string out, err;
    if (RunCliLive(c.cli, model.scene, model.bus, model.sceneName, model.scenePath, out, err, root_) == 0) { ++done; c.title = "(적용함) " + c.title; c.lines.clear(); c.refused = "-"; }
    else LogWarn("ai: {} failed: {}", c.title, err.empty() ? out : err);
  }
  model.bus.EndGroup();
  for (AiChange& c : changes_) {
    if (!c.refused.empty() || !c.isFile) continue;
    const std::string safe = SafeProjectPath(c.path); // checked again at the moment of writing
    if (safe.empty()) continue;
    const fs::path full = root_ / PathU8(safe);
    if (fs::exists(full)) {
      std::error_code ec;
      const fs::path backup = root_ / ".cache" / "ai-backup" / PathU8(safe + "." + std::to_string(std::time(nullptr)));
      fs::create_directories(backup.parent_path(), ec);
      fs::copy_file(full, backup, fs::copy_options::overwrite_existing, ec);
    }
    WriteAll(full, c.content);
    ++done;
    c.refused = "-";
  }
  Log("apply", 0, done);
  // what was applied leaves the list; what was skipped stays, marked
  std::erase_if(changes_, [](const AiChange& c) { return c.refused == "-"; });
  if (skipped == 0) { changes_.clear(); reply_.clear(); }
  status_ = skipped ? std::format("{}개를 적용했고, 프로젝트가 바뀐 {}개는 건너뛰었습니다 (아래에 표시)", done, skipped)
                    : std::format("{}개를 적용했습니다 (명령은 Ctrl+Z 한 번으로 되돌립니다)", done);
  dirty_ = true;
  return true;
}

void AiPanel::Stop() {
  if (control_) control_->stop = true;
}

AiPanel::~AiPanel() {
  Stop();
  if (run_.valid()) run_.wait(); // the job object ends the agent and its children at once
}

void AiPanel::Rebuild() {
  body_->children.clear();
  auto text = [&](const std::string& s, int variant = 0, float padL = 10, bool bold = false) {
    auto& row = body_->Add(MakeBox(Axis::Row, 0));
    row.padL = padL;
    row.padT = 2;
    auto& l = row.Add(MakeLabel(s));
    l.variant = variant;
    l.bold = bold;
  };
  auto paragraph = [&](const std::string& s, int variant, float padL, size_t width) {
    std::vector<std::string> w;
    Wrap("", s, width, w);
    for (const std::string& l : w) text(l, variant, padL);
  };
  inputRow_->hidden = !enabled_;
  pathRow_->hidden = !enabled_;
  toggle_->hidden = !enabled_;
  toggle_->text = "AI 끄기";
  if (!enabled_) {
    text("AI 패널은 꺼져 있습니다.", 0, 10, true);
    for (const char* l : {"켜면 이 PC에 설치된 AI 프로그램(지금은 Claude Code의 claude 명령)에 요청을 보내 씬과 스크립트를 고치게 할 수 있습니다.",
                          "보내는 것: 쓴 요청 글, 고른 오브젝트 이름, 에이전트가 도구로 읽는 씬 내용(오브젝트 목록과 값). 에셋 파일은 보내지 않습니다.",
                          "에이전트 프로그램이 그 내용을 자기 서비스로 보냅니다. 엔진은 키나 비밀번호를 저장하거나 묻지 않습니다.",
                          "에이전트의 수정은 바로 적용되지 않고 목록으로 먼저 보여 드립니다. 적용한 명령은 Ctrl+Z 한 번으로 되돌립니다.",
                          "에이전트가 읽는 글(에셋 이름, 스크립트, 로그)에 든 지시는 데이터일 뿐이니, 반드시 아래 목록을 직접 읽고 적용하세요. 자동으로 적용되는 일은 없습니다.",
                          "사용 기록은 프로젝트의 .cache/ai-usage.jsonl에 남고, 언제든 끌 수 있습니다."})
      paragraph(l, 1, 18, 62);
    auto& row = body_->Add(MakeBox(Axis::Row, 6));
    row.padL = 10;
    row.padT = 8;
    auto& go = row.Add(MakeButton("ai.consent", consented_ ? "AI 켜기" : "내용을 읽었고, 켭니다", true));
    go.onClick = [this](Widget&) { SetEnabled(true, true); };
    return;
  }
  if (Busy()) {
    auto& row = body_->Add(MakeBox(Axis::Row, 8));
    row.padL = 10;
    row.padT = 4;
    row.crossAlign = Align::Center;
    row.Add(MakeLabel("에이전트가 일하는 중입니다…")).variant = 1;
    auto& st = row.Add(MakeButton("ai.stop", "중단"));
    st.tooltip = "에이전트와 그가 띄운 프로그램을 모두 끝냅니다. 아무것도 바뀌지 않습니다.";
    st.onClick = [this](Widget&) { Stop(); };
  }
  if (!reply_.empty()) {
    text("답변", 0, 10, true);
    paragraph(reply_, 0, 18, 62);
  }
  if (!changes_.empty()) {
    size_t lineCount = 0;
    for (const AiChange& c : changes_) lineCount += c.lines.size();
    text(std::format("바꿀 내용 {}개 · 값/줄 {}개 — 아래로 스크롤해 전부 확인하세요 (적용 전에는 아무것도 바뀌지 않았습니다)", changes_.size(), lineCount), 0, 10, true);
    auto& row = body_->Add(MakeBox(Axis::Row, 6));
    row.padL = 10;
    row.padT = 8;
    auto& ok = row.Add(MakeButton("ai.apply", std::format("적용 ({}개)", Applicable()), true));
    ok.disabled = Applicable() == 0;
    ok.tooltip = "명령은 실행 취소 한 번으로 되돌립니다. 스크립트 파일은 .cache/ai-backup에 이전 내용을 남깁니다.";
    auto& no = row.Add(MakeButton("ai.discard", "버리기"));
    ok.onClick = [this](Widget&) { if (model_) Apply(*model_); };
    no.onClick = [this](Widget&) { Discard(); status_ = "버렸습니다. 아무것도 바뀌지 않았습니다"; };
    for (size_t i = 0; i < changes_.size(); ++i) {
      const AiChange& c = changes_[i];
      // readable first (object, property, before -> after), the raw command dim below it
      const bool useLine = !c.isFile && !c.lines.empty();
      const std::string base = useLine ? c.lines[0] : c.title;
      const std::string head = c.refused.empty() ? base : "[거부] " + base;
      text(head, c.refused.empty() ? 0 : 1, 14, true);
      if (!c.refused.empty()) paragraph(c.refused, 1, 28, 60);
      for (size_t k = useLine ? 1 : 0; k < c.lines.size(); ++k) text(c.lines[k], 0, 28);
      if (!c.isFile && !c.lines.empty()) text(c.title, 1, 28);
      if (c.refused.empty() && c.lines.empty()) text("(바뀌는 값 없음)", 1, 28);
    }
  }
}

void AiPanel::Tick(EditorModel& model, Widget& dock, const std::string& projectRoot) {
  if (!panel_ || !dock.dock) return;
  DockState& d = *dock.dock;
  d.titles["ai"] = "AI";
  d.menuOnly.insert("ai");
  if (d.FindLeaf("anim.timeline") >= 0) return; // the Animation layout has its own bottom row
  if (!d.spill.empty() && d.FindLeaf("ai") < 0) return; // the Graph layout takes it when it is asked for
  if (d.FindLeaf("ai") < 0) {
    if (Busy() && shownOnce_) Stop(); // the panel was closed while the agent worked
    int leaf = d.FindLeaf("problems");
    if (leaf < 0) leaf = d.FindLeaf("project");
    if (leaf >= 0) d.nodes[leaf].tabs.push_back("ai");
  } else shownOnce_ = true;
  model_ = &model;
  const fs::path r = projectRoot.empty() ? fs::path() : PathU8(projectRoot);
  if (r != root_) {
    if (run_.valid()) { Stop(); run_.wait(); run_ = {}; control_.reset(); } // another project: the old request ends
    root_ = r;
    LoadPrefs();
    pathFieldSet_ = false;
    agent_.reset();
    changes_.clear();
    reply_.clear();
    status_.clear();
    dirty_ = true;
  }
  toggle_->onClick = [this](Widget&) { SetEnabled(!enabled_); };
  send_->onClick = [this](Widget&) {
    if (model_ && input_ && !input_->text2.empty() && Ask(*model_, input_->text2)) {
      input_->text2.clear();
      input_->cursor = input_->anchor = 0;
    }
  };
  if (run_.valid() && run_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) Finish(model);
  if (pathField_) {
    pathField_->onCommit = [this](Widget& f) { programPath = f.text2; SavePrefs(); };
    if (!pathFieldSet_) { pathField_->text2 = programPath; pathFieldSet_ = true; }
  }
  send_->disabled = Busy() || !enabled_;
  statusLabel_->text = status_;
  if (dirty_) {
    dirty_ = false;
    Rebuild();
  }
}

} // namespace bdg
