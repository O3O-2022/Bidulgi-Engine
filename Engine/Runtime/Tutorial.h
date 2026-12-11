#pragma once
// First-run tutorial (1.0, Docs/features/projects-and-templates.md §1): six short steps over the editor the first time a
// project opens — move the camera, select, add an object, Play, save, done. Each step finishes by itself when the
// editor sees it done (or with 다음); 건너뛰기 ends it. Shown once per user (%LOCALAPPDATA%/Bidulgi/TutorialDone);
// BDG_TUTORIAL=1 shows it anyway (and never writes the flag), 0 never. Automated runs leave it off.
#include "Core/Math.h"
#include "Platform/Window.h"
#include <string>
#include <vector>

namespace bdg {
class UIContext;

class Tutorial {
public:
  // What the editor reports each frame.
  struct Signals {
    float camera = 0;      // any number that changes when the Scene view camera moves
    size_t selected = 0;   // selected objects
    std::string selectedId;
    size_t objects = 0;    // objects in the scene
    bool playing = false;
    bool dirty = false;    // unsaved changes
  };
  struct Step { const char* title; const char* body; const char* target; }; // target: widget id to point at

  static bool ShouldShow(bool automatedRun);
  static void MarkShown();
  static const std::vector<Step>& Steps();

  bool active = false;
  size_t step = 0;
  bool skipped = false, finished = false;

  void Start(const Signals& now);
  void Update(const Signals& now);                                 // advances when the step is done
  void Next();                                                     // 다음 / 닫기
  void Skip();                                                     // 건너뛰기
  void HandleEvents(std::vector<InputEvent>& events);              // clicks on the box (before the editor's UI)
  void Draw(UIContext& ui, float windowW, float windowH);          // after the editor's UI
  // test hooks (UI units, last draw)
  bool SkipCenter(float& x, float& y) const;
  bool NextCenter(float& x, float& y) const;
  bool Fits() const { return fits_; }

private:
  struct Rect { float x = 0, y = 0, w = 0, h = 0; bool Has(float px, float py) const { return w > 0 && px >= x && py >= y && px < x + w && py < y + h; } };
  Signals start_;
  bool sawDirty_ = false, rebegin_ = false, fits_ = true;
  Rect box_, skip_, next_;
  float mx_ = -1, my_ = -1;
  void Begin(const Signals& now);
};
}
