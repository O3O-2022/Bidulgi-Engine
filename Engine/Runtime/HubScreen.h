#pragma once
// The project hub (1.0, Docs/features/projects-and-templates.md §1; Unity Hub / Unreal launcher style): the screen the
// editor starts on when no project is given, and File > 프로젝트 허브.
//   left:   프로젝트 / 새 프로젝트, the engine version at the bottom
//   프로젝트: the recent list (picture, name, folder, when it was last opened; × takes it off the list), 열기… for a
//           folder on disk; a click opens the project
//   새 프로젝트: template cards with their picture and a line each (빈 프로젝트, 기본 3D, 기본 2D, 1인칭 슈팅,
//           3인칭 액션, 2D 플랫포머, 멀티플레이 아레나), the project's name and location, 만들기
// It is its own UI screen (like the component gallery); the editor decides what opening / making a project does
// (Engine.cpp: in this editor when none is open yet, else a new editor for it).
#include "Platform/Window.h"
#include "Project/EngineVersions.h"
#include "Project/Projects.h"
#include "RHI/RHI.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class UIContext;
struct Widget;

class HubScreen {
public:
  enum class Page { Projects, New };
  std::function<void(const std::string& dir)> onOpen;
  std::function<void(const std::string& templ, const std::string& name, const std::string& location)> onCreate;
  std::function<void(std::function<void(const std::string&)>)> pickFolder; // a folder dialog
  std::function<void()> onBack;                                             // back to the open project
  Page page = Page::Projects;
  std::string selectedTemplate = "basic3d";
  bool multiplayer = false; // "멀티플레이 기본" was on when 만들기 was pressed (N-5)
  std::string status;
  bool projectOpen = false;
  RecentProjects recents;

  std::unique_ptr<Widget> Build(const std::string& version);
  void Attach(UIContext& ui, RHI& rhi);
  void Refresh();                   // the recent list and the templates again (each time the hub shows)
  void SetPage(Page p);
  void HandleEvents(std::vector<InputEvent>& events, UIContext& ui);
  std::string DefaultLocation() const;

  // test hooks (UI units, last draw)
  bool RowCenter(size_t row, float& x, float& y) const;
  bool RemoveCenter(size_t row, float& x, float& y) const;
  bool CardCenter(const std::string& templ, float& x, float& y) const;
  const std::vector<HubTemplate>& Templates() const { return templates_; }
  const std::vector<InstalledEngine>& Engines() const { return engines_; }
  std::string ProjectVersion(const std::string& dir) const { auto it = versions_.find(dir); return it == versions_.end() ? std::string() : it->second; }
  bool Fits(std::string* why = nullptr) const;

private:
  struct Rect { float x, y, w, h; };
  UIContext* ui_ = nullptr;
  RHI* rhi_ = nullptr;
  std::vector<HubTemplate> templates_;
  std::map<std::string, std::string> versions_; // project folder -> the engine version its .bdgproject records ("" = none)
  std::vector<InstalledEngine> engines_;        // the engines installed side by side (shown at the bottom left, tooltip)
  std::vector<Rect> rows_, removes_;
  std::vector<std::pair<std::string, Rect>> cards_;
  std::map<std::string, TextureHandle> textures_; // picture path -> texture (empty handle: could not be read)
  std::map<std::string, std::pair<int, int>> sizes_;
  float listScroll_ = 0, cardScroll_ = 0, mouseX_ = -1, mouseY_ = -1;
  float listX_ = 0, listY_ = 0, listW_ = 0, listH_ = 0, cardX_ = 0, cardY_ = 0, cardW_ = 0, cardH_ = 0;
  TextureHandle Picture(const std::string& path);
  void DrawList(Widget& w, UIContext& ui);
  void DrawCards(Widget& w, UIContext& ui);
};
}
