#include "GameUI/OnGui.h"
#include "Core/Image.h"
#include "Core/Utf8Path.h"
#include "Render2D/Batch2D.h"
#include "Text/Font.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <yyjson.h>

namespace bdg {
namespace {
constexpr float kRow = 22, kGap = 4, kPad = 8, kTitle = 24, kWidth = 260, kLine = 16;

std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += (char)c;
    else if (c == '\n') o += "\\n";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
std::string Str(yyjson_val* v) {
  const char* s = yyjson_get_str(v);
  return s ? std::string(s, yyjson_get_len(v)) : std::string();
}
double Num(yyjson_val* v) { return yyjson_is_bool(v) ? (yyjson_get_bool(v) ? 1.0 : 0.0) : yyjson_get_num(v); }
void PopUtf8(std::string& s) {
  while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
  if (!s.empty()) s.pop_back();
}
bool Focusable(const std::string& kind) {
  return kind == "button" || kind == "repeat" || kind == "slider" || kind == "toggle" || kind == "field" || kind == "area" || kind == "toolbar" ||
         kind == "grid" || kind == "win";
}
OnGui::Rect Cut(const OnGui::Rect& a, const OnGui::Rect& b) {
  const float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y), x1 = std::min(a.x + a.w, b.x + b.w), y1 = std::min(a.y + a.h, b.y + b.h);
  return {x0, y0, std::max(x1 - x0, 0.f), std::max(y1 - y0, 0.f)};
}
} // namespace

OnGui& OnGui::Instance() {
  static OnGui g;
  return g;
}

void OnGui::Reset() {
  lists_.clear();
  items_.clear();
  windows_.clear();
  scroll_.clear();
  contentHeight_.clear();
  results_.clear();
  active_.clear();
  focus_.clear();
  typing_.clear();
  hot_.clear();
  wasDown_ = padFocus_ = pointerCaptured_ = guardDown_ = false;
}

void OnGui::BeginFrame() {
  items_.clear(); // they point into the lists
  lists_.clear();
}

std::string OnGui::Submit(const std::string& owner, yyjson_val* commands) {
  items_.clear();
  List& list = lists_[owner];
  list = {};
  std::vector<int> open; // the groups being filled
  std::string answer;
  const std::string prefix = owner + "\n";
  size_t i, n;
  yyjson_val* c;
  yyjson_arr_foreach(commands, i, n, c) {
    Node node;
    node.kind = Str(yyjson_arr_get(c, 0));
    if (node.kind == "end") {
      if (!open.empty()) open.pop_back();
      continue;
    }
    node.id = Str(yyjson_arr_get(c, 1));
    node.text = Str(yyjson_arr_get(c, 2));
    yyjson_val* v = yyjson_arr_get(c, 3);
    if (yyjson_is_str(v)) node.str = Str(v);
    else node.value = Num(v);
    node.a = Num(yyjson_arr_get(c, 4));
    node.b = Num(yyjson_arr_get(c, 5));
    size_t k, m;
    yyjson_val* e;
    yyjson_val* items = yyjson_arr_get(c, 6);
    yyjson_arr_foreach(items, k, m, e) node.items.push_back(Str(e));
    yyjson_val* r = yyjson_arr_get(c, 7);
    if (yyjson_is_arr(r) && yyjson_arr_size(r) == 4) {
      node.hasRect = true;
      node.rect = {(float)Num(yyjson_arr_get(r, 0)), (float)Num(yyjson_arr_get(r, 1)), (float)Num(yyjson_arr_get(r, 2)), (float)Num(yyjson_arr_get(r, 3))};
    }
    if (!results_.empty()) { // what happened to it since it was last sent; the value shows at once
      const auto it = results_.find(prefix + node.id);
      if (it != results_.end()) {
        const Result& res = it->second;
        answer += (answer.empty() ? "" : ",") + Quote(node.id) + ":";
        if (res.type == 4) answer += Quote(res.text), node.str = node.text = res.text;
        else if (res.type == 3) answer += std::format("{}", res.number), node.value = res.number;
        else answer += res.number != 0 ? "true" : "false", node.value = res.type == 2 ? res.number : node.value;
        results_.erase(it);
      }
    }
    const int index = (int)list.nodes.size();
    const bool group = node.kind == "win" || node.kind == "h" || node.kind == "v" || node.kind == "scroll";
    list.nodes.push_back(std::move(node));
    (open.empty() ? list.roots : list.nodes[open.back()].children).push_back(index);
    if (group) open.push_back(index);
  }
  return std::format(R"({{"debug":{},"r":{{{}}}}})", debugEnabled ? "true" : "false", answer);
}

std::string OnGui::Take(const std::string& owner) {
  const std::string prefix = owner + "\n";
  std::string answer;
  for (auto it = results_.lower_bound(prefix); it != results_.end() && it->first.compare(0, prefix.size(), prefix) == 0; it = results_.erase(it)) {
    const Result& res = it->second;
    answer += (answer.empty() ? "" : ",") + Quote(it->first.substr(prefix.size())) + ":";
    if (res.type == 4) answer += Quote(res.text);
    else if (res.type == 3) answer += std::format("{}", res.number);
    else answer += res.number != 0 ? "true" : "false";
  }
  return std::format(R"({{"debug":{},"r":{{{}}}}})", debugEnabled ? "true" : "false", answer);
}

// Lays a node out at the top of `area` and returns the height it took.
float OnGui::Place(List& list, const std::string& owner, int index, Rect area, const Rect& clip, int window) {
  Node& node = list.nodes[index];
  if (node.hasRect && node.kind != "win") area = node.rect;
  const auto add = [&](const Rect& r, const Rect& c, int part = -1) {
    Item it;
    it.node = &node;
    it.owner = &owner;
    it.id = owner + "\n" + node.id;
    it.rect = r;
    it.clip = c;
    it.window = window;
    it.part = part;
    items_.push_back(std::move(it));
  };
  if (node.kind == "v" || node.kind == "scroll") {
    Rect inner = area;
    float offset = 0;
    Rect cut = clip;
    const std::string id = owner + "\n" + node.id;
    const float view = node.kind == "scroll" ? (float)node.a : 0;
    if (node.kind == "scroll") {
      offset = std::clamp(scroll_[id], 0.f, std::max(contentHeight_[id] - view, 0.f));
      scroll_[id] = offset;
      add({area.x, area.y, area.w, view}, clip); // drawn under the children, and catches the wheel
      cut = Cut(clip, {area.x, area.y, area.w, view});
      inner.w -= 8; // the scroll bar
    }
    float y = area.y - offset;
    for (int child : node.children) y += Place(list, owner, child, {inner.x, y, inner.w, kRow}, cut, window) + kGap;
    const float used = std::max(y - (area.y - offset) - kGap, 0.f);
    if (node.kind == "scroll") {
      contentHeight_[id] = used;
      return view;
    }
    return used;
  }
  if (node.kind == "h") {
    const float n = (float)std::max<size_t>(node.children.size(), 1);
    const float each = (area.w - kGap * (n - 1)) / n;
    float x = area.x, tallest = 0;
    for (int child : node.children) {
      tallest = std::max(tallest, Place(list, owner, child, {x, area.y, each, kRow}, clip, window));
      x += each + kGap;
    }
    return tallest;
  }
  float h = kRow;
  if (node.kind == "label") h = kRow + kLine * (float)std::count(node.text.begin(), node.text.end(), '\n');
  else if (node.kind == "area") h = kLine * std::max((float)node.a, 2.f) + 8;
  else if (node.kind == "space") h = (float)node.a;
  else if (node.kind == "image") h = (float)node.b;
  else if (node.kind == "grid") h = kRow * std::ceil((float)node.items.size() / std::max((float)node.a, 1.f));
  if (node.hasRect) h = area.h;
  add({area.x, area.y, node.kind == "image" && !node.hasRect ? (float)node.a : area.w, h}, clip);
  return h;
}

void OnGui::Layout() {
  items_.clear();
  const Rect all{0, 0, screen_.w / scale_, screen_.h / scale_};
  // windows in the order they were last clicked (the newest on top), controls outside windows first (underneath)
  struct Win { uint64_t z; List* list; const std::string* owner; int node; };
  std::vector<Win> windows;
  int order = 0;
  for (auto& [owner, list] : lists_) {
    float y = 10;
    for (int root : list.roots) {
      Node& node = list.nodes[root];
      if (node.kind == "win") {
        if (node.value != 0 && !debugEnabled) continue;
        WindowState& w = windows_[owner + "\n" + node.id];
        if (!w.placed) w.placed = true, w.pos = {(float)node.a, (float)node.b}, w.z = ++z_;
        windows.push_back({w.z, &list, &owner, root});
      } else {
        y += Place(list, owner, root, {10, y, kWidth, kRow}, all, order) + kGap;
      }
    }
  }
  std::sort(windows.begin(), windows.end(), [](const Win& a, const Win& b) { return a.z < b.z; });
  for (const Win& win : windows) {
    Node& node = win.list->nodes[win.node];
    WindowState& w = windows_[*win.owner + "\n" + node.id];
    const float width = node.hasRect && node.rect.w > 0 ? node.rect.w : kWidth;
    // the title stays reachable
    w.pos.x = std::clamp(w.pos.x, 40.f - width, std::max(all.w - 40.f, 0.f));
    w.pos.y = std::clamp(w.pos.y, 0.f, std::max(all.h - kTitle, 0.f));
    const size_t first = items_.size();
    ++order;
    Item frame;
    frame.node = &node;
    frame.owner = win.owner;
    frame.id = *win.owner + "\n" + node.id;
    frame.window = order;
    frame.clip = all;
    items_.push_back(frame);
    float y = w.pos.y + kTitle + kPad;
    const Rect inner{w.pos.x + kPad, y, width - kPad * 2, kRow};
    const float fixed = node.hasRect ? node.rect.h : 0;
    const Rect clip = fixed > 0 ? Cut(all, {w.pos.x, w.pos.y, width, fixed}) : all;
    if (!w.collapsed)
      for (int child : node.children) y += Place(*win.list, *win.owner, child, {inner.x, y, inner.w, kRow}, clip, order) + kGap;
    const float height = w.collapsed ? kTitle : fixed > 0 ? fixed : y - w.pos.y + kPad - (node.children.empty() ? 0 : kGap);
    items_[first].rect = {w.pos.x, w.pos.y, width, height};
  }
}

void OnGui::Set(const Item& item, int type, double number, const std::string& text) {
  results_[item.id] = {type, number, text};
  Node& n = *item.node; // drawn with the new value right away
  if (type == 4) n.str = n.text = text;
  else if (type != 1) n.value = number;
}

bool OnGui::Over(const glm::vec2& mouse) const {
  for (const Item& it : items_) {
    const std::string& k = it.node->kind;
    if (k == "label" || k == "space") continue;
    if (Cut(it.rect, it.clip).Has(mouse)) return true;
  }
  return false;
}

// A press on the control (mouse down, or the pad's A).
void OnGui::Press(Item& item, const glm::vec2& mouse) {
  Node& n = *item.node;
  if (n.kind == "slider") {
    const Rect& r = item.rect;
    const float x0 = r.x + r.w * 0.4f, w = r.w * 0.6f - 44;
    const double t = std::clamp((mouse.x - x0) / std::max(w, 1.f), 0.f, 1.f);
    const double v = n.a + (n.b - n.a) * t;
    if (v != n.value) Set(item, 3, v);
  }
}

void OnGui::Interact(const Input& in, const glm::vec2& mouse) {
  const bool pressed = in.down && !wasDown_, released = !in.down && wasDown_;
  // the top-most control under the pointer (later items are on top)
  int under = -1;
  for (int i = (int)items_.size() - 1; i >= 0 && under < 0; --i) {
    const std::string& k = items_[i].node->kind;
    if (k != "space" && Cut(items_[i].rect, items_[i].clip).Has(mouse)) under = i;
  }
  hot_ = under >= 0 ? items_[under].id : std::string();
  if (in.wheel != 0)
    for (int i = (int)items_.size() - 1; i >= 0; --i)
      if (items_[i].node->kind == "scroll" && items_[i].rect.Has(mouse)) {
        scroll_[items_[i].id] -= in.wheel * kRow * 2;
        break;
      }
  const auto find = [&](const std::string& id) -> Item* {
    for (Item& it : items_)
      if (it.id == id) return &it;
    return nullptr;
  };
  const auto clicked = [&](Item& it, const glm::vec2& at) {
    Node& n = *it.node;
    if (n.kind == "button") Set(it, 1, 1);
    else if (n.kind == "toggle") Set(it, 2, n.value != 0 ? 0 : 1);
    else if (n.kind == "toolbar" || n.kind == "grid") {
      const int columns = n.kind == "toolbar" ? (int)n.items.size() : std::max((int)n.a, 1);
      if (columns <= 0 || n.items.empty()) return;
      const int col = std::clamp((int)((at.x - it.rect.x) / (it.rect.w / columns)), 0, columns - 1);
      const int row = std::max((int)((at.y - it.rect.y) / kRow), 0);
      const int index = n.kind == "toolbar" ? col : row * columns + col;
      if (index >= 0 && index < (int)n.items.size() && index != (int)n.value) Set(it, 3, index);
    }
  };

  if (pressed) {
    typing_.clear();
    active_.clear();
    padFocus_ = false;
    if (under >= 0) {
      Item& it = items_[under];
      for (const Item& frame : items_) // a click brings its window forward
        if (frame.window == it.window && frame.node->kind == "win") windows_[frame.id].z = ++z_;
      active_ = it.id;
      held_ = 0;
      if (it.node->kind == "win") {
        WindowState& w = windows_[it.id];
        const bool title = mouse.y < it.rect.y + kTitle;
        if (title && mouse.x >= it.rect.x + it.rect.w - kTitle) w.collapsed = !w.collapsed, active_.clear();
        else if (title) grab_ = mouse - w.pos;
        else active_.clear();
      } else if (it.node->kind == "field" || it.node->kind == "area") typing_ = it.id;
      else Press(it, mouse);
    }
  }
  if (!active_.empty())
    if (Item* it = find(active_)) {
      if (in.down && it->node->kind == "win") windows_[it->id].pos = mouse - grab_;
      if (in.down && it->node->kind == "slider") Press(*it, mouse);
      if (in.down && it->node->kind == "repeat" && Cut(it->rect, it->clip).Has(mouse)) Set(*it, 1, 1);
      if (released && Cut(it->rect, it->clip).Has(mouse)) clicked(*it, mouse);
    }
  if (!in.down) active_.clear();
  wasDown_ = in.down;

  if (in.padToggle) padFocus_ = !padFocus_, focus_.clear();
  if (padFocus_) {
    std::vector<int> stops;
    for (int i = 0; i < (int)items_.size(); ++i)
      if (Focusable(items_[i].node->kind)) stops.push_back(i);
    if (stops.empty()) padFocus_ = false;
    else {
      int at = 0;
      for (int k = 0; k < (int)stops.size(); ++k)
        if (items_[stops[k]].id == focus_) at = k;
      if (focus_.empty()) at = 0; // the first time: the top of the first window
      else if (in.navY != 0) at = (at + in.navY + (int)stops.size()) % (int)stops.size();
      if (focus_.empty() && in.navY > 0) at = std::min(1, (int)stops.size() - 1);
      Item& it = items_[stops[at]];
      focus_ = it.id;
      Node& n = *it.node;
      if (in.navX != 0) {
        if (n.kind == "slider") Set(it, 3, std::clamp(n.value + (n.b - n.a) * 0.05 * in.navX, std::min(n.a, n.b), std::max(n.a, n.b)));
        else if ((n.kind == "toolbar" || n.kind == "grid") && !n.items.empty())
          Set(it, 3, std::clamp((int)n.value + in.navX, 0, (int)n.items.size() - 1));
      }
      if (in.activate) {
        if (n.kind == "win") windows_[it.id].collapsed = !windows_[it.id].collapsed;
        else if (n.kind == "button" || n.kind == "repeat") Set(it, 1, 1);
        else if (n.kind == "toggle") Set(it, 2, n.value != 0 ? 0 : 1);
      }
    }
  }

  if (!typing_.empty()) {
    Item* it = find(typing_);
    if (!it) typing_.clear();
    else if (!in.text.empty() || in.backspaces > 0 || in.enter) {
      std::string s = it->node->str.empty() ? it->node->text : it->node->str;
      for (int i = 0; i < in.backspaces; ++i) PopUtf8(s);
      s += in.text;
      const bool area = it->node->kind == "area";
      if (in.enter && area) s += "\n";
      Set(*it, 4, 0, s);
      if (in.enter && !area) typing_.clear();
    }
  }
}

void OnGui::Update(const Input& in, const Rect& screen) {
  const auto t0 = std::chrono::steady_clock::now();
  screen_ = screen;
  scale_ = std::max(1.f, screen.h / 720.f); // readable on large screens
  Layout();
  const glm::vec2 mouse = (in.mouse - glm::vec2(screen.x, screen.y)) / scale_;
  lastMouse_ = mouse;
  Interact(in, mouse);
  Layout(); // a drag, a collapse or a scroll shows in the same frame
  updateMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

OnGui::Capture OnGui::Guard(const glm::vec2& mouse, bool down) {
  const bool over = !items_.empty() && Over((mouse - glm::vec2(screen_.x, screen_.y)) / scale_);
  if (!down) pointerCaptured_ = false;
  else if (!guardDown_) pointerCaptured_ = over; // whose press it is is decided when it begins
  guardDown_ = down;
  return {down ? pointerCaptured_ : over, !typing_.empty(), padFocus_};
}

bool OnGui::Find(const std::string& owner, const std::string& id, Rect& out) const {
  const std::string key = owner + "\n" + id;
  for (const Item& it : items_)
    if (it.id == key) {
      out = {screen_.x + it.rect.x * scale_, screen_.y + it.rect.y * scale_, it.rect.w * scale_, it.rect.h * scale_};
      return true;
    }
  return false;
}

void OnGui::Draw(Batch2D& b, Font* font, RHI* rhi, const std::string& assetRoot) {
  drawMs_ = 0;
  if (items_.empty()) return;
  const auto t0 = std::chrono::steady_clock::now();
  const Color back{0.10f, 0.11f, 0.13f, 0.94f}, title{0.17f, 0.19f, 0.23f, 1}, line{0.36f, 0.39f, 0.45f, 1}, face{0.23f, 0.26f, 0.31f, 1},
      hot{0.30f, 0.34f, 0.41f, 1}, down{0.18f, 0.38f, 0.62f, 1}, accent{0.33f, 0.62f, 0.95f, 1}, text{0.93f, 0.94f, 0.96f, 1},
      dim{0.62f, 0.65f, 0.70f, 1}, sunk{0.05f, 0.06f, 0.08f, 1}, ring{1, 0.72f, 0.2f, 1};
  const float s = scale_, size = 13 * s;
  const auto rect = [&](const Rect& r, Color fill, float radius = 3, float border = 0, Color edge = {0, 0, 0, 0}) {
    b.Rect(screen_.x + r.x * s, screen_.y + r.y * s, r.w * s, r.h * s, fill, radius * s, border * s, edge);
  };
  const auto write = [&](float x, float y, std::string_view t, Color c) {
    if (font && !t.empty()) font->DrawText(b, std::round(screen_.x + x * s), std::round(screen_.y + y * s), size, c, t);
  };
  const auto width = [&](std::string_view t) { return font ? font->Measure(size, t) / s : 7.f * t.size(); };
  const auto centred = [&](const Rect& r, std::string_view t, Color c) { write(r.x + std::max((r.w - width(t)) * 0.5f, 3.f), r.y + (r.h - 17) * 0.5f, t, c); };
  const float screenRight = screen_.w / s, screenBottom = screen_.h / s;
  for (const Item& it : items_) {
    const Node& n = *it.node;
    const Rect& r = it.rect;
    const Rect c = Cut(Cut(it.clip, {0, 0, screenRight, screenBottom}), r);
    if (c.w <= 0 || c.h <= 0) continue;
    b.PushClip(screen_.x + c.x * s, screen_.y + c.y * s, c.w * s, c.h * s);
    const bool over = it.id == hot_, pushed = it.id == active_ && wasDown_;
    const Color button = pushed ? down : over ? hot : face;
    if (n.kind == "win") {
      rect(r, back, 6, 1, line);
      rect({r.x + 1, r.y + 1, r.w - 2, kTitle - 1}, title, 5);
      write(r.x + kPad, r.y + 3, n.text, text);
      centred({r.x + r.w - kTitle, r.y, kTitle, kTitle}, windows_[it.id].collapsed ? "+" : "-", dim);
    } else if (n.kind == "label") {
      size_t at = 0;
      float y = r.y + 2;
      while (at <= n.text.size()) {
        size_t end = n.text.find('\n', at);
        if (end == std::string::npos) end = n.text.size();
        write(r.x, y, std::string_view(n.text).substr(at, end - at), text);
        at = end + 1;
        y += kLine;
      }
    } else if (n.kind == "button" || n.kind == "repeat") {
      rect(r, button, 4, 1, line);
      centred(r, n.text, text);
    } else if (n.kind == "toggle") {
      const Rect box{r.x, r.y + 3, 16, 16};
      rect(box, button, 3, 1, line);
      if (n.value != 0) rect({box.x + 4, box.y + 4, 8, 8}, accent, 2);
      write(r.x + 22, r.y + 2, n.text, text);
    } else if (n.kind == "slider") {
      write(r.x, r.y + 2, n.text, text);
      const Rect track{r.x + r.w * 0.4f, r.y + 8, r.w * 0.6f - 44, 6};
      rect(track, sunk, 3);
      const float t = n.b != n.a ? (float)std::clamp((n.value - n.a) / (n.b - n.a), 0.0, 1.0) : 0.f;
      rect({track.x, track.y, track.w * t, track.h}, accent, 3);
      rect({track.x + track.w * t - 5, r.y + 3, 10, 16}, button, 3, 1, line);
      write(track.x + track.w + 8, r.y + 2, std::format("{:.3g}", n.value), dim);
    } else if (n.kind == "field" || n.kind == "area") {
      const bool typing = it.id == typing_;
      rect(r, sunk, 3, 1, typing ? accent : line);
      std::string shown = (n.str.empty() ? n.text : n.str) + (typing ? "|" : "");
      float y = r.y + 2;
      size_t at = 0;
      while (at <= shown.size()) {
        size_t end = shown.find('\n', at);
        if (end == std::string::npos) end = shown.size();
        write(r.x + 5, y, std::string_view(shown).substr(at, end - at), text);
        at = end + 1;
        y += kLine;
      }
    } else if ((n.kind == "toolbar" || n.kind == "grid") && !n.items.empty()) {
      const int columns = n.kind == "toolbar" ? (int)n.items.size() : std::max((int)n.a, 1);
      const float w = r.w / columns;
      for (int i = 0; i < (int)n.items.size(); ++i) {
        const Rect cell{r.x + w * (i % columns), r.y + kRow * (i / columns), w - 1, kRow - 1};
        rect(cell, i == (int)n.value ? down : over && cell.Has(lastMouse_) ? hot : face, 3, 1, line);
        centred(cell, n.items[i], text);
      }
    } else if (n.kind == "progress") {
      rect(r, sunk, 3, 1, line);
      rect({r.x + 1, r.y + 1, (r.w - 2) * (float)std::clamp(n.value, 0.0, 1.0), r.h - 2}, down, 3);
      centred(r, n.text, text);
    } else if (n.kind == "scroll") {
      const float content = contentHeight_[it.id];
      if (content > r.h) {
        rect({r.x + r.w - 5, r.y, 5, r.h}, sunk, 2);
        rect({r.x + r.w - 5, r.y + r.h * scroll_[it.id] / content, 5, r.h * r.h / content}, hot, 2);
      }
    } else if (n.kind == "image") {
      auto found = textures_.find(n.text);
      if (found == textures_.end()) { // loaded once; a missing file stays an empty box
        TextureHandle texture;
        int32_t w = 0, h = 0;
        std::vector<uint8_t> pixels;
        if (rhi && LoadImageRGBA(PathU8(assetRoot + "/" + n.text), w, h, pixels)) texture = rhi->CreateTexture({w, h}, pixels.data());
        found = textures_.emplace(n.text, texture).first;
      }
      if (found->second.Valid()) b.Image(screen_.x + r.x * s, screen_.y + r.y * s, r.w * s, r.h * s, found->second);
      else rect(r, sunk, 3, 1, line);
    }
    if (padFocus_ && it.id == focus_) rect(r, {0, 0, 0, 0}, 4, 2, ring);
    b.PopClip();
  }
  drawMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace bdg
