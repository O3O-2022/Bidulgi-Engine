#pragma once
// Python editor tools (QUEUE 5-4): the project's Tools/*.py run with the Python installed on this PC, as a child
// process (Engine/Python/bdg.py is the module they import and the program that runs them). One JSON line per message
// on its stdin / stdout; the child asks, the editor answers on the main thread, and every change goes through the
// command bus. Nothing of a project runs before the user allows it; that answer is kept outside the project folder.
#include "Runtime/Problems.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;

class PyTools {
public:
  PyTools();
  ~PyTools();
  enum class Trust { NoScripts, Ask, Allowed, Refused };
  struct Item { std::string label, file; };

  // Once a frame, main thread: looks for changed files, answers the child, keeps the time limit, starts the validators.
  void Tick(EditorModel& model, const std::string& projectRoot, double now);
  Trust State() const { return trust_; }
  void Answer(bool allow); // the question's buttons
  bool PythonFound();      // looked for once; false: the menu says how to get it
  const std::vector<Item>& Menus() const { return menus_; }
  bool Run(const std::string& label); // false: not allowed, no Python, or a run is going on
  void Stop();                        // the stop button
  bool Busy() const;                  // a child process is running
  const std::string& Running() const { return running_; } // the menu item being run ("" = none)
  const std::vector<Problem>& Problems() const { return problems_; } // the validators'
  uint64_t ProblemsRevision() const { return problemsRev_; }

  // Tests: another interpreter ("none" = not installed) and time limit.
  void SetPython(const std::string& exe);
  void SetTimeLimit(int runMs) { runLimitMs_ = runMs; }

private:
  struct Child;
  enum class Job { None, List, Run, Validate };
  bool Start(Job job, const std::string& label);
  void Finish(const char* why); // ends the job: closes the open undo group, publishes results
  void Message(const std::string& line);
  bool Answer(EditorModel& model, const std::string& method, const void* request, std::string& result, std::string& error);
  uint64_t Scan() const; // hash of the script files' names, times and sizes; 0 = none use bdg

  std::unique_ptr<Child> child_;
  Job job_ = Job::None;
  EditorModel* model_ = nullptr;
  std::filesystem::path root_;
  Trust trust_ = Trust::NoScripts;
  std::vector<Item> menus_, newMenus_;
  std::vector<Problem> problems_, newProblems_;
  uint64_t problemsRev_ = 0, files_ = 0, sceneSeen_ = ~0ull, listedFiles_ = 0;
  double nextScan_ = 0, started_ = 0, now_ = 0, validateAt_ = 0;
  int validators_ = 0, undoDepth_ = 0, runLimitMs_ = 30000;
  std::string running_, python_, pythonArgs_;
  int pythonState_ = -1; // -1 not looked for, 0 none, 1 found
};
} // namespace bdg
