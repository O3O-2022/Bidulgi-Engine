#pragma once
// The guide (UX-2, Docs/features/guide.md; it replaced the 1.0 first-run box): "첫 게임 만들기" in six steps — floor and
// wall, a player, make it move, an enemy, a score on screen, export an exe. Whether a step is done is read from the scene
// each frame (any order), so the guide follows what the user does by hand. Per step: 위치 보기 outlines the UI to use and
// puts a speech bubble by it; 대신 해 줘 does the step as commands (one undo). The guide is the left "가이드" tab
// (GuidePanel); it opens by itself the first time a project opens, once per user (%LOCALAPPDATA%/Bidulgi/TutorialDone),
// and Help > 가이드 opens it again. BDG_TUTORIAL=1 shows it anyway (and never writes the flag), 0 never. Automated runs
// leave it off.
#include "Platform/Window.h"
#include <functional>
#include <string>
#include <vector>

namespace bdg {
class CommandBus;
class Scene;
class UIContext;

class Tutorial {
public:
  // What the editor reports each frame.
  struct Signals {
    const Scene* scene = nullptr;
    bool built = false; // a build finished with an exe this session
  };
  struct Step {
    const char* title;
    const char* body;   // what to do, in the panel
    const char* target; // widget id 위치 보기 points at
    const char* bubble; // its speech bubble
  };

  static bool ShouldShow(bool automatedRun);
  static void MarkShown();
  static const std::vector<Step>& Steps();
  // Which steps the scene shows done (size Steps()).
  static std::vector<bool> Done(const Scene& scene, bool built);
  // 대신 해 줘: the step as commands in one group (one undo). assetsDir: where step 3 writes its script. Step 6 (export)
  // is not a scene edit: it calls `build`. note: what was done, for the status line.
  bool DoStep(size_t index, const Scene& scene, CommandBus& bus, const std::string& assetsDir, std::string* note = nullptr, std::string* error = nullptr);

  bool active = false;           // the guide tab is open
  size_t step = 0;               // the first step not done (Steps().size() when all are)
  size_t doneCount = 0;
  std::vector<bool> done;
  bool skipped = false, finished = false;
  int pointing = -1;             // 위치 보기: the step whose bubble shows (-1 none)
  std::function<void()> build;   // step 6's 대신 해 줘 (the editor's build)

  void Start(const Signals& now);
  void Update(const Signals& now);                                 // re-reads the steps from the scene
  void Skip();                                                     // 닫기: the tab goes, the flag is written
  void Point(int index);                                           // 위치 보기: the step's bubble (a click anywhere hides it)
  void HandleEvents(std::vector<InputEvent>& events);              // a click anywhere hides the bubble
  void Draw(UIContext& ui, float windowW, float windowH);          // the outline and bubble, after the editor's UI
  bool Fits() const { return fits_; }                              // the bubble is inside the window (test hook)

private:
  bool fits_ = true;
};
}
