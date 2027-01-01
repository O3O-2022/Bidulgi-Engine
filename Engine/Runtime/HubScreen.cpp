#include "Runtime/HubScreen.h"
#include "Core/Image.h"
#include "Core/Utf8Path.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>

namespace bdg {
namespace fs = std::filesystem;
namespace {
constexpr float kRowH = 76, kThumbW = 112, kThumbH = 63, kCardW = 240, kCardH = 214;
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
}

std::string HubScreen::DefaultLocation() const {
  if (const char* env = std::getenv("BDG_HUB_DIR")) return env;
#ifdef _WIN32
  if (const wchar_t* home = _wgetenv(L"USERPROFILE")) return PathToU8(fs::path(home) / "Documents" / "Bidulgi Projects");
#endif
  std::error_code ec;
  return PathToU8(fs::current_path(ec) / "Projects");
}

std::unique_ptr<Widget> HubScreen::Build(const std::string& version) {
  auto root = MakeBox(Axis::Row, 0);
  root->id = "hub";
  // left: the two pages, the version
  auto& nav = root->Add(MakeBox(Axis::Column, 6));
  nav.id = "hub.nav";
  nav.width = Length::Px(200);
  nav.padL = 14, nav.padR = 14, nav.padT = 18, nav.padB = 14;
  auto& logo = nav.Add(MakeCustom("hub.logo", [](Widget& w, UIContext& ui) { ui.Icon("brand", w.x, w.y, 64); }));
  logo.width = logo.height = Length::Px(64);
  auto& brand = nav.Add(MakeLabel("비둘기 엔진"));
  brand.fontSize = 20;
  auto& sub = nav.Add(MakeLabel("프로젝트 허브"));
  sub.variant = 1;
  nav.Add(MakeBox(Axis::Column)).height = Length::Px(12);
  auto& p1 = nav.Add(MakeButton("hub.nav.projects", "프로젝트"));
  p1.variant = 3; // a list item: left-aligned, the chosen one is the grey selection surface
  p1.onClick = [this](Widget&) { SetPage(Page::Projects); };
  auto& p2 = nav.Add(MakeButton("hub.nav.new", "새 프로젝트"));
  p2.variant = 3;
  p2.onClick = [this](Widget&) { SetPage(Page::New); };
  auto& back = nav.Add(MakeButton("hub.back", "편집기로 돌아가기"));
  back.variant = 3;
  back.tooltip = "열려 있는 프로젝트로 돌아갑니다";
  back.hidden = true;
  back.onClick = [this](Widget&) { if (onBack) onBack(); };
  nav.Add(MakeBox(Axis::Column)).height = Length::Fill();
  auto& ver = nav.Add(MakeLabel("엔진 버전 " + version));
  ver.id = "hub.version";
  ver.variant = 1;
  ver.tooltip = "이 편집기의 비둘기 엔진 버전";
  // right: the pages
  auto& body = root->Add(MakeBox(Axis::Column, 10));
  body.width = Length::Fill();
  body.padL = 20, body.padR = 20, body.padT = 18, body.padB = 14;
  {
    auto& pg = body.Add(MakeBox(Axis::Column, 10));
    pg.id = "hub.page.projects";
    pg.height = Length::Fill();
    auto& head = pg.Add(MakeBox(Axis::Row, 8));
    head.crossAlign = Align::Center;
    auto& t = head.Add(MakeLabel("최근 프로젝트"));
    t.fontSize = 18;
    t.width = Length::Fill();
    auto& open = head.Add(MakeButton("hub.open", "열기…"));
    open.tooltip = "디스크의 프로젝트 폴더를 엽니다 (Assets가 있는 폴더)";
    open.onClick = [this](Widget&) {
      if (pickFolder)
        pickFolder([this](const std::string& folder) {
          std::error_code ec;
          const fs::path dir = PathU8(folder);
          const fs::path proj = fs::is_directory(dir / "Assets", ec) ? dir : dir.filename() == "Assets" ? dir.parent_path() : fs::path();
          if (proj.empty()) status = "Assets 폴더가 있는 프로젝트 폴더를 고르세요";
          else if (onOpen) onOpen(PathToU8(proj));
        });
    };
    auto& nw = head.Add(MakeButton("hub.newbtn", "새 프로젝트", true));
    nw.onClick = [this](Widget&) { SetPage(Page::New); };
    auto& list = pg.Add(MakeCustom("hub.list", [this](Widget& w, UIContext& ui) { DrawList(w, ui); }));
    list.height = Length::Fill();
  }
  {
    auto& pg = body.Add(MakeBox(Axis::Column, 10));
    pg.id = "hub.page.new";
    pg.height = Length::Fill();
    pg.hidden = true;
    auto& t = pg.Add(MakeLabel("새 프로젝트"));
    t.fontSize = 18;
    auto& cards = pg.Add(MakeCustom("hub.cards", [this](Widget& w, UIContext& ui) { DrawCards(w, ui); }));
    cards.height = Length::Fill();
    auto labeled = [&](const char* text) -> Widget& { // "이름 [         ]": a short label, the field takes the rest
      auto& row = pg.Add(MakeBox(Axis::Row, 8));
      row.crossAlign = Align::Center;
      auto& l = row.Add(MakeLabel(text));
      l.width = Length::Px(44);
      return row;
    };
    auto& nameRow = labeled("이름");
    auto& name = nameRow.Add(MakeField("hub.name", "", "새 게임"));
    name.width = Length::Fill();
    name.tooltip = "프로젝트 이름 (폴더 이름이 됩니다)";
    auto& locRow = labeled("위치");
    auto& loc = locRow.Add(MakeField("hub.location", "", DefaultLocation()));
    loc.width = Length::Fill();
    loc.tooltip = "이 폴더 안에 이름의 폴더를 만듭니다";
    auto& browse = locRow.Add(MakeButton("hub.browse", "찾아보기…"));
    browse.onClick = [this](Widget&) {
      if (pickFolder)
        pickFolder([this](const std::string& folder) {
          if (Widget* l = ui_ ? ui_->Find("hub.location") : nullptr) l->text2 = folder;
        });
    };
    auto& mp = pg.Add(MakeToggle("hub.multiplayer", "멀티플레이 기본", false)); // N-5
    mp.tooltip = "Play가 리슨 서버 + 클라이언트 창으로 시작하고, 플레이어·서버 전용 규칙 스크립트가 들어갑니다 (기본 3D·2D·빈 장면)";
    auto& row = pg.Add(MakeBox(Axis::Row, 8));
    row.crossAlign = Align::Center;
    auto& st = row.Add(MakeLabel(""));
    st.id = "hub.status";
    st.variant = 1;
    st.width = Length::Fill();
    auto& create = row.Add(MakeButton("hub.create", "만들기", true));
    create.onClick = [this](Widget&) {
      const Widget* n = ui_ ? ui_->Find("hub.name") : nullptr;
      const Widget* l = ui_ ? ui_->Find("hub.location") : nullptr;
      const Widget* mpw = ui_ ? ui_->Find("hub.multiplayer") : nullptr;
      multiplayer = mpw && mpw->text2 == "true";
      const std::string nm = n ? n->text2 : std::string(), lc = l ? l->text2 : std::string();
      if (nm.empty() || nm.find_first_of("\\/:*?\"<>|") != std::string::npos) {
        status = "이름에 쓸 수 없는 글자가 있습니다";
        return;
      }
      if (onCreate) onCreate(selectedTemplate, nm, lc);
    };
  }
  return root;
}

void HubScreen::Attach(UIContext& ui, RHI& rhi) {
  ui_ = &ui;
  rhi_ = &rhi;
  Refresh();
}

void HubScreen::Refresh() {
  recents.Load();
  templates_ = HubTemplates();
  versions_.clear();
  for (const RecentProject& r : recents.List()) {
    ProjectFile pf;
    versions_[r.path] = ReadProjectFile(r.path, pf) ? pf.engine : std::string();
  }
  engines_ = EngineRegistry().List();
  if (ui_)
    if (Widget* v = ui_->Find("hub.version")) { // the engines installed side by side
      v->text = std::format("엔진 버전 {} · 설치된 엔진 {}개", CurrentEngineVersion(), engines_.size());
      std::string tip = "이 편집기의 비둘기 엔진 버전. 설치된 엔진:";
      for (const InstalledEngine& e : engines_) tip += std::format("\n  {}{}  {}", e.version, e.current ? " (이 엔진)" : "", e.folder);
      tip += "\n(내려받기는 서버가 필요해 아직 없음: bdg engine add <폴더>로 등록)";
      v->tooltip = tip;
    }
  if (ui_)
    if (Widget* b = ui_->Find("hub.back")) { // without a project: the editor with the engine's sample scene
      b->hidden = false;
      b->text = projectOpen ? "편집기로 돌아가기" : "프로젝트 없이 계속";
      b->tooltip = projectOpen ? "열려 있는 프로젝트로 돌아갑니다" : "엔진의 예제 장면으로 편집기를 엽니다";
    }
}

void HubScreen::SetPage(Page p) {
  page = p;
  if (!ui_) return;
  if (Widget* w = ui_->Find("hub.page.projects")) w->hidden = p != Page::Projects;
  if (Widget* w = ui_->Find("hub.page.new")) w->hidden = p != Page::New;
  if (Widget* w = ui_->Find("hub.nav.projects")) w->selected = p == Page::Projects;
  if (Widget* w = ui_->Find("hub.nav.new")) w->selected = p == Page::New;
  status.clear();
}

TextureHandle HubScreen::Picture(const std::string& path) {
  if (path.empty() || !rhi_) return {};
  auto it = textures_.find(path);
  if (it != textures_.end()) return it->second;
  int32_t w = 0, h = 0;
  std::vector<uint8_t> rgba;
  TextureHandle t;
  if (LoadImageRGBA(PathU8(path), w, h, rgba) && w > 0 && h > 0) {
    t = rhi_->CreateTexture2D(w, h, TextureFormat::RGBA8, rgba.data());
    sizes_[path] = {w, h};
  }
  return textures_[path] = t;
}

bool HubScreen::RowCenter(size_t row, float& x, float& y) const {
  if (row >= rows_.size()) return false;
  x = rows_[row].x + rows_[row].w * 0.4f, y = rows_[row].y + rows_[row].h * 0.5f;
  return true;
}
bool HubScreen::RemoveCenter(size_t row, float& x, float& y) const {
  if (row >= removes_.size()) return false;
  x = removes_[row].x + removes_[row].w * 0.5f, y = removes_[row].y + removes_[row].h * 0.5f;
  return true;
}
bool HubScreen::CardCenter(const std::string& templ, float& x, float& y) const {
  for (const auto& [n, r] : cards_)
    if (n == templ) {
      x = r.x + r.w * 0.5f, y = r.y + r.h * 0.4f;
      return y > cardY_ && y < cardY_ + cardH_;
    }
  return false;
}
bool HubScreen::Fits(std::string* why) const {
  if (!ui_) return false;
  const Widget* root = const_cast<UIContext*>(ui_)->Find("hub");
  for (const char* id : {"hub.open", "hub.newbtn", "hub.create", "hub.browse", "hub.nav.projects", "hub.nav.new", "hub.version"}) {
    const Widget* w = const_cast<UIContext*>(ui_)->Find(id);
    if (!w || w->hidden || !root) continue;
    const bool pageShown = [&] {
      for (const char* pg : {"hub.page.projects", "hub.page.new"})
        if (const Widget* p = const_cast<UIContext*>(ui_)->Find(pg); p && p->hidden && w->x >= p->x - 1 && w->x < p->x + p->w + 1 && w->y >= p->y - 1 && w->y < p->y + p->h + 1) return false;
      return true;
    }();
    if (!pageShown) continue;
    if (w->x < root->x - 0.5f || w->x + w->w > root->x + root->w + 0.5f || w->y + w->h > root->y + root->h + 0.5f) {
      if (why) *why = std::string(id) + " clipped";
      return false;
    }
  }
  return true;
}

void HubScreen::HandleEvents(std::vector<InputEvent>& events, UIContext& ui) {
  using T = InputEvent::Type;
  if (ui.ModalOpen()) return;
  std::erase_if(events, [&](const InputEvent& ev) {
    if (ev.type == T::MouseMove) mouseX_ = ev.x, mouseY_ = ev.y;
    const bool inList = page == Page::Projects && ev.x >= listX_ && ev.y >= listY_ && ev.x < listX_ + listW_ && ev.y < listY_ + listH_;
    const bool inCards = page == Page::New && ev.x >= cardX_ && ev.y >= cardY_ && ev.x < cardX_ + cardW_ && ev.y < cardY_ + cardH_;
    if (ev.type == T::Wheel && (inList || inCards)) {
      float& s = inList ? listScroll_ : cardScroll_;
      s = std::max(0.f, s - ev.wheel * 60);
      return true;
    }
    if (ev.type != T::MouseDown || ev.button != 1) return (inList || inCards) && ev.type == T::MouseUp;
    if (inList) {
      for (size_t i = 0; i < removes_.size(); ++i) {
        const Rect& r = removes_[i];
        if (ev.x >= r.x && ev.y >= r.y && ev.x < r.x + r.w && ev.y < r.y + r.h && i < recents.List().size()) {
          recents.Remove(recents.List()[i].path);
          recents.Save();
          return true;
        }
      }
      for (size_t i = 0; i < rows_.size(); ++i) {
        const Rect& r = rows_[i];
        if (ev.x >= r.x && ev.y >= r.y && ev.x < r.x + r.w && ev.y < r.y + r.h && i < recents.List().size()) {
          std::error_code ec;
          const std::string path = recents.List()[i].path;
          if (!fs::is_directory(PathU8(path) / "Assets", ec)) status = "폴더가 없습니다: " + path;
          else if (onOpen) onOpen(path);
          return true;
        }
      }
      return true;
    }
    if (inCards) {
      for (const auto& [n, r] : cards_)
        if (ev.x >= r.x && ev.y >= r.y && ev.x < r.x + r.w && ev.y < r.y + r.h) selectedTemplate = n;
      return true;
    }
    return false;
  });
  if (Widget* st = ui.Find("hub.status")) st->text = status;
}

void HubScreen::DrawList(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("body", 13), small = t.FontSize("caption", 12);
  listX_ = w.x, listY_ = w.y, listW_ = w.w, listH_ = w.h;
  rows_.clear();
  removes_.clear();
  b.Rect(w.x, w.y, w.w, w.h, t.C("sunk"), 8);
  const auto& list = recents.List();
  if (list.empty()) {
    const std::string a = "최근 프로젝트가 없습니다", c = "새 프로젝트를 만들거나 열기…로 폴더를 고르세요";
    ui.Text(w.x + (w.w - ui.Measure(fs, a)) * 0.5f, w.y + w.h * 0.4f, fs, t.C("fg"), a);
    ui.Text(w.x + (w.w - ui.Measure(small, ui.FitText(small, c, w.w - 20))) * 0.5f, w.y + w.h * 0.4f + fs + 10, small, t.C("fg-dim"), ui.FitText(small, c, w.w - 20));
    return;
  }
  listScroll_ = std::clamp(listScroll_, 0.f, std::max(0.f, list.size() * (kRowH + 6) - w.h + 12));
  b.PushClip(w.x, w.y, w.w, w.h);
  const int64_t now = RecentProjects::Now();
  for (size_t i = 0; i < list.size(); ++i) {
    const RecentProject& r = list[i];
    const float y = w.y + 6 + i * (kRowH + 6) - listScroll_, x = w.x + 6, rw = w.w - 12;
    rows_.push_back({x, y, rw, kRowH});
    const bool hot = mouseX_ >= x && mouseY_ >= y && mouseX_ < x + rw && mouseY_ < y + kRowH;
    std::error_code ec;
    const bool there = fs::is_directory(PathU8(r.path) / "Assets", ec);
    b.Rect(x, y, rw, kRowH, hot ? t.C("raise-hover") : t.C("raise"), 6);
    // picture: the project's own (written by the editor), else its template's, else an empty frame
    std::string pic = PathToU8(PathU8(r.path) / ".cache" / "ProjectThumb.png");
    if (!fs::exists(PathU8(pic), ec)) {
      pic.clear();
      for (const HubTemplate& h : templates_)
        if (h.name == r.templ) pic = h.thumbnail;
    }
    const float tx = x + 8, ty = y + (kRowH - kThumbH) * 0.5f;
    if (TextureHandle tex = Picture(pic); tex.Valid()) b.Image(tx, ty, kThumbW, kThumbH, tex);
    else {
      b.Rect(tx, ty, kThumbW, kThumbH, t.C("sunk"), 4, 1, t.C("line"));
      ui.Text(tx + 10, ty + kThumbH * 0.5f - small * 0.5f - 1, small, t.C("fg-faint"), "그림 없음");
    }
    const float textX = tx + kThumbW + 14, removeW = 30, ago = ui.Measure(small, RecentProjects::Ago(r.lastOpened, now)) + 12;
    const float room = std::max(x + rw - textX - removeW - ago - 12, 40.f);
    ui.Text(textX, y + 14, fs + 1, there ? t.C("fg") : t.C("fg-faint"), ui.FitText(fs + 1, r.name.empty() ? ProjectName(r.path) : r.name, room));
    ui.Text(textX, y + 18 + fs + 2, small, t.C("fg-dim"), ui.FitText(small, there ? r.path : "폴더 없음 · " + r.path, room));
    ui.Text(x + rw - removeW - ago, y + 14, small, t.C("fg-dim"), RecentProjects::Ago(r.lastOpened, now));
    if (const std::string pv = ProjectVersion(r.path); !pv.empty()) { // the engine this project is for: dim when it is this one, warm when it is not installed
      const bool same = EngineVer::Parse(pv).Compare(EngineVer::Parse(CurrentEngineVersion())) == 0;
      bool have = same;
      for (const InstalledEngine& en : engines_) have = have || EngineVer::Parse(en.version).Compare(EngineVer::Parse(pv)) == 0;
      const std::string tag = "엔진 " + pv;
      ui.Text(x + rw - removeW - 12 - ui.Measure(small, tag), y + 18 + fs + 2, small, same ? t.C("fg-faint") : have ? t.C("fg-dim") : t.C("warn"), tag);
    }
    const Rect rm{x + rw - removeW - 4, y + (kRowH - 24) * 0.5f, removeW - 4, 24};
    removes_.push_back(rm);
    const bool rmHot = mouseX_ >= rm.x && mouseY_ >= rm.y && mouseX_ < rm.x + rm.w && mouseY_ < rm.y + rm.h;
    if (hot) {
      b.Rect(rm.x, rm.y, rm.w, rm.h, rmHot ? t.C("err") : t.C("sunk"), 4);
      ui.Text(rm.x + rm.w * 0.5f - 4, rm.y + (rm.h - small) * 0.5f - 1, small, t.C("fg"), "×");
    }
  }
  b.PopClip();
  if (const float total = list.size() * (kRowH + 6) + 6; total > w.h + 0.5f) {
    const float barH = std::max(24.f, w.h * w.h / total), barY = w.y + (w.h - barH) * (listScroll_ / (total - w.h + 6));
    b.Rect(w.x + w.w - 4, barY, 4, barH, t.C("line-strong"), 2);
  }
  // hover help for ×
  for (size_t i = 0; i < removes_.size(); ++i) {
    const Rect& rm = removes_[i];
    if (mouseX_ >= rm.x && mouseY_ >= rm.y && mouseX_ < rm.x + rm.w && mouseY_ < rm.y + rm.h) {
      const std::string tip = "목록에서 빼기 (폴더는 그대로)";
      const float tw = ui.Measure(small, tip) + 16, tx = std::min(rm.x, w.x + w.w - tw);
      b.Rect(tx, rm.y + rm.h + 4, tw, small + 12, t.C("raise"), 4, 1, t.C("line-strong"));
      ui.Text(tx + 8, rm.y + rm.h + 9, small, t.C("fg"), tip);
    }
  }
}

void HubScreen::DrawCards(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("body", 13), small = t.FontSize("caption", 12);
  cardX_ = w.x, cardY_ = w.y, cardW_ = w.w, cardH_ = w.h;
  cards_.clear();
  const float gap = 12;
  // as many columns as keep each card at most kCardW wide (narrow windows: three small cards, not two big ones)
  int cols = std::max(1, (int)std::ceil((w.w + gap) / (kCardW + gap)));
  while (cols > 1 && (w.w - gap * (cols - 1)) / cols < 150) --cols;
  const float cw = (w.w - gap * (cols - 1)) / cols, ch = std::min(kCardH, cw * 9.f / 16.f + 90.f);
  const int rowsN = ((int)templates_.size() + cols - 1) / cols;
  cardScroll_ = std::clamp(cardScroll_, 0.f, std::max(0.f, rowsN * (ch + gap) - w.h));
  b.PushClip(w.x, w.y, w.w, w.h);
  for (size_t i = 0; i < templates_.size(); ++i) {
    const HubTemplate& h = templates_[i];
    const float x = w.x + (i % cols) * (cw + gap), y = w.y + (i / cols) * (ch + gap) - cardScroll_;
    cards_.push_back({h.name, {x, y, cw, ch}});
    const bool sel = h.name == selectedTemplate, hot = mouseX_ >= x && mouseY_ >= y && mouseX_ < x + cw && mouseY_ < y + ch;
    b.Rect(x, y, cw, ch, hot ? t.C("raise-hover") : t.C("raise"), 8, sel ? 2.5f : 1.f, sel ? t.C("focus") : t.C("line"));
    const float pw = cw - 12, ph = std::min(pw * 9.f / 16.f, ch - 70);
    if (TextureHandle tex = Picture(h.thumbnail); tex.Valid()) b.Image(x + 6, y + 6, pw, ph, tex);
    else b.Rect(x + 6, y + 6, pw, ph, t.C("sunk"), 6);
    ui.Text(x + 10, y + ph + 14, fs + 1, t.C("fg"), ui.FitText(fs + 1, h.title, cw - 20));
    { // the description on up to two lines (the second cut with "…")
      std::string first, rest = h.description;
      for (size_t sp = rest.find(' '); sp != std::string::npos; sp = rest.find(' ', sp + 1)) {
        if (ui.Measure(small, rest.substr(0, sp)) > cw - 20) break;
        first = rest.substr(0, sp);
      }
      if (ui.Measure(small, rest) <= cw - 20 || first.empty()) first = rest, rest.clear();
      else rest = rest.substr(first.size() + 1);
      const float ty = y + ph + 18 + fs + 2;
      ui.Text(x + 10, ty, small, t.C("fg-dim"), ui.FitText(small, first, cw - 20));
      if (!rest.empty()) ui.Text(x + 10, ty + small * 1.4f, small, t.C("fg-dim"), ui.FitText(small, rest, cw - 20));
    }
    if (sel) {
      b.Rect(x + cw - 30, y + 12, 20, 20, t.C("focus"), 10);
      ui.Text(x + cw - 25, y + 12 + (20 - small) * 0.5f - 1, small, t.C("on-accent"), "✓");
    }
  }
  b.PopClip();
  const float total = rowsN * (ch + gap) - gap;
  if (total > w.h + 0.5f) { // more cards below: a scroll bar says so (the wheel scrolls)
    const float barH = std::max(24.f, w.h * w.h / total), barY = w.y + (w.h - barH) * (cardScroll_ / (total - w.h));
    b.Rect(w.x + w.w - 4, barY, 4, barH, t.C("line-strong"), 2);
  }
}
}
