#include "Runtime/ProfilerStats.h"
#include "Core/Utf8Path.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <format>
#include <yyjson.h>

namespace bdg {

namespace {
std::atomic<uint64_t> g_allocCount{0}, g_allocBytes{0};
std::string Q(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c < 0x20) o += ' ';
    else o += (char)c;
  }
  return o + "\"";
}
} // namespace

void AllocCounterAdd(size_t bytes) {
  g_allocCount.fetch_add(1, std::memory_order_relaxed);
  g_allocBytes.fetch_add(bytes, std::memory_order_relaxed);
}

std::string FormatBytes(uint64_t b) {
  if (b >= (1ull << 30)) return std::format("{:.2f} GB", (double)b / (1ull << 30));
  if (b >= (1ull << 20)) return std::format("{:.1f} MB", (double)b / (1ull << 20));
  if (b >= (1ull << 10)) return std::format("{:.1f} KB", (double)b / (1ull << 10));
  return std::format("{} B", b);
}

ProfilerStats& ProfilerStats::Instance() {
  static ProfilerStats s;
  return s;
}

void ProfilerStats::FrameEnd(double ms) {
  const uint64_t c = g_allocCount.load(std::memory_order_relaxed), by = g_allocBytes.load(std::memory_order_relaxed);
  allocsPerFrame_ = c - lastCount_;
  allocBytesPerFrame_ = by - lastBytes_;
  lastCount_ = c;
  lastBytes_ = by;
  allocHistory_.push_back((float)allocsPerFrame_);
  if (allocHistory_.size() > 120) allocHistory_.erase(allocHistory_.begin());
  times_.push_back((float)ms);
  if (times_.size() > 60) times_.erase(times_.begin());
  double sum = 0;
  for (float t : times_) sum += t;
  frameMs = times_.empty() ? 0 : sum / (double)times_.size();
}

ProfilerStats::Capture ProfilerStats::Take() const {
  Capture c;
  c.frameMs = frameMs;
  c.mem = memory;
  c.allocs = allocsPerFrame_;
  c.allocBytes = allocBytesPerFrame_;
  c.top = topAssets;
  return c;
}

std::string ProfilerStats::Capture::ToJson() const {
  std::string o = std::format(R"({{"format":"bidulgi-frame-capture","version":1,"frameMs":{:.3f},"allocs":{},"allocBytes":{},"memory":{{"textures":{},"meshes":{},"targets":{},"audio":{},"scripts":{},"ui":{},"process":{}}},"top":[)",
                              frameMs, allocs, allocBytes, mem.textures, mem.meshes, mem.targets, mem.audio, mem.scripts, mem.ui, mem.process);
  for (size_t i = 0; i < top.size(); ++i) o += std::format("{}{{\"path\":{},\"size\":{}}}", i ? "," : "", Q(top[i].first), top[i].second);
  return o + "]}\n";
}

bool ProfilerStats::Capture::FromJson(const std::string& json, Capture& out) {
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
  if (!yyjson_is_obj(r) || std::string(yyjson_get_str(yyjson_obj_get(r, "format")) ? yyjson_get_str(yyjson_obj_get(r, "format")) : "") != "bidulgi-frame-capture") {
    if (d) yyjson_doc_free(d);
    return false;
  }
  Capture c;
  c.frameMs = yyjson_get_num(yyjson_obj_get(r, "frameMs"));
  c.allocs = (uint64_t)yyjson_get_num(yyjson_obj_get(r, "allocs"));
  c.allocBytes = (uint64_t)yyjson_get_num(yyjson_obj_get(r, "allocBytes"));
  if (yyjson_val* m = yyjson_obj_get(r, "memory")) {
    auto n = [&](const char* k) { return (uint64_t)yyjson_get_num(yyjson_obj_get(m, k)); };
    c.mem = {n("textures"), n("meshes"), n("targets"), n("audio"), n("scripts"), n("ui"), n("process")};
  }
  if (yyjson_val* t = yyjson_obj_get(r, "top"); yyjson_is_arr(t)) {
    size_t i, mx;
    yyjson_val* e;
    yyjson_arr_foreach(t, i, mx, e) {
      const char* p = yyjson_get_str(yyjson_obj_get(e, "path"));
      c.top.emplace_back(p ? p : "", (uint64_t)yyjson_get_num(yyjson_obj_get(e, "size")));
    }
  }
  yyjson_doc_free(d);
  out = std::move(c);
  return true;
}

bool ProfilerStats::SaveCapture(const std::string& folder, std::string* path, std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(PathU8(folder), ec);
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
  std::string file = folder + "/frame-" + stamp + ".json";
  for (int k = 2; std::filesystem::exists(PathU8(file), ec); ++k) file = std::format("{}/frame-{}-{}.json", folder, stamp, k);
  Capture c = Take();
  c.name = std::filesystem::path(PathU8(file)).filename().string();
  const std::string text = c.ToJson();
  std::FILE* f = OpenU8(file, "wb");
  if (!f || std::fwrite(text.data(), 1, text.size(), f) != text.size()) {
    if (f) std::fclose(f);
    if (error) *error = "cannot write " + file;
    return false;
  }
  std::fclose(f);
  if (path) *path = file;
  return true;
}

std::vector<std::string> ProfilerStats::ListCaptures(const std::string& folder) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(PathU8(folder), ec)) {
    const std::string n = e.path().filename().string();
    if (n.rfind("frame-", 0) == 0 && e.path().extension() == ".json") out.push_back(PathToU8(e.path()));
  }
  std::sort(out.rbegin(), out.rend()); // the time is in the name: newest first
  return out;
}

bool ProfilerStats::LoadCapture(const std::string& path, Capture& out) {
  std::string text;
  if (!ReadTextU8(path, text)) return false;
  if (!Capture::FromJson(text, out)) return false;
  out.name = std::filesystem::path(PathU8(path)).filename().string();
  return true;
}

std::string ProfilerStats::Compare(const Capture& a, const Capture& b) {
  auto signedBytes = [](uint64_t x, uint64_t y) { return std::format("{}{}", y >= x ? "+" : "-", FormatBytes(y >= x ? y - x : x - y)); };
  std::string o = std::format("{} -> 지금\n", a.name.empty() ? "저장된 캡처" : a.name);
  o += std::format("프레임 {:.2f} ms -> {:.2f} ms ({:+.2f})\n", a.frameMs, b.frameMs, b.frameMs - a.frameMs);
  struct Row { const char* name; uint64_t x, y; };
  for (const Row& r : {Row{"텍스처", a.mem.textures, b.mem.textures}, Row{"메시", a.mem.meshes, b.mem.meshes}, Row{"렌더 타깃", a.mem.targets, b.mem.targets},
                       Row{"오디오", a.mem.audio, b.mem.audio}, Row{"스크립트", a.mem.scripts, b.mem.scripts}, Row{"UI", a.mem.ui, b.mem.ui}})
    o += std::format("{} {} -> {} ({})\n", r.name, FormatBytes(r.x), FormatBytes(r.y), signedBytes(r.x, r.y));
  o += std::format("할당 {} -> {} 회/프레임 ({:+})", a.allocs, b.allocs, (long long)b.allocs - (long long)a.allocs);
  return o;
}

void ProfilerStats::Draw(Batch2D& b, UIContext& ui, float x, float y, float w, float h) const {
  const Theme& t = ui.Tokens();
  const float fs = t.FontSize("label", 12), cap = t.FontSize("caption", 10.5f), rowH = fs + 6;
  float cy = y + 6;
  ui.Text(x, cy, cap, t.C("fg-faint"), "메모리 (카테고리별)");
  cy += rowH;
  struct Row { const char* name; uint64_t v; };
  const Row rows[] = {{"텍스처", memory.textures}, {"메시", memory.meshes}, {"렌더 타깃", memory.targets}, {"오디오", memory.audio}, {"스크립트", memory.scripts}, {"UI", memory.ui}};
  uint64_t mx = 1;
  for (const Row& r : rows) mx = std::max(mx, r.v);
  const float labelW = 70, barW = std::max(20.f, w - labelW - 110);
  for (const Row& r : rows) {
    ui.Text(x, cy, fs, t.C("fg-dim"), r.name);
    b.Rect(x + labelW, cy + 2, barW, fs - 2, t.C("sunk"), 2);
    b.Rect(x + labelW, cy + 2, std::max(1.f, barW * (float)((double)r.v / (double)mx)), fs - 2, t.C("prefab"), 2);
    ui.Text(x + labelW + barW + 8, cy, fs, t.C("fg"), FormatBytes(r.v));
    cy += rowH;
  }
  ui.Text(x, cy, fs, t.C("fg-faint"), std::format("합계 {}  ·  프로세스 {}", FormatBytes(memory.Total()), FormatBytes(memory.process)));
  cy += rowH + 4;
  ui.Text(x, cy, cap, t.C("fg-faint"), "할당 (프레임당)");
  cy += rowH;
  ui.Text(x, cy, fs, t.C("fg"), std::format("{} 회  ·  {}", allocsPerFrame_, FormatBytes(allocBytesPerFrame_)));
  { // a small history line
    float mxh = 1;
    for (float v : allocHistory_) mxh = std::max(mxh, v);
    const float gx = x + 170, gw = std::max(20.f, w - 180), gh = rowH - 2;
    for (size_t i = 0; i < allocHistory_.size(); ++i)
      b.Rect(gx + gw * (float)i / 120.f, cy + gh - gh * allocHistory_[i] / mxh, std::max(1.f, gw / 120.f - 0.5f), gh * allocHistory_[i] / mxh, t.C("warn"));
  }
  cy += rowH + 4;
  ui.Text(x, cy, cap, t.C("fg-faint"), "가장 큰 에셋");
  cy += rowH;
  const size_t keep = (size_t)std::max(0.f, (y + h - cy - 8) / rowH);
  for (size_t i = 0; i < topAssets.size() && i < std::min<size_t>(keep, 8); ++i) {
    ui.Text(x, cy, fs, t.C("fg-dim"), topAssets[i].first);
    const std::string s = FormatBytes(topAssets[i].second);
    ui.Text(x + w - 20 - ui.Measure(fs, s), cy, fs, t.C("fg"), s);
    cy += rowH;
  }
  if (!note.empty()) { // the last capture / compare
    std::string line;
    float ny = y + h - 4 - rowH * 6;
    for (char c : note + "\n") {
      if (c == '\n') {
        ui.Text(x, ny, cap, t.C("fg-dim"), line);
        ny += cap + 3;
        line.clear();
      } else line += c;
    }
  }
}

} // namespace bdg
