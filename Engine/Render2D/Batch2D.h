#pragma once
#include "RHI/RHI.h"
#include <vector>

namespace bdg {
// 2D batch renderer: rects, rounded rects (SDF), borders, lines and SDF text glyphs in one pipeline.
// Coordinates are pixels, origin top-left, y down. Basis for the UI framework.
class Batch2D {
public:
  bool Init(RHI& rhi);
  void Shutdown();

  void Begin(int32_t viewportW, int32_t viewportH);
  void Rect(float x, float y, float w, float h, Color fill, float radius = 0.f,
            float border = 0.f, Color borderColor = {0, 0, 0, 0});
  void Line(float x0, float y0, float x1, float y1, float thickness, Color color);
  // Soft-edged rounded rect for drop shadows (CSS box-shadow): blur = edge falloff width in pixels.
  void Shadow(float x, float y, float w, float h, Color color, float radius, float blur);
  // Isosceles triangle inside the box, pointing right (Graph exec pins). border > 0 draws an outline.
  void Triangle(float x, float y, float w, float h, Color fill, float border = 0.f, Color borderColor = {0, 0, 0, 0});
  // Filled convex quad, corners in order (gizmo plane handles); no anti-aliased edge.
  void Quad(const float corners[4][2], Color fill);
  // A polyline with joined corners and soft edges along its sides (n points; no gaps or overlaps between the segments).
  void Strip(const float (*points)[2], int n, float thickness, Color color);
  // One glyph quad sampled from the SDF text atlas (see SetTextAtlas).
  void GlyphBitmap(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c); // hinted coverage, mode 5
  void Glyph(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color color);
  void SetTextAtlas(TextureHandle atlas); // flushes when it changes (the game UI draws with several fonts)
  TextureHandle TextAtlas() const { return atlas_; }
  // Looks for the game UI (GUI-1). None of them changes what the calls above draw.
  // Rounded rect with a radius per corner (top left, top right, bottom right, bottom left); blur > 0: a soft shadow.
  void RoundRect(float x, float y, float w, float h, const float radii[4], Color fill, float border = 0.f,
                 Color borderColor = {0, 0, 0, 0}, float blur = 0.f);
  // The soft shadow of that box, moved by (dx, dy) and cut out where the box is, so a see-through box stays clean.
  void DropShadow(float x, float y, float w, float h, const float radii[4], float dx, float dy, float blur, Color color);
  // The part (u0, v0)-(u1, v1) of a picture, blurred over (ru, rv) texture units, with rounded corners (frosted glass).
  void Blurred(float x, float y, float w, float h, TextureHandle texture, float u0, float v0, float u1, float v1, float ru, float rv, float radius);
  // Ring (thickness > 0) or pie (0) sector: `start` is measured clockwise from 12 o'clock, `sweep` < 0 runs the
  // other way (radians). With an image it is cut to the sector (uv over the circle's bounding square).
  void Arc(float cx, float cy, float radius, float thickness, float start, float sweep, Color color, bool roundCaps = false);
  void ArcImage(float cx, float cy, float radius, float thickness, float start, float sweep, TextureHandle texture, Color tint);
  // An SDF glyph grown by `grow` and softened by `soft` (both in atlas distance units): text outlines and shadows.
  void GlyphStyled(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color color, float grow, float soft);
  // Every colour drawn until EndRamp() blends from its own to `to` along `degrees` (0 = left to right, 90 = top to
  // bottom) over the box. EndRamp() switches it off.
  void Ramp(float x, float y, float w, float h, Color to, float degrees);
  void EndRamp() { ramp_ = false; }
  void Opacity(float a) { opacity_ = a; } // every colour drawn from now on is this much opaque (1 = as given)
  // Editor icons (UI/IconAtlas): their own texture slot, so icons never split the batch. uv as for Glyph.
  void SetIconAtlas(TextureHandle atlas) { icons_ = atlas; }
  void Icon(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color tint = {1, 1, 1, 1});
  // Textured quad (RGBA, colour multiplied by tint). A different texture than the previous image flushes the
  // batch. uv (0,0) = the texture's first row: pass v0 = 1, v1 = 0 for a render target (bottom-up).
  void Image(float x, float y, float w, float h, TextureHandle texture, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1,
             Color tint = {1, 1, 1, 1});
  // Clip rectangles (intersected when nested). Stored per vertex, so clipping never splits the batch.
  void PushClip(float x, float y, float w, float h);
  // What is drawn until EndMask() is also cut to this rounded rect (the game UI's masks; it starts a new draw call).
  void Mask(float x, float y, float w, float h, float radius);
  void EndMask();
  void PopClip();
  void End(); // flushes remaining quads

  uint32_t QuadsThisFrame() const { return quadsFrame_; }
  uint32_t FlushesThisFrame() const { return flushesFrame_; }

private:
  struct Vertex {
    float x, y;           // pixel position
    float lx, ly;         // local position relative to shape center (shape frame)
    float hw, hh;         // half size
    float radius, border;
    float r, g, b, a;     // fill
    float br, bg, bb, ba; // border color
    float u, v, mode, blur; // mode 0 = rounded rect, 1 = SDF glyph, 2 = triangle, 3 = image, 4 = icon; blur = soft edge width
    float cx0, cy0, cx1, cy1; // clip rectangle
  };
  static constexpr uint32_t kMaxQuads = 16384;

  void PushQuad(const float corners[4][2], const float local[4][2], float hw, float hh,
                float radius, float border, Color fill, Color borderColor, float mode = 0.f, float blur = 0.f);
  void Flush();
  void PushBox(float x, float y, float w, float h, const float radii[4], Color fill, float border, Color borderColor, float mode, float blur);
  void PushTextured(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c, float mode,
                    float radius = 0.f, float border = 0.f, float blur = 0.f);
  void PushArc(float cx, float cy, float radius, float thickness, float start, float sweep, Color color, float mode);
  void ApplyPaint(); // the ramp and the opacity, to the last four vertices
  bool Painted() const { return ramp_ || opacity_ < 1.f; }
  float opacity_ = 1.f;

  bool ramp_ = false;
  float frame_[12] = {}; // the uniform block: viewport, mask rect, mask radius
  void UploadFrame();
  Color rampTo_{0, 0, 0, 0};
  float rampX_ = 0, rampY_ = 0, rampDirX_ = 1, rampDirY_ = 0, rampMin_ = 0, rampLen_ = 1;

  RHI* rhi_ = nullptr;
  PipelineHandle pipeline_;
  BufferHandle vertexBuffer_, indexBuffer_, uniformBuffer_;
  TextureHandle dummyTexture_, atlas_, image_, icons_;
  std::vector<Vertex> vertices_;
  struct Clip { float x0, y0, x1, y1; };
  std::vector<Clip> clips_;
  Clip clip_{-1e9f, -1e9f, 1e9f, 1e9f};
  uint32_t quadsFrame_ = 0, flushesFrame_ = 0;
};
}
