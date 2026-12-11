#include "Runtime/Tutorial.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>

namespace bdg {
namespace fs = std::filesystem;
namespace {
fs::path FlagPath() {
#ifdef _WIN32
  if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) return fs::path(local) / "Bidulgi" / "TutorialDone";
#endif
  if (const char* home = std::getenv("HOME")) return fs::path(home) / ".bidulgi" / "TutorialDone";
  return {};
}
// Word wrap at spaces (Korean sentences have spaces between words).
std::vector<std::string> WrapWords(UIContext& ui, float size, const std::string& text, float maxW) {
  std::vector<std::string> lines;
  std::string line;
  size_t i = 0;
  while (i < text.size()) {
    const size_t sp = text.find(' ', i);
    const std::string word = text.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
    const std::string tryLine = line.empty() ? word : line + " " + word;
    if (!line.empty() && ui.Measure(size, tryLine) > maxW) {
      lines.push_back(line);
      line = word;
    } else line = tryLine;
    if (sp == std::string::npos) break;
    i = sp + 1;
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}
}

bool Tutorial::ShouldShow(bool automatedRun) {
  if (const char* env = std::getenv("BDG_TUTORIAL")) return std::string(env) != "0";
  if (automatedRun) return false;
  std::error_code ec;
  const fs::path flag = FlagPath();
  return !flag.empty() && !fs::exists(flag, ec);
}

void Tutorial::MarkShown() {
  if (std::getenv("BDG_TUTORIAL")) return; // forced on or off: the user's flag is left alone
  const fs::path flag = FlagPath();
  if (flag.empty()) return;
  std::error_code ec;
  fs::create_directories(flag.parent_path(), ec);
  std::ofstream(flag) << "1\n";
}

const std::vector<Tutorial::Step>& Tutorial::Steps() {
  static const std::vector<Step> steps = {
      {"카메라 움직이기", "Scene 뷰에서 마우스 오른쪽 버튼을 누른 채 끌어 둘러보세요. 휠을 굴리면 가까이 가고 멀어집니다.", "scene"},
      {"오브젝트 고르기", "Scene 뷰나 Hierarchy에서 오브젝트를 클릭해 보세요. Inspector에 그 값이 나옵니다.", "hierarchy"},
      {"오브젝트 넣기", "GameObject 메뉴에서 Cube를 골라 장면에 넣어 보세요.", "menu.GameObject"},
      {"플레이", "▶ 플레이를 누르면 게임이 실행됩니다. 다시 누르면 멈추고 편집으로 돌아옵니다.", "tool.play"},
      {"저장", "Ctrl+S로 장면을 저장하세요. 제목 옆의 ● 표시가 사라집니다.", "title.scene"},
      {"준비 끝", "이제 마음껏 만들어 보세요. 단축키 목록과 도움말은 F1에 있습니다.", ""},
  };
  return steps;
}

void Tutorial::Start(const Signals& now) {
  active = true;
  step = 0;
  skipped = finished = false;
  Begin(now);
  LogInfo("tutorial: started ({} steps)", Steps().size());
}

void Tutorial::Begin(const Signals& now) {
  start_ = now;
  sawDirty_ = now.dirty;
}

void Tutorial::Update(const Signals& now) {
  if (!active) return;
  if (rebegin_) {
    Begin(now);
    rebegin_ = false;
  }
  if (now.dirty) sawDirty_ = true;
  bool done = false;
  switch (step) {
  case 0: done = now.camera != start_.camera; break;
  case 1: done = now.selected > 0 && now.selectedId != start_.selectedId; break;
  case 2: done = now.objects > start_.objects; break;
  case 3: done = now.playing; break;
  case 4: done = sawDirty_ && !now.dirty && !now.playing; break;
  default: break;
  }
  if (done) {
    LogInfo("tutorial: step {} done ({})", step + 1, Steps()[step].title);
    ++step;
    Begin(now);
  }
}

void Tutorial::Next() {
  if (!active) return;
  if (step + 1 >= Steps().size()) {
    active = false;
    finished = true;
    MarkShown();
    LogInfo("tutorial: finished");
    return;
  }
  ++step;
  rebegin_ = true; // the next step starts from what the editor shows now (the next Update)
  LogInfo("tutorial: next -> step {}", step + 1);
}

void Tutorial::Skip() {
  if (!active) return;
  active = false;
  skipped = true;
  MarkShown();
  LogInfo("tutorial: skipped at step {}", step + 1);
}

void Tutorial::HandleEvents(std::vector<InputEvent>& events) {
  if (!active) return;
  using T = InputEvent::Type;
  std::erase_if(events, [&](const InputEvent& ev) {
    if (ev.type == T::MouseMove) mx_ = ev.x, my_ = ev.y;
    if (!box_.Has(ev.x, ev.y) || (ev.type != T::MouseDown && ev.type != T::MouseUp)) return false;
    if (ev.type == T::MouseDown && ev.button == 1) {
      if (skip_.Has(ev.x, ev.y)) Skip();
      else if (next_.Has(ev.x, ev.y)) Next();
    }
    return true; // the box eats its clicks
  });
}

void Tutorial::Draw(UIContext& ui, float windowW, float windowH) {
  if (!active) return;
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const Step& s = Steps()[std::min(step, Steps().size() - 1)];
  const float body = t.FontSize("body", 13), small = t.FontSize("caption", 12), titleSize = body + 3;
  // the thing the step is about: outlined
  Widget* target = s.target[0] ? ui.Find(s.target) : nullptr;
  if (target && (target->hidden || target->w <= 0)) target = nullptr;
  if (target) b.Rect(target->x - 2, target->y - 2, target->w + 4, target->h + 4, Color{0, 0, 0, 0}, 6, 2.f, t.C("accent"));
  // the box: below the target, else above, else inside it (the Scene view), else bottom centre
  const float pad = 14, bw = std::min(380.f, windowW - 24);
  const std::vector<std::string> lines = WrapWords(ui, body, s.body, bw - pad * 2);
  const float lineH = body * 1.45f, btnH = 28;
  const float bh = pad + small + 6 + titleSize + 10 + lines.size() * lineH + 12 + btnH + pad;
  float bx = (windowW - bw) * 0.5f, by = windowH - bh - 40;
  if (target) {
    bx = std::clamp(target->x, 12.f, windowW - bw - 12);
    if (target->h > windowH * 0.4f) bx = target->x + 16, by = target->y + target->h - bh - 16;
    else if (target->y + target->h + 10 + bh < windowH - 8) by = target->y + target->h + 10;
    else if (target->y - 10 - bh > 8) by = target->y - 10 - bh;
  }
  bx = std::clamp(bx, 8.f, std::max(8.f, windowW - bw - 8));
  by = std::clamp(by, 8.f, std::max(8.f, windowH - bh - 8));
  box_ = {bx, by, bw, bh};
  fits_ = bx >= 0 && by >= 0 && bx + bw <= windowW + 0.5f && by + bh <= windowH + 0.5f;
  b.Shadow(bx, by, bw, bh, Color{0, 0, 0, 0.45f}, 10, 18);
  b.Rect(bx, by, bw, bh, t.C("raise"), 10, 1.f, t.C("accent"));
  float y = by + pad;
  ui.Text(bx + pad, y, small, t.C("fg-dim"), std::format("처음 사용 안내 · {} / {}", step + 1, Steps().size()));
  y += small + 6;
  ui.Text(bx + pad, y, titleSize, t.C("fg"), s.title);
  y += titleSize + 10;
  for (const std::string& l : lines) {
    ui.Text(bx + pad, y, body, t.C("fg-dim"), l);
    y += lineH;
  }
  y = by + bh - pad - btnH;
  const bool last = step + 1 >= Steps().size();
  const std::string nextText = last ? "닫기" : "다음", skipText = "건너뛰기";
  const float nw = ui.Measure(body, nextText) + 28, sw = ui.Measure(body, skipText) + 24;
  next_ = {bx + bw - pad - nw, y, nw, btnH};
  skip_ = last ? Rect{} : Rect{next_.x - 8 - sw, y, sw, btnH};
  b.Rect(next_.x, next_.y, next_.w, next_.h, t.C("accent"), 6);
  ui.Text(next_.x + 14, y + (btnH - body) * 0.5f - 1, body, t.C("on-accent"), nextText);
  if (!last) {
    b.Rect(skip_.x, skip_.y, skip_.w, skip_.h, skip_.Has(mx_, my_) ? t.C("raise-hover") : t.C("sunk"), 6);
    ui.Text(skip_.x + 12, y + (btnH - body) * 0.5f - 1, body, t.C("fg"), skipText);
  }
}

bool Tutorial::SkipCenter(float& x, float& y) const {
  if (!active || skip_.w <= 0) return false;
  x = skip_.x + skip_.w * 0.5f, y = skip_.y + skip_.h * 0.5f;
  return true;
}
bool Tutorial::NextCenter(float& x, float& y) const {
  if (!active || next_.w <= 0) return false;
  x = next_.x + next_.w * 0.5f, y = next_.y + next_.h * 0.5f;
  return true;
}
}
