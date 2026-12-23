#pragma once
// The in-editor AI panel (QUEUE 6-6, Docs/features/agent-integration.md): a request goes to an agent program that is
// already installed on this PC (first: the `claude` command line in its non-interactive mode, connected to our own MCP
// server in propose mode). The engine never stores or asks for a key or password.
//
//   request -> the agent's edits are only RECORDED (bdg mcp --propose) -> a readable list: object, property, before ->
//   after (text files: a diff) -> 적용 runs them through the command bus as ONE undo step, 버리기 drops them.
//
// Off by default; the first switch-on says what will be sent; the usage log is <project>/.cache/ai-usage.jsonl.
// Nothing outside the project is ever written, and only set / add / del / addcomp / rmcomp may run.
// Tests use a fake agent program (BDG_AI_AGENT=<command>), never the real one (a real call spends the user's quota).
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
struct Widget;

// Shared with the worker thread: Stop sets `stop`; the time limit ends the agent and everything it started (a job object).
struct AiRunControl {
  std::atomic<bool> stop{false};
  std::atomic<bool> timedOut{false};
  int timeoutMs = 10 * 60 * 1000;
};

// A value the proposal expects to find: checked again when 적용 is pressed (the scene may have changed meanwhile).
struct AiCheck {
  std::string object, path, expected; // object id, flattened field path ("" = the object itself), the value seen at review
  bool expectMissing = false;         // the object must not exist (an "add")
  bool expectPresent = true;          // path == "": the object must exist (a "del")
};

struct AiChange {
  bool isFile = false;
  std::vector<std::string> cli; // a bdg command line (set / add / del / addcomp / rmcomp)
  std::string path, content;    // a text file under Assets/ or ProjectSettings/
  std::vector<std::string> lines; // what changes, readable
  std::string refused;            // why it will not be applied ("" = it will)
  std::vector<AiCheck> checks;    // the "before" values (scene commands)
  std::string fileBefore;         // a text file: its text at review
  bool fileExisted = false;
  bool conflict = false;          // refused because the project changed after the review
  std::string title;              // the one-line summary
};

// An agent program behind a small interface (more can be added: Codex, Gemini CLI, ...).
class AiAgent {
public:
  virtual ~AiAgent() = default;
  virtual std::string Name() const = 0;
  virtual bool Available(std::string& hint) const = 0; // false: why not and how to get it (nothing is downloaded)
  // Runs the agent on a prompt (blocking; worker thread). Its edits must end up in `proposal` (lines of bdg mcp --propose).
  virtual int Run(const std::string& prompt, const std::filesystem::path& project, const std::filesystem::path& proposal,
                  AiRunControl& control, std::string& reply, std::string& error) = 0;
};
std::unique_ptr<AiAgent> MakeAgent(const std::string& programPath = {}); // BDG_AI_AGENT (a test's fake program) or the `claude` command line
// The exact arguments `claude` is started with (a unit test pins this list: dropping one would let the agent keep its own tools).
std::vector<std::string> ClaudeAgentArgs(const std::string& mcpConfigPath);

class AiPanel {
public:
  void Install(Widget& dock);
  // Once a frame: puts the tab beside Problems, follows the project, collects a finished request, rebuilds on change.
  void Tick(EditorModel& model, Widget& dock, const std::string& projectRoot);

  bool Enabled() const { return enabled_; }
  bool Consented() const { return consented_; }
  // Off -> on needs the consent text shown once (consent = true is the user's click on it). false: refused (why in Status()).
  bool SetEnabled(bool on, bool consent = false);
  // A request (or "AI에게 설명" on an error). false when off, busy or no agent (why in Status()).
  bool Ask(EditorModel& model, const std::string& request);
  void Explain(EditorModel& model, const std::string& errorText, const std::string& sourceLines);
  bool Busy() const { return run_.valid(); }
  void Stop();                    // ends the agent and its children (the 중단 button, closing the panel or the editor)
  ~AiPanel();
  const std::vector<AiChange>& Changes() const { return changes_; }
  const std::string& Reply() const { return reply_; }
  const std::string& Status() const { return status_; }
  size_t Applicable() const;
  bool Apply(EditorModel& model); // the accepted changes, one undo step; text files are written (the old text is kept in .cache/ai-backup/)
  void Discard();                 // drops the proposal: nothing changes
  std::filesystem::path UsageLog() const { return root_.empty() ? std::filesystem::path() : root_ / ".cache" / "ai-usage.jsonl"; }
  std::string programPath;       // "프로그램 위치" (empty = look on PATH and in the usual install folders)
  std::function<void()> openTab; // brings the AI tab forward (set by the editor)

private:
  void Rebuild();
  void Finish(EditorModel& model);
  void Review(EditorModel& model, const std::string& proposalText);
  void LoadPrefs();
  void SavePrefs() const;
  void Log(const std::string& kind, size_t chars, size_t changes) const;
  struct Result { int rc = 0; std::string reply, error; };
  std::filesystem::path root_;
  std::unique_ptr<AiAgent> agent_;
  std::future<Result> run_;
  std::shared_ptr<AiRunControl> control_;
  bool shownOnce_ = false, pathFieldSet_ = false;
  std::vector<AiChange> changes_;
  std::string reply_, status_, request_;
  bool enabled_ = false, consented_ = false, dirty_ = true, showConsent_ = false;
  Widget* panel_ = nullptr;
  Widget* body_ = nullptr;
  Widget* input_ = nullptr;
  Widget* inputRow_ = nullptr;
  Widget* pathRow_ = nullptr;
  Widget* pathField_ = nullptr;
  EditorModel* model_ = nullptr;
  Widget* send_ = nullptr;
  Widget* toggle_ = nullptr;
  Widget* statusLabel_ = nullptr;
};

} // namespace bdg
