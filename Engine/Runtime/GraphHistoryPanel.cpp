#include "Runtime/GraphHistoryPanel.h"
#include "Core/Log.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphRunner.h"
#include "Graph/GraphTrace.h"
#include "Runtime/EditorModel.h"
#include "Scene/Scene.h"
#include "UI/Dock.h"
#include "UI/UI.h"
#include <algorithm>
#include <format>

namespace bdg {
namespace {
constexpr int kRows = 10; // frames listed at once ("더 이전" pages back)
constexpr size_t kValues = 10;

std::string Short(std::string s, size_t max) {
  if (s.size() <= max) return s;
  size_t cut = max; // not inside a UTF-8 sequence
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
  return s.substr(0, cut) + "…";
}

const GraphBehaviour* GraphOf(Scene& scene, const std::string& id) {
  SceneObject* o = scene.Find(id);
  const Component* c = o ? o->Find("GraphBehaviour") : nullptr;
  return c ? static_cast<const GraphBehaviour*>(c->data) : nullptr;
}

std::string FirstWithGraph(Scene& scene) {
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    if (o->Find("GraphBehaviour")) return o->id;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
  }
  return {};
}
} // namespace

void GraphHistoryPanel::Install(Widget& dock) {
  if (dock.dock) { // known before a saved layout loads: it keeps the tab where it was; an older layout gets it from Tick
    dock.dock->titles["graphhistory"] = "실행 기록";
    dock.dock->menuOnly.insert("graphhistory");
  }
  auto& p = dock.Add(MakeBox(Axis::Column, 0));
  p.id = "graphhistory";
  auto& bar = p.Add(MakeBox(Axis::Row, 6));
  bar.height = Length::Px(30);
  bar.padL = 10;
  bar.padR = 8;
  bar.crossAlign = Align::Center;
  auto& watch = bar.Add(MakeLabel(""));
  watch.id = "graphhistory.watch";
  watch.variant = 1;
  watch.width = Length::Fill();
  auto& pick = bar.Add(MakeButton("graphhistory.pick", "선택한 오브젝트 보기"));
  pick.tooltip = "Hierarchy에서 고른 오브젝트의 그래프를 기록합니다";
  auto& st = bar.Add(MakeButton("graphhistory.step", "한 노드 (F10)"));
  st.tooltip = "멈춘 노드 하나를 실행하고 다음 노드에서 다시 멈춥니다";
  auto& ct = bar.Add(MakeButton("graphhistory.continue", "계속 (F5)", true));
  ct.tooltip = "다음 중단점까지 게임을 이어 갑니다";
  auto& stopRow = p.Add(MakeBox(Axis::Row, 0));
  stopRow.id = "graphhistory.stoprow";
  stopRow.padL = 10;
  stopRow.height = Length::Px(24);
  stopRow.crossAlign = Align::Center;
  stopRow.hidden = true;
  auto& stop = stopRow.Add(MakeLabel(""));
  stop.id = "graphhistory.stop";
  stopRow_ = &stopRow;
  auto& split = p.Add(MakeBox(Axis::Row, 12));
  split.height = Length::Fill();
  split.padL = 4;
  auto& list = split.Add(MakeBox(Axis::Column, 0));
  list.id = "graphhistory.list";
  list.width = Length::Px(230);
  auto& detail = split.Add(MakeBox(Axis::Column, 2));
  detail.id = "graphhistory.detail";
  detail.width = Length::Fill();
  detail.padT = 4;
  panel_ = &p;
  watch_ = &watch;
  stop_ = &stop;
  list_ = &list;
  detail_ = &detail;
  pick_ = &pick;
  stepBtn_ = &st;
  contBtn_ = &ct;
  st.onClick = [this](Widget&) { if (step) step(); };
  ct.onClick = [this](Widget&) { if (resume) resume(); };
}

const GraphTraceFrame* GraphHistoryPanel::Shown(const GraphTrace& trace) const {
  const auto& h = trace.History();
  if (h.empty()) return nullptr;
  if (viewing_ >= 0)
    for (const GraphTraceFrame& f : h)
      if (f.frame == viewing_) return &f;
  return &h.back();
}

void GraphHistoryPanel::Watch(EditorModel& model, GraphTrace& trace, const std::string& object) {
  if (!GraphOf(model.scene, object)) {
    status_ = "고른 오브젝트에 GraphBehaviour가 없습니다";
    dirty_ = true;
    return;
  }
  if (trace.object != object) {
    trace.Clear();
    trace.object = object;
    viewing_ = -1;
    offset_ = 0;
    LogInfo("graph history: watching {}", object);
  }
  status_.clear();
  dirty_ = true;
}

void GraphHistoryPanel::Rebuild(EditorModel& model, GraphRunner& runner, GraphTrace& trace) {
  const SceneObject* o = trace.object.empty() ? nullptr : model.scene.Find(trace.object);
  const GraphBehaviour* gb = o ? GraphOf(model.scene, trace.object) : nullptr;
  if (!status_.empty()) watch_->text = status_;
  else if (!model.playing) watch_->text = "플레이하면 그래프가 붙은 오브젝트가 무엇을 했는지 여기에 쌓입니다";
  else if (!gb) watch_->text = "그래프가 붙은 오브젝트가 없습니다";
  else watch_->text = std::format("보는 대상: {} ({})", o->name, gb->graph);

  const bool held = runner.Held() > 0;
  stopRow_->hidden = !held;
  if (held) {
    const std::string why = trace.Why(trace.StoppedAt());
    const std::string call = trace.stoppedCall.empty() ? std::string() : " (호출: " + trace.stoppedCall + ")"; // which call of the function
    stop_->text = Short(std::format("● 멈춤: {}{}{}", trace.StoppedAt(), call, why.empty() ? "" : "  —  " + why), 160);
  }
  stepBtn_->disabled = contBtn_->disabled = !held;

  list_->children.clear();
  const auto& h = trace.History();
  const int total = (int)h.size();
  offset_ = std::clamp(offset_, 0, std::max(0, total - kRows));
  if (offset_ > 0) {
    auto& newer = list_->Add(MakeButton("graphhistory.newer", "▲ 최근"));
    newer.variant = 2;
    newer.onClick = [this](Widget&) { offset_ = std::max(0, offset_ - kRows); dirty_ = true; };
  }
  const GraphTraceFrame* shown = Shown(trace);
  for (int k = 0; k < kRows && offset_ + k < total; ++k) {
    const GraphTraceFrame& f = h[(size_t)(total - 1 - offset_ - k)];
    auto& row = list_->Add(MakeButton(std::format("graphhistory.frame.{}", f.frame),
                                      std::format("프레임 {}   {:.2f}초   노드 {}{}", f.frame, f.time, f.nodes.size(), f.cut ? "+" : "")));
    row.variant = 2;
    row.bold = &f == shown;
    const int frame = f.frame;
    row.onClick = [this, frame](Widget&) { Pick(frame); };
  }
  if (offset_ + kRows < total) {
    auto& older = list_->Add(MakeButton("graphhistory.older", "▼ 더 이전"));
    older.variant = 2;
    older.onClick = [this](Widget&) { offset_ += kRows; dirty_ = true; };
  }
  if (h.empty()) list_->Add(MakeLabel("기록 없음")).variant = 1;

  detail_->children.clear();
  if (!shown) return;
  auto& title = detail_->Add(MakeLabel(std::format("프레임 {} · {:.2f}초{}", shown->frame, shown->time, viewing_ < 0 ? " (최신)" : "")));
  title.bold = true;
  title.id = "graphhistory.title";
  const std::string path = shown->PathText(24);
  auto& ran = detail_->Add(MakeLabel(path.empty() ? "이 프레임에는 실행된 노드가 없습니다" : "지나간 노드: " + path));
  ran.variant = 1;
  ran.id = "graphhistory.path";
  ran.wrap = true;
  for (size_t i = 0; i < shown->values.size() && i < kValues; ++i) {
    const auto& [name, json] = shown->values[i];
    detail_->Add(MakeLabel(Short(name + " = " + json, 90)));
  }
  if (shown->values.size() > kValues) detail_->Add(MakeLabel(std::format("값 {}개 더", shown->values.size() - kValues))).variant = 1;
  if (!shown->vars.empty() && shown->vars != "{}") detail_->Add(MakeLabel(Short("변수 " + shown->vars, 120))).variant = 1;
}

void GraphHistoryPanel::Tick(EditorModel& model, GraphRunner& runner, GraphTrace& trace, Widget& dock, double now) {
  if (!panel_ || !dock.dock) return;
  DockState& d = *dock.dock;
  if (d.FindLeaf("anim.details") >= 0) return; // the Animation layout has its own bottom row
  if (d.FindLeaf("graphhistory") < 0) {
    const int leaf = d.FindLeaf("console");
    if (leaf >= 0) {
      auto& tabs = d.nodes[leaf].tabs;
      auto at = std::find(tabs.begin(), tabs.end(), "console");
      tabs.insert(at == tabs.end() ? tabs.end() : at + 1, "graphhistory");
    }
  }
  d.titles["graphhistory"] = "실행 기록";
  if (model.playing != wasPlaying_) {
    wasPlaying_ = model.playing;
    status_.clear();
    viewing_ = -1;
    dirty_ = true;
  }
  if (model.playing && (trace.object.empty() || !model.scene.Find(trace.object))) { // pick one to watch
    std::string id = GraphOf(model.scene, model.Selected()) ? model.Selected() : FirstWithGraph(model.scene);
    if (!id.empty()) Watch(model, trace, id);
  }
  pick_->onClick = [this, &model, &trace](Widget&) { Watch(model, trace, model.Selected()); };
  if (runner.Held() != shownHeld_) {
    if (runner.Held() > shownHeld_) d.SelectPanel("graphhistory"); // a breakpoint: show where and why
    shownHeld_ = runner.Held();
    dirty_ = true;
  }
  const int last = trace.Last() ? trace.Last()->frame : -1;
  if (last != shownFrame_ && now - built_ > 0.25) dirty_ = true; // a few times a second while playing
  if (dirty_) {
    dirty_ = false;
    shownFrame_ = last;
    built_ = now;
    Rebuild(model, runner, trace);
  }
}

} // namespace bdg
