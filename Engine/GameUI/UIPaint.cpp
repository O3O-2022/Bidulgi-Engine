#include "GameUI/UIPaint.h"
#include "Core/Image.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "GameUI/GameUI.h"
#include "Render2D/Batch2D.h"
#include "Text/Font.h"
#include <cmath>
#include <filesystem>
#include <string_view>
#include <vector>

namespace bdg {
using uistyle::Shade;

UIPaint::UIPaint() = default;
UIPaint::~UIPaint() = default;

void UIPaint::Begin(Batch2D& b, Font* mainFont, RHI& rhi, const std::string& assetsDir) {
  batch = &b;
  font = mainFont;
  rhi_ = &rhi;
  assets_ = assetsDir;
}

void UIPaint::Shutdown(RHI& rhi) {
  for (auto& [path, t] : images_)
    if (t.t.Valid()) rhi.DestroyTexture(t.t);
  images_.clear();
  for (auto& [path, f] : fonts_)
    if (f) f->Shutdown();
  fonts_.clear();
}

uint64_t UIPaint::ImageBytes() const {
  uint64_t n = 0;
  for (const auto& [path, im] : images_) n += (uint64_t)im.w * (uint64_t)im.h * 4;
  return n;
}

void UIPaint::Radii(const UILook& look, float radius, float scale, float out[4]) {
  const Vec4& c = look.corners;
  const float v[4] = {c.x, c.y, c.z, c.w};
  for (int k = 0; k < 4; ++k) out[k] = v[k] < 0 ? radius : v[k] * scale;
}

const UIPaint::Image& UIPaint::ImageFor(const std::string& path) {
  auto it = images_.find(path);
  if (it == images_.end()) {
    Image t{};
    int32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (!path.empty() && LoadImageRGBA(PathU8(assets_) / PathU8(path), w, h, rgba)) {
      TextureDesc d;
      d.w = w;
      d.h = h;
      d.mipmaps = true;
      t = {rhi_->CreateTexture(d, rgba.data()), w, h};
    } else if (!path.empty()) {
      LogWarn("ui: image {} not found under {}", path, assets_);
    }
    it = images_.emplace(path, t).first;
  }
  return it->second;
}

Font* UIPaint::FontFor(const std::string& path) {
  Font* main = font;
  if (path.empty()) return main;
  auto it = fonts_.find(path);
  if (it == fonts_.end()) {
    auto f = std::make_unique<Font>();
    const std::string full = PathToU8(PathU8(assets_) / PathU8(path));
    std::error_code ec;
    if (std::filesystem::exists(PathU8(full), ec) && f->Load(*rhi_, full.c_str())) {
      if (main) f->AddFallback(main->Path().c_str());
    } else {
      LogWarn("ui: font {} not found under {}", path, assets_);
      f->Shutdown();
      f.reset();
    }
    it = fonts_.emplace(path, std::move(f)).first;
  }
  Font* f = it->second.get();
  if (f && main) f->SetDeviceScale(main->DeviceScale());
  return f ? f : main;
}

void UIPaint::Box(const UILook& L, float s, const Rect& r, Color fill, float radius, float border, Color borderColor, float shade, bool shadows) {
  Batch2D& b = *batch;
  if (&L == &PlainLook()) {
    if (fill.a > 0 || border > 0) b.Rect(r.x, r.y, r.w, r.h, fill, radius, border, borderColor);
    return;
  }
  float rr[4];
  Radii(L, radius, s, rr);
  if (shadows && L.shadowColor.a > 0)
    b.DropShadow(r.x, r.y, r.w, r.h, rr, L.shadowOffset.x * s, L.shadowOffset.y * s, L.shadowBlur * s, L.shadowColor);
  if (fill.a > 0 || L.gradient) {
    if (L.gradient) b.Ramp(r.x, r.y, r.w, r.h, Shade(L.gradientColor, shade), L.gradientAngle);
    b.RoundRect(r.x, r.y, r.w, r.h, rr, fill);
    b.EndRamp();
  }
  if (L.outlineWidth > 0) {
    const Color inner{L.outlineColor.r, L.outlineColor.g, L.outlineColor.b, 0};
    b.RoundRect(r.x, r.y, r.w, r.h, rr, inner, L.outlineWidth * s, L.outlineColor);
  }
  if (border > 0) b.RoundRect(r.x, r.y, r.w, r.h, rr, {borderColor.r, borderColor.g, borderColor.b, 0}, border, borderColor);

}

bool UIPaint::Picture(const std::string& path, const Rect& r, float slice, float scale, Color tint) {
  Batch2D& b = *batch;
  const Image& t = ImageFor(path);
  if (!t.t.Valid()) return false;
  if (slice > 0) { // 9-slice: corners keep their size
    GameUI::Rect parts[9];
    float uv[9][4];
    GameUI::NineSlice({r.x, r.y, r.w, r.h}, slice * scale, slice, t.w, t.h, parts, uv);
    for (int k = 0; k < 9; ++k)
      if (parts[k].w > 0 && parts[k].h > 0) b.Image(parts[k].x, parts[k].y, parts[k].w, parts[k].h, t.t, uv[k][0], uv[k][1], uv[k][2], uv[k][3], tint);
  } else {
    b.Image(r.x, r.y, r.w, r.h, t.t, 0, 0, 1, 1, tint);
  }
  return true;

}

float UIPaint::Width(const UILook& look, float scale, float fontSize, const std::string& text) {
  Font* f = FontFor(look.font);
  return f ? f->Measure(fontSize * scale, text) : 0.f;
}

void UIPaint::Text(const UILook& L, float scale, float fontSize, const Rect& r, const std::string& str, UITextAlign align, Color col) {
  Batch2D& b = *batch;
  Font* f = FontFor(L.font);
  if (!f || str.empty()) return;
  const float s = scale, size = fontSize * s, lh = f->LineHeight(size);
  std::vector<std::string_view> lines;
  for (size_t a = 0; a <= str.size();) {
    size_t n = str.find('\n', a);
    if (n == std::string::npos) n = str.size();
    lines.emplace_back(str.data() + a, n - a);
    a = n + 1;
  }
  const float top = r.y + (r.h - lh * (float)lines.size()) * 0.5f;
  const float pad = align == UITextAlign::Center ? 0 : std::min(12 * s, r.w * 0.1f);
  std::vector<float> xs;
  float left = r.x + r.w, right = r.x;
  for (std::string_view l : lines) {
    const float w = f->Measure(size, l);
    const float x = align == UITextAlign::Left ? r.x + pad : align == UITextAlign::Right ? r.x + r.w - pad - w : r.x + (r.w - w) * 0.5f;
    xs.push_back(x);
    left = std::min(left, x);
    right = std::max(right, x + w);
  }
  const TextureHandle main = b.TextAtlas();
  if (f != font) b.SetTextAtlas(f->Atlas());
  auto each = [&](float dx, float dy, auto&& draw) {
    float y = top + dy;
    for (size_t k = 0; k < lines.size(); ++k, y += lh) draw(xs[k] + dx, y, lines[k]);
  };
  // A style gives one weight and one rim for a class of text; on small letters both shrink, or the strokes run together.
  const float weight = std::clamp((size - 16.f) * 0.045f, 0.f, L.textWeight * s); // bold: the glyphs themselves grown
  const float rim = std::min(L.textOutlineWidth * s, size * 0.06f);
  const float outline = L.textOutlineWidth > 0 ? rim + weight : weight; // the shadow covers the bold shape
  const bool lined = L.textOutlineWidth > 0, styled = lined || weight > 0;
  if (L.textShadowColor.a > 0) {
    // Under heavy letters a long shadow reads as a blot on small text: keep it near the letters there.
    const float reach = styled ? size * 0.1f : 1e6f;
    const float blur = std::min(L.textShadowBlur * s, reach);
    const float dx = std::clamp(L.textShadowOffset.x * s, -reach, reach), dy = std::clamp(L.textShadowOffset.y * s, -reach, reach);
    each(dx, dy, [&](float x, float y, std::string_view l) {
      if (outline > 0 || blur > 0) f->DrawStyled(b, x, y, size, L.textShadowColor, l, outline, blur);
      else f->DrawText(b, x, y, size, L.textShadowColor, l);
    });
  }
  if (lined)
    each(0, 0, [&](float x, float y, std::string_view l) { f->DrawStyled(b, x, y, size, L.textOutlineColor, l, outline, 0); });
  if (L.textGradient) {
    Color to = L.textGradientColor;
    to.a *= col.a; // dimmed text (placeholders) stays dimmed
    b.Ramp(left, top, right - left, lh * (float)lines.size(), to, L.textGradientAngle);
  }
  each(0, 0, [&](float x, float y, std::string_view l) {
    if (styled) f->DrawStyled(b, x, y, size, col, l, weight, 0); // the same glyph shapes as its outline
    else f->DrawText(b, x, y, size, col, l);
  });
  b.EndRamp();
  if (f != font) b.SetTextAtlas(main);
}

} // namespace bdg
