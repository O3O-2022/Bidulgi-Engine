#include "Text/Font.h"
#include "Render2D/Batch2D.h"
#include "Core/Log.h"
#include <algorithm>
#include <cstring>
#include <vector>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H

namespace bdg {
namespace {
// Decodes one UTF-8 code point; advances i. Invalid bytes become U+FFFD.
uint32_t NextCodepoint(std::string_view s, size_t& i) {
  unsigned char c = (unsigned char)s[i++];
  if (c < 0x80) return c;
  int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : -1;
  if (extra < 0) return 0xFFFD;
  uint32_t cp = c & (0x3F >> extra);
  for (int k = 0; k < extra; ++k) {
    if (i >= s.size() || ((unsigned char)s[i] & 0xC0) != 0x80) return 0xFFFD;
    cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
  }
  return cp;
}
}

bool Font::Load(RHI& rhi, const char* path, int basePixelSize) {
  rhi_ = &rhi;
  basePx_ = basePixelSize;
  path_ = path;
  FT_Library lib = nullptr;
  if (FT_Init_FreeType(&lib)) { LogError("FreeType init failed"); return false; }
  library_ = lib;
  FT_Int spread = 8; // SDF range in pixels at the base size
  FT_Property_Set(lib, "sdf", "spread", &spread);
  FT_Property_Set(lib, "bsdf", "spread", &spread);

  FT_Face face = nullptr;
  if (FT_New_Face(lib, path, 0, &face)) { LogError("font load failed: {}", path); return false; }
  face_ = face;
  FT_Set_Pixel_Sizes(face, 0, (FT_UInt)basePx_);
  ascender_ = face->size->metrics.ascender / 64.f;
  lineHeight_ = face->size->metrics.height / 64.f;
  float upem = face->units_per_EM > 0 ? (float)face->units_per_EM : 1000.f;
  ascEm_ = face->ascender / upem;
  descEm_ = -face->descender / upem;
  gapEm_ = (face->height - (face->ascender - face->descender)) / upem;

  atlas_ = rhi.CreateTexture2D(kAtlasSize, kAtlasSize, TextureFormat::R8, nullptr);
  LogInfo("font: {} ({}, base {}px, SDF atlas {}x{})", path, face->family_name ? face->family_name : "?",
          basePx_, kAtlasSize, kAtlasSize);
  return true;
}

bool Font::LoadMono(const char* path) {
  FT_Face face = nullptr;
  if (!library_ || FT_New_Face((FT_Library)library_, path, 0, &face)) { LogWarn("mono font load failed: {}", path); return false; }
  FT_Set_Pixel_Sizes(face, 0, (FT_UInt)basePx_);
  monoFace_ = face;
  LogInfo("font (mono): {} ({})", path, face->family_name ? face->family_name : "?");
  return true;
}

bool Font::AddFallback(const char* path) {
  FT_Face face = nullptr;
  if (!library_ || fallbackFace_ || FT_New_Face((FT_Library)library_, path, 0, &face)) return false;
  FT_Set_Pixel_Sizes(face, 0, (FT_UInt)basePx_);
  fallbackFace_ = face;
  return true;
}

float Font::DrawStyled(Batch2D& batch, float x, float y, float sizePx, Color color, std::string_view s, float growPx, float softPx) {
  const float scale = sizePx / (float)basePx_, baseline = y + ascender_ * scale;
  // the atlas holds distances of +-8 base pixels as 0..1: a screen pixel is 1 / (16 * scale)
  const float unit = 1.f / (16.f * std::max(scale, 1e-4f));
  // the atlas knows nothing further than 0.5 out: the grown edge and its blur must end before that, or the whole quad tints
  const float grow = std::clamp(growPx * unit, 0.f, 0.42f), soft = std::clamp(softPx * unit, 0.f, 2.f * (0.47f - grow));
  float pen = x;
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = Get(NextCodepoint(s, i), false);
    if (g.w > 0)
      batch.GlyphStyled(pen + g.left * scale, baseline - g.top * scale, g.w * scale, g.h * scale, g.u0, g.v0, g.u1, g.v1, color, grow, soft);
    pen += g.advance * scale;
  }
  return pen - x;
}

void Font::Shutdown() {
  if (fallbackFace_) FT_Done_Face((FT_Face)fallbackFace_);
  fallbackFace_ = nullptr;
  if (smallFace_) FT_Done_Face((FT_Face)smallFace_);
  smallFace_ = nullptr;
  small_.clear();
  if (monoFace_) FT_Done_Face((FT_Face)monoFace_);
  monoFace_ = nullptr;
  if (face_) FT_Done_Face((FT_Face)face_);
  if (library_) FT_Done_FreeType((FT_Library)library_);
  if (rhi_) rhi_->DestroyTexture(atlas_);
  face_ = library_ = nullptr;
  rhi_ = nullptr;
  glyphs_.clear();
}

const Font::Glyph& Font::Get(uint32_t cp, bool mono) {
  FT_Face face = (FT_Face)face_;
  if (mono && monoFace_ && FT_Get_Char_Index((FT_Face)monoFace_, cp)) face = (FT_Face)monoFace_;
  else {
    mono = false;
    if (fallbackFace_ && !FT_Get_Char_Index(face, cp) && FT_Get_Char_Index((FT_Face)fallbackFace_, cp)) face = (FT_Face)fallbackFace_;
  }
  uint32_t key = cp | (mono ? 0x80000000u : 0u);
  auto it = glyphs_.find(key);
  if (it != glyphs_.end()) return it->second;
  Glyph g;
  if (face && !FT_Load_Char(face, cp, FT_LOAD_DEFAULT)) {
    g.advance = face->glyph->linearHoriAdvance / 65536.f; // unhinted: scales exactly to any size (browser-equal widths)
    if (face->glyph->outline.n_points > 0 && !FT_Render_Glyph(face->glyph, FT_RENDER_MODE_SDF)) {
      const FT_Bitmap& bm = face->glyph->bitmap;
      int w = (int)bm.width, h = (int)bm.rows;
      if (penX_ + w + 1 >= kAtlasSize) { penX_ = 1; penY_ += rowH_ + 1; rowH_ = 0; } // next shelf
      if (w > 0 && h > 0 && penY_ + h + 1 < kAtlasSize) {
        // Copy row by row: FreeType pitch may differ from width.
        std::vector<uint8_t> pixels((size_t)w * h);
        for (int row = 0; row < h; ++row)
          std::memcpy(&pixels[(size_t)row * w], bm.buffer + (ptrdiff_t)row * bm.pitch, (size_t)w);
        rhi_->UpdateTexture2D(atlas_, penX_, penY_, w, h, TextureFormat::R8, pixels.data());
        g.w = w; g.h = h;
        g.left = face->glyph->bitmap_left;
        g.top = face->glyph->bitmap_top;
        g.u0 = penX_ / (float)kAtlasSize; g.v0 = penY_ / (float)kAtlasSize;
        g.u1 = (penX_ + w) / (float)kAtlasSize; g.v1 = (penY_ + h) / (float)kAtlasSize;
        penX_ += w + 1;
        if (h > rowH_) rowH_ = h;
      } else if (w > 0) {
        LogWarn("font atlas full (U+{:04X})", cp);
      }
    }
  }
  return glyphs_.emplace(key, g).first->second;
}

bool Font::PlaceBitmap(const unsigned char* buf, int w, int h, int pitch, Glyph& g) {
  if (penX_ + w + 1 >= kAtlasSize) { penX_ = 1; penY_ += rowH_ + 1; rowH_ = 0; }
  if (w <= 0 || h <= 0 || penY_ + h + 1 >= kAtlasSize) return false;
  std::vector<uint8_t> pixels((size_t)w * h);
  for (int row = 0; row < h; ++row) std::memcpy(&pixels[(size_t)row * w], buf + (ptrdiff_t)row * pitch, (size_t)w);
  rhi_->UpdateTexture2D(atlas_, penX_, penY_, w, h, TextureFormat::R8, pixels.data());
  g.w = w; g.h = h;
  g.u0 = penX_ / (float)kAtlasSize; g.v0 = penY_ / (float)kAtlasSize;
  g.u1 = (penX_ + w) / (float)kAtlasSize; g.v1 = (penY_ + h) / (float)kAtlasSize;
  penX_ += w + 1;
  if (h > rowH_) rowH_ = h;
  return true;
}

const Font::Glyph& Font::GetSmall(uint32_t cp, int devPx) {
  const uint64_t key = ((uint64_t)devPx << 32) | cp;
  auto it = small_.find(key);
  if (it != small_.end()) return it->second;
  Glyph g;
  if (!smallFace_ && !path_.empty()) {
    FT_Face f = nullptr;
    if (!FT_New_Face((FT_Library)library_, path_.c_str(), 0, &f)) smallFace_ = f;
  }
  if (FT_Face f = (FT_Face)smallFace_) {
    if (smallPx_ != devPx) { FT_Set_Pixel_Sizes(f, 0, (FT_UInt)devPx); smallPx_ = devPx; }
    if (fallbackFace_ && !FT_Get_Char_Index(f, cp)) { // the fallback face, hinted at the same size
      FT_Face fb = (FT_Face)fallbackFace_;
      FT_Set_Pixel_Sizes(fb, 0, (FT_UInt)devPx);
      f = fb;
    }
    if (!FT_Load_Char(f, cp, FT_LOAD_TARGET_LIGHT | FT_LOAD_FORCE_AUTOHINT | FT_LOAD_RENDER)) {
      const FT_Bitmap& bm = f->glyph->bitmap;
      g.left = f->glyph->bitmap_left;
      g.top = f->glyph->bitmap_top;
      if (bm.width > 0 && bm.rows > 0 && !PlaceBitmap(bm.buffer, (int)bm.width, (int)bm.rows, bm.pitch, g)) {
        g.w = g.h = 0;
        LogWarn("font atlas full (U+{:04X}, small)", cp);
      }
    }
  }
  if (fallbackFace_) FT_Set_Pixel_Sizes((FT_Face)fallbackFace_, 0, (FT_UInt)basePx_); // back to the SDF size
  return small_.emplace(key, g).first->second;
}

float Font::DrawSmall(Batch2D& batch, float x, float y, float sizePx, int devPx, Color color, std::string_view s) {
  const float dev = deviceScale_, scale = sizePx / (float)basePx_;
  float pen = x * dev; // device pixels
  const float baseline = std::round((y + ascender_ * scale) * dev);
  for (size_t i = 0; i < s.size();) {
    const uint32_t cp = NextCodepoint(s, i);
    const Glyph& g = GetSmall(cp, devPx);
    if (g.w > 0)
      batch.GlyphBitmap((std::round(pen) + g.left) / dev, (baseline - g.top) / dev, g.w / dev, g.h / dev, g.u0, g.v0, g.u1, g.v1, color);
    pen += Get(cp, false).advance * scale * dev; // the unhinted advance: Measure() stays exact
  }
  return pen / dev - x;
}

float Font::DrawText(Batch2D& batch, float x, float y, float sizePx, Color color, std::string_view s, bool mono) {
  if (!mono) {
    const int devPx = (int)std::lround(sizePx * deviceScale_);
    if (devPx >= 6 && devPx <= 20) return DrawSmall(batch, x, y, sizePx, devPx, color, s);
  }
  float scale = sizePx / (float)basePx_, pen = x, baseline = y + ascender_ * scale;
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = Get(NextCodepoint(s, i), mono);
    if (g.w > 0)
      batch.Glyph(pen + g.left * scale, baseline - g.top * scale, g.w * scale, g.h * scale,
                  g.u0, g.v0, g.u1, g.v1, color);
    pen += g.advance * scale;
  }
  return pen - x;
}

float Font::Measure(float sizePx, std::string_view s, bool mono) {
  float scale = sizePx / (float)basePx_, w = 0;
  for (size_t i = 0; i < s.size();) w += Get(NextCodepoint(s, i), mono).advance * scale;
  return w;
}
}
