#include "Runtime/GraphSentencePanel.h"
#include "Graph/GraphDoc.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/GraphEditor.h"
#include "UI/Dock.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace bdg {

namespace {
constexpr float kLineH = 28, kIndent = 24, kPadX = 14;
Color A(Color c, float a) { return {c.r, c.g, c.b, a}; }
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
} // namespace

void GraphSentencePanel::Install(Widget& dock) {
  if (dock.dock) {
    dock.dock->titles["graphsentence"] = "문장으로 보기";
    dock.dock->menuOnly.insert("graphsentence");
  }
  auto& p = dock.Add(MakeBox(Axis::Column, 0));
  p.id = "graphsentence";
  auto& bar = p.Add(MakeBox(Axis::Row, 6));
  bar.height = Length::Px(26);
  bar.padL = 12;
  bar.padR = 12;
  bar.crossAlign = Align::Center;
  auto& hint = bar.Add(MakeLabel("여기서 고치면 그래프도 같이 바뀝니다"));
  hint.variant = 1;
  hint.width = Length::Fill();
  p.Add(MakeCustom("graphsentence.list", [](Widget&, UIContext&) {})).height = Length::Fill(); // drawn by GraphSentencePanel
}

void GraphSentencePanel::Tick(Widget& dock) {
  if (!dock.dock) return;
  DockState& d = *dock.dock;
  if (d.FindLeaf("anim.timeline") >= 0) return;
  if (d.FindLeaf("graphsentence") < 0) {
    const int leaf = d.FindLeaf("console");
    if (leaf >= 0) {
      auto& tabs = d.nodes[leaf].tabs;
      const auto after = std::find(tabs.begin(), tabs.end(), d.FindLeaf("graphhistory") == leaf ? "graphhistory" : "console");
      tabs.insert(after == tabs.end() ? after : after + 1, "graphsentence"); // never before the open tab: that would open another one
    }
  }
  d.titles["graphsentence"] = "문장으로 보기";
}

int GraphSentencePanel::LinkCount() const {
  int n = 0;
  for (const SentenceLine& l : lines_)
    for (const SentenceSeg& s : l.segs) n += s.kind == SentenceSeg::Link;
  return n;
}

bool GraphSentencePanel::ChipPos(const std::string& node, const std::string& pin, SentenceSeg::Kind kind, float& x, float& y) const {
  for (const Chip& c : chips_) {
    const SentenceSeg& s = lines_[(size_t)c.line].segs[(size_t)c.seg];
    if (s.kind == kind && s.node == node && s.pin == pin && c.w > 0) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  }
  return false;
}

void GraphSentencePanel::StartEdit(int line, int seg) {
  const SentenceSeg& s = lines_[(size_t)line].segs[(size_t)seg];
  editing_ = true;
  editLine_ = line;
  editSeg_ = seg;
  text_ = s.text == "—" ? std::string() : s.text;
}

void GraphSentencePanel::Commit(EditorModel* model, GraphEditor& graph) {
  if (!editing_) return;
  editing_ = false;
  if (editLine_ < 0 || editLine_ >= (int)lines_.size() || editSeg_ < 0 || editSeg_ >= (int)lines_[(size_t)editLine_].segs.size()) return;
  const SentenceSeg s = lines_[(size_t)editLine_].segs[(size_t)editSeg_];
  if (model && (s.kind == SentenceSeg::Value || s.kind == SentenceSeg::Var) && s.text != text_) graph.SetInput(*model, s.node, s.pin, text_);
}

void GraphSentencePanel::HandleEvents(std::vector<InputEvent>& events, UIContext& ui, EditorModel* model, GraphEditor& graph) {
  using T = InputEvent::Type;
  if (!model || w_ < 2 || h_ < 2) return;
  for (size_t i = 0; i < events.size();) {
    const InputEvent& e = events[i];
    bool used = false;
    const bool inside = In(e.x, e.y, x_, y_, w_, h_);
    if (e.type == T::MouseMove) {
      mouseX_ = e.x;
      mouseY_ = e.y;
    } else if (editing_ && e.type == T::Text) {
      text_ += e.text;
      used = true;
    } else if (editing_ && e.type == T::KeyDown) {
      used = true;
      if (e.key == Key::Enter) Commit(model, graph);
      else if (e.key == Key::Escape) editing_ = false;
      else if (e.key == Key::Backspace) {
        while (!text_.empty() && ((unsigned char)text_.back() & 0xC0) == 0x80) text_.pop_back();
        if (!text_.empty()) text_.pop_back();
      } else if (e.key == Key::V && e.ctrl) {
        std::string c = ui.Clipboard();
        if (const size_t nl = c.find_first_of("\r\n"); nl != std::string::npos) c.resize(nl);
        text_ += c;
      } else used = !e.ctrl;
    } else if (inside && !ui.MenuOpen() && e.type == T::Wheel) {
      scroll_ = std::clamp(scroll_ - e.wheel * kLineH * 2, 0.f, std::max(0.f, content_ - h_));
      used = true;
    } else if (inside && !ui.MenuOpen() && e.type == T::MouseDown && e.button == 1) {
      used = true;
      if (editing_) Commit(model, graph);
      bool hit = false;
      for (const Chip& c : chips_) {
        if (!In(e.x, e.y, c.x, c.y, c.w, c.h)) continue;
        hit = true;
        const SentenceSeg s = lines_[(size_t)c.line].segs[(size_t)c.seg];
        if (s.kind == SentenceSeg::Value || s.kind == SentenceSeg::Var) StartEdit(c.line, c.seg);
        else if (s.kind == SentenceSeg::Link) {
          graph.SelectNode(s.node);
          graph.FocusNode(*model, graph.DocKey(), s.node);
        } else if (s.kind == SentenceSeg::Compare) {
          const GraphDoc* d = graph.Doc();
          const GraphNode* n = d ? d->graph->Find(s.node) : nullptr;
          if (n) {
            std::vector<UIContext::MenuItem> items;
            const bool words = s.text.size() > 3 && s.text.find("으면") != std::string::npos; // a Branch's condition reads "보다 작으면"
            for (const CompareChoice& ch : GraphCompareChoices(n->op)) {
              const std::string id = s.node, op = ch.op;
              items.push_back({words ? ch.words : ch.symbol, [&graph, model, id, op] { graph.ChangeOp(*model, id, op); }, true, n->op == ch.op});
            }
            ui.OpenMenu(c.x, c.y + c.h + 2, std::move(items));
          }
        }
        break;
      }
      if (!hit) // a click on a line: its node in the graph
        for (size_t k = 0; k < lines_.size(); ++k)
          if (k < lineY_.size() && k < lineH_.size() && e.y >= lineY_[k] && e.y < lineY_[k] + lineH_[k] && !lines_[k].node.empty()) {
            graph.SelectNode(lines_[k].node);
            break;
          }
    } else if (editing_ && e.type == T::MouseDown) {
      Commit(model, graph); // a click elsewhere keeps what was typed
    }
    if (used) events.erase(events.begin() + (std::ptrdiff_t)i);
    else ++i;
  }
}

void GraphSentencePanel::Draw(Widget& w, UIContext& ui, EditorModel* model, GraphEditor& graph) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  x_ = w.x; y_ = w.y; w_ = w.w; h_ = w.h;
  b.Rect(w.x, w.y, w.w, w.h, t.C("sunk"));
  chips_.clear();
  lineY_.clear();
  const GraphDoc* d = graph.Doc();
  const float fs = t.FontSize("label", 12);
  if (!d || !model) {
    const char* msg = "그래프를 열면 여기에 문장으로 나옵니다";
    ui.Text(w.x + (w.w - ui.Measure(fs, msg)) * 0.5f, w.y + w.h * 0.5f - fs, fs, t.C("fg-faint"), msg);
    lines_.clear();
    return;
  }
  if (rev_ != d->rev || doc_ != graph.DocKey()) { // the graph changed (here or in the editor): the sentences are made again
    rev_ = d->rev;
    doc_ = graph.DocKey();
    lines_ = GraphSentences(*d->graph);
    if (editing_ && editLine_ >= (int)lines_.size()) editing_ = false;
  }
  // each line is laid out in rows: a segment that would pass the right edge starts a new row, a little further in (a small window)
  auto place = [&](size_t li, float ly, bool draw) -> int {
    const SentenceLine& l = lines_[li];
    const float x0 = w.x + kPadX + (float)l.indent * kIndent, right = w.x + w.w - 10;
    float x = x0;
    int row = 0;
    for (size_t si = 0; si < l.segs.size(); ++si) {
      const SentenceSeg& s = l.segs[si];
      const bool editingThis = editing_ && editLine_ == (int)li && editSeg_ == (int)si;
      const float sfs = l.header ? fs + 1 : fs;
      const bool chip = s.kind == SentenceSeg::Value || s.kind == SentenceSeg::Var || s.kind == SentenceSeg::Compare;
      const std::string shown = editingThis ? text_ : s.text;
      const float tw = ui.Measure(chip ? fs : sfs, chip && shown.empty() ? std::string(" ") : shown);
      const float sw = chip ? std::max(editingThis ? 60.f : 24.f, tw + 16) : tw;
      if (x + sw > right && x > x0 + 0.5f) { x = x0 + kIndent; ++row; } // wrapped
      const float cy = ly + (float)row * kLineH + kLineH * 0.5f;
      if (draw) {
        if (s.kind == SentenceSeg::Text) ui.Text(x, cy - sfs * 0.5f - 1, sfs, l.header ? t.C("fg") : t.C("fg-dim"), s.text);
        else if (s.kind == SentenceSeg::Link) {
          const bool hot = In(mouseX_, mouseY_, x, cy - kLineH * 0.5f, tw, kLineH);
          ui.Text(x, cy - sfs * 0.5f - 1, sfs, hot ? t.C("fg") : t.C("focus"), s.text);
          b.Rect(x, cy + sfs * 0.5f, tw, 1, hot ? t.C("fg") : t.C("focus"));
          chips_.push_back({x, cy - kLineH * 0.5f + 2, tw, kLineH - 4, (int)li, (int)si});
        } else { // Value / Var / Compare: a chip
          const float ch = kLineH - 8;
          const bool hot = In(mouseX_, mouseY_, x, cy - ch * 0.5f, sw, ch);
          const bool var = s.kind == SentenceSeg::Var; // a variable's name: tinted, so it reads differently from a number
          b.Rect(x, cy - ch * 0.5f, sw, ch, editingThis ? t.C("ground") : hot ? t.C("raise-hover") : var ? A(t.C("focus"), 0.22f) : t.C("raise"), 4, 1,
                 editingThis ? t.C("focus") : hot ? t.C("fg-faint") : var ? A(t.C("focus"), 0.7f) : t.C("line-strong"));
          ui.Text(x + 8, cy - fs * 0.5f - 1, fs, editingThis ? t.C("fg") : s.kind == SentenceSeg::Compare ? t.C("fg-dim") : t.C("fg"), shown);
          if (editingThis) b.Rect(x + 8 + tw + 1, cy - fs * 0.5f - 1, 1, fs + 2, t.C("focus"));
          chips_.push_back({x, cy - ch * 0.5f, sw, ch, (int)li, (int)si});
        }
      }
      x += sw + 7;
    }
    return row + 1;
  };
  float total = 6;
  for (size_t li = 0; li < lines_.size(); ++li) total += (float)place(li, 0, false) * kLineH;
  content_ = total + 6;
  scroll_ = std::clamp(scroll_, 0.f, std::max(0.f, content_ - w.h));
  b.PushClip(w.x, w.y, w.w, w.h);
  float ly = w.y + 6 - scroll_;
  lineH_.clear();
  for (size_t li = 0; li < lines_.size(); ++li) {
    const int rows = place(li, 0, false);
    const float lh = (float)rows * kLineH;
    lineY_.push_back(ly);
    lineH_.push_back(lh);
    if (ly + lh >= w.y && ly <= w.y + w.h) {
      if (!lines_[li].node.empty() && graph.Selected().count(lines_[li].node)) b.Rect(w.x, ly, w.w, lh, A(t.C("selection"), 0.35f));
      place(li, ly, true);
    }
    ly += lh;
  }
  b.PopClip();
}

} // namespace bdg
