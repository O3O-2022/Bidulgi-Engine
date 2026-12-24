// Scripted editor checks: assets (moved out of Engine.cpp). Included by Engine.cpp just before the
// C API, in the same translation unit: bdg_engine and every editor helper are visible here.
// New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h) instead of editing Engine.cpp.
#include "Scripting/SaveGame.h"
#include "VFX/VfxComponents.h"
#include "VFX/VfxWorld.h"
#include "Terrain/TerrainData.h"
#include "Terrain/TerrainTool.h"
#include "Terrain/TerrainView.h"
#include "Net/PlaySession.h"

// Scripted check of 2-5d (BDG_IMPORT_TEST=1, BDG_IMPORT_SRC = a folder outside the project with rock.png 8x8,
// Box.gltf + Box.bin; BDG_ASSETS = an empty project whose AssetRules.json wants T_ textures up to 4 px): drop two
// files on the Project panel (the .gltf brings its .bin), the same file again (renamed), rule problems, the Rules
// view, the model dropped on the Scene view (placed, one undo step, the .bin shared), the .bin changed on disk (the
// model is imported again) and the warnings on save.
void InjectImportTest(bdg_engine* e, int frame) {
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen) return;
  auto* v = e->importTestValues;
  const float s = e->editor->Scale();
  const char* srcEnv = std::getenv("BDG_IMPORT_SRC");
  const std::filesystem::path src = srcEnv ? srcEnv : "";
  auto drop = [&](const char* widget, std::initializer_list<const char*> names) {
    bdg::Widget* w = e->editor->Find(widget);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("import test: {} is not visible", widget); return; }
    for (const char* n : names) {
      bdg::InputEvent ev{T::DropFile, (w->x + w->w * 0.5f) * s, (w->y + w->h * 0.5f) * s};
      ev.text = (src / n).string();
      e->window.InjectEvent(ev);
    }
  };
  static size_t depth0;
  static int reimportAt = 0;
  if (frame == 2) {
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("project");
  }
  if (frame == 3) drop("project", {"rock.png", "Box.gltf"});
  if (frame == 5) {
    v[0] = std::format("{}", e->assets.ByPath("rock.png") && e->assets.ByPath("Box.gltf") && e->assets.ByPath("Box.bin") ? 1 : 0);
    drop("project", {"rock.png"});
  }
  if (frame == 7) {
    v[1] = std::format("{}", e->assets.ByPath("rock 1.png") ? 1 : 0);
    const std::vector<std::string> only = {"rock.png", "Box.gltf"};
    const auto issues = m->CheckAssetRules(&only);
    auto has = [&](const char* path, const char* rule) {
      return std::any_of(issues.begin(), issues.end(), [&](const bdg::AssetIssue& i) { return i.path == path && i.rule == rule; });
    };
    v[2] = std::format("{}", issues.size() == 2 && has("rock.png", "prefix") && has("rock.png", "size") ? 1 : 0);
    m->ShowProjectView(bdg::EditorModel::ProjectView::Rules);
  }
  if (frame == 9) {
    v[3] = std::format("{}", e->editor->Find("p.issue.0") && e->editor->Find("p.issue.3") && !e->editor->Find("p.issue.4") ? 1 : 0);
    m->ShowProjectView(bdg::EditorModel::ProjectView::Files);
    depth0 = m->bus.UndoDepth();
    drop("scene", {"Box.gltf"});
  }
  if (frame == 11) {
    bdg::SceneObject* o = m->scene.Find(m->Selected());
    bdg::Component* c = o ? o->Find("MeshRenderer") : nullptr;
    const std::string mesh = c ? static_cast<const bdg::MeshRenderer*>(c->data)->mesh : std::string();
    v[4] = std::format("{}", mesh == "Box 1.gltf" && m->bus.UndoDepth() == depth0 + 1 && !e->assets.ByPath("Box 1.bin") ? 1 : 0);
  }
  if (frame == 14) { // a bigger triangle, written by another program
    const float tri[9] = {0, 0, 0, 3, 0, 0, 0, 3, 0};
    std::ofstream(std::filesystem::path(std::u8string((const char8_t*)e->assets.Root().c_str())) / "Box.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(tri), sizeof tri);
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the watcher thread sees it
  }
  if (frame > 14 && !reimportAt && e->sceneView && e->sceneView->ReimportCount() > 0) {
    v[5] = "1";
    reimportAt = frame;
    m->SaveScene();
    v[6] = std::format("{}", m->lastRuleIssues == 4 ? 1 : 0); // rock.png and rock 1.png: prefix + size each
  }
}

// Scripted check of E-5 (BDG_FBX_TEST=1, BDG_ASSETS = a project with Quad.obj + .mtl + texture and an ASCII
// Tri.fbx): both get rendered thumbnails that show something, both are placed in the scene and drawn (the
// Scene view's triangle count grows), and the Inspector calls the FBX a Model.
void InjectFbxTest(bdg_engine* e, int frame) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->previewsReady || !e->sceneView || !e->r3d) return;
  auto* v = e->fbxTestValues;
  const std::filesystem::path cache = std::filesystem::path(std::u8string((const char8_t*)e->assets.Root().c_str())).parent_path() / ".cache" / "thumbnails";
  static int ready = 0;
  static uint64_t tris0 = 0;
  if (frame > 2 && !ready && frame < 60) {
    bool all = true;
    for (const char* p : {"Quad.obj", "Tri.fbx"})
      if (const bdg::AssetRecord* r = e->assets.ByPath(p)) all = all && e->previews.Thumbnail(*r).Valid();
      else all = false;
    if (all) {
      ready = frame;
      v[0] = "1";
      bool shows = true;
      for (const char* p : {"Quad.obj", "Tri.fbx"}) {
        const bdg::AssetRecord* r = e->assets.ByPath(p);
        int32_t w = 0, h = 0;
        std::vector<uint8_t> px;
        int differ = 0;
        if (r && bdg::LoadImageRGBA(cache / std::format("{}-{:016x}-r1.png", r->guid, r->hash), w, h, px) && w == 64)
          for (int i = 0; i < 64 * 64; ++i)
            differ += std::abs(px[i * 4] - px[0]) + std::abs(px[i * 4 + 1] - px[1]) + std::abs(px[i * 4 + 2] - px[2]) > 30;
        shows = shows && differ > 40;
        if (differ <= 40) bdg::LogError("fbx test: {} thumbnail shows {} pixels", p, differ);
      }
      v[1] = shows ? "1" : "0";
      tris0 = e->r3d->TrianglesLastFrame();
      if (bdg::Widget* sw = e->editor->Find("scene")) {
        e->sceneView->PlaceModel(*m, "Quad.obj", sw->x + sw->w * 0.4f, sw->y + sw->h * 0.6f);
        e->sceneView->PlaceModel(*m, "Tri.fbx", sw->x + sw->w * 0.6f, sw->y + sw->h * 0.6f);
      }
    }
  }
  if (ready && frame == ready + 4) {
    const uint64_t tris1 = e->r3d->TrianglesLastFrame();
    v[2] = std::format("{}", tris1 >= tris0 + 3 ? 1 : 0); // the quad's 2 triangles and the FBX's 1 (shadow passes add more)
    if (v[2] != "1") bdg::LogError("fbx test: triangles {} -> {}", tris0, tris1);
    m->InspectAsset("Tri.fbx");
  }
  if (ready && frame == ready + 6) {
    bdg::Widget* kind = e->editor->Find("insp.asset.종류");
    v[3] = std::format("{}", kind && kind->text2 == "Model" && e->editor->Find("insp.preview") ? 1 : 0);
  }
}

// Scripted check of E-1 (BDG_PREVIEW_TEST=1, BDG_ASSETS = a project with T_Red.png, Tri.gltf + Tri.bin and a red
// M_Red.material): tiles, thumbnails for all three (rendered ones cached as PNG; the material's is red; the
// model's shows something), clicking a tile shows the asset in the Inspector with a live preview that turns when
// dragged, the Hierarchy brings the objects back, and the list layout still works.
void InjectPreviewTest(bdg_engine* e, int frame) {
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->previewsReady) return;
  auto* v = e->previewTestValues;
  const float s = e->editor->Scale();
  auto click = [&](const std::string& id) {
    bdg::Widget* w = e->editor->Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("preview test: {} is not clickable", id); return; }
    const float x = (w->x + w->w * 0.5f) * s, y = (w->y + w->h * 0.5f) * s;
    e->window.InjectEvent({T::MouseMove, x, y});
    e->window.InjectEvent({T::MouseDown, x, y, 1});
    e->window.InjectEvent({T::MouseUp, x, y, 1});
  };
  const std::filesystem::path cache = std::filesystem::path(std::u8string((const char8_t*)e->assets.Root().c_str())).parent_path() / ".cache" / "thumbnails";
  auto rendered = [&](const char* path, std::vector<uint8_t>& px) {
    const bdg::AssetRecord* r = e->assets.ByPath(path);
    int32_t w = 0, h = 0;
    return r && bdg::LoadImageRGBA(cache / std::format("{}-{:016x}-r1.png", r->guid, r->hash), w, h, px) && w == 64 && h == 64;
  };
  static int ready = 0;
  static std::vector<uint8_t> liveA;
  if (frame == 2)
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("project");
  if (frame == 4) {
    bdg::Widget* tile = e->editor->Find("p.item.T_Red.png");
    v[0] = std::format("{}", tile && tile->kind == bdg::WidgetKind::Custom && std::abs(tile->w - 84) < 1 ? 1 : 0);
  }
  if (frame > 4 && !ready && frame < 60) {
    bool all = true;
    for (const char* p : {"T_Red.png", "Tri.gltf", "M_Red.material"})
      if (const bdg::AssetRecord* r = e->assets.ByPath(p)) all = all && e->previews.Thumbnail(*r).Valid();
      else all = false;
    if (all) {
      ready = frame;
      v[1] = "1";
      std::vector<uint8_t> mat, mdl;
      const bool okMat = rendered("M_Red.material", mat), okMdl = rendered("Tri.gltf", mdl);
      const uint8_t* c = okMat ? &mat[(32 * 64 + 32) * 4] : nullptr;
      v[2] = std::format("{}", okMat && okMdl && c[0] > c[1] + 60 && c[0] > c[2] + 60 ? 1 : 0);
      int differ = 0; // the model's picture is not just the background
      if (okMdl)
        for (int i = 0; i < 64 * 64; ++i)
          differ += std::abs(mdl[i * 4] - mdl[0]) + std::abs(mdl[i * 4 + 1] - mdl[1]) + std::abs(mdl[i * 4 + 2] - mdl[2]) > 30;
      v[3] = std::format("{}", differ > 40 ? 1 : 0);
      click("p.item.Tri.gltf");
    }
  }
  if (ready && frame == ready + 3) {
    bdg::Widget* kind = e->editor->Find("insp.asset.종류");
    v[4] = std::format("{}", m->InspectedAsset() == "Tri.gltf" && e->editor->Find("insp.preview") && kind && kind->text2 == "Model" ? 1 : 0);
    int32_t w = 0, h = 0;
    e->previews.ReadLive(w, h, liveA);
    if (bdg::Widget* pv = e->editor->Find("insp.preview")) { // drag across the preview
      const float x = (pv->x + pv->w * 0.5f) * s, y = (pv->y + pv->h * 0.5f) * s;
      e->window.InjectEvent({T::MouseMove, x, y});
      e->window.InjectEvent({T::MouseDown, x, y, 1});
      e->window.InjectEvent({T::MouseMove, x + 100 * s, y + 20 * s});
      e->window.InjectEvent({T::MouseUp, x + 100 * s, y + 20 * s, 1});
    }
  }
  if (ready && frame == ready + 6) {
    int32_t w = 0, h = 0;
    std::vector<uint8_t> liveB;
    e->previews.ReadLive(w, h, liveB);
    int differ = 0;
    for (size_t i = 0; i + 3 < std::min(liveA.size(), liveB.size()); i += 4)
      differ += std::abs(liveA[i] - liveB[i]) + std::abs(liveA[i + 1] - liveB[i + 1]) + std::abs(liveA[i + 2] - liveB[i + 2]) > 30;
    v[5] = std::format("{}", !liveA.empty() && liveA.size() == liveB.size() && differ > 100 && std::abs(e->previewYaw - 35) > 20 ? 1 : 0);
    if (v[5] != "1") bdg::LogError("preview test: orbit differ={} yaw={} sizes {} {}", differ, e->previewYaw, liveA.size(), liveB.size());
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("inspector");
    click("h.g8");
  }
  if (ready && frame == ready + 9) {
    v[6] = std::format("{}", m->InspectedAsset().empty() && !e->editor->Find("insp.preview") && m->Selected() == "g8" ? 1 : 0);
    m->SetProjectTiles(!m->projectTiles); // the view button is in the Project ⋯ menu now (UI review B8; BDG_SEARCH_TEST clicks it)
  }
  if (ready && frame == ready + 12) {
    bdg::Widget* row = e->editor->Find("p.item.T_Red.png");
    v[7] = std::format("{}", row && row->kind == bdg::WidgetKind::ListRow ? 1 : 0);
  }
}

// Scripted material check (BDG_MATERIAL_TEST=1 with BDG_ASSETS = an empty folder, queue 3-1b): writes a small project
// (two materials, an instance, two textures), assigns them through commands and reads the rendered colours back.
void InjectMaterialTest(bdg_engine* e, int frame) {
  namespace fs = std::filesystem;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m || !e->assetsOpen) return;
  auto* v = e->materialTestValues;
  fs::path root = fs::path(std::u8string((const char8_t*)e->assets.Root().c_str()));
  auto write = [&](const char* rel, const std::string& text) {
    fs::create_directories((root / rel).parent_path());
    std::FILE* f = _wfopen((root / rel).c_str(), L"wb");
    if (f) { std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
  };
  // 64x64 picture in 4 quadrants (top-left first) and a gently bumpy normal map.
  static const uint8_t quad[4][3] = {{230, 60, 160}, {60, 200, 220}, {250, 150, 30}, {120, 90, 230}};
  auto set = [&](const char* id, const char* material) {
    bdg::Command c;
    c.name = "set";
    c.target = id;
    c.args = std::format(R"({{"path":"MeshRenderer.material","value":"{}"}})", material);
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("material test: {}", err);
  };
  auto pixel = [&](glm::vec3 world, int rgb[3]) {
    int32_t w, h;
    std::vector<uint8_t> px;
    sv->ReadPixels(w, h, px);
    float x, y;
    rgb[0] = rgb[1] = rgb[2] = -1;
    if (!bdg::ProjectToPixel(sv->camera.ToCamera(), w, h, world, x, y) || x < 0 || y < 0 || x >= w || y >= h) return;
    const uint8_t* p = &px[((size_t)y * w + (size_t)x) * 4];
    rgb[0] = p[0]; rgb[1] = p[1]; rgb[2] = p[2];
  };
  auto close = [](const int a[3], int r, int g, int b, int tol) {
    return std::abs(a[0] - r) <= tol && std::abs(a[1] - g) <= tol && std::abs(a[2] - b) <= tol;
  };
  static size_t undo0;
  if (frame == 2) {
    std::vector<uint8_t> img(64 * 64 * 4), nrm(64 * 64 * 4);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 64; ++x) {
        const uint8_t* c = quad[(y / 32) * 2 + x / 32];
        uint8_t* p = &img[(y * 64 + x) * 4];
        p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; p[3] = 255;
        float nx = 0.3f * std::sin(x * 0.4f), ny = 0.3f * std::cos(y * 0.4f), nz = std::sqrt(1 - nx * nx - ny * ny);
        uint8_t* q = &nrm[(y * 64 + x) * 4];
        q[0] = (uint8_t)std::lround((nx * 0.5f + 0.5f) * 255); q[1] = (uint8_t)std::lround((ny * 0.5f + 0.5f) * 255);
        q[2] = (uint8_t)std::lround((nz * 0.5f + 0.5f) * 255); q[3] = 255;
      }
    std::vector<uint8_t> png;
    bdg::EncodePNG(64, 64, img.data(), false, png);
    write("Textures/T_Check_D.png", std::string(png.begin(), png.end()));
    bdg::EncodePNG(64, 64, nrm.data(), false, png);
    write("Textures/T_Bumps_N.png", std::string(png.begin(), png.end()));
    write("Materials/M_TestRed.material", "{\"material\":\"M_TestRed\",\"shading\":\"unlit\",\"blend\":\"opaque\"}\n"
                                           "{\"param\":\"BaseColor\",\"type\":\"color\",\"value\":\"#d02020\"}\n");
    write("Materials/MI_TestBlue.matinst", "{\"instance\":\"MI_TestBlue\",\"parent\":\"M_TestRed\"}\n"
                                            "{\"set\":\"BaseColor\",\"value\":\"#2050e0\"}\n");
    write("Materials/M_Textured.material", "{\"material\":\"M_Textured\",\"shading\":\"unlit\"}\n"
                                            "{\"param\":\"BaseColorMap\",\"type\":\"texture\",\"value\":\"Textures/T_Check_D.png\"}\n"
                                            "{\"param\":\"NormalMap\",\"type\":\"texture\",\"value\":\"Textures/T_Bumps_N.png\"}\n");
    e->assets.Refresh();
    e->materials.Invalidate();
    undo0 = m->bus.UndoDepth();
    set("g8", "M_TestRed");
    set("g6", "MI_TestBlue");
    set("g5", "Materials/M_Textured.material");
  }
  if (frame == 4) {
    int c[3];
    glm::vec3 center;
    float r;
    sv->ObjectCenter(*m, "g8", center, r);
    pixel(center, c);
    auto shown = [&](int r, int g, int b, int out[3]) { // what the tier's tone map makes of an unlit sRGB colour
      bdg::Color lin = bdg::SrgbToLinear((uint8_t)r, (uint8_t)g, (uint8_t)b);
      const bdg::QualitySettings& q = sv->quality;
      float ch[3] = {lin.r, lin.g, lin.b};
      for (int k = 0; k < 3; ++k) {
        float x = ch[k] * q.exposure;
        x = q.toneMap ? bdg::ToneMapACES(x) : std::clamp(x, 0.f, 1.f);
        out[k] = (int)std::lround((x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f) * 255.f);
      }
    };
    int red[3], blue[3], q0[3], q3[3];
    shown(208, 32, 32, red);
    shown(32, 80, 224, blue);
    shown(quad[0][0], quad[0][1], quad[0][2], q0);
    shown(quad[3][0], quad[3][1], quad[3][2], q3);
    v[0] = std::format("{}", close(c, red[0], red[1], red[2], 3) ? 1 : 0);
    sv->ObjectCenter(*m, "g6", center, r);
    pixel(center + glm::vec3(0, -0.25f, 0), c); // below the Weapon child
    v[1] = std::format("{}", close(c, blue[0], blue[1], blue[2], 3) ? 1 : 0);
    int tl[3], br[3]; // ground plane: picture top-left at (-x, -z), bottom-right at (+x, +z)
    pixel({-4.5f, 0, -4.5f}, tl); // cell centres: the 1 m grid lines are drawn over the ground
    pixel({1.5f, 0, 3.5f}, br);
    bool texOk = close(tl, q0[0], q0[1], q0[2], 8) && close(br, q3[0], q3[1], q3[2], 8);
    v[2] = texOk ? "1" : std::format("0(tl={},{},{} br={},{},{})", tl[0], tl[1], tl[2], br[0], br[1], br[2]);
    auto preset = [&](const char* rel) {
      std::vector<uint8_t> b;
      bdg::ReadFileBytes(root / (std::string(rel) + ".meta"), b);
      return std::string(bdg::PresetName(bdg::ParseTextureSettings(std::string(b.begin(), b.end()), rel).preset));
    };
    v[3] = preset("Textures/T_Check_D.png") + "," + preset("Textures/T_Bumps_N.png");
    v[4] = std::format("{}", e->materials.Cooker().GetStats().cooked);
    e->materials.Shutdown(); // drop the GPU copies: the next lookups read the cooked DDS files
    e->materials.Invalidate();
  }
  if (frame == 6) {
    v[5] = std::format("{}", e->materials.Cooker().GetStats().loaded);
    std::string formats;
    for (const char* rel : {"Textures/T_Check_D.png", "Textures/T_Bumps_N.png"}) {
      const bdg::AssetRecord* r = e->assets.ByPath(rel);
      bdg::CookedTexture t;
      for (auto& f : fs::directory_iterator(root.parent_path() / ".cache" / "cooked"))
        if (r && f.path().filename().string().starts_with(r->guid)) bdg::ReadDDS(f.path(), t);
      formats += std::string(formats.empty() ? "" : ",") + (t.format == bdg::CookedFormat::BC7_SRGB ? "BC7_SRGB" : t.format == bdg::CookedFormat::BC5 ? "BC5" : "?");
      formats += std::format("x{}", t.mips.size());
    }
    v[6] = formats;
    v[7] = std::format("{}", m->bus.UndoDepth() - undo0);
  }
}

// Scripted check of 2-5b (BDG_REFS_TEST=1, BDG_ASSETS = the small project CI writes): references of the knight
// model (from the open scene), a click on one selects the object, the unused list (a texture reached through the
// material counts as used), a delete warning for a used asset, deleting an unused one, replacing the model in the
// open scene (one undo step) and a batch rename of two objects.
void InjectRefsTest(bdg_engine* e, int frame) {
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen) return;
  auto* v = e->refsTestValues;
  const float s = e->editor->Scale();
  auto click = [&](const std::string& id) {
    bdg::Widget* w = e->editor->Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("refs test: {} is not clickable", id); return; }
    const float x = (w->x + w->w * 0.5f) * s, y = (w->y + w->h * 0.5f) * s;
    e->window.InjectEvent({T::MouseMove, x, y});
    e->window.InjectEvent({T::MouseDown, x, y, 1});
    e->window.InjectEvent({T::MouseUp, x, y, 1});
  };
  auto mesh = [&](const char* id) {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("MeshRenderer") : nullptr;
    return c ? static_cast<const bdg::MeshRenderer*>(c->data)->mesh : std::string();
  };
  static size_t depth0;
  if (frame == 2) {
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("project");
    m->SelectProjectItem("Characters/Knight.glb");
    m->Select("g8");
  }
  if (frame == 4) click("p.refs");
  if (frame == 6) {
    const auto refs = m->FindReferences("Characters/Knight.glb");
    v[0] = std::format("{}", refs.size() == 1 && refs[0].from == "열린 장면" && refs[0].where == "g6 Player · MeshRenderer.mesh" ? 1 : 0);
    click("p.ref.0"); // selects the Player
  }
  if (frame == 8) {
    v[1] = std::format("{}", m->Selected() == "g6" ? 1 : 0);
    m->ShowProjectView(bdg::EditorModel::ProjectView::Unused); // in the Project ⋯ menu now (UI review B8)
  }
  if (frame == 10) {
    const auto unused = m->FindUnused();
    auto has = [&](const char* p) { return std::find(unused.begin(), unused.end(), p) != unused.end(); };
    v[2] = std::format("{}", has("Textures/old.png") && has("Models/Unused.glb") && !has("Textures/knight.png") && !has("Characters/Knight.glb") &&
                                     e->editor->Find("p.unused.Models/Unused.glb") ? 1 : 0);
    m->ShowProjectView(bdg::EditorModel::ProjectView::Files);
    m->SelectProjectItem("Characters/Knight.glb");
  }
  if (frame == 12) click("p.delete"); // used: only a warning
  if (frame == 14) {
    v[3] = std::format("{}", m->DeleteWarningShown() && e->assets.ByPath("Characters/Knight.glb") ? 1 : 0);
    m->SelectProjectItem("Models/Unused.glb");
  }
  if (frame == 16) click("p.delete"); // unused: deleted at once
  if (frame == 18) {
    v[4] = std::format("{}", !e->assets.ByPath("Models/Unused.glb") && !std::filesystem::exists(std::filesystem::path(e->assets.Root()) / "Models/Unused.glb")
                                 ? 1 : 0);
    depth0 = m->bus.UndoDepth();
    m->ReplaceReferences("Characters/Knight.glb", "Characters/Other.glb");
  }
  if (frame == 20) {
    v[5] = std::format("{}", mesh("g6") == "Other.glb" && m->bus.UndoDepth() == depth0 + 1 ? 1 : 0);
    std::string err;
    m->bus.Undo(&err);
  }
  if (frame == 22) {
    v[6] = std::format("{}", mesh("g6") == "Knight.glb" ? 1 : 0);
    m->SetSelection({"g6", "g8"});
  }
  if (frame == 24) {
    bdg::Widget* name = e->editor->Find("insp.name");
    if (name && name->onCommit) {
      name->text2 = "Hero_##";
      name->onCommit(*name);
    }
  }
  if (frame == 26) {
    const bdg::SceneObject* a = m->scene.Find("g6");
    const bdg::SceneObject* b = m->scene.Find("g8");
    v[7] = std::format("{}", a && b && a->name == "Hero_01" && b->name == "Hero_02" ? 1 : 0);
  }
}

// Scripted Project panel check (BDG_PROJECT_TEST=1 with BDG_ASSETS holding Scripts/Weapon.h + .cpp and more):
// open the Scripts folder, select the C++ class item, rename it to Sword through the name field.
void InjectProjectTest(bdg_engine* e, int frame, float scale) {
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen) return;
  auto click = [&](const std::string& id) {
    bdg::Widget* w = e->editor->Find(id);
    if (!w) { bdg::LogError("project test: no widget {}", id); return; }
    float x = (w->x + 30) * scale, y = (w->y + w->h * 0.5f) * scale;
    e->window.InjectEvent({T::MouseMove, x, y});
    e->window.InjectEvent({T::MouseDown, x, y, 1});
    e->window.InjectEvent({T::MouseUp, x, y, 1});
  };
  auto* v = e->projectTestValues;
  static std::string guidH, guidCpp;
  if (frame == 2) {
    guidH = e->assets.ByPath("Scripts/Weapon.h") ? e->assets.ByPath("Scripts/Weapon.h")->guid : "";
    guidCpp = e->assets.ByPath("Scripts/Weapon.cpp") ? e->assets.ByPath("Scripts/Weapon.cpp")->guid : "";
    click("p.folder.Scripts");
  }
  if (frame == 4) {
    std::string rows;
    for (const char* id : {"p.item.Scripts/Weapon", "p.item.Scripts/Weapon.h", "p.item.Scripts/Weapon.cpp", "p.item.Scripts/PlayerMove.cs"})
      if (bdg::Widget* w = e->editor->Find(id)) rows += (rows.empty() ? "" : ",") + w->text + ":" + w->text2;
    v[0] = rows;
    click("p.item.Scripts/Weapon");
  }
  if (frame == 6) {
    v[1] = m->ProjectSelected();
    if (bdg::Widget* f = e->editor->Find("p.name")) {
      e->editor->Focus(f);
      bdg::InputEvent a{T::KeyDown}; a.key = bdg::Key::A; a.ctrl = true; e->window.InjectEvent(a);
      bdg::InputEvent t{T::Text}; t.text = "Sword"; e->window.InjectEvent(t);
      bdg::InputEvent en{T::KeyDown}; en.key = bdg::Key::Enter; e->window.InjectEvent(en);
    }
  }
  if (frame == 8) {
    const bdg::AssetRecord* h = e->assets.ByPath("Scripts/Sword.h");
    const bdg::AssetRecord* c = e->assets.ByPath("Scripts/Sword.cpp");
    v[2] = std::string(h ? "Sword.h" : "-") + "," + (c ? "Sword.cpp" : "-");
    v[3] = h && c && h->guid == guidH && c->guid == guidCpp ? "1" : "0";
  }
}

// Scripted check of 6-3 (BDG_AUDIO_TEST=1 with BDG_SCRIPT_ASSEMBLIES=<Managed>/Bidulgi.Samples.dll; no output
// device: BDG_AUDIO_NULL is set): a camera with an AudioListener at the origin and a looping 3D AudioSource 2 m in
// front. In play mode the source plays at once (playOnStart), the mixed level drops when the source is moved 40 m
// away (an Inspector-style set command), pausing silences it and resuming brings it back; then the C# AudioProbe is
// added (Audio.Play, groups, a missing clip, AudioSource.Play), and Stop ends every sound.
#include "Audio/Audio.h"

void InjectAudioTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  static std::string probe;
  static float level[4] = {-1, -1, -1, -1};
  static int playing[2] = {-1, -1};
  const std::filesystem::path dir = std::filesystem::current_path() / ".cache" / "audio-test";
  auto run = [&](const char* name, const char* target, const char* args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("audio test: {}", err);
  };
  bdg::AudioSystem& audio = bdg::AudioSystem::Instance();
  if (frame == 2) {
    _putenv_s("BDG_AUDIO_NULL", "1"); // measure instead of playing out loud
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    { // a 2 s, 440 Hz mono tone
      const int rate = 48000;
      const uint32_t frames = rate * 2;
      std::vector<int16_t> pcm(frames);
      for (uint32_t i = 0; i < frames; ++i) pcm[i] = (int16_t)(std::sin(6.283185307 * 440.0 * i / rate) * 16000);
      std::ofstream f(dir / "Beep.wav", std::ios::binary);
      auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
      auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
      f.write("RIFF", 4); u32(36 + frames * 2); f.write("WAVE", 4);
      f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
      f.write("data", 4); u32(frames * 2);
      f.write(reinterpret_cast<const char*>(pcm.data()), (std::streamsize)pcm.size() * 2);
    }
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.rfind("audio probe: ", 0) == 0) probe = l; });
    run("add", "", R"({"id":"au0","name":"Ears"})");
    run("addcomp", "au0", R"({"type":"Camera"})");
    run("addcomp", "au0", R"({"type":"AudioListener"})");
    run("add", "", R"({"id":"au1","name":"Speaker"})");
    run("set", "au1", R"({"path":"Transform.position","value":[0,0,-2]})");
    run("addcomp", "au1", R"({"type":"AudioSource","value":{"clip":".cache/audio-test/Beep.wav","loop":true,"spatial":true}})");
    run("add", "", R"({"id":"au2","name":"Probe"})");
    run("addcomp", "au2", R"({"type":"AudioSource","value":{"clip":".cache/audio-test/Beep.wav","playOnStart":false,"spatial":false}})");
  }
  if (frame == 3) TogglePlay(e);
  if (frame > 3 && frame < 26) std::this_thread::sleep_for(std::chrono::milliseconds(12));
  if (frame == 8) {
    level[0] = audio.Stats().rms;
    playing[0] = audio.Stats().playing;
    run("set", "au1", R"({"path":"Transform.position","value":[0,0,-40]})");
  }
  if (frame == 13) level[1] = audio.Stats().rms;
  if (frame == 14) SetPlayPaused(e, true);
  if (frame == 16) level[2] = audio.Stats().rms;
  if (frame == 17) SetPlayPaused(e, false);
  if (frame == 20) level[3] = audio.Stats().rms;
  if (frame == 21) // the C# part after the measurements (its own 2D sounds would cover the distance fade)
    run("addcomp", "au2", R"({"type":"AudioProbe","value":{"clip":".cache/audio-test/Beep.wav"}})");
  if (frame == 26) TogglePlay(e);
  if (frame == 28) {
    playing[1] = audio.Stats().playing;
    bdg::SetLogHook({});
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    const bool plays = level[0] > 0.02f && playing[0] >= 1;
    const bool follows = level[1] > 0.f && level[1] < level[0] * 0.25f;
    const bool paused = level[2] < 1e-4f && level[3] > 0.f;
    bdg::LogInfo("audio test: plays={} distance={} pause={} csharp={} stopped={} (rms near {:.3f} far {:.4f} paused {:.5f} resumed {:.4f}, playing {})",
                 plays ? 1 : 0, follows ? 1 : 0, paused ? 1 : 0,
                 probe.find("play=1 group=1 missing=1 component=1 stopped=1") != std::string::npos ? 1 : 0, playing[1] == 0 ? 1 : 0, level[0], level[1],
                 level[2], level[3], playing[0]);
  }
}
BDG_EDITOR_TEST("BDG_AUDIO_TEST", InjectAudioTest, nullptr)



// Game UI (7-3) check helpers: an element's field as JSON, and a checksum of its pixels on screen (the back buffer
// holds the last frame while a check injects).
std::string UiField(bdg_engine* e, const char* id, const char* field) {
  bdg::SceneObject* o = e->model ? e->model->scene.Find(id) : nullptr;
  bdg::Component* c = o ? o->Find("UIElement") : nullptr;
  std::string json;
  if (c) bdg::Registry::Get(c->data, *c->type, field, json);
  return json;
}
uint64_t UiPixels(bdg_engine* e, const char* id, float scale) {
  bdg::GameUI::Rect r;
  if (!GameViewUI().ElementRect(id, r)) return 0;
  int32_t w = 0, h = 0;
  e->window.GetDrawableSize(w, h);
  std::vector<uint8_t> px;
  e->rhi.ReadPixels(w, h, px);
  if (px.size() < (size_t)w * h * 4) return 0;
  const int x0 = std::clamp((int)(r.x * scale), 0, w), x1 = std::clamp((int)((r.x + r.w) * scale), 0, w);
  const int y0 = std::clamp((int)(r.y * scale), 0, h), y1 = std::clamp((int)((r.y + r.h) * scale), 0, h);
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (int y = y0; y < y1; ++y) // rows are bottom-up
    for (int x = x0; x < x1; ++x)
      for (int k = 0; k < 3; ++k) { hash ^= px[((size_t)(h - 1 - y) * w + x) * 4 + k]; hash *= 0x100000001b3ULL; }
  return hash;
}

// Scripted check of the FPS template (BDG_FPS_TEST=1, run in a project made by `bdg new <dir> --template fps` with
// that folder as the working folder and BDG_ASSETS=<dir>/Assets): Play, then input injected through the focused Game
// view — W walks the player toward the first target, Space jumps, once landed a left click fires a physics bullet
// that hits the target (it is knocked away and the score in the log goes up), a mouse move turns the head; Stop.
// The HUD (7-3): the score element's text goes from "점수 0" to "점수 1" and its pixels on screen change.
// 6-5b / 6-VFX: the hit throws sparks (particles spawned), the best score goes to "최고 1" and is in the save file after
// Stop (the slot is deleted first; the built game then starts with best 1, checked in CI).
// Run with --frames 220 (the shot waits for the landing, the report for the explosion).
void InjectFpsTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  using T = bdg::InputEvent::Type;
  static std::string score;
  static float z0 = 0, z1 = 0, y0 = 0, yMax = -1e9f, yaw0 = 0, yaw1 = 0;
  static bdg::Vec3 target0{};
  static bool targetMoved = false, playing = false;
  static std::string hudBefore, hudAfter, bestAfter;
  static uint64_t pixBefore = 0, pixAfter = 0, sparks = 0;
  static std::set<std::string> played; // the effects seen playing after the shot: the trail, the chips, the blast
  if (e->play.Playing())
    for (const auto& in : bdg::VfxWorld::Instance().All()) played.insert(in.def->name);
  auto key = [&](bdg::Key k, bool down) {
    bdg::InputEvent ev{down ? T::KeyDown : T::KeyUp};
    ev.key = k;
    e->window.InjectEvent(ev);
  };
  auto transform = [&](const char* id) -> const bdg::Transform* {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<const bdg::Transform*>(c->data) : nullptr;
  };
  bdg::Widget* game = e->editor->Find("game");
  const float gx = game ? game->x + game->w * 0.5f : 0, gy = game ? game->y + game->h * 0.5f : 0;
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20)); // game time passes (fixed steps)
  if (frame == 2) {
    bdg::DeleteSaveSlot(bdg::GameSaveFolder(), "main"); // a first run: no best score yet
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.rfind("score: ", 0) == 0) score = l; });
    TogglePlay(e);
    playing = e->play.Playing();
  }
  if (frame == 8) { // landed on the ground by now
    if (const auto* t = transform("player")) { z0 = t->position.z; y0 = t->position.y; }
    if (const auto* t = transform("target1")) target0 = t->position;
    key(bdg::Key::W, true);
  }
  if (frame == 16) key(bdg::Key::Space, true);
  if (frame == 18) key(bdg::Key::Space, false);
  if (frame >= 16 && frame <= 34)
    if (const auto* t = transform("player")) yMax = std::max(yMax, t->position.y);
  if (frame == 30) key(bdg::Key::W, false);
  static int fired = 0; // the frame of the shot: once the player has landed again (height steady near the start)
  static float lastY = 0;
  if (frame >= 40 && !fired)
    if (const auto* t = transform("player"); t && ((frame > 44 && std::fabs(t->position.y - lastY) < 0.002f && t->position.y < y0 + 0.2f) || frame >= 110)) {
      fired = frame;
      z1 = t->position.z;
      hudBefore = UiField(e, "ui_score", "text");
      pixBefore = UiPixels(e, "ui_score", scale);
      e->window.InjectEvent({T::MouseMove, gx * scale, gy * scale, 0});
      e->window.InjectEvent({T::MouseDown, gx * scale, gy * scale, 1});
    }
  if (const auto* t = transform("player")) lastY = t->position.y;
  if (fired && frame == fired + 2) e->window.InjectEvent({T::MouseUp, gx * scale, gy * scale, 1});
  if (fired && frame > fired && frame <= fired + 80) // pushed at any time before it goes (1.5 s after the hit): on a slow PC the hit itself comes late
    if (const auto* t = transform("target1"))
      targetMoved = targetMoved || glm::length(glm::vec3(t->position.x - target0.x, t->position.y - target0.y, t->position.z - target0.z)) > 0.05f;
  if (fired && frame == fired + 20) { // the bullet has hit
    if (const auto* h = transform("head")) yaw0 = h->rotation.y;
    e->window.InjectEvent({T::MouseMove, (gx + 40) * scale, gy * scale, 0});
    hudAfter = UiField(e, "ui_score", "text");
    pixAfter = UiPixels(e, "ui_score", scale);
    bestAfter = UiField(e, "ui_best", "text");
    sparks = bdg::VfxWorld::Instance().Totals().spawned;
  }
  if (fired && frame == fired + 24)
    if (const auto* h = transform("head")) yaw1 = h->rotation.y;
  if (fired && frame == fired + 104) TogglePlay(e); // after the hit target has gone (1.5 s), with its explosion
  if (fired && frame == fired + 106) {
    bdg::SetLogHook({});
    const bool moved = z0 - z1 > 1.0f, jumped = yMax - y0 > 0.4f, hit = score.find("score: 1 (+1 Target)") != std::string::npos ||
                                                                         score.find("score: 1 ") != std::string::npos;
    const bool hud = hudBefore == "\"점수 0\"" && hudAfter == "\"점수 1\"" && pixBefore != 0 && pixAfter != 0 && pixBefore != pixAfter;
    std::string saved, err;
    const bool best = bestAfter == "\"최고 1\"" && bdg::ReadSaveSlot(bdg::GameSaveFolder(), "main", saved, &err) && saved.find("\"best\":1") != std::string::npos;
    bdg::LogInfo("fps test: play={} moved={} jumped={} hit={} pushed={} look={} hud={} sparks={} best={} trail={} debris={} explosion={} (z {:.2f} -> {:.2f}, jump {:.2f} m, shot at frame {}, yaw {:.1f} -> {:.1f}, hud {} -> {}, {} particles, best {} saved {}, last \"{}\")",
                 playing ? 1 : 0, moved ? 1 : 0, jumped ? 1 : 0, hit ? 1 : 0, targetMoved ? 1 : 0, std::fabs(yaw1 - yaw0) > 1 ? 1 : 0, hud ? 1 : 0,
                 sparks >= 10 ? 1 : 0, best ? 1 : 0, (int)played.count("BulletTrail"), (int)played.count("Debris"), (int)played.count("Explosion"), z0, z1, yMax - y0, fired, yaw0, yaw1, hudBefore, hudAfter, sparks, bestAfter, saved, score);
  }
}
BDG_EDITOR_TEST("BDG_FPS_TEST", InjectFpsTest, nullptr)


// Scripted check of the 2D platformer template (BDG_PLATFORMER_TEST=1, run in a project made by `bdg new <dir>
// --template platformer2d` with that folder as the working folder): Play, D held runs the hero right on Box2D and
// through the first two coins (triggers: the coin count in the log goes up), then Space jumps, the camera follows;
// then a click on the HUD's help button (7-3) reaches C# (GameRules shows the help panel); Stop.
void InjectPlatformerTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  using T = bdg::InputEvent::Type;
  static std::string coins, help, coinsHud;
  static float x0 = 0, x1 = 0, y0 = 0, yMax = -1e9f, cam0 = 0, cam1 = 0;
  static bool panelBefore = true, panelAfter = false;
  auto key = [&](bdg::Key k, bool down) {
    bdg::InputEvent ev{down ? T::KeyDown : T::KeyUp};
    ev.key = k;
    e->window.InjectEvent(ev);
  };
  auto pos = [&](const char* id) -> bdg::Vec3 {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<const bdg::Transform*>(c->data)->position : bdg::Vec3{-999, -999, -999};
  };
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.rfind("coins: ", 0) == 0) coins = l;
      if (l.rfind("platformer: help", 0) == 0) help = l;
    });
    TogglePlay(e);
  }
  if (frame == 8) {
    x0 = pos("hero").x;
    y0 = pos("hero").y;
    cam0 = pos("camera").x;
    key(bdg::Key::D, true);
  }
  static int jumpedAt = 0; // jump once past the first two coins (x > 5)
  if (frame > 8 && !jumpedAt && (pos("hero").x > 5 || frame >= 50)) {
    jumpedAt = frame;
    key(bdg::Key::Space, true);
  }
  if (jumpedAt && frame == jumpedAt + 10) key(bdg::Key::Space, false);
  if (jumpedAt && frame <= 60) yMax = std::max(yMax, pos("hero").y);
  if (frame == 60) {
    key(bdg::Key::D, false);
    x1 = pos("hero").x;
    cam1 = pos("camera").x;
  }
  bdg::GameUI::Rect hb;
  if (frame == 62 && GameViewUI().ElementRect("ui_help", hb)) { // click the help button (UI units -> window pixels)
    panelBefore = UiField(e, "ui_helppanel", "visible") == "true";
    coinsHud = UiField(e, "ui_coins", "text");
    const float cx = (hb.x + hb.w * 0.5f) * scale, cy = (hb.y + hb.h * 0.5f) * scale;
    e->window.InjectEvent({T::MouseMove, cx, cy, 0});
    e->window.InjectEvent({T::MouseDown, cx, cy, 1});
  }
  if (frame == 64 && GameViewUI().ElementRect("ui_help", hb))
    e->window.InjectEvent({T::MouseUp, (hb.x + hb.w * 0.5f) * scale, (hb.y + hb.h * 0.5f) * scale, 1});
  if (frame == 68) panelAfter = UiField(e, "ui_helppanel", "visible") == "true";
  if (frame == 70) TogglePlay(e);
  if (frame == 72) {
    bdg::SetLogHook({});
    const int count = coins.size() > 7 ? std::atoi(coins.c_str() + 7) : 0;
    const bool button = !panelBefore && panelAfter && help.find("shown") != std::string::npos && GameViewUI().Clicks() >= 1;
    bdg::LogInfo("platformer test: ran={} jumped={} coins={} camera={} button={} hud={} (x {:.2f} -> {:.2f}, jump {:.2f} m, camera {:.2f} -> {:.2f}, hud {}, last \"{}\")",
                 x1 - x0 > 2 ? 1 : 0, yMax - y0 > 1 ? 1 : 0, count >= 2 ? 1 : 0, cam1 - cam0 > 0.5f ? 1 : 0, button ? 1 : 0,
                 coinsHud == "\"동전 2 / 8\"" ? 1 : 0, x0, x1, yMax - y0, cam0, cam1, coinsHud, coins);
  }
}
BDG_EDITOR_TEST("BDG_PLATFORMER_TEST", InjectPlatformerTest, nullptr)


// ---- Game API (6-5b) and particles (6-VFX P-1) ----

namespace edtest_gameapi {
std::string report, run1, run2; // probe lines (BDG_GAMEAPI_TEST)
void Run(bdg::EditorModel* m, const char* name, const char* target, const char* args, const char* who) {
  bdg::Command c;
  c.name = name;
  c.target = target;
  c.args = args;
  std::string err;
  if (!m->bus.Execute(c, &err)) bdg::LogError("{}: {} {}: {}", who, name, target, err);
}
// Writes an effect into <BDG_ASSETS>/Effects (the test project's assets).
bool WriteEffect(const char* file, const char* text) {
  const char* assets = std::getenv("BDG_ASSETS");
  if (!assets) return false;
  const std::filesystem::path dir = bdg::PathU8(assets) / "Effects";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  std::ofstream(dir / file, std::ios::binary | std::ios::trunc) << text;
  return true;
}
// Average brightness (0..255) of the middle of the Game view on screen.
double GameViewLuma(bdg_engine* e, float scale) {
  bdg::Widget* g = e->editor->Find("game");
  if (!g || g->w <= 0) return -1;
  int32_t w = 0, h = 0;
  e->window.GetDrawableSize(w, h);
  std::vector<uint8_t> px;
  e->rhi.ReadPixels(w, h, px);
  if (px.size() < (size_t)w * h * 4) return -1;
  const int x0 = std::clamp((int)((g->x + g->w * 0.3f) * scale), 0, w), x1 = std::clamp((int)((g->x + g->w * 0.7f) * scale), 0, w);
  const int y0 = std::clamp((int)((g->y + g->h * 0.3f) * scale), 0, h), y1 = std::clamp((int)((g->y + g->h * 0.7f) * scale), 0, h);
  double sum = 0;
  size_t n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x, ++n) {
      const uint8_t* p = &px[((size_t)(h - 1 - y) * w + x) * 4];
      sum += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
    }
  return n ? sum / (double)n : -1;
}
} // namespace edtest_gameapi

// Scripted check of 6-5b (BDG_GAMEAPI_TEST=1 with BDG_SCRIPT_ASSEMBLIES=<Managed>/Bidulgi.Samples.dll, BDG_ASSETS = an
// empty assets folder, BDG_SAVE_DIR = an empty folder): the C# GameApiProbe saves values (Vector3, list, Korean
// text) and writes the slot, uses the event bus (by name, with a value, by type, Off, a destroyed listener's handler
// goes), raycasts against static boxes (the crate ahead with its normal, the ground below, a miss), overlaps a sphere
// and plays a particle effect (12 sparks, then gone; a missing effect is a warning). Stop, Play again: the second run
// reads what the first saved. The save file is versioned JSON. Run with --frames 200.
void InjectGameApiTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  using edtest_gameapi::Run;
  using edtest_gameapi::report, edtest_gameapi::run1, edtest_gameapi::run2;
  static int stopAt = 0, play2At = 0;
  if (frame == 2) {
    bdg::DeleteSaveSlot(bdg::GameSaveFolder(), "main");
    edtest_gameapi::WriteEffect("TestSpark.vfx", R"({"vfx":"TestSpark"}
{"emitter":"Sparks","max":32,"duration":0.1,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":12}
{"stage":"particle-spawn","module":"Lifetime","value":0.3}
{"stage":"particle-spawn","module":"VelocityCone","angle":45,"speed":[1,3]}
{"stage":"render","module":"Sprite","blend":"additive","intensity":3}
)");
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.rfind("game api probe: save=", 0) == 0) report = l;
      else if (l.rfind("game api probe: run=1", 0) == 0) run1 = l;
      else if (l.rfind("game api probe: run=2", 0) == 0) run2 = l;
    });
    const char* who = "game api test";
    Run(m, "add", "", R"({"id":"ga_ground","name":"Ground"})", who);
    Run(m, "set", "ga_ground", R"({"path":"Transform.position","value":[0,-0.5,0]})", who);
    Run(m, "addcomp", "ga_ground", R"({"type":"Collider","value":{"shape":"Box","size":[20,1,20]}})", who);
    Run(m, "add", "", R"({"id":"ga_crate","name":"Crate"})", who);
    Run(m, "set", "ga_crate", R"({"path":"Transform.position","value":[0,1,-5]})", who);
    Run(m, "addcomp", "ga_crate", R"({"type":"Collider","value":{"shape":"Box"}})", who);
    Run(m, "add", "", R"({"id":"ga_listen","name":"Listener"})", who); // before the probe: its Start runs first
    Run(m, "addcomp", "ga_listen", R"({"type":"GameApiProbe","value":{"listener":true}})", who);
    Run(m, "add", "", R"({"id":"ga_probe","name":"Prober"})", who);
    Run(m, "addcomp", "ga_probe", R"({"type":"GameApiProbe"})", who);
  }
  if (frame == 3) TogglePlay(e);
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20)); // game time passes
  if (!stopAt && frame > 3 && (!report.empty() || frame >= 150)) {
    stopAt = frame;
    TogglePlay(e);
  }
  if (stopAt && frame == stopAt + 2) {
    play2At = frame;
    TogglePlay(e); // the second run: reads the first run's save
  }
  if (play2At && frame == play2At + 6) TogglePlay(e);
}
void ReportGameApiTest(bdg_engine*) {
  bdg::SetLogHook({});
  using edtest_gameapi::report, edtest_gameapi::run1, edtest_gameapi::run2;
  auto flag = [&](const char* key) { return report.find(std::string(key) + "=1") != std::string::npos ? 1 : 0; };
  std::string text;
  const std::string path = bdg::SaveSlotPath(bdg::GameSaveFolder(), "main");
  const bool file = bdg::ReadTextU8(path, text) && text.find(R"("format":"bidulgi-save","version":1)") != std::string::npos &&
                    text.find(R"("runs":2)") != std::string::npos && text.find("비둘기") != std::string::npos;
  const bool restored = run1.find("restored=1") != std::string::npos && run2.find("restored=1") != std::string::npos;
  bdg::LogInfo("game api test: save={} events={} raycast={} overlap={} vfx={} restored={} file={} ({}; {})", flag("save"), flag("events"),
               flag("raycast"), flag("overlap"), flag("vfx"), restored ? 1 : 0, file ? 1 : 0, report, run2);
}
BDG_EDITOR_TEST("BDG_GAMEAPI_TEST", InjectGameApiTest, ReportGameApiTest)

// Scripted check of 6-VFX P-1 (BDG_VFX_TEST=1, BDG_ASSETS = an empty assets folder): a ParticleSystem with a looping
// flame (200 particles/s, 1 s each, bright additive sprites) 4 m in front of the game camera. While playing the live
// count climbs to the steady state (rate x lifetime), particles die, the component shows the count; the middle of the
// Game view is brighter than the same view once the flame's particles are cleared (pixels). Then a 3000-particle burst
// at the potato tier is cut to its budget (500 for the whole scene, the rest dropped), at ultra it is not. Stop
// clears all. Run with --frames 150.
void InjectVfxTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  using edtest_gameapi::Run;
  static double lumaDuring = -1, lumaAfter = -1;
  static size_t aliveEarly = 0, aliveSteady = 0, componentCount = 0, potatoAlive = 0, ultraAlive = 0;
  static uint64_t died = 0, dropped = 0;
  static double tEarly = 0, tSteady = 0;
  static int playAt = 0, burstAt = 0;
  static bool cleared = false;
  bdg::VfxWorld& vfx = bdg::VfxWorld::Instance();
  const char* who = "vfx test";
  if (frame == 2) {
    edtest_gameapi::WriteEffect("TestFlame.vfx", R"({"vfx":"TestFlame"}
{"emitter":"Flame","max":1000,"duration":1,"loop":true}
{"stage":"emitter-update","module":"SpawnRate","rate":200}
{"stage":"particle-spawn","module":"Lifetime","value":1}
{"stage":"particle-spawn","module":"PositionSphere","radius":0.4}
{"stage":"particle-spawn","module":"Velocity","value":[0,0.3,0],"random":[0.1,0.1,0.1]}
{"stage":"particle-spawn","module":"Size","value":[0.6,0.9]}
{"stage":"particle-spawn","module":"Color","value":[1,0.55,0.15,1]}
{"stage":"particle-update","module":"ColorOverLife","gradient":[[0,[1,1,1,1]],[0.8,[1,0.6,0.3,0.8]],[1,[1,0.3,0.1,0]]]}
{"stage":"render","module":"Sprite","blend":"additive","intensity":2}
)");
    edtest_gameapi::WriteEffect("TestBurst.vfx", R"({"vfx":"TestBurst"}
{"emitter":"Many","max":5000,"duration":0.1,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":3000}
{"stage":"particle-spawn","module":"Lifetime","value":3}
{"stage":"particle-spawn","module":"Size","value":0.01}
)");
    // 4 m in front of the first camera (the one the Game view shows); add one if the scene has none
    std::string camId;
    std::vector<std::string> stack(m->scene.Roots().rbegin(), m->scene.Roots().rend());
    while (!stack.empty() && camId.empty()) {
      const bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
      if (const_cast<bdg::SceneObject*>(o)->Find("Camera")) camId = o->id;
    }
    if (camId.empty()) {
      Run(m, "add", "", R"({"id":"vx_cam","name":"Camera"})", who);
      Run(m, "addcomp", "vx_cam", R"({"type":"Camera"})", who);
      camId = "vx_cam";
    }
    const glm::mat4 w = m->scene.WorldMatrix(camId);
    const glm::vec3 at = glm::vec3(w[3]) - glm::normalize(glm::vec3(w[2])) * 4.f;
    Run(m, "add", "", R"({"id":"vx_flame","name":"Flame"})", who);
    Run(m, "set", "vx_flame", std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", at.x, at.y, at.z).c_str(), who);
    Run(m, "addcomp", "vx_flame", R"({"type":"ParticleSystem","value":{"effect":"TestFlame"}})", who);
    Run(m, "add", "", R"({"id":"vx_burst","name":"Burst"})", who);
    Run(m, "addcomp", "vx_burst", R"({"type":"ParticleSystem","value":{"effect":"Effects/TestBurst.vfx","playOnStart":false}})", who);
  }
  if (frame == 7) {
    TogglePlay(e);
    playAt = frame;
  }
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (playAt && e->play.Playing() && !aliveEarly && e->play.Time() >= 0.3) {
    aliveEarly = vfx.Alive();
    tEarly = vfx.SimTime(); // simulated time: a slow frame drops time (at most 4 steps per frame)
  }
  if (playAt && e->play.Playing() && !aliveSteady && e->play.Time() >= 1.6) {
    aliveSteady = vfx.Alive();
    tSteady = vfx.SimTime();
    died = vfx.Totals().died;
    if (bdg::SceneObject* o = m->scene.Find("vx_flame"))
      if (bdg::Component* c = o->Find("ParticleSystem")) componentCount = (size_t)static_cast<const bdg::ParticleSystem*>(c->data)->particles;
    lumaDuring = edtest_gameapi::GameViewLuma(e, scale);
    burstAt = frame;
  }
  auto playBurst = [&] {
    if (bdg::SceneObject* o = m->scene.Find("vx_burst"))
      if (bdg::Component* c = o->Find("ParticleSystem")) static_cast<bdg::ParticleSystem*>(c->data)->Play();
  };
  if (burstAt && frame == burstAt + 1) // the flame's particles go at once: the same view without them
    for (const bdg::VfxWorld::Effect& fx : vfx.All())
      if (fx.object == "vx_flame") vfx.Stop(fx.id, true);
  if (burstAt && frame == burstAt + 3) {
    lumaAfter = edtest_gameapi::GameViewLuma(e, scale);
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Potato); // the renderer passes the tier on
  }
  if (burstAt && frame == burstAt + 5) playBurst();
  if (burstAt && frame == burstAt + 7) {
    potatoAlive = vfx.Alive();
    dropped = vfx.Totals().dropped;
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Ultra);
  }
  if (burstAt && frame == burstAt + 9) playBurst(); // again (the first is cleared): all 3000 fit now
  if (burstAt && frame == burstAt + 11) {
    ultraAlive = vfx.Alive();
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
    TogglePlay(e);
  }
  if (burstAt && frame == burstAt + 13) cleared = !vfx.Active() && vfx.Alive() == 0 && vfx.Instances() == 0;
  if (burstAt && frame == burstAt + 14) {
    // rate x time early (+-25%), rate x lifetime at the steady state (+-15%)
    const double early = 200.0 * tEarly;
    const bool count = aliveEarly > early * 0.75 && aliveEarly < early * 1.25 && aliveSteady > 170 && aliveSteady < 230 && died > 50 &&
                       componentCount + 10 >= aliveSteady && componentCount <= aliveSteady + 10;
    const bool render = lumaDuring >= 0 && lumaAfter >= 0 && lumaDuring > lumaAfter + 3;
    const bool tiers = potatoAlive == 500 && dropped >= 2500 && ultraAlive == 3000;
    bdg::LogInfo("vfx test: count={} render={} tiers={} cleared={} (alive {} at {:.2f} s, {} at {:.2f} s, died {}, component {}, luma {:.1f} -> {:.1f} without, potato {} dropped {}, ultra {})",
                 count ? 1 : 0, render ? 1 : 0, tiers ? 1 : 0, cleared ? 1 : 0, aliveEarly, tEarly, aliveSteady, tSteady, died, componentCount,
                 lumaDuring, lumaAfter, potatoAlive, dropped, ultraAlive);
  }
}
BDG_EDITOR_TEST("BDG_VFX_TEST", InjectVfxTest, nullptr)


// ---- Terrain and foliage (round 6) ----
namespace edtest_terrain {
// Share of the Scene view's last picture that is sky (blue above red and green): cracks in the terrain show it.
double SkyShare(bdg_engine* e) {
  int32_t w = 0, h = 0;
  std::vector<uint8_t> px;
  e->sceneView->ReadPixels(w, h, px);
  if (px.size() < (size_t)w * h * 4 || w == 0) return -1;
  size_t sky = 0;
  for (size_t i = 0; i < (size_t)w * h; ++i) {
    const uint8_t* p = &px[i * 4];
    sky += p[2] > p[0] + 8 && p[2] > p[1] + 4;
  }
  return sky / double((size_t)w * h);
}
// Grass plants (foliage layer 0) within `radius` of a terrain-local point. before: the same count from the terrain as it
// was when the test saved its plants list (frame 17), so both counts use the same point.
std::vector<bdg::FoliageInstance> g_before;
size_t PlantsNear(bdg::TerrainData* t, glm::vec2 at, float radius, size_t* before = nullptr) {
  if (!t) return 0;
  std::vector<bdg::FoliageInstance> all, chunk;
  for (int cz = 0; cz < bdg::TerrainChunksZ(*t); ++cz)
    for (int cx = 0; cx < bdg::TerrainChunksX(*t); ++cx) {
      bdg::ScatterFoliage(*t, 0, cx, cz, 1, chunk);
      all.insert(all.end(), chunk.begin(), chunk.end());
    }
  if (!before) g_before = all; // the first call keeps every plant
  auto count = [&](const std::vector<bdg::FoliageInstance>& v) {
    size_t n = 0;
    for (const bdg::FoliageInstance& f : v) n += glm::length(glm::vec2(f.position.x, f.position.z) - at) < radius;
    return n;
  };
  if (before) *before = count(g_before);
  return count(all);
}
// Average colour of the middle of the Scene view's last picture.
glm::vec3 MiddleColor(bdg_engine* e) {
  int32_t w = 0, h = 0;
  std::vector<uint8_t> px;
  e->sceneView->ReadPixels(w, h, px);
  glm::vec3 sum(0);
  int n = 0;
  for (int y = h * 2 / 5; y < h * 3 / 5; ++y)
    for (int x = w * 2 / 5; x < w * 3 / 5; ++x, ++n) sum += glm::vec3(px[((size_t)y * w + x) * 4], px[((size_t)y * w + x) * 4 + 1], px[((size_t)y * w + x) * 4 + 2]);
  return n ? sum / float(n) : glm::vec3(0);
}
} // namespace edtest_terrain

// Scripted check of round 6 terrain + foliage (BDG_TERRAIN_TEST=1, BDG_ASSETS = an empty assets folder,
// BDG_SCRIPT_ASSEMBLIES = the samples): a 128 x 128 m terrain (hills, 4 layers, grass and trees) is written to the
// assets and placed. Seen from above at an angle the Scene view draws its chunks at several LODs, with grass, trees
// and far tree cards; looking straight down no sky shows through (no cracks between LODs). The Terrain tool (T) raises
// the ground under a drag (one undo step: undo puts it back, redo again), paints a layer (the colour there changes)
// and erases grass; per tier the chunk triangles, plants and CPU ms are reported (potato: no grass). In play a C#
// TerrainProbe on a Character capsule falls onto the height field collider and stands where Terrain.HeightAt says.
// Run with --frames 200.
void InjectTerrainTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->sceneView) return;
  using T = bdg::InputEvent::Type;
  static std::string probe, perTier;
  static int render = 0, cracks = 0, lods = 0, sculpt = 0, undo = 0, paint = 0, foliage = 0, tiers = 0, stand = 0;
  static float h0 = 0, h1 = 0;
  static glm::vec3 color0{0}, color1{0};
  static int grass0 = 0, playAt = 0;
  static size_t chunkGrass0 = 0, chunkGrass1 = 0, chunkGrass0Before = 0; // grass within 12 m of the paint stroke, from the data
  static double sky = -1;
  bdg::TerrainView& tv = e->sceneView->Terrains();
  bdg::Widget* sw = e->editor->Find("scene");
  const float cx = sw ? sw->x + sw->w * 0.5f : 0, cy = sw ? sw->y + sw->h * 0.5f : 0;
  auto ev = [&](T type, float x, float y) { e->window.InjectEvent({type, x * scale, y * scale, type == T::MouseMove ? 0 : 1}); };
  auto run = [&](const char* name, const char* target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("terrain test: {} {}: {}", name, target, err);
  };
  auto data = [&]() { return bdg::TerrainRegistry::Instance().Get("Terrain/Test.terrain", m->assets ? m->assets->Root() : std::string()); };
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.rfind("terrain probe: ", 0) == 0) probe = l; });
    bdg::TerrainData t = bdg::MakeTerrain("Test", 129, {128, 128}, 24, 10, 11);
    t.foliage.push_back({"Grass", bdg::FoliageKind::Grass, 3, 0, 0.7f, 1.3f, 25, 35, 70, 35, {0.33f, 0.52f, 0.2f}});
    t.foliage.push_back({"Trees", bdg::FoliageKind::Tree, 0.004f, -1, 0.8f, 1.3f, 160, 200, 45, 30, {0.2f, 0.38f, 0.15f}});
    const char* assets = std::getenv("BDG_ASSETS");
    std::string err;
    if (!assets || !bdg::SaveTerrain(t, std::string(assets) + "/Terrain/Test.terrain", &err)) bdg::LogError("terrain test: cannot write the terrain: {}", err);
    run("add", "", R"({"id":"tr_ter","name":"Ground Terrain"})");
    run("set", "tr_ter", R"({"path":"Transform.position","value":[-64,0,-64]})");
    run("addcomp", "tr_ter", R"({"type":"Terrain","value":{"asset":"Terrain/Test.terrain"}})");
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
    e->sceneView->showGrid = false;
    e->sceneView->camera.pivot = {0, 6, 0};
    e->sceneView->camera.distance = 55;
    e->sceneView->camera.pitch = -28;
    e->sceneView->camera.yaw = 20;
  }
  if (frame == 6) { // drawn: several LODs, plants, far cards
    const bdg::TerrainView::Stats& s = tv.LastStats();
    int used = 0;
    for (int c : s.lodCount) used += c > 0;
    lods = used >= 2 ? 1 : 0;
    render = s.terrains == 1 && s.chunks > 0 && s.triangles > 0 && s.culled > 0 && e->sceneView->LastStats().triangles >= (uint64_t)s.triangles ? 1 : 0;
    foliage = s.grass > 500 && s.trees > 0 && s.impostors > 0 ? 1 : 0;
    perTier = std::format("medium: {} chunks {} tris, grass {} trees {} cards {}, {:.2f} ms cpu, bake {:.1f} ms", s.chunks, s.triangles, s.grass, s.trees,
                          s.impostors, s.ms, s.bakeMs);
    e->sceneView->camera.pitch = -89; // straight down from high up: every chunk LOD at once, no sky may show through
    e->sceneView->camera.distance = 120;
  }
  if (frame == 9) {
    sky = edtest_terrain::SkyShare(e);
    cracks = sky >= 0 && sky < 0.0005 && tv.LastStats().chunks >= 9 ? 1 : 0;
    e->sceneView->camera.pitch = -60;
    e->sceneView->camera.distance = 40;
    m->tool = "terrain";
    m->Select("tr_ter");
    run("set", "tr_ter", R"({"path":"Terrain.brushRadius","value":10})");
    run("set", "tr_ter", R"({"path":"Terrain.brushStrength","value":1})");
  }
  if (frame == 12) { // a drag across the middle raises it
    bdg::TerrainData* t = data();
    h0 = t ? t->HeightAt(64, 64) : 0;
    ev(T::MouseMove, cx, cy);
    ev(T::MouseDown, cx, cy);
    for (int k = 1; k <= 6; ++k) ev(T::MouseMove, cx + k * 2.f, cy);
    ev(T::MouseUp, cx + 12, cy);
  }
  if (frame == 15) {
    bdg::TerrainData* t = data();
    h1 = t ? t->HeightAt(64, 64) : 0;
    sculpt = h1 > h0 + 0.3f && e->sceneView->TerrainBrushTool().strokes == 1 ? 1 : 0;
    std::string err;
    const bool undone = m->bus.Undo(&err) && t && std::fabs(t->HeightAt(64, 64) - h0) < 1e-3f;
    const bool redone = m->bus.Redo(&err) && t && std::fabs(t->HeightAt(64, 64) - h1) < 1e-3f;
    undo = undone && redone ? 1 : 0;
    run("set", "tr_ter", R"({"path":"Terrain.brush","value":"Paint"})");
    run("set", "tr_ter", R"({"path":"Terrain.brushLayer","value":3})"); // sand
    run("set", "tr_ter", R"({"path":"Terrain.brushRadius","value":30})");
    e->sceneView->camera.pitch = -28; // near enough for the grass
    e->sceneView->camera.distance = 55;
  }
  if (frame == 17) {
    color0 = edtest_terrain::MiddleColor(e);
    grass0 = tv.LastStats().grass;
    chunkGrass0 = edtest_terrain::PlantsNear(data(), {64, 64}, 12);
    if (const char* shot = std::getenv("BDG_TERRAIN_SHOT")) { // a look at it (not part of the check)
      int32_t w = 0, h = 0;
      std::vector<uint8_t> px;
      e->sceneView->ReadPixels(w, h, px);
      bdg::WritePNG(shot, w, h, px.data(), true);
    }
  }
  if (frame == 18) {
    ev(T::MouseMove, cx, cy);
    ev(T::MouseDown, cx, cy);
    for (int k = 1; k <= 8; ++k) ev(T::MouseMove, cx + (k % 2) * 3.f, cy);
    ev(T::MouseUp, cx, cy);
  }
  if (frame == 22) { // the sand shows (the colour map was rebaked there), the grass that grows on layer 1 is gone there
    color1 = edtest_terrain::MiddleColor(e);
    bdg::TerrainData* t = data();
    paint = t && t->LayerWeight(3, 64, 64) > 0.8f && glm::length(color1 - color0) > 8 ? 1 : 0;
    const int grassAfter = tv.LastStats().grass;
    const glm::vec3 at = e->sceneView->TerrainBrushTool().LastPoint() + glm::vec3(64, 0, 64); // terrain-local
    chunkGrass0 = edtest_terrain::PlantsNear(t, {at.x, at.z}, 12, &chunkGrass0Before);
    chunkGrass1 = chunkGrass0;
    chunkGrass0 = chunkGrass0Before;
    foliage = foliage && grassAfter <= grass0 && chunkGrass1 * 4 < chunkGrass0 ? 1 : 0;
    m->SetSelection({});
    m->tool = "move";
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Potato);
  }
  static int tris[3] = {}, grass[3] = {};
  static double ms[3] = {};
  if (frame == 25) {
    const auto& s = tv.LastStats();
    tris[0] = s.triangles; grass[0] = s.grass; ms[0] = s.ms;
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
  }
  if (frame == 28) {
    const auto& s = tv.LastStats();
    tris[1] = s.triangles; grass[1] = s.grass; ms[1] = s.ms;
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Ultra);
  }
  if (frame == 31) {
    const auto& s = tv.LastStats();
    tris[2] = s.triangles; grass[2] = s.grass; ms[2] = s.ms;
    tiers = grass[0] == 0 && grass[1] > 0 && grass[2] > grass[1] && tris[0] < tris[1] && tris[1] < tris[2] ? 1 : 0;
    perTier += std::format("; potato {} tris {} grass {:.2f} ms; medium {} / {} / {:.2f}; ultra {} / {} / {:.2f}", tris[0], grass[0], ms[0], tris[1], grass[1],
                           ms[1], tris[2], grass[2], ms[2]);
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
    // a walker over the terrain, then Play: it falls onto the height field collider
    run("add", "", R"({"id":"tr_walk","name":"Walker"})");
    run("set", "tr_walk", R"({"path":"Transform.position","value":[10,16,-6]})");
    run("addcomp", "tr_walk", R"({"type":"Rigidbody","value":{"type":"Character"}})");
    run("addcomp", "tr_walk", R"({"type":"Collider","value":{"shape":"Capsule","radius":0.4,"height":2}})");
    run("addcomp", "tr_walk", R"({"type":"TerrainProbe"})");
  }
  if (frame == 33) {
    TogglePlay(e);
    playAt = frame;
  }
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (playAt && e->play.Playing() && (!probe.empty() || frame > playAt + 150)) {
    TogglePlay(e);
    stand = probe.find("stand=1 normal=1 missing=1") != std::string::npos ? 1 : 0;
  }
  if (playAt && frame == 198) {
    bdg::SetLogHook({});
    bdg::LogInfo("terrain test: render={} lods={} cracks={} sculpt={} undo={} paint={} foliage={} tiers={} stand={} (sky {:.4f}, height {:.2f} -> {:.2f}, colour {:.0f},{:.0f},{:.0f} -> {:.0f},{:.0f},{:.0f}, grass {} -> {} (painted chunk {} -> {}); {}; \"{}\")",
                 render, lods, cracks, sculpt, undo, paint, foliage, tiers, stand, sky, h0, h1, color0.r, color0.g, color0.b, color1.r, color1.g, color1.b,
                 grass0, tv.LastStats().grass, chunkGrass0, chunkGrass1, perTier, probe);
  }
}
BDG_EDITOR_TEST("BDG_TERRAIN_TEST", InjectTerrainTest, nullptr)


// Scripted check of round 6 foliage (BDG_FOLIAGE_TEST=1, BDG_ASSETS = an empty assets folder): a gentle 128 m
// terrain with dense grass and trees, seen from 1.7 m above the ground. Plants are drawn (grass clumps, trees at
// LOD 0, LOD 1 and as far cards); the wind moves them (two wind times give different pictures) and with the
// Terrain's wind at 0 the same two times give the same picture; from high above every plant has faded out and the
// trees left are cards; facing away from the terrain its chunks and plants are culled; the low tier keeps the grass
// under its budget. Run with --frames 40.
void InjectFoliageTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->sceneView) return;
  static int plants = 0, lods = 0, wind = 0, calm = 0, fade = 0, culled = 0, budget = 0;
  static std::vector<uint8_t> a, b;
  static double windDiff = 0, calmDiff = 0;
  static std::string info;
  bdg::TerrainView& tv = e->sceneView->Terrains();
  auto run = [&](const char* name, const char* target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("foliage test: {} {}: {}", name, target, err);
  };
  auto shot = [&](std::vector<uint8_t>& px) {
    int32_t w = 0, h = 0;
    e->sceneView->ReadPixels(w, h, px);
  };
  auto differ = [](const std::vector<uint8_t>& x, const std::vector<uint8_t>& y) {
    if (x.size() != y.size() || x.empty()) return 1.0;
    size_t n = 0;
    for (size_t i = 0; i + 3 < x.size(); i += 4) n += std::abs(x[i] - y[i]) + std::abs(x[i + 1] - y[i + 1]) + std::abs(x[i + 2] - y[i + 2]) > 6;
    return n / double(x.size() / 4);
  };
  auto view = [&](glm::vec3 pivot, float yaw, float pitch, float distance) {
    e->sceneView->camera.pivot = pivot;
    e->sceneView->camera.yaw = yaw;
    e->sceneView->camera.pitch = pitch;
    e->sceneView->camera.distance = distance;
  };
  if (frame == 2) {
    bdg::TerrainData t = bdg::MakeTerrain("Meadow", 129, {128, 128}, 10, 3, 4);
    t.foliage.push_back({"Grass", bdg::FoliageKind::Grass, 6, -1, 0.8f, 1.4f, 20, 30, 70, 40, {0.36f, 0.58f, 0.22f}});
    t.foliage.push_back({"Trees", bdg::FoliageKind::Tree, 0.02f, -1, 0.9f, 1.3f, 120, 160, 50, 40, {0.2f, 0.38f, 0.15f}});
    for (size_t i = 0; i < t.heights.size(); ++i) t.splat[0][i * 4] = 0, t.splat[0][i * 4 + 2] = 255; // dirt: the grass stands out
    const char* assets = std::getenv("BDG_ASSETS");
    std::string err;
    if (!assets || !bdg::SaveTerrain(t, std::string(assets) + "/Terrain/Meadow.terrain", &err)) bdg::LogError("foliage test: {}", err);
    run("add", "", R"({"id":"fo_ter","name":"Meadow"})");
    run("set", "fo_ter", R"({"path":"Transform.position","value":[-64,0,-64]})");
    run("addcomp", "fo_ter", R"({"type":"Terrain","value":{"asset":"Terrain/Meadow.terrain"}})");
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
    e->sceneView->showGrid = false;
    bdg::TerrainData* td = bdg::TerrainRegistry::Instance().Get("Terrain/Meadow.terrain");
    const float ground = td ? td->HeightAt(64, 84) : 0;
    view({0, ground + 1.7f, 20}, 0, -8, 0.01f); // standing in the meadow, looking along -Z
    tv.windTime = 0;
  }
  if (frame == 6) {
    const auto& s = tv.LastStats();
    plants = s.grass > 2000 && s.trees > 20 ? 1 : 0;
    lods = s.trees - s.treesLod1 - s.impostors > 0 && s.treesLod1 > 0 && s.impostors > 0 ? 1 : 0;
    info = std::format("grass {} trees {} (lod1 {}, cards {}), {} chunks, {:.2f} ms", s.grass, s.trees, s.treesLod1, s.impostors, s.chunks, s.ms);
    shot(a);
    tv.windTime = 0.8;
  }
  if (frame == 8) {
    shot(b);
    windDiff = differ(a, b);
    wind = windDiff > 0.005 ? 1 : 0;
    run("set", "fo_ter", R"({"path":"Terrain.wind","value":0})");
    tv.windTime = 0;
  }
  if (frame == 10) {
    shot(a);
    tv.windTime = 0.8;
  }
  if (frame == 12) {
    shot(b);
    calmDiff = differ(a, b);
    calm = calmDiff < 0.0005 ? 1 : 0;
    view({0, 0, 0}, 0, -89, 140); // high above: the grass has faded, the trees left are cards
  }
  if (frame == 15) {
    const auto& s = tv.LastStats();
    fade = s.grass == 0 && s.impostors > 0 && s.trees == s.impostors ? 1 : 0;
    info += std::format("; from 140 m: grass {} trees {} cards {}", s.grass, s.trees, s.impostors);
    view({0, 3, -70}, 0, 0, 0.01f); // past the -Z edge, facing away (-Z; the terrain is behind): nothing of it in view
  }
  if (frame == 18) {
    const auto& s = tv.LastStats();
    culled = s.culled > 0 && s.chunks <= 4 && s.grass == 0 ? 1 : 0;
    info += std::format("; facing away: {} chunks drawn, {} culled, grass {}", s.chunks, s.culled, s.grass);
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Low);
    run("set", "fo_ter", R"({"path":"Terrain.wind","value":1})");
    bdg::TerrainData* td = bdg::TerrainRegistry::Instance().Get("Terrain/Meadow.terrain");
    view({0, (td ? td->HeightAt(64, 84) : 0) + 1.7f, 20}, 0, -8, 0.01f);
  }
  if (frame == 21) {
    const auto& s = tv.LastStats();
    budget = s.grass > 0 && s.grass <= bdg::TerrainTier(bdg::QualityTier::Low).grassBudget ? 1 : 0;
    info += std::format("; low tier: grass {} ({:.2f} ms)", s.grass, s.ms);
    e->sceneView->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
    tv.windTime = -1;
  }
  if (frame == 23)
    bdg::LogInfo("foliage test: plants={} lods={} wind={} calm={} fade={} culled={} budget={} (wind {:.4f}, calm {:.5f}; {})", plants, lods, wind, calm,
                 fade, culled, budget, windDiff, calmDiff, info);
}
BDG_EDITOR_TEST("BDG_FOLIAGE_TEST", InjectFoliageTest, nullptr)


// ---- Multiplayer (round 7) ----
// Scripted check of round 7 (BDG_NET_TEST=1, BDG_SCRIPT_ASSEMBLIES = the samples, BDG_NET_DIR = an empty folder for a
// small project): the editor plays as a Listen Server through the Play options (2 players, 10 % loss): one client
// process joins, a second one joins late; the C# NetProbe checks spawns, the owner's predicted moves reaching the
// server, a [Replicated] field with OnRep on the clients, [Server] / [Client] / [Multicast] calls, the late joiner
// getting the world, and the first client's leaving cleaning up its player everywhere. Every stage waits for what it
// needs (a join, a move, the late joiner's world, the goodbye) with a generous time limit, so slow machines (software
// OpenGL: clients take seconds to start) pass the same way; client 1 leaves when the check writes its --quit-file.
// The editor quits when done (at most 400 s). Run with --frames 100000: a ceiling that is never what ends it.
void InjectNetTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  namespace fs = std::filesystem;
  using clock = std::chrono::steady_clock;
  static std::vector<std::string> lines; // the editor's (server's) own log
  static clock::time_point started, joined1, launched2, joined2, leaveAt;
  static std::string quitFile, c2log;
  static int stage = 0;
  static float p1x0 = 0, p1x1 = 0;
  static std::string dir, p1;
  bdg::PlaySession& ps = bdg::PlaySession::Instance();
  auto seconds = [](clock::time_point t) { return std::chrono::duration<double>(clock::now() - t).count(); };
  auto byName = [&](const char* name) -> std::string {
    std::vector<std::string> stack(m->scene.Roots().begin(), m->scene.Roots().end());
    while (!stack.empty()) {
      const bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == name) return o->id;
      stack.insert(stack.end(), o->children.begin(), o->children.end());
    }
    return {};
  };
  auto x = [&](const std::string& id) {
    const bdg::SceneObject* o = m->scene.Find(id);
    const bdg::Component* c = o ? const_cast<bdg::SceneObject*>(o)->Find("Transform") : nullptr;
    return c ? static_cast<const bdg::Transform*>(c->data)->position.x : -999.f;
  };
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) { if (l.find("net probe: ") != std::string_view::npos || l.rfind("net: ", 0) == 0) lines.emplace_back(l); });
    const char* d = std::getenv("BDG_NET_DIR");
    dir = d ? d : (fs::temp_directory_path() / "bdg-net-test").string();
    std::error_code ec;
    fs::create_directories(fs::path(dir) / "ProjectSettings", ec);
    fs::create_directories(fs::path(dir) / "Scenes", ec);
    std::ofstream(fs::path(dir) / "ProjectSettings" / "Project.json", std::ios::binary)
        << R"({"description":{"name":"Net Test"},"maps":{"gameStartScene":"Scenes/Main.scene"},"display":{"width":320,"height":240}})";
    std::ofstream(fs::path(dir) / "Scenes" / "Main.scene", std::ios::binary) << R"({"v":1,"scene":"Main"}
{"id":"rules","name":"Rules","GameMode":{"playerPrefab":"PlayerProto"}}
{"id":"start1","name":"PlayerStart A","pos":[0,0,0],"PlayerStart":{"order":0}}
{"id":"start2","name":"PlayerStart B","pos":[4,0,0],"PlayerStart":{"order":1}}
{"id":"start3","name":"PlayerStart C","pos":[8,0,0],"PlayerStart":{"order":2}}
{"id":"proto","name":"PlayerProto","pos":[0,-50,0],"NetworkObject":{},"NetworkTransform":{"maxSpeed":8},"NetProbe":{"role":"player"}}
{"id":"board","name":"Board","NetworkObject":{},"NetProbe":{"role":"board"}}
{"id":"cam","name":"Camera","pos":[4,3,10],"Camera":{}}
)";
    if (!m->OpenScene((fs::path(dir) / "Scenes" / "Main.scene").string())) bdg::LogError("net test: cannot open the scene");
    ps.options = {};
    ps.options.mode = bdg::NetMode::ListenServer;
    ps.options.players = 2;
    ps.options.port = 0;
    ps.options.lossPercent = 10;
    // a starved frame on software GL (three processes on a small CI machine) must not drop peers: 30 s, not 5 s
    ps.options.timeoutMs = std::getenv("BDG_NET_TEST_TIMEOUT") ? (uint32_t)std::atoi(std::getenv("BDG_NET_TEST_TIMEOUT")) : 30000u; // ms
    ps.options.projectDir = dir;
    quitFile = (fs::path(dir) / ".cache" / "net" / "leave-client1").string();
    fs::remove(fs::path(quitFile), ec);
    ps.options.extraArgs = {"--quit-file", quitFile}; // the first client leaves when told (a polite goodbye)
  }
  if (frame == 3) {
    TogglePlay(e); // the editor hosts; the Play options start "Client 1"
    started = clock::now();
    stage = 1;
  }
  auto client2Has = [&](const char* s) { // read again every 10 frames (small file)
    if (frame % 10 == 0) bdg::ReadTextU8((fs::path(dir) / ".cache" / "net" / "Client 2.log").string(), c2log);
    return c2log.find(s) != std::string::npos;
  };
  if (stage == 1 && (byName("Player 1").size() || seconds(started) > 120)) { // client 1 is in
    p1 = byName("Player 1");
    p1x0 = x(p1);
    joined1 = clock::now();
    stage = 2;
  }
  auto onreps1 = [&] { // [Replicated] updates client 1 has seen (read again every 10 frames)
    static int n = 0;
    if (frame % 10 == 0) {
      std::string c1;
      bdg::ReadTextU8((fs::path(dir) / ".cache" / "net" / "Client 1.log").string(), c1);
      n = 0;
      for (size_t at = c1.find("net probe: onrep score="); at != std::string::npos; at = c1.find("net probe: onrep score=", at + 1)) ++n;
    }
    return n;
  };
  if (stage == 2 && seconds(joined1) > 1 && ((x(p1) > p1x0 + 1.5f && onreps1() >= 3) || seconds(joined1) > 90)) { // its moves and updates arrive; now a late joiner
    p1x1 = x(p1);
    ps.options.extraArgs.clear(); // client 2 stays until Stop
    ps.LaunchClient("Client 2");
    launched2 = clock::now();
    stage = 3;
  }
  if (stage == 3 && ((byName("Player 2").size() && client2Has("net probe: start player Player 1")) || seconds(launched2) > 120)) {
    joined2 = clock::now(); // client 2 is in and has the world: client 1 may go
    if (const char* stall = std::getenv("BDG_NET_TEST_STALL")) // a starved frame (software GL on a busy CI machine), seconds
      std::this_thread::sleep_for(std::chrono::milliseconds((int)(std::atof(stall) * 1000)));
    std::ofstream(fs::path(quitFile), std::ios::binary) << "leave";
    leaveAt = clock::now();
    stage = 4;
  }
  auto onreps2 = [&] { // [Replicated] updates the late joiner has seen
    int n = 0;
    for (size_t at = c2log.find("net probe: onrep score="); at != std::string::npos; at = c2log.find("net probe: onrep score=", at + 1)) ++n;
    return n;
  };
  if (stage == 4 && ((!ps.Running(0) && !m->scene.Find(p1) && client2Has("net probe: gone Player 1") && onreps2() >= 2) || seconds(leaveAt) > 90)) {
    stage = 5; // client 1 has left, the server and client 2 cleaned up
  }
  if (stage >= 1 && stage < 5 && seconds(started) > 400) { // the overall wall-clock limit (the stages have their own)
    bdg::LogError("net test: stage {} still waiting after {:.0f} s", stage, seconds(started));
    stage = 5;
  }
  if (stage == 5) {
    const bool p1Gone = !m->scene.Find(p1);
    TogglePlay(e); // closes Client 2
    bdg::SetLogHook({});
    std::string c1, c2;
    bdg::ReadTextU8((fs::path(dir) / ".cache" / "net" / "Client 1.log").string(), c1);
    bdg::ReadTextU8((fs::path(dir) / ".cache" / "net" / "Client 2.log").string(), c2);
    std::error_code rmErr;
    fs::remove(fs::path(quitFile), rmErr);
    auto has = [&](const std::string& s) { return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; }); };
    auto count = [](const std::string& text, const std::string& s) {
      int n = 0;
      for (size_t at = text.find(s); at != std::string::npos; at = text.find(s, at + 1)) ++n;
      return n;
    };
    const bool spawn = !p1.empty() && c1.find("net: joined as player 1") != std::string::npos && c1.find("net probe: start player Player 1 server=False client=True owner=True") != std::string::npos;
    const bool sync = p1x1 > p1x0 + 1.0f; // the owner's predicted moves reached the server
    const bool onrep = count(c1, "net probe: onrep score=") >= 3 && count(c2, "net probe: onrep score=") >= 2;
    const bool rpc = has("net probe: fire 7 on Player 1") && c1.find("net probe: hit 14 on Player 1 owner=True") != std::string::npos &&
                     c1.find("net probe: boom on Player 1") != std::string::npos && has("net probe: boom on Player 1");
    const bool late = c2.find("net: joined as player 2") != std::string::npos && c2.find("net probe: start player Player 1 server=False client=True owner=False") != std::string::npos;
    const bool left = p1Gone && has("net probe: left 1") && c2.find("net probe: gone Player 1") != std::string::npos;
    bdg::LogInfo("net test: spawn={} sync={} onrep={} rpc={} late={} left={} (player 1 x {:.2f} -> {:.2f}, onrep {} / {}, stage times {:.1f} s)", spawn ? 1 : 0,
                 sync ? 1 : 0, onrep ? 1 : 0, rpc ? 1 : 0, late ? 1 : 0, left ? 1 : 0, p1x0, p1x1, count(c1, "onrep"), count(c2, "onrep"), seconds(started));
    ps.options = {};
    stage = 6;
    e->quitNow = true; // done: no need to wait for --frames
  }
}
BDG_EDITOR_TEST("BDG_NET_TEST", InjectNetTest, nullptr)

// ---- AI-4 live link for `bdg mcp` (Tools/LiveLink.h): always on in a normal editor session (not in automated or
// hidden runs, so `bdg shot` / `bdg check` editors never take over .cache/editor.json from the one the user has open).
// Requests run here on the main thread: the open scene, its command bus (one undo step each), nothing saved.
#include "Tools/Cli.h"
#include "Tools/LiveLink.h"
#include <SDL3/SDL_events.h>

bdg::live::Server& LiveLinkServer() {
  static bdg::live::Server server;
  return server;
}
void TickLiveLink(bdg_engine* e, int, float) {
  static bool tried = false;
  bdg::live::Server& server = LiveLinkServer();
  if (!tried && e->model) {
    tried = true;
    if (!std::getenv("BDG_MCP_LIVE_TEST") && (e->prefsPath.empty() || std::getenv("BDG_HIDDEN"))) return;
    server.wake = [] { // any SDL event wakes the editor's event loop (safe even after the window is gone)
      SDL_Event ev{};
      ev.type = SDL_EVENT_USER;
      SDL_PushEvent(&ev);
    };
    std::string err;
    if (server.Start(std::filesystem::current_path(), &err)) bdg::LogInfo("live link: 127.0.0.1:{} (.cache/editor.json, bdg mcp)", server.Port());
    else bdg::LogWarn("live link: {}", err);
  }
  if (!server.Running() || !e->model) return;
  server.Serve([e](const std::vector<std::string>& cli) {
    if (e->play.Playing())
      return std::string(R"({"ok":false,"exit":1,"command":"live","output":[],"error":{"code":"playing","message":"에디터가 Play 중: Stop한 뒤 다시"}})");
    std::string out, err;
    bdg::EditorModel& m = *e->model;
    bdg::RunCliLive(cli, m.scene, m.bus, m.sceneName, m.scenePath, out, err, std::filesystem::current_path());
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
  });
}
BDG_EDITOR_SERVICE(TickLiveLink)

// Scripted check of the live link (BDG_MCP_LIVE_TEST=1, --frames 90): a client thread does what `bdg mcp` does —
// reads .cache/editor.json, renames the first object (set), a dry run, a view — while the editor keeps drawing; then
// the rename is in the open scene, one Ctrl+Z restores it, the dry run changed nothing, the view saw the new name.
void InjectMcpLiveTest(bdg_engine* e, int frame, float) {
  static std::thread client;
  static std::atomic<bool> done{false};
  static std::string answers[3];
  static std::string id, oldName;
  static bool checked = false;
  bdg::EditorModel* m = e->model.get();
  if (!m || checked) return;
  if (frame == 3 && !client.joinable()) {
    if (m->scene.Roots().empty()) { bdg::LogError("mcp live test: empty scene"); checked = true; return; }
    id = m->scene.Roots()[0];
    oldName = m->scene.Find(id)->name;
    client = std::thread([] {
      const std::filesystem::path root = std::filesystem::current_path();
      answers[0] = bdg::live::Forward(root, std::format(R"({{"cli":["set","{}","name=LiveRenamed"]}})", id));
      answers[1] = bdg::live::Forward(root, std::format(R"({{"cli":["set","{}","name=DryOnly","--dry-run"]}})", id));
      answers[2] = bdg::live::Forward(root, R"({"cli":["view"]})");
      done = true;
    });
  }
  if (!done) return;
  client.join();
  checked = true;
  const bdg::SceneObject* o = m->scene.Find(id);
  std::error_code ec;
  const bool file = std::filesystem::exists(std::filesystem::current_path() / ".cache" / "editor.json", ec);
  const bool set = answers[0].find(R"("ok":true)") != std::string::npos && o && o->name == "LiveRenamed" && m->Dirty();
  const bool dry = answers[1].find(R"("ok":true)") != std::string::npos && answers[1].find("DryOnly") != std::string::npos && o && o->name == "LiveRenamed";
  const bool view = answers[2].find("LiveRenamed") != std::string::npos;
  std::string err;
  const bool undo = m->bus.Undo(&err) && m->scene.Find(id) && m->scene.Find(id)->name == oldName;
  if (!set || !dry || !view) bdg::LogError("mcp live test answers: {} | {} | {}", answers[0], answers[1], answers[2].substr(0, 300));
  bdg::LogInfo("mcp live test: file={} set={} dry={} view={} undo={}", file ? 1 : 0, set ? 1 : 0, dry ? 1 : 0, view ? 1 : 0, undo ? 1 : 0);
  e->quitNow = true;
}
BDG_EDITOR_TEST("BDG_MCP_LIVE_TEST", InjectMcpLiveTest, nullptr)

// Scripted check of UI review B1 (BDG_CREATE_TEST=1, --frames 40): making objects and adding components with real
// clicks. The Hierarchy "+" opens the make menu, "큐브" adds a Cube (selected, one undo step); a right-click on its row
// -> "자식 만들기…" -> "점광" adds a Point Light under it; the Inspector's "+ Add Component" opens the list, typing
// "rigid" narrows it and Enter adds a Rigidbody; a right-click on the Hierarchy's empty space -> "UI 텍스트" adds a
// Text under a new Canvas (one undo step takes both away); Ctrl+Shift+N adds an empty GameObject at the top level.
namespace createtest {
std::string plus = "-", child = "-", addcomp = "-", uiText = "-", shortcut = "-", undo = "-", hints = "-";
std::string cube, light;
size_t roots0 = 0;
}
void InjectCreateTest(bdg_engine* e, int frame, float scale) {
  using namespace createtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  auto at = [&](T type, float x, float y, int button) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto clickAt = [&](float x, float y, int button = 1) { at(T::MouseMove, x, y, 0); at(T::MouseDown, x, y, button); at(T::MouseUp, x, y, button); };
  auto clickWidget = [&](const std::string& id, int button = 1) {
    bdg::Widget* w = ui.Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("create test: {} is not on screen", id); return; }
    clickAt(w->x + w->w * 0.5f, w->y + w->h * 0.5f, button);
  };
  auto clickItem = [&](const std::string& label) { // a real click on the open menu's item
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label == label) {
        float x, y, w, h;
        if (ui.MenuItemRect(i, x, y, w, h)) { clickAt(x + w * 0.5f, y + h * 0.5f); return; }
      }
    bdg::LogError("create test: no menu item {} (menu open: {})", label, ui.MenuOpen() ? 1 : 0);
  };
  auto byName = [&](const std::string& name, const std::string& parent) {
    const std::vector<std::string>& ids = parent.empty() ? m->scene.Roots() : m->scene.Find(parent)->children;
    for (const std::string& id : ids)
      if (m->scene.Find(id)->name == name) return id;
    return std::string();
  };
  if (frame == 3) { roots0 = m->scene.Roots().size(); m->SetSelection({}); }
  if (frame == 5) clickWidget("h.create");
  if (frame == 7) {
    if (!ui.MenuOpen()) bdg::LogError("create test: + did not open a menu");
    clickItem("큐브");
  }
  if (frame == 9) {
    cube = m->Selected();
    bdg::SceneObject* o = m->scene.Find(cube);
    bdg::Component* c = o ? o->Find("MeshRenderer") : nullptr;
    std::string mesh;
    if (c) bdg::Registry::Get(c->data, *c->type, "mesh", mesh);
    plus = o && o->name == "Cube" && mesh == "\"Cube\"" && m->scene.Roots().size() == roots0 + 1 ? "1" : "0(" + mesh + ")";
    clickWidget("h." + cube, 3); // right-click: the row's menu
  }
  if (frame == 11) {
    bool dup = false, del = false; // the menu shows the keys next to the actions
    for (const auto& it : ui.Menu()) { dup = dup || (it.label == "복제" && it.keys == "Ctrl+D"); del = del || (it.label == "삭제" && it.keys == "Delete"); }
    hints = dup && del ? "1" : "0";
    clickItem("자식 만들기…");
  }
  if (frame == 13) clickItem("점광");
  if (frame == 15) {
    light = byName("Point Light", cube);
    bdg::SceneObject* o = m->scene.Find(light);
    child = o && o->Find("Light") && m->Selected() == light ? "1" : "0";
    clickWidget("insp.add");
  }
  if (frame == 17) {
    bdg::InputEvent t{T::Text};
    t.text = "rigid";
    e->window.InjectEvent(t);
  }
  if (frame == 19) {
    bdg::InputEvent k{T::KeyDown};
    k.key = bdg::Key::Enter;
    e->window.InjectEvent(k);
  }
  if (frame == 21) {
    bdg::SceneObject* o = m->scene.Find(light);
    addcomp = o && o->Find("Rigidbody") && !ui.MenuOpen() ? "1" : "0";
    if (bdg::Widget* h = ui.Find("hierarchy")) clickAt(h->x + h->w * 0.5f, h->y + h->h - 20, 3); // the empty space below the rows
  }
  if (frame == 23) clickItem("UI 텍스트");
  if (frame == 25) {
    const std::string text = m->Selected();
    bdg::SceneObject* o = m->scene.Find(text);
    bdg::SceneObject* p = o && !o->parent.empty() ? m->scene.Find(o->parent) : nullptr;
    uiText = o && o->Find("UIElement") && p && p->Find("UICanvas") ? "1" : "0";
    bdg::InputEvent k{T::KeyDown}; // Ctrl+Shift+N: an empty object at the top level
    k.key = bdg::Key::N;
    k.ctrl = k.shift = true;
    e->window.InjectEvent(k);
  }
  if (frame == 27) {
    bdg::SceneObject* o = m->scene.Find(m->Selected());
    shortcut = o && o->name == "GameObject" && o->parent.empty() && o->components.size() == 1 ? "1" : "0";
    std::string err; // undo: the GameObject, then the Text and its new Canvas together, then the Rigidbody
    const size_t roots = m->scene.Roots().size();
    bool ok = m->bus.Undo(&err) && m->scene.Roots().size() == roots - 1;
    ok = ok && m->bus.Undo(&err) && m->scene.Roots().size() == roots - 2 && byName("Canvas", "").empty();
    ok = ok && m->bus.Undo(&err) && m->scene.Find(light) && !m->scene.Find(light)->Find("Rigidbody");
    undo = ok ? "1" : "0(" + err + ")";
    bdg::LogInfo("create test: plus={} child={} hints={} addcomp={} ui={} shortcut={} undo={}", plus, child, hints, addcomp, uiText, shortcut, undo);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_CREATE_TEST", InjectCreateTest, nullptr)

// Scripted check of UI review B12 / U12 (BDG_LANG_TEST=1, --frames 30): engine terms stay English, the rest is Korean.
// The Light's Intensity field and the Light card keep their English names; a real hover shows the Korean name as the
// tooltip's first line (design-system/project/editor.ko.json); no button in the Inspector, the Project bar or the
// Project Settings head mixes Korean with English other than an engine term (a component name); "+ 컴포넌트 추가"
// opens the list, typing the Korean name "강체" finds Rigidbody and Enter adds it.
#include "UI/EditorNames.h"
namespace langtest {
std::string names = "-", tooltip = "-", card = "-", mixed = "-", search = "-", bad;
}
void InjectLangTest(bdg_engine* e, int frame, float scale) {
  using namespace langtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  auto center = [&](bdg::Widget* w, float& x, float& y) {
    if (!w || w->hidden || w->w <= 0) return false;
    x = (w->x + w->w * 0.5f) * scale;
    y = (w->y + w->h * 0.5f) * scale;
    return true;
  };
  const std::string light = [&] { // the sample's first Light
    for (const std::string& r : m->scene.Roots())
      if (bdg::SceneObject* o = m->scene.Find(r); o && o->Find("Light")) return r;
    return std::string();
  }();
  if (frame == 2) m->Select(light);
  if (frame == 5) {
    bdg::Widget* f = ui.Find("f.Light.intensity");
    bdg::Widget* c = ui.Find("c.Light");
    names = f && f->text == "Intensity" && c && c->text == "Light" ? "1" : "0";
    float x, y;
    if (center(f, x, y)) e->window.InjectEvent({T::MouseMove, x, y}); // a real hover
  }
  if (frame == 8) {
    bdg::Widget* f = ui.Find("f.Light.intensity");
    const std::string first = f ? f->tooltip.substr(0, f->tooltip.find('\n')) : std::string(); // the tooltip's first line
    tooltip = f && f->hovered && first == "강도" ? "1" : std::format("0(hovered {} '{}')", f && f->hovered ? 1 : 0, first);
    bdg::Widget* c = ui.Find("c.Light");
    card = c && c->tooltip == "라이트" ? "1" : "0";
    // buttons: Korean, or English engine terms, never both in one label (a component name may sit in a Korean label)
    std::vector<std::string> terms;
    for (const bdg::TypeInfo* t : bdg::Registry::Instance().Types()) terms.push_back(t->name);
    auto hangul = [](const std::string& s) { // U+AC00..U+D7A3 in UTF-8: EA B0 80 .. ED 9E A3
      for (size_t i = 0; i + 2 < s.size(); ++i)
        if ((unsigned char)s[i] >= 0xEA && (unsigned char)s[i] <= 0xED && ((unsigned char)s[i + 1] & 0xC0) == 0x80) return true;
      return false;
    };
    auto latinWords = [&](std::string s) { // English words left after removing engine terms
      for (const std::string& t : terms)
        for (size_t at = s.find(t); at != std::string::npos; at = s.find(t)) s.erase(at, t.size());
      int letters = 0;
      for (char ch : s) letters += std::isalpha((unsigned char)ch) ? 1 : 0;
      return letters >= 2;
    };
    std::function<void(bdg::Widget&)> walk = [&](bdg::Widget& w) {
      if (w.hidden) return;
      if (w.kind == bdg::WidgetKind::Button && hangul(w.text) && latinWords(w.text)) bad += (bad.empty() ? "" : " | ") + w.text;
      for (auto& ch : w.children) walk(*ch);
    };
    for (const char* panel : {"inspector", "project", "settings"})
      if (bdg::Widget* p = ui.Find(panel)) walk(*p);
    mixed = bad.empty() ? "1" : "0(" + bad + ")";
    float x, y;
    if (center(ui.Find("insp.add"), x, y)) {
      e->window.InjectEvent({T::MouseMove, x, y});
      e->window.InjectEvent({T::MouseDown, x, y, 1});
      e->window.InjectEvent({T::MouseUp, x, y, 1});
    }
  }
  if (frame == 10) {
    bdg::InputEvent t{T::Text};
    t.text = "강체";
    e->window.InjectEvent(t);
  }
  if (frame == 12) {
    const auto& items = ui.Menu();
    const bool first = !items.empty() && items[0].label == "Rigidbody";
    bdg::InputEvent k{T::KeyDown};
    k.key = bdg::Key::Enter;
    e->window.InjectEvent(k);
    search = first ? "1" : "0(" + (items.empty() ? std::string("no menu") : items[0].label) + ")";
  }
  if (frame == 14) {
    bdg::SceneObject* o = m->scene.Find(light);
    if (search == "1") search = o && o->Find("Rigidbody") ? "1" : "0(not added)";
    bdg::LogInfo("lang test: names={} tooltip={} card={} mixed={} search={}", names, tooltip, card, mixed, search);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_LANG_TEST", InjectLangTest, nullptr)

// Scripted check of UI review B8 (BDG_SEARCH_TEST=1 with BDG_ASSETS = a copy of Assets/Icons in an Icons folder, --frames
// 60): real clicks and typing in the four search boxes. Hierarchy: "main cam" leaves Main Camera, "t:Light" only the
// lights, empty brings the tree back. Inspector (Sun): the Korean "강도" leaves Light's Intensity. Project (at the
// Assets root): "light" finds the icons in Icons/ (every folder), "t:texture camera" narrows to comp-camera.png; the
// ⋯ menu switches tiles / list. Project Settings: "중력" opens the physics card on its gravity rows, hides the rest.
namespace searchtest {
std::string hier = "-", types = "-", back = "-", insp = "-", proj = "-", kind = "-", more = "-", settings = "-";
bool tiles0 = false;
}
void InjectSearchTest(bdg_engine* e, int frame, float scale) {
  using namespace searchtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  auto clickAt = [&](float x, float y) {
    e->window.InjectEvent({T::MouseMove, x * scale, y * scale});
    e->window.InjectEvent({T::MouseDown, x * scale, y * scale, 1});
    e->window.InjectEvent({T::MouseUp, x * scale, y * scale, 1});
  };
  auto click = [&](const char* id) {
    bdg::Widget* w = ui.Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("search test: {} is not on screen", id); return; }
    clickAt(w->x + w->w * 0.5f, w->y + w->h * 0.5f);
  };
  auto type = [&](const std::string& text) { // select all, then type (an empty text clears)
    bdg::InputEvent a{T::KeyDown};
    a.key = bdg::Key::A;
    a.ctrl = true;
    e->window.InjectEvent(a);
    if (text.empty()) {
      bdg::InputEvent b{T::KeyDown};
      b.key = bdg::Key::Backspace;
      e->window.InjectEvent(b);
    } else {
      bdg::InputEvent t{T::Text};
      t.text = text;
      e->window.InjectEvent(t);
    }
  };
  auto rows = [&] { // the object ids the Hierarchy lists
    std::vector<std::string> ids;
    if (bdg::Widget* h = ui.Find("hierarchy"))
      for (auto& c : h->children)
        if (c->kind == bdg::WidgetKind::ListRow && c->id.rfind("h.", 0) == 0 && c->id != "h.scene") ids.push_back(c->id.substr(2));
    return ids;
  };
  if (frame == 2)
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("project");
  const auto showPanel = [&](const char* id) { if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel(id); }; // a narrow window stacks the Hierarchy and Details as tabs: pick the tab first
  if (frame == 3) showPanel("hierarchy");
  if (frame == 4) click("h.search");
  if (frame == 6) type("main cam");
  if (frame == 9) {
    const auto ids = rows();
    hier = ids.size() == 1 && m->scene.Find(ids[0]) && m->scene.Find(ids[0])->name == "Main Camera" ? "1" : std::format("0({} rows)", ids.size());
    type("t:Light");
  }
  if (frame == 12) {
    const auto ids = rows();
    bool lights = ids.size() >= 2;
    for (const std::string& id : ids) lights = lights && m->scene.Find(id) && m->scene.Find(id)->Find("Light");
    types = lights ? "1" : std::format("0({} rows)", ids.size());
    type("");
  }
  if (frame == 15) {
    back = rows().size() >= 8 ? "1" : std::format("0({} rows)", rows().size());
    std::string sun;
    for (const std::string& r : m->scene.Roots())
      if (m->scene.Find(r)->name == "Sun") sun = r;
    click(("h." + sun).c_str());
  }
  if (frame == 17) showPanel("inspector");
  if (frame == 18) click("insp.search");
  if (frame == 20) type("강도");
  if (frame == 23) {
    insp = ui.Find("f.Light.intensity") && !ui.Find("f.Light.color") && !ui.Find("f.Transform.position") ? "1" : "0";
    click("p.search");
  }
  if (frame == 25) type("light");
  if (frame == 28) {
    proj = ui.Find("p.item.Icons/comp-light.png") && ui.Find("p.item.Icons/comp-light-probe.png") && !ui.Find("p.item.Icons/comp-camera.png") &&
                   !ui.Find("p.item.Icons") ? "1" : "0";
    type("t:texture camera");
  }
  if (frame == 31) {
    kind = ui.Find("p.item.Icons/comp-camera.png") && !ui.Find("p.item.Icons/comp-light.png") ? "1" : "0";
    tiles0 = m->projectTiles;
    click("p.more");
  }
  if (frame == 33) { // the ⋯ menu: tiles / list
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label == "목록으로 보기" || items[i].label == "타일로 보기") {
        float x, y, w, h;
        if (ui.MenuItemRect(i, x, y, w, h)) clickAt(x + w * 0.5f, y + h * 0.5f);
      }
  }
  if (frame == 36) {
    more = m->projectTiles != tiles0 ? "1" : "0";
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("settings");
  }
  if (frame == 38) click("ps.search");
  if (frame == 40) type("중력");
  if (frame == 43) {
    bdg::Widget* physics = ui.Find("ps.physics");
    bdg::Widget* gravity = ui.Find("ps.physics.gravity");
    bdg::Widget* fixed = ui.Find("ps.physics.fixedTimestep");
    bdg::Widget* desc = ui.Find("ps.description");
    settings = physics && !physics->hidden && !physics->collapsed && gravity && !gravity->hidden && fixed && fixed->hidden && desc && desc->hidden ? "1" : "0";
    bdg::LogInfo("search test: hierarchy={} types={} back={} inspector={} project={} kind={} more={} settings={}", hier, types, back, insp, proj, kind,
                 more, settings);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_SEARCH_TEST", InjectSearchTest, nullptr)

// Scripted check of UI review B6 (BDG_STATES_TEST=1, --frames 40): widget states with the real mouse and keys, on the
// Sun's Inspector. "+ 컴포넌트 추가" under the mouse takes raise-hover, held down raise-press; Project Settings' Save (nothing
// unsaved) is greyed (fg-faint) and a click on it does nothing (no undo step, no focus); a click
// on Intensity focuses it with the ring; Tab never lands on the greyed button; an on toggle (Cast Shadows) has the
// selection track, not the accent; a range's fill is neutral until it is focused (then the accent); Project Settings'
// Save is not the primary (accent) button while nothing is unsaved.
namespace statestest {
std::string hover = "-", press = "-", disabled = "-", ring = "-", tab = "-", toggle = "-", slider = "-", save = "-";
size_t depth0 = 0;
}
void InjectStatesTest(bdg_engine* e, int frame, float scale) {
  using namespace statestest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  const bdg::Theme& th = e->theme;
  auto same = [](bdg::Color a, bdg::Color b) { return std::abs(a.r - b.r) < 0.01f && std::abs(a.g - b.g) < 0.01f && std::abs(a.b - b.b) < 0.01f && std::abs(a.a - b.a) < 0.01f; };
  auto at = [&](const char* id, float& x, float& y) {
    bdg::Widget* w = ui.Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("states test: {} is not on screen", id); return false; }
    x = (w->x + w->w * 0.5f) * scale;
    y = (w->y + w->h * 0.5f) * scale;
    return true;
  };
  float x = 0, y = 0;
  if (frame == 2)
    for (const std::string& r : m->scene.Roots())
      if (m->scene.Find(r)->name == "Sun") m->Select(r);
  if (frame == 5 && at("insp.add", x, y)) e->window.InjectEvent({T::MouseMove, x, y});
  if (frame == 7) {
    bdg::Widget* b = ui.Find("insp.add");
    hover = b && b->hovered && same(ui.ButtonFill(*b), th.C("raise")) ? "1" : "0"; // v0.4: flat until hovered, then the raise fill
    if (at("insp.add", x, y)) e->window.InjectEvent({T::MouseDown, x, y, 1});
  }
  if (frame == 9) {
    bdg::Widget* b = ui.Find("insp.add");
    press = b && b->pressed && same(ui.ButtonFill(*b), th.C("raise-press")) ? "1" : "0";
    if (at("insp.add", x, y)) e->window.InjectEvent({T::MouseUp, x, y, 1}); // opens the list (closed next)
  }
  if (frame == 11) {
    bdg::InputEvent esc{T::KeyDown};
    esc.key = bdg::Key::Escape;
    e->window.InjectEvent(esc); // close the Add Component list
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("settings");
  }
  if (frame == 12) {
    depth0 = m->bus.UndoDepth();
    if (at("ps.save", x, y)) { // greyed (nothing unsaved)
      e->window.InjectEvent({T::MouseMove, x, y});
      e->window.InjectEvent({T::MouseDown, x, y, 1});
      e->window.InjectEvent({T::MouseUp, x, y, 1});
    }
  }
  if (frame == 14) {
    bdg::Widget* b = ui.Find("ps.save");
    disabled = b && b->disabled && m->bus.UndoDepth() == depth0 && ui.Focused() != b && same(ui.ButtonText(*b), th.C("fg-faint")) &&
                       !b->tooltip.empty() ? "1" : "0";
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("inspector");
  }
  if (frame == 15) {
    if (at("f.Light.intensity", x, y)) {
      e->window.InjectEvent({T::MouseDown, x, y, 1});
      e->window.InjectEvent({T::MouseUp, x, y, 1});
    }
  }
  if (frame == 17) {
    bdg::Widget* f = ui.Find("f.Light.intensity");
    ring = f && ui.Focused() == f && ui.FocusRingShown(*f) ? "1" : "0";
    slider = "0(not a range)";
    if (f && f->slider) slider = same(ui.SliderFill(*f), bdg::Color{th.C("focus").r, th.C("focus").g, th.C("focus").b, 0.22f}) ? "focused" : "0(focused)";
    bdg::Widget* t = ui.Find("f.Light.castShadows");
    toggle = t && t->text2 == "true" && same(ui.ToggleTrack(true), th.C("selection")) && !same(ui.ToggleTrack(true), th.C("accent")) ? "1" : "0";
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("settings"); // Tab past the greyed Save
    for (int k = 0; k < 40; ++k) { // Tab through: the greyed button is never focused
      bdg::InputEvent tabKey{T::KeyDown};
      tabKey.key = bdg::Key::Tab;
      e->window.InjectEvent(tabKey);
    }
  }
  static bool landed = false;
  if (frame >= 18 && frame <= 20)
    if (bdg::Widget* b = ui.Find("ps.save"); b && ui.Focused() == b) landed = true;
  if (frame == 21) {
    tab = !landed ? "1" : "0";
    bdg::Widget* f = ui.Find("f.Light.intensity");
    if (slider == "focused") // focus elsewhere: the fill goes back to neutral
      slider = f && ui.Focused() != f && same(ui.SliderFill(*f), bdg::Color{th.C("fg-faint").r, th.C("fg-faint").g, th.C("fg-faint").b, 0.35f}) ? "1" : "0(idle)";
    bdg::Widget* s = ui.Find("ps.save");
    save = s && !s->primary && s->disabled ? "1" : "0";
    bdg::LogInfo("states test: hover={} press={} disabled={} ring={} tab={} toggle={} slider={} save={}", hover, press, disabled, ring, tab, toggle, slider,
                 save);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_STATES_TEST", InjectStatesTest, nullptr)

// Scripted check of UI review B7 + B15 (BDG_COMPMENU_TEST=1, --frames 50): the component card's ⋯ menu with real clicks
// (copy the Sun's Light, paste it on the Lantern's, Ctrl+Z, a right-click on the header opens the same menu, back to
// defaults, remove; undo brings it back); names keep acronyms ("FOV", "UI Element"); a colour shows as #RRGGBB and a
// typed "#FF0000" is red; a UI Button shows its kind's fields (text yes, placeholder / spacing no) and no Transform
// card; as a Panel it gets the layout field.
namespace compmenutest {
std::string menu = "-", copy = "-", paste = "-", undo = "-", right = "-", reset = "-", removed = "-", names = "-", hex = "-", uikind = "-", uinot3d = "-";
std::string sun, lantern, light0, uiButton;
size_t depth0 = 0;
}
void InjectCompMenuTest(bdg_engine* e, int frame, float scale) {
  using namespace compmenutest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  auto clickAt = [&](float x, float y, int mouseButton = 1) {
    e->window.InjectEvent({T::MouseMove, x * scale, y * scale});
    e->window.InjectEvent({T::MouseDown, x * scale, y * scale, mouseButton});
    e->window.InjectEvent({T::MouseUp, x * scale, y * scale, mouseButton});
  };
  auto dots = [&](const char* card) { // the card's ⋯ uiButton
    bdg::Widget* c = ui.Find(card);
    if (!c || c->hidden || c->w <= 0) { bdg::LogError("compmenu test: {} is not on screen", card); return; }
    float x, y, w, h;
    bdg::UIContext::CardMenuBox(*c, x, y, w, h);
    clickAt(x + w * 0.5f, y + h * 0.5f);
  };
  auto item = [&](const std::string& label) {
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label == label) {
        float x, y, w, h;
        if (ui.MenuItemRect(i, x, y, w, h)) { clickAt(x + w * 0.5f, y + h * 0.5f); return items[i].enabled; }
      }
    bdg::LogError("compmenu test: no menu item {}", label);
    return false;
  };
  auto light = [&](const std::string& id) {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("Light") : nullptr;
    std::string v;
    if (c) {
      bdg::ValueType vt;
      vt.type = bdg::FieldType::Struct;
      vt.structType = c->type;
      v = bdg::Registry::ToJson(c->data, vt);
    }
    return v;
  };
  if (frame == 2) {
    for (const std::string& r : m->scene.Roots()) {
      if (m->scene.Find(r)->name == "Sun") sun = r;
      if (m->scene.Find(r)->name == "Lantern Light") lantern = r;
    }
    m->Select(sun);
  }
  if (frame == 4) dots("c.Light");
  if (frame == 6) {
    bool pasteGrey = false;
    for (const auto& it : ui.Menu()) pasteGrey = pasteGrey || (it.label == "값 붙여넣기" && !it.enabled);
    menu = ui.MenuOpen() && pasteGrey ? "1" : "0";
    item("값 복사");
  }
  if (frame == 8) { copy = light(sun).empty() ? "0" : "1"; m->Select(lantern); light0 = light(lantern); }
  if (frame == 10) dots("c.Light");
  if (frame == 12) { depth0 = m->bus.UndoDepth(); paste = item("값 붙여넣기") ? "1" : "0(greyed)"; }
  if (frame == 14) {
    paste = paste == "1" && light(lantern) == light(sun) && m->bus.UndoDepth() == depth0 + 1 ? "1" : "0";
    bdg::InputEvent z{T::KeyDown};
    z.key = bdg::Key::Z;
    z.ctrl = true;
    e->window.InjectEvent(z);
  }
  if (frame == 16) {
    undo = light(lantern) == light0 ? "1" : "0";
    if (bdg::Widget* c = ui.Find("c.Light")) clickAt(c->x + 60, c->y + 16, 3); // right-click on the header's title
  }
  if (frame == 18) {
    right = ui.MenuOpen() ? "1" : "0";
    item("기본값으로");
  }
  if (frame == 20) {
    float intensity = -1;
    if (bdg::SceneObject* o = m->scene.Find(lantern); o && o->Find("Light")) intensity = static_cast<const bdg::Light*>(o->Find("Light")->data)->intensity;
    reset = intensity == 1.f ? "1" : std::format("0({})", intensity);
    dots("c.Light");
  }
  if (frame == 22) item("컴포넌트 제거");
  if (frame == 24) {
    const bool gone = !m->scene.Find(lantern)->Find("Light");
    std::string err;
    m->bus.Undo(&err);
    removed = gone && m->scene.Find(lantern)->Find("Light") ? "1" : "0";
    for (const std::string& r : m->scene.Roots())
      if (m->scene.Find(r)->name == "Main Camera") m->Select(r);
  }
  if (frame == 26) {
    bdg::Widget* fov = ui.Find("f.Camera.fov");
    names = fov && fov->text == "FOV" ? "1" : std::format("0({})", fov ? fov->text : "-");
    m->Select(sun);
  }
  if (frame == 28) {
    bdg::Widget* col = ui.Find("f.Light.color");
    const bool shown = col && !col->text2.empty() && col->text2[0] == '#';
    if (col) { // type a colour
      ui.Focus(col);
      bdg::InputEvent a{T::KeyDown};
      a.key = bdg::Key::A;
      a.ctrl = true;
      e->window.InjectEvent(a);
      bdg::InputEvent t{T::Text};
      t.text = "#FF0000";
      e->window.InjectEvent(t);
      bdg::InputEvent en{T::KeyDown};
      en.key = bdg::Key::Enter;
      e->window.InjectEvent(en);
    }
    hex = shown ? "shown" : std::format("0({})", col ? col->text2 : "-");
  }
  if (frame == 30) {
    const bdg::Light* l = static_cast<const bdg::Light*>(m->scene.Find(sun)->Find("Light")->data);
    if (hex == "shown") hex = l->color.r == 1 && l->color.g == 0 && l->color.b == 0 ? "1" : "0(typed)";
    uiButton = m->CreateObject("ui.button");
  }
  if (frame == 33) {
    uikind = ui.Find("f.UIElement.text") && !ui.Find("f.UIElement.placeholder") && !ui.Find("f.UIElement.spacing") && !ui.Find("f.UIElement.layout") ? "kind"
                                                                                                                                                       : "0(button)";
    bdg::Widget* card = ui.Find("c.UIElement");
    uinot3d = !ui.Find("c.Transform") && card && card->text == "UI Element" ? "1" : "0";
    bdg::Command c;
    c.name = "set";
    c.target = uiButton;
    c.args = R"({"path":"UIElement.kind","value":"Panel"})";
    m->bus.Execute(c);
  }
  if (frame == 36) {
    if (uikind == "kind") uikind = ui.Find("f.UIElement.layout") && !ui.Find("f.UIElement.spacing") && !ui.Find("f.UIElement.text") ? "1" : "0(panel)";
    bdg::LogInfo("compmenu test: menu={} copy={} paste={} undo={} right={} reset={} removed={} names={} hex={} uikind={} uinot3d={}", menu, copy, paste, undo,
                 right, reset, removed, names, hex, uikind, uinot3d);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_COMPMENU_TEST", InjectCompMenuTest, nullptr)

// Scripted check of the graph editor (queue 5-2; BDG_GRAPH_TEST=1 with BDG_ASSETS=<a project's Assets>, --frames 130):
// the "Graph" workspace tab, "새 그래프 만들기" from the file menu, right-click -> search "Health.Dam" -> Enter adds a
// node, an Expr node the same way, a wire dragged from the Update event's exec dot to the node and from the Expr's
// value dot to its "amount" pin, a typed input ("3 + 4"), undo / redo through the command bus, a box select, a drag
// move, the wheel zoom, a bad node (shown red, the rest fine), Save, then Play: a GraphBehaviour with that file damages
// the object's Health every frame; stopping Play brings the health back.
#include "Graph/GraphComponents.h"
namespace graphtest {
std::string open = "-", add = "-", wire = "-", edit = "-", undo = "-", select = "-", move = "-", zoom = "-", bad = "-", save = "-", play = "-";
std::string lanes = "-", hover = "-", boolmenu = "-", symbol = "-", gt = "-";
int healthMin2 = 100;
std::string gtId;
float zoom0 = 1;
double moveX0 = 0;
int healthMin = 100;
} // namespace graphtest
void InjectGraphTest(bdg_engine* e, int frame, float scale) {
  using namespace graphtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  bdg::GraphEditor& g = e->graphEditor;
  g.SetListOpen(false); // the 5-2 check clicks fixed places on the canvas; the node list has its own check (graphbuild)
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y, int button = 1) {
    at(T::MouseMove, x, y);
    at(T::MouseDown, x, y, button);
    at(T::MouseUp, x, y, button);
  };
  auto drag = [&](float x0, float y0, float x1, float y1) {
    at(T::MouseMove, x0, y0);
    at(T::MouseDown, x0, y0, 1);
    for (int i = 1; i <= 4; ++i) at(T::MouseMove, x0 + (x1 - x0) * (float)i / 4, y0 + (y1 - y0) * (float)i / 4);
    at(T::MouseUp, x1, y1, 1);
  };
  auto key = [&](bdg::Key k) {
    bdg::InputEvent ev{T::KeyDown};
    ev.key = k;
    e->window.InjectEvent(ev);
  };
  auto text = [&](const char* s) {
    bdg::InputEvent ev{T::Text};
    ev.text = s;
    e->window.InjectEvent(ev);
  };
  bdg::Widget* scene = ui.Find("scene");
  if (!scene) return;
  const float vx = scene->x, vy = scene->y + 30; // below the graph toolbar
  auto doc = [&]() { return g.Doc(); };
  auto node = [&](const char* id) -> const bdg::GraphNode* { return doc() ? doc()->graph->Find(id) : nullptr; };
  float x = 0, y = 0, w = 0, h = 0, x2 = 0, y2 = 0;
  if (frame == 3) {
    if (bdg::Widget* tabs = ui.Find("ws.tabs")) tabs->selectedIndex = 1;
  }
  if (frame == 6 && g.ControlCenter("file", x, y)) click(x, y);
  if (frame == 8) {
    bool found = false;
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label == "새 그래프 만들기" && ui.MenuItemRect(i, x, y, w, h)) {
        click(x + w * 0.5f, y + h * 0.5f);
        found = true;
      }
    if (!found) bdg::LogError("graph test: no file menu (open {})", ui.MenuOpen() ? 1 : 0);
  }
  if (frame == 10) {
    open = g.DocKey() == "NewGraph.graph" && node("update") && node("update")->hasPos ? "1" : "0";
    zoom0 = g.zoom;
    click(vx + 420, vy + 40, 3); // right-click the empty canvas: the node list
  }
  if (frame == 12) {
    text("Health.Dam");
    key(bdg::Key::Enter);
  }
  if (frame == 14) click(vx + 120, vy + 220, 3);
  if (frame == 16) {
    text("Expr");
    key(bdg::Key::Enter);
  }
  if (frame == 19) {
    const bdg::GraphNode* a = node("damage");
    const bdg::GraphNode* b = node("expr");
    add = a && a->op == "Health.Damage" && a->error.empty() && b && b->op == "Expr" && g.VisibleNodes() == 3 ? "1" : "0";
    if (g.PinPos("update", "then", "exec-out", x, y) && g.PinPos("damage", "", "exec-in", x2, y2)) drag(x, y, x2, y2);
    else bdg::LogError("graph test: no exec pins");
  }
  if (frame == 21) {
    if (g.PinPos("expr", "v", "out", x, y) && g.PinPos("damage", "amount", "in", x2, y2)) drag(x, y, x2, y2);
    else bdg::LogError("graph test: no value pins");
  }
  if (frame == 23 && g.FieldPos("expr", "v", x, y)) click(x, y);
  if (frame == 25) {
    key(bdg::Key::Backspace);
    text("3 + 4");
    key(bdg::Key::Enter);
  }
  if (frame == 28) {
    const bdg::GraphNode* d2 = node("damage");
    wire = d2 && d2->after == "update" && d2->Input("amount") && d2->Input("amount")->text == "expr" && g.WireCount() == 2 ? "1" : std::format("0(wires {})", g.WireCount());
    edit = node("expr") && node("expr")->Input("v") && node("expr")->Input("v")->text == "3 + 4" && !g.Editing() ? "1" : "0";
    std::string err; // the edit, then the wire, one undo step each; redo brings them back
    bool ok = node("expr") && node("damage") && m->bus.Undo(&err) && node("expr")->Input("v")->text == "0";
    ok = ok && m->bus.Undo(&err) && node("damage")->Input("amount") && node("damage")->Input("amount")->text == "0";
    ok = ok && m->bus.Redo(&err) && m->bus.Redo(&err) && node("expr")->Input("v")->text == "3 + 4" && node("damage")->Input("amount")->text == "expr";
    undo = ok ? "1" : "0(" + err + ")";
  }
  if (frame == 31) drag(vx + 4, vy + 4, scene->x + scene->w - 6, scene->y + scene->h - 6); // box select over everything
  if (frame == 34) {
    select = g.Selected().size() == 3 ? "1" : "0(" + std::to_string(g.Selected().size()) + ")";
    click(vx + 4, vy + scene->h - 60); // an empty spot: the selection goes
  }
  if (frame == 36 && g.NodeRect("damage", x, y, w, h)) {
    moveX0 = node("damage") ? node("damage")->x : 0;
    drag(x + 40, y + 10, x + 80, y + 30);
  }
  if (frame == 39) {
    const double dx = node("damage") ? node("damage")->x - moveX0 : 0;
    move = node("damage") && dx > 30 && dx < 50 && node("damage")->hasPos ? "1" : "0(" + std::to_string(dx) + ")";
    at(T::MouseMove, vx + 300, vy + 200);
    bdg::InputEvent wheel{T::Wheel, (vx + 300) * scale, (vy + 200) * scale};
    wheel.wheel = 3;
    e->window.InjectEvent(wheel);
  }
  if (frame == 42) {
    zoom = g.zoom > zoom0 * 1.2f && g.zoom < 2.5f ? "1" : std::format("0({} -> {})", zoom0, g.zoom);
    if (!doc()) return;
    std::string err; // a node that does not check out: red, the others are fine
    m->bus.Execute(bdg::GraphDocs::Edit(g.DocKey(), "broken", R"({"id":"broken","op":"No.Such.Op","after":"update"})"), &err);
  }
  if (frame == 44) {
    bad = g.ErrorNodes() == 1 && node("broken") && !node("broken")->error.empty() && node("damage") && node("damage")->error.empty() ? "1" : "0";
    if (g.ControlCenter("save", x, y)) click(x, y);
  }
  if (frame == 48) {
    std::string content;
    save = !g.Dirty() && bdg::ReadTextU8(m->assets->Root() + "/NewGraph.graph", content) && content.find("\"op\":\"Health.Damage\"") != std::string::npos &&
                   content.find("No.Such.Op") != std::string::npos
               ? "1"
               : "0";
    m->scene.Create("graphhero", "GraphHero", "");
    m->scene.AddComponent("graphhero", bdg::Health::StaticType());
    static_cast<bdg::GraphBehaviour*>(m->scene.AddComponent("graphhero", bdg::GraphBehaviour::StaticType()))->graph = "NewGraph.graph";
    TogglePlay(e);
  }
  if (frame > 48 && frame < 100) {
    if (bdg::SceneObject* o = m->scene.Find("graphhero"))
      if (const bdg::Component* c = o->Find("Health")) healthMin = std::min(healthMin, static_cast<const bdg::Health*>(c->data)->current);
  }
  if (frame == 100 && e->play.Playing()) TogglePlay(e);
  if (frame == 104) {
    bdg::SceneObject* o = m->scene.Find("graphhero");
    const bdg::Component* c = o ? o->Find("Health") : nullptr;
    const bool back = !c || static_cast<const bdg::Health*>(c->data)->current == 100; // the edited world is back
    play = healthMin < 100 && back && !e->play.Playing() ? "1" : std::format("0(min {} back {})", healthMin, back ? 1 : 0);
  }
  // ---- round two: operator nodes, wire lanes, hover ----
  if (frame == 106 && doc()) { // a Branch between the event and the damage, its condition not wired yet; the bad node goes
    bdg::GraphNode br;
    br.id = "br";
    br.op = "Branch";
    br.after = "update";
    bdg::GraphNodeIn cond;
    cond.pin = "cond";
    cond.text = "true";
    br.in.push_back(cond);
    br.next.emplace_back("true", "damage");
    br.x = 230;
    br.y = 20;
    br.hasPos = true;
    bdg::GraphNode dmg = *node("damage");
    dmg.after = "br.true";
    m->bus.BeginGroup("graph test: branch", "ui");
    std::string err;
    m->bus.Execute(bdg::GraphDocs::Edit(g.DocKey(), "broken", ""), &err);
    m->bus.Execute(bdg::GraphDocs::Edit(g.DocKey(), "br", bdg::Graph::NodeLine(br)), &err);
    m->bus.Execute(bdg::GraphDocs::Edit(g.DocKey(), "damage", bdg::Graph::NodeLine(dmg)), &err);
    m->bus.EndGroup();
  }
  if (frame == 108 && g.ControlCenter("fit", x, y)) click(x, y);
  if (frame == 110) { // let go of the empty Branch.cond on the empty canvas: the list holds only things with a true / false output
    if (g.PinPos("br", "cond", "in", x, y)) drag(x, y, scene->x + scene->w * 0.62f, scene->y + scene->h * 0.82f);
    else bdg::LogError("graph test: no Branch.cond pin");
  }
  if (frame == 113) {
    bool others = false, greater = false;
    for (const auto& it : ui.Menu()) {
      others |= it.label.find("Branch") != std::string::npos || it.label.find("Update") != std::string::npos || it.label.find("Log") != std::string::npos; // GX-2: labels carry the Korean name too
      greater |= it.label.find("Greater  >") != std::string::npos;
    }
    boolmenu = ui.MenuOpen() && greater && !others ? "1" : std::format("0(open {} greater {} others {})", ui.MenuOpen() ? 1 : 0, greater ? 1 : 0, others ? 1 : 0);
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label.find("Greater  >") != std::string::npos && items[i].label.find(">=") == std::string::npos && ui.MenuItemRect(i, x, y, w, h)) click(x + w * 0.5f, y + h * 0.5f);
  }
  if (frame == 116) {
    const bdg::GraphNode* b2 = node("br");
    const bdg::GraphNodeIn* c = b2 ? b2->Input("cond") : nullptr;
    const bdg::GraphNode* op = c ? node(c->text.c_str()) : nullptr;
    gtId = c ? c->text : "";
    gt = op && op->op == "Op.>" ? "1" : "0(" + gtId + ")";
    if (op) { // frame > 3
      g.SetInput(*m, gtId, "a", "frame");
      g.SetInput(*m, gtId, "b", "3");
    }
    click(scene->x + scene->w * 0.55f, vy + 20, 3); // the node list, searched by symbol
  }
  if (frame == 118) {
    text(">=");
    key(bdg::Key::Enter);
  }
  if (frame == 121) {
    bool found = false;
    for (const bdg::GraphNode& n : doc()->graph->nodes) found |= n.op == "Op.>=" && n.error.empty();
    symbol = found ? "1" : "0";
    float vxm = 0, mx = 0, my = 0, vxm2 = 0, mx2 = 0, my2 = 0;
    const bool a = g.WireInfo("damage", "", vxm, mx, my), b2 = g.WireInfo("damage", "amount", vxm2, mx2, my2);
    lanes = a && b2 && std::fabs(vxm - vxm2) >= 8.f ? "1" : std::format("0({} {} {})", a ? 1 : 0, b2 ? 1 : 0, std::fabs(vxm - vxm2));
    if (b2) at(T::MouseMove, mx2, my2); // onto the value wire
  }
  if (frame == 124) {
    const std::set<std::string>& hn = g.HoverNodes();
    hover = g.HoverWire() == "expr->damage" && hn.size() == 2 && hn.count("expr") && hn.count("damage") && g.HotWires() == 1 ? "1"
            : std::format("0(wire '{}' nodes {} hot {})", g.HoverWire(), hn.size(), g.HotWires());
    if (g.NodeRect("br", x, y, w, h)) at(T::MouseMove, x + w * 0.5f, y + 6); // the header
  }
  if (frame == 127) {
    if (g.HotWires() != 3 || !g.HoverNodes().empty()) hover += std::format("+node(hot {})", g.HotWires()); // update->br, br->damage, gt->br
    if (g.ControlCenter("save", x, y)) click(x, y);
  }
  if (frame == 131) TogglePlay(e);
  if (frame > 131 && frame < 178) {
    if (bdg::SceneObject* o = m->scene.Find("graphhero"))
      if (const bdg::Component* c = o->Find("Health")) healthMin2 = std::min(healthMin2, static_cast<const bdg::Health*>(c->data)->current);
  }
  if (frame == 178 && e->play.Playing()) TogglePlay(e);
  if (frame == 182) {
    if (gt == "1" && healthMin2 >= 100) gt = std::format("0(health {})", healthMin2); // the `>` node feeding the Branch must let the damage through
    bdg::LogInfo("graph test: open={} add={} wire={} edit={} undo={} select={} move={} zoom={} bad={} save={} play={} lanes={} hover={} bool={} symbol={} gt={}", open, add, wire,
                 edit, undo, select, move, zoom, bad, save, play, lanes, hover, boolmenu, symbol, gt);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_TEST", InjectGraphTest, nullptr)

// BDG_GRAPH_OPEN=<graph asset path> (with BDG_ASSETS): opens the Graph workspace on that file, nothing else (a README screenshot).
void InjectGraphOpen(bdg_engine* e, int frame, float) {
  if (!e->model || !e->editor) return;
  if (frame == 3)
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
  if (frame == 4) {
    const char* path = std::getenv("BDG_GRAPH_OPEN");
    if (path) e->graphEditor.Open(*e->model, path);
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_OPEN", InjectGraphOpen, nullptr)

// Scripted check of Lua scripts (queue 5-3; BDG_LUA_TEST=1 with BDG_ASSETS=<a project's Assets>, --frames 130): a LuaBehaviour
// runs Mover.lua in Play and moves its object along x; the file is edited while playing (it now moves along y); the
// running instance reloads without losing its `counter`; stopping Play brings the object back.
#include "Scripting/LuaComponents.h"
namespace luatest {
std::string moves = "-", reload = "-", state = "-", restored = "-", err = "-";
double x1 = 0;
std::string counter1;
void Write(bdg::EditorModel* m, const std::string& text) {
  std::FILE* f = bdg::OpenU8(m->assets->Root() + "/Mover.lua", "wb");
  if (f) {
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
  }
}
} // namespace luatest
void InjectLuaTest(bdg_engine* e, int frame, float) {
  using namespace luatest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  auto pos = [&]() {
    bdg::SceneObject* o = m->scene.Find("luahero");
    return static_cast<bdg::Transform*>(o->Find("Transform")->data)->position;
  };
  if (frame == 3) {
    Write(m,
          "return Behaviour {\n  counter = 0,\n  Update = function(self, dt)\n    self.counter = self.counter + 1\n"
          "    self.transform.position = self.transform.position + Vector3(dt * 10, 0, 0)\n  end,\n}\n");
    m->scene.Create("luahero", "LuaHero", "");
    m->scene.AddComponent("luahero", bdg::Transform::StaticType());
    static_cast<bdg::LuaBehaviour*>(m->scene.AddComponent("luahero", bdg::LuaBehaviour::StaticType()))->script = "Mover.lua";
  }
  if (frame == 5) {
    e->play.Lua().reloadCheckSeconds = 0; // look at the file every frame: the headless frames are far faster than real time
    TogglePlay(e);
  }
  if (frame == 35) {
    x1 = pos().x;
    counter1 = e->play.Lua().Field("luahero", "counter");
    moves = x1 > 0.01 && !counter1.empty() && counter1 != "0" ? "1" : std::format("0(x {} counter {})", x1, counter1);
    Write(m, "return Behaviour {\n  counter = 0,\n  Update = function(self, dt)\n    self.counter = self.counter + 1\n"
             "    self.transform.position = self.transform.position + Vector3(0, dt * 10, 0)\n  end,\n}\n");
  }
  if (frame == 90) {
    const bdg::Vec3 p = pos();
    const std::string c2 = e->play.Lua().Field("luahero", "counter");
    reload = e->play.Lua().Reloads() >= 1 && p.y > 0.01f ? "1" : std::format("0(reloads {} y {})", e->play.Lua().Reloads(), p.y);
    state = !c2.empty() && std::stoi(c2) > std::stoi(counter1) ? "1" : "0(" + counter1 + " -> " + c2 + ")";
    err = std::to_string(e->play.Lua().Errors());
    TogglePlay(e);
  }
  if (frame == 94) {
    const bdg::Vec3 p = pos();
    restored = !e->play.Playing() && p.x == 0 && p.y == 0 ? "1" : std::format("0({} {})", p.x, p.y);
    bdg::LogInfo("lua test: moves={} reload={} state={} restored={} errors={}", moves, reload, state, restored, err);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_LUA_TEST", InjectLuaTest, nullptr)

// Scripted check of the UI widget designer workflow (queue 7-3; BDG_UIMENU_TEST=1 with BDG_ASSETS=<a project's Assets>,
// --frames 160): in the UI Designer tab, "화면 > 새 화면", a Text and a Button dragged from the palette, the Text bound to
// Hero.Health.current, the Button's onClick a component call and a second Button's onClick an event for a Lua behaviour,
// "선택한 캔버스를 .ui 파일로 저장"; then a UIScreen opens that file in Play: the text shows "HP 50", a click on the
// button calls Revive (HP 100, the text follows), a click on the other fires the event (a Lua function sets 7), arrow
// keys + Enter navigate to a button and press it; stopping Play restores the scene.
#include "GameUI/GameUIComponents.h"
#include "Scripting/LuaComponents.h"
namespace uimenutest {
std::string designer = "-", palette = "-", saved = "-", bound = "-", clicked = "-", event = "-", nav = "-", restored = "-";
std::string textId, btnId, goId;
}
void InjectUiMenuTest(bdg_engine* e, int frame, float scale) {
  using namespace uimenutest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::UIContext& ui = *e->editor;
  bdg::UIDesigner& d = e->uiDesigner;
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y) {
    at(T::MouseMove, x, y);
    at(T::MouseDown, x, y, 1);
    at(T::MouseUp, x, y, 1);
  };
  auto drag = [&](float x0, float y0, float x1, float y1) {
    at(T::MouseMove, x0, y0);
    at(T::MouseDown, x0, y0, 1);
    for (int i = 1; i <= 4; ++i) at(T::MouseMove, x0 + (x1 - x0) * (float)i / 4, y0 + (y1 - y0) * (float)i / 4);
    at(T::MouseUp, x1, y1, 1);
  };
  auto clickItem = [&](const std::string& label) {
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label == label) {
        float x, y, w, h;
        if (ui.MenuItemRect(i, x, y, w, h)) { click(x + w * 0.5f, y + h * 0.5f); return true; }
      }
    return false;
  };
  auto byName = [&](const std::string& name) {
    std::string found;
    std::vector<std::string> stack(m->scene.Roots().begin(), m->scene.Roots().end());
    while (!stack.empty()) {
      bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == name) found = o->id;
      for (const std::string& c : o->children) stack.push_back(c);
    }
    return found;
  };
  auto set = [&](const std::string& id, const std::string& path, const std::string& value) {
    bdg::Command c;
    c.name = "set";
    c.target = id;
    c.args = std::format(R"({{"path":"{}","value":{}}})", path, value);
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("ui menu test: {}", err);
  };
  float x = 0, y = 0;
  if (frame == 3) {
    if (bdg::Widget* tabs = ui.Find("ws.tabs")) tabs->selectedIndex = 3;
    m->scene.Create("hero", "Hero", "");
    m->scene.AddComponent("hero", bdg::Transform::StaticType());
    m->scene.AddComponent("hero", bdg::Health::StaticType());
    static_cast<bdg::Health*>(m->scene.Find("hero")->Find("Health")->data)->current = 50;
    m->scene.AddComponent("hero", bdg::LuaBehaviour::StaticType());
    static_cast<bdg::LuaBehaviour*>(m->scene.Find("hero")->Find("LuaBehaviour")->data)->script = "Hero.lua";
    std::FILE* f = bdg::OpenU8(m->assets->Root() + "/Hero.lua", "wb");
    const std::string lua = "return Behaviour { OnGo = function(self) self.object:Get('Health').current = 7 end }\n";
    if (f) { std::fwrite(lua.data(), 1, lua.size(), f); std::fclose(f); }
  }
  if (frame == 6 && d.ControlCenter("screen", x, y)) click(x, y);
  if (frame == 8) {
    if (!clickItem("새 화면")) bdg::LogError("ui menu test: no screen menu");
  }
  if (frame == 11) {
    const bdg::GameUI::Rect s = d.Screen();
    float px = 0, py = 0;
    if (d.ControlCenter("pal.Text", px, py)) drag(px, py, s.x + s.w * 0.5f, s.y + s.h * 0.2f);
    else bdg::LogError("ui menu test: no palette");
  }
  if (frame == 14) {
    const bdg::GameUI::Rect s = d.Screen();
    float px = 0, py = 0;
    if (d.ControlCenter("pal.Button", px, py)) drag(px, py, s.x + s.w * 0.5f, s.y + s.h * 0.5f);
  }
  if (frame == 17) {
    const bdg::GameUI::Rect s = d.Screen();
    float px = 0, py = 0;
    if (d.ControlCenter("pal.Button", px, py)) drag(px, py, s.x + s.w * 0.5f, s.y + s.h * 0.75f);
  }
  if (frame == 20) {
    textId = byName("Text");
    const std::string canvas = byName("Screen");
    std::vector<std::string> buttons;
    if (!canvas.empty())
      for (const std::string& c : m->scene.Find(canvas)->children)
        if (m->scene.Find(c)->name == "Button") buttons.push_back(c);
    palette = !textId.empty() && buttons.size() == 2 ? "1" : std::format("0(text {} buttons {})", textId.empty() ? 0 : 1, buttons.size());
    designer = !canvas.empty() && m->scene.Find(canvas)->Find("UICanvas") ? "1" : "0";
    if (buttons.size() == 2) {
      btnId = buttons[0];
      goId = buttons[1];
      set(textId, "UIElement.bind", "\"Hero.Health.current\"");
      set(textId, "UIElement.bindFormat", "\"HP {}\"");
      set(btnId, "UIElement.onClick", "\"Hero.Health.Revive\"");
      set(btnId, "UIElement.text", "\"회복\"");
      set(goId, "UIElement.onClick", "\"Hero:OnGo\"");
      set(goId, "UIElement.text", "\"이벤트\"");
      m->Select(canvas);
    }
  }
  if (frame == 22 && d.ControlCenter("screen", x, y)) click(x, y);
  if (frame == 24) {
    if (!clickItem("선택한 캔버스를 .ui 파일로 저장")) bdg::LogError("ui menu test: no save item ({} items)", ui.Menu().size());
  }
  if (frame == 28) {
    std::string text;
    saved = bdg::ReadTextU8(m->assets->Root() + "/UI/Screen.ui", text) && text.find("Hero.Health.current") != std::string::npos && text.find("Hero:OnGo") != std::string::npos ? "1" : "0";
    // the instance used for editing goes; a UIScreen opens the file when play starts
    const std::string canvas = byName("Screen");
    if (!canvas.empty()) {
      bdg::Command c;
      c.name = "del";
      c.target = canvas;
      std::string err;
      m->bus.Execute(c, &err);
    }
    m->scene.Create("loader", "Loader", "");
    static_cast<bdg::UIScreen*>(m->scene.AddComponent("loader", bdg::UIScreen::StaticType()))->screen = "Screen";
    TogglePlay(e);
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("game"); // the Game view shows the UI
  }
  const bdg::GameUI::Rect view{0, 0, 1920, 1080};
  bdg::GameUI& gu = GameViewUI();
  auto elementCenter = [&](const std::string& name, float& cx, float& cy) {
    const std::string id = byName(name);
    bdg::GameUI::Rect r;
    gu.Layout(m->scene, view);
    if (id.empty() || !gu.ElementRect(id, r)) return false;
    cx = r.x + r.w * 0.5f;
    cy = r.y + r.h * 0.5f;
    return true;
  };
  auto uiText = [&](const std::string& name) {
    const std::string id = byName(name);
    bdg::SceneObject* o = id.empty() ? nullptr : m->scene.Find(id);
    return o && o->Find("UIElement") ? static_cast<bdg::UIElement*>(o->Find("UIElement")->data)->text : std::string("?");
  };
  auto hp = [&]() { return static_cast<bdg::Health*>(m->scene.Find("hero")->Find("Health")->data)->current; };
  if (frame == 34) {
    bound = e->play.Playing() && uiText("Text") == "HP 50" ? "1" : "0(" + uiText("Text") + ")";
    const std::string id = byName("Button"); // the first button, with a real click in the Game view
    bdg::GameUI::Rect r;
    if (!id.empty() && gu.ElementRect(id, r)) { // the game UI samples the mouse once a frame: press now, release next frame
      at(T::MouseMove, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
      at(T::MouseDown, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 1);
    } else bdg::LogError("ui menu test: the button is not in the Game view");
  }
  if (frame == 36) {
    const std::string id = byName("Button");
    bdg::GameUI::Rect r;
    if (!id.empty() && gu.ElementRect(id, r)) at(T::MouseUp, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 1);
  }
  if (frame == 40) clicked = hp() == 100 && uiText("Text") == "HP 100" ? "1" : std::format("0(hp {} text {} guiClicks {} btnClicks {} elems {} focus {} game {}x{}@{},{} {})", hp(), uiText("Text"), gu.Clicks(), static_cast<bdg::UIElement*>(m->scene.Find(byName("Button"))->Find("UIElement")->data)->clicks, gu.Elements(), bdg::InputSystem::Instance().gameFocused ? 1 : 0, ui.Find("game") ? ui.Find("game")->w : -1.f, ui.Find("game") ? ui.Find("game")->h : -1.f, ui.Find("game") ? ui.Find("game")->x : -1.f, ui.Find("game") ? ui.Find("game")->y : -1.f, ui.Find("game") && ui.Find("game")->hidden ? "hidden" : "shown");
  if (frame == 41) { // the second button, by keyboard: arrows move the focus, Enter presses
    bdg::GameUI::Pointer p;
    p.x = p.y = -1;
    p.navY = 1;
    gu.Input(m->scene, view, p); // focus the first control
    p.navY = 1;
    gu.Input(m->scene, view, p); // the one below
    p.navY = 0;
    p.activate = true;
    gu.Input(m->scene, view, p);
  }
  if (frame == 46) {
    event = hp() == 7 ? "1" : std::format("0(hp {})", hp());
    nav = !gu.NavFocus().empty() ? "1" : "0";
    TogglePlay(e);
  }
  if (frame == 50) {
    restored = !e->play.Playing() && hp() == 50 && byName("Screen").empty() ? "1" : std::format("0(hp {} screen '{}')", hp(), byName("Screen"));
    bdg::LogInfo("uimenu test: designer={} palette={} saved={} bound={} click={} event={} nav={} restored={}", designer, palette, saved, bound, clicked, event, nav, restored);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_UIMENU_TEST", InjectUiMenuTest, nullptr)

// BDG_UI_OPEN=<.ui asset> (with BDG_ASSETS): opens the UI Designer on that screen, nothing else (a README screenshot).
void InjectUiOpen(bdg_engine* e, int frame, float) {
  if (!e->model || !e->editor || !e->model->assets) return;
  if (frame == 3)
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 3;
  if (frame == 4)
    if (const char* path = std::getenv("BDG_UI_OPEN")) e->model->AddPrefabInstance(path, "", nullptr);
}
BDG_EDITOR_TEST("BDG_UI_OPEN", InjectUiOpen, nullptr)

// Scripted check of the settings and save menus (1.0 game basics; BDG_SETTINGS_TEST=1 with BDG_ASSETS=<a project's Assets>,
// BDG_SETTINGS_DIR and BDG_SAVE_DIR set, --frames 160, narrow window scale in CI): the FPS template's menus are copied in;
// in Play, P opens the pause menu, the button "설정" opens the settings, the audio slider is clicked (volume), the key
// button of Jump is clicked and J pressed (rebound), Sprint is given J too (the conflict warning shows), "적용하고 저장" writes
// the file; Play is stopped and started again (a restart: the settings are read back): the volume and the Jump key are
// still there. The save menu: slot 1 saved (a timestamp), deleted.
#include "Scripting/GameSettings.h"
#include "Scripting/LuaComponents.h"
namespace settest {
std::string menus = "-", volume = "-", rebind = "-", conflict = "-", saved = "-", persisted = "-", slots = "-", quit = "-";
}
void InjectSettingsTest(bdg_engine* e, int frame, float scale) {
  using namespace settest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::UIContext& ui = *e->editor;
  bdg::GameUI& gu = GameViewUI();
  bdg::GameSettings& gs = bdg::GameSettings::Instance();
  bdg::InputSystem& in = bdg::InputSystem::Instance();
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto key = [&](bdg::Key k) {
    bdg::InputEvent ev{T::KeyDown};
    ev.key = k;
    e->window.InjectEvent(ev);
  };
  auto byName = [&](const std::string& name) {
    std::string found;
    std::vector<std::string> stack(m->scene.Roots().begin(), m->scene.Roots().end());
    while (!stack.empty()) {
      bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == name) found = o->id;
      for (const std::string& c : o->children) stack.push_back(c);
    }
    return found;
  };
  // a click in the Game view: press now, release two frames later (the game UI samples the mouse once a frame)
  static std::string pendingUp;
  static float upX = 0, upY = 0;
  auto press = [&](const std::string& name, float fx = 0.5f) {
    const std::string id = byName(name);
    bdg::GameUI::Rect r;
    if (id.empty() || !gu.ElementRect(id, r)) { bdg::LogError("settings test: {} is not in the Game view", name); return; }
    upX = r.x + r.w * fx;
    upY = r.y + r.h * 0.5f;
    at(T::MouseMove, upX, upY);
    at(T::MouseDown, upX, upY, 1);
    pendingUp = name;
  };
  if (!pendingUp.empty() && frame % 3 == 1) { // two frames after a press (all steps below are on frames divisible by 3)
    at(T::MouseUp, upX, upY, 1);
    pendingUp.clear();
  }
  auto textOf = [&](const std::string& name) {
    const std::string id = byName(name);
    bdg::SceneObject* o = id.empty() ? nullptr : m->scene.Find(id);
    return o && o->Find("UIElement") ? static_cast<bdg::UIElement*>(o->Find("UIElement")->data)->text : std::string("?");
  };
  namespace fs = std::filesystem;
  if (frame == 3) {
    const fs::path templ = fs::current_path() / "Templates" / "fps";
    const fs::path assets = bdg::PathU8(m->assets->Root()), project = assets.parent_path();
    std::error_code ec;
    fs::create_directories(assets / "UI", ec);
    fs::create_directories(assets / "Game", ec);
    for (const char* f : {"UI/PauseMenu.ui", "UI/SettingsMenu.ui", "UI/SaveMenu.ui", "UI/MainMenu.ui", "Game/Menus.lua"})
      fs::copy_file(templ / "Assets" / f, assets / f, fs::copy_options::overwrite_existing, ec);
    fs::copy(templ / "Input", project / "Input", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    m->scene.Create("menus", "Menus", "");
    m->scene.AddComponent("menus", bdg::Transform::StaticType());
    static_cast<bdg::LuaBehaviour*>(m->scene.AddComponent("menus", bdg::LuaBehaviour::StaticType()))->script = "Menus.lua";
    m->scene.Create("player", "Player", "");
    m->scene.AddComponent("player", bdg::Transform::StaticType());
    gs.Reset();
    gs.Apply();
  }
  if (frame == 6) {
    TogglePlay(e);
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("game");
  }
  if (frame == 21) key(bdg::Key::P); // the pause menu
  if (frame == 27) {
    menus = bdg::UIRuntime::IsOpen(m->scene, "PauseMenu") ? "1" : "0";
    press("settings");
  }
  if (frame == 33) {
    menus = menus == "1" && bdg::UIRuntime::IsOpen(m->scene, "SettingsMenu") ? "1" : "0";
    press("tabbtn_audio");
  }
  if (frame == 39) press("set_master", 0.3f); // the slider at 30 %
  if (frame == 45) {
    volume = std::fabs(gs.Num("audio.master") - 0.3) < 0.08 && std::fabs(bdg::AudioSystem::Instance().GroupVolume("Master") - gs.Num("audio.master")) < 0.01 ? "1"
             : std::format("0(setting {} group {})", gs.Num("audio.master"), bdg::AudioSystem::Instance().GroupVolume("Master"));
    press("tabbtn_controls");
  }
  if (frame == 51) press("set_key_Jump");
  if (frame == 57) key(bdg::Key::J); // the new key for Jump
  if (frame == 63) {
    const std::vector<std::string> keys = in.KeysOf("Jump");
    rebind = keys == std::vector<std::string>({"J"}) && textOf("set_key_Jump") == "J" ? "1" : "0(" + (keys.empty() ? std::string("none") : keys[0]) + " / " + textOf("set_key_Jump") + ")";
    press("set_key_Sprint");
  }
  if (frame == 69) key(bdg::Key::J); // the same key for Sprint: a conflict
  if (frame == 75) {
    conflict = textOf("set_conflict").rfind("주의", 0) == 0 ? "1" : "0(" + textOf("set_conflict") + ")";
    press("set_save");
  }
  if (frame == 81) {
    std::string text;
    saved = bdg::ReadTextU8(gs.Folder() + "/settings.json", text) && text.find("\"audio.master\":0.") != std::string::npos && text.find("\"audio.master\":1") == std::string::npos && text.find("\"Jump\":[\"J\"]") != std::string::npos ? "1"
            : "0(" + text.substr(0, 120) + ")";
    TogglePlay(e); // a restart: Play stopped, the settings forgotten, Play started again
  }
  if (frame == 84) {
    gs.Reset();
    in.SetBindingOverrides({});
    bdg::AudioSystem::Instance().SetGroupVolume("Master", 1.f);
    TogglePlay(e);
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("game");
  }
  if (frame == 93) {
    persisted = std::fabs(gs.Num("audio.master") - 0.3) < 0.08 && std::fabs(bdg::AudioSystem::Instance().GroupVolume("Master") - gs.Num("audio.master")) < 0.01 &&
                    in.KeysOf("Jump") == std::vector<std::string>({"J"})
                ? "1" : std::format("0(master {} jump {})", gs.Num("audio.master"), in.KeysOf("Jump").empty() ? std::string("none") : in.KeysOf("Jump")[0]);
    key(bdg::Key::P);
  }
  if (frame == 99) press("saves");
  if (frame == 105) press("savebtn1");
  if (frame == 111) {
    const std::string t = textOf("save_info_1"); // "슬롯 1 - 2026-12-11 09:30"
    const bool stamped = t.find("20") != std::string::npos && t.find(':') != std::string::npos;
    slots = stamped ? "1" : "0(" + t + ")";
    press("delbtn1");
  }
  if (frame == 117) {
    slots = slots == "1" && textOf("save_info_1").find("비어") != std::string::npos ? "1" : "0(" + textOf("save_info_1") + ")";
    bdg::ConsumeGameQuit();
    bdg::RequestGameQuit(); // what the 종료 button calls (Game.Quit()): the editor stops Play
  }
  if (frame == 123) {
    quit = !e->play.Playing() ? "1" : "0";
    bdg::LogInfo("settings test: menus={} volume={} rebind={} conflict={} saved={} persisted={} slots={} quit={}", menus, volume, rebind, conflict, saved, persisted, slots, quit);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_GAMESETTINGS_TEST", InjectSettingsTest, nullptr)

// Scripted check of debug draw (queue 4-4b; BDG_DEBUGDRAW_TEST=1 with BDG_ASSETS=<a project's Assets>, --frames 50): a Lua
// behaviour calls Debug.DrawLine / Box / Sphere / Capsule / Arrow / Ray / Text every frame in Play; the Scene view draws their
// segments over the picture, the Game view (with the scene's camera) too, and stopping Play clears them.
#include "Debug/DebugDraw.h"
#include "Scripting/LuaComponents.h"
namespace dbgtest {
std::string scene = "-", game = "-", cleared = "-", live = "-";
}
void InjectDebugDrawTest(bdg_engine* e, int frame, float) {
  using namespace dbgtest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::DebugDraw& dd = bdg::DebugDraw::Instance();
  if (frame == 3) {
    const std::string lua =
        "return Behaviour { Update = function(self, dt)\n"
        "  Debug.DrawLine(Vector3(-2, 0, 0), Vector3(2, 2, 0), {1, 0, 0, 1})\n"
        "  Debug.DrawBox(Vector3(0, 1, 0), Vector3(1, 1, 1), {0, 1, 0, 1}, 1)\n"
        "  Debug.DrawSphere(Vector3(0, 1, 0), 0.7, {0, 0.6, 1, 1})\n"
        "  Debug.DrawCapsule(Vector3(1, 0.3, 0), Vector3(1, 1.5, 0), 0.3)\n"
        "  Debug.DrawArrow(Vector3(0, 0, 0), Vector3(0, 2, 0))\n"
        "  Debug.DrawRay(Vector3(0, 0.5, 0), Vector3(1, 0, 0), 3)\n"
        "  Debug.DrawText(Vector3(0, 2.2, 0), 'hello')\n"
        "end }\n";
    std::FILE* f = bdg::OpenU8(m->assets->Root() + "/DebugLines.lua", "wb");
    if (f) { std::fwrite(lua.data(), 1, lua.size(), f); std::fclose(f); }
    m->scene.Create("dbg", "Dbg", "");
    m->scene.AddComponent("dbg", bdg::Transform::StaticType());
    static_cast<bdg::LuaBehaviour*>(m->scene.AddComponent("dbg", bdg::LuaBehaviour::StaticType()))->script = "DebugLines.lua";
  }
  if (frame == 5) TogglePlay(e);
  if (frame == 18) {
    live = dd.Count() >= 6 ? "1" : "0(" + std::to_string(dd.Count()) + ")";
    scene = dd.LastDrawn() >= 40 ? "1" : "0(" + std::to_string(dd.LastDrawn()) + ")"; // the Scene view's segments
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("game");
  }
  if (frame == 28) game = dd.LastDrawn() >= 20 ? "1" : "0(" + std::to_string(dd.LastDrawn()) + ")";
  if (frame == 30) TogglePlay(e);
  if (frame == 34) {
    cleared = dd.Count() == 0 ? "1" : "0(" + std::to_string(dd.Count()) + ")";
    bdg::LogInfo("debugdraw test: live={} scene={} game={} cleared={}", live, scene, game, cleared);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_DEBUGDRAW_TEST", InjectDebugDrawTest, nullptr)

// Scripted check of the Console's debugging helpers (queue 4-4b; BDG_CONSOLEJUMP_TEST=1 with BDG_ASSETS=<a project's Assets>,
// --frames 40): identical errors collapse into one row with a count (the "묶기" button shows them all), a click on a Lua error
// opens that file at its line, a click on an error naming a Graph node opens the Graph editor with the node selected.
namespace conjump {
std::string collapse = "-", toggle = "-", lua = "-", graph = "-";
std::string openedPath;
int openedLine = 0;
}
void InjectConsoleJumpTest(bdg_engine* e, int frame, float scale) {
  using namespace conjump;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::ConsoleView& c = e->console;
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto clickRow = [&](const std::string& part) {
    const auto texts = c.ShownTexts();
    for (size_t i = 0; i < texts.size(); ++i)
      if (texts[i].find(part) != std::string::npos) {
        float x, y, w, h;
        c.ScrollTo(i); // a narrow window shows one or two rows, the target may be scrolled out
        if (c.RowRect(i, x, y, w, h)) {
          at(T::MouseMove, x + 60, y + h * 0.5f);
          at(T::MouseDown, x + 60, y + h * 0.5f, 1);
          at(T::MouseUp, x + 60, y + h * 0.5f, 1);
          return true;
        }
      }
    return false;
  };
  auto rowCount = [&](const std::string& part) {
    const auto texts = c.ShownTexts();
    const auto counts = c.ShownCounts();
    for (size_t i = 0; i < texts.size(); ++i)
      if (texts[i].find(part) != std::string::npos) return counts[i];
    return 0;
  };
  namespace fs = std::filesystem;
  if (frame == 3) {
    const fs::path assets = bdg::PathU8(m->assets->Root());
    std::FILE* f = bdg::OpenU8(m->assets->Root() + "/jump.graph", "wb");
    const std::string g = "{\"v\":1}\n{\"id\":\"up\",\"op\":\"Event.Update\",\"pos\":[0,0]}\n{\"id\":\"dmg\",\"op\":\"Health.Damage\",\"after\":\"up\",\"in\":{\"amount\":3},\"pos\":[300,40]}\n";
    if (f) { std::fwrite(g.data(), 1, g.size(), f); std::fclose(f); }
    std::FILE* l = bdg::OpenU8(m->assets->Root() + "/Hero.lua", "wb");
    const std::string luaSrc = "return Behaviour {}\n";
    if (l) { std::fwrite(luaSrc.data(), 1, luaSrc.size(), l); std::fclose(l); }
    m->assets->Refresh();
    c.open = [](const std::string& path, int line) { openedPath = path; openedLine = line; };
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("console");
  }
  if (frame == 5)
    for (int i = 0; i < 3; ++i) bdg::LogError("lua: [hero.Update] Hero.lua:12: attempt to index nil with 'y'");
  if (frame == 6) bdg::LogError("graph jump.graph on hero: node dmg (Health.Damage): input amount: unknown name \"x\"");
  if (frame == 10) {
    collapse = rowCount("Hero.lua:12") == 3 && c.Collapsed() ? "1" : "0(" + std::to_string(rowCount("Hero.lua:12")) + ")";
    if (bdg::Widget* b = e->editor->Find("console.collapse")) {
      at(T::MouseMove, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f));
      at(T::MouseDown, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f), 1);
      at(T::MouseUp, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f), 1);
    }
  }
  if (frame == 14) {
    int n = 0;
    for (const std::string& t : c.ShownTexts()) n += t.find("Hero.lua:12") != std::string::npos;
    toggle = !c.Collapsed() && n == 3 ? "1" : "0(" + std::to_string(n) + ")";
    if (bdg::Widget* b = e->editor->Find("console.collapse")) { // back to collapsed
      at(T::MouseMove, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f));
      at(T::MouseDown, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f), 1);
      at(T::MouseUp, (b->x + b->w * 0.5f), (b->y + b->h * 0.5f), 1);
    }
  }
  if (frame == 18 && !clickRow("Hero.lua:12")) {
    const bdg::Widget* list = e->editor->Find("console.list");
    bdg::LogError("console jump test: the Lua row is not visible (list {:.0f}x{:.0f} at {:.0f},{:.0f}; {} rows; scroll {:.1f})", list ? list->w : -1.f, list ? list->h : -1.f,
                  list ? list->x : -1.f, list ? list->y : -1.f, c.ShownTexts().size(), c.Scroll());
  }
  if (frame == 22) {
    lua = openedPath.size() > 8 && openedPath.find("Hero.lua") != std::string::npos && openedLine == 12 ? "1" : "0(" + openedPath + ":" + std::to_string(openedLine) + ")";
    if (!clickRow("node dmg")) bdg::LogError("console jump test: the Graph row is not visible");
  }
  if (frame == 26) {
    const bdg::Widget* tabs = e->editor->Find("ws.tabs");
    graph = tabs && tabs->selectedIndex == 1 && e->graphEditor.DocKey() == "jump.graph" && e->graphEditor.Selected().count("dmg") ? "1"
            : std::format("0(tab {} doc {})", tabs ? tabs->selectedIndex : -1, e->graphEditor.DocKey());
    bdg::LogInfo("consolejump test: collapse={} toggle={} lua={} graph={}", collapse, toggle, lua, graph);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_CONSOLEJUMP_TEST", InjectConsoleJumpTest, nullptr)

// Scripted check of the runtime state debugger and the Profiler additions (queue 7-3b; BDG_RTDEBUG_TEST=1 with BDG_ASSETS=<a project's
// Assets>, --frames 60): in Play the "실행 중 상태" panel lists the selected object's component values and the Lua behaviour's
// variables live; a click on a row pins it; a typed break condition ("Hero.Health.current < 70") pauses the game on the frame it
// turns true (the Lua counter stops); the Profiler tab has memory per category, allocations per frame and the biggest asset;
// "캡처 저장" writes a capture file and "마지막 캡처와 비교" shows the differences.
#include "Runtime/ProfilerStats.h"
#include "Runtime/RuntimeStatePanel.h"
#include "Scripting/LuaComponents.h"
namespace rtdbg {
std::string rows = "-", lua = "-", watch = "-", brk = "-", frozen = "-", mem = "-", allocs = "-", top = "-", capture = "-", compare = "-";
std::string counter1;
}
void InjectRtDebugTest(bdg_engine* e, int frame, float scale) {
  using namespace rtdbg;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::UIContext& ui = *e->editor;
  bdg::ProfilerStats& ps = bdg::ProfilerStats::Instance();
  bdg::RuntimeStatePanel& panel = e->runtimeState;
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto click = [&](const std::string& id) {
    bdg::Widget* w = ui.Find(id);
    if (!w || w->hidden || w->w <= 0) { bdg::LogError("rtdebug test: {} is not on screen", id); return; }
    const float x = w->x + w->w * 0.5f, y = w->y + w->h * 0.5f;
    at(T::MouseMove, x, y);
    at(T::MouseDown, x, y, 1);
    at(T::MouseUp, x, y, 1);
  };
  auto rowValue = [&](const std::string& name) {
    for (const auto& r : panel.Rows())
      if (r.first == name) return r.second;
    return std::string();
  };
  auto showTab = [&](const char* tab) {
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel(tab);
  };
  if (frame == 3) {
    const std::string luaSrc =
        "return Behaviour { counter = 0, Update = function(self, dt)\n  self.counter = self.counter + 1\n"
        "  local h = self.object:Get('Health')\n  h.current = h.current - 1\n"
        "  Debug.DrawSphere(Vector3(0, 1, 0), 0.8, {1, 0.5, 0, 1})\n  Debug.DrawBox(Vector3(0, 1, 0), Vector3(1.4, 2, 1.4), {0.3, 1, 0.4, 1})\n"
        "  Debug.DrawArrow(Vector3(0, 0, 0), Vector3(2, 2, 0), {0.4, 0.8, 1, 1})\n  Debug.DrawText(Vector3(0, 2.3, 0), 'HP ' .. h.current, {1, 1, 1, 1})\nend }\n";
    std::FILE* f = bdg::OpenU8(m->assets->Root() + "/Hero.lua", "wb");
    if (f) { std::fwrite(luaSrc.data(), 1, luaSrc.size(), f); std::fclose(f); }
    for (const auto& [name, size] : {std::pair<const char*, size_t>{"big.bin", 300000}, {"small.bin", 100000}}) {
      std::FILE* b = bdg::OpenU8(m->assets->Root() + "/" + name, "wb");
      if (b) { const std::string data(size, 'x'); std::fwrite(data.data(), 1, data.size(), b); std::fclose(b); }
    }
    m->assets->Refresh();
    m->scene.Create("hero", "Hero", "");
    m->scene.AddComponent("hero", bdg::Transform::StaticType());
    m->scene.AddComponent("hero", bdg::Health::StaticType());
    static_cast<bdg::LuaBehaviour*>(m->scene.AddComponent("hero", bdg::LuaBehaviour::StaticType()))->script = "Hero.lua";
    m->Select("hero");
    showTab("runtimestate");
  }
  if (frame == 6) TogglePlay(e);
  if (frame == 12) {
    rows = rowValue("Health.current") != "" && rowValue("Health.maxHealth") == "100" ? "1" : "0(" + std::to_string(panel.Rows().size()) + " rows)";
    counter1 = rowValue("counter");
    lua = !counter1.empty() && std::atoi(counter1.c_str()) > 0 ? "1" : "0(" + counter1 + ")";
  }
  if (frame == 14) click("rs.cond");
  if (frame == 16) {
    bdg::InputEvent ev{T::Text};
    ev.text = "Hero.Health.current < 70";
    e->window.InjectEvent(ev);
  }
  if (frame == 18) click("rs.apply");
  if (frame == 24)
    if (bdg::Widget* w = ui.Find("rs.c.hero.Transform.position")) ui.ScrollIntoView(*w); // the component rows are below the fold
  if (frame == 27) click("rs.c.hero.Transform.position"); // pin it
  if (frame == 31) {
    watch = e->play.Debug().Watching("hero.Transform.position") && e->play.Debug().watches.size() == 1 ? "1" : "0";
  }
  if (frame == 40) {
    const auto h = static_cast<bdg::Health*>(m->scene.Find("hero")->Find("Health")->data)->current;
    brk = e->play.Paused() && e->play.Debug().Breaks() == 1 && h == 69 && e->play.Debug().LastBreak().find("Health.current = 69") != std::string::npos ? "1"
          : std::format("0(paused {} breaks {} hp {})", e->play.Paused() ? 1 : 0, e->play.Debug().Breaks(), h);
    counter1 = e->play.Lua().Field("hero", "counter");
  }
  if (frame == 46) {
    frozen = e->play.Lua().Field("hero", "counter") == counter1 ? "1" : "0(" + counter1 + " -> " + e->play.Lua().Field("hero", "counter") + ")";
    showTab("profiler");
  }
  if (frame == 50) click("prof.capture");
  if (frame == 54) {
    mem = ps.memory.textures > 0 && ps.memory.meshes > 0 && ps.memory.scripts > 0 ? "1"
          : std::format("0(tex {} mesh {} scripts {})", ps.memory.textures, ps.memory.meshes, ps.memory.scripts);
    allocs = ps.AllocsPerFrame() > 0 ? "1" : "0(0)";
    top = !ps.topAssets.empty() && ps.topAssets[0].first == "big.bin" && ps.topAssets[0].second >= 300000 ? "1" : "0";
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(bdg::PathU8(m->assets->Root())).parent_path() / "Captures";
    std::error_code ec;
    int n = 0;
    for (const auto& f : fs::directory_iterator(dir, ec)) n += f.path().extension() == ".json";
    capture = n == 1 && ps.note.find("저장했습니다") != std::string::npos ? "1" : std::format("0({} files, '{}')", n, ps.note);
    click("prof.compare");
  }
  if (frame == 58) {
    compare = ps.note.find("프레임") != std::string::npos && ps.note.find("텍스처") != std::string::npos ? "1" : "0(" + ps.note.substr(0, 60) + ")";
    bdg::LogInfo("rtdebug test: rows={} lua={} watch={} break={} frozen={} mem={} allocs={} top={} capture={} compare={}", rows, lua, watch, brk, frozen, mem, allocs, top, capture, compare);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_RTDEBUG_TEST", InjectRtDebugTest, nullptr)

// Scripted check of the command palette and the shortcut list (UI polish round; BDG_PALETTE_TEST=1 with BDG_ASSETS=<a project's Assets>):
// Ctrl+K opens the palette over every command / asset / object, typed words narrow it (all words must match), Enter runs the first match
// ("build log" opens that tab), "Cube" finds the GameObject kind, an asset and a scene object are found by name, Esc closes it, "?" opens
// the shortcut list with the keys of the current preset.
namespace {
void InjectPaletteTest(bdg_engine* e, int frame, float) {
  using T = bdg::InputEvent::Type;
  static int found = 0, filtered = 0, ran = 0, cube = 0, asset = 0, object = 0, closed = 0, sheet = 0, tabbed = 0, undone = 0, hinted = 0, emptied = 0, luaDrop = 0, hEmpty = 0, tabsOk = 0, csDrop = 0;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  auto key = [&](bdg::Key k, bool ctrl = false, bool shift = false) {
    bdg::InputEvent ev{T::KeyDown};
    ev.key = k, ev.ctrl = ctrl, ev.shift = shift;
    e->window.InjectEvent(ev);
  };
  auto type = [&](const char* s) { bdg::InputEvent ev{T::Text}; ev.text = s; e->window.InjectEvent(ev); };
  auto has = [&](const char* needle) {
    for (size_t i = 0; i < ui.MenuCount(); ++i)
      if (ui.MenuLabel(i).find(needle) != std::string::npos) return true;
    return false;
  };
  auto tab = [&](const char* id) {
    bdg::Widget* dw = ui.Find("dock");
    if (!dw || !dw->dock) return false;
    const int leaf = dw->dock->FindLeaf(id);
    return leaf >= 0 && !dw->dock->nodes[(size_t)leaf].tabs.empty() && dw->dock->nodes[(size_t)leaf].tabs[(size_t)dw->dock->nodes[(size_t)leaf].sel] == id;
  };
  if (frame == 3) {
    if (m->assets) {
      std::filesystem::create_directories(std::filesystem::path(bdg::PathU8(m->assets->Root())) / "Scripts");
      std::ofstream(std::filesystem::path(bdg::PathU8(m->assets->Root())) / "Scripts" / "PaletteProbe.lua") << "return Behaviour {}\n";
    }
    bdg::Command c;
    c.name = "add";
    c.args = R"({"id":"hero7","name":"HeroSeven"})";
    std::string err;
    m->bus.Execute(c, &err);
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) dw->dock->SelectPanel("console");
  }
  if (frame == 5) { // a tab row that overflows (narrow window): the selected tab stays visible and "»" lists every tab
    tabsOk = 1;
    if (bdg::Widget* dw = ui.Find("dock"); dw && dw->dock) {
      const int leaf = dw->dock->FindLeaf("console");
      const auto ov = dw->dock->overflowRects.find(leaf);
      if (ov != dw->dock->overflowRects.end()) {
        tabsOk = dw->dock->tabRects.count("console") ? 1 : 0;
        const float cx = ov->second.x + ov->second.w * 0.5f, cy = ov->second.y + ov->second.h * 0.5f, sc = ui.Scale();
        e->window.InjectEvent({T::MouseMove, cx * sc, cy * sc, 0});
        e->window.InjectEvent({T::MouseDown, cx * sc, cy * sc, 1});
        e->window.InjectEvent({T::MouseUp, cx * sc, cy * sc, 1});
      }
    }
  }
  if (frame == 6 && ui.MenuOpen()) {
    bdg::Widget* dw = ui.Find("dock");
    const int leaf = dw && dw->dock ? dw->dock->FindLeaf("console") : -1;
    tabsOk = leaf >= 0 && ui.MenuCount() == dw->dock->nodes[(size_t)leaf].tabs.size() + 1 ? tabsOk : 0; // + "? 이 패널의 도움말"
    key(bdg::Key::Escape);
  }
  if (frame == 8) key(bdg::Key::K, true);
  if (frame == 10) found = ui.MenuOpen() && ui.MenuCount() > 40 && has("플레이 / 정지") && has("작업 공간 › Graph") ? 1 : 0;
  if (frame == 11) type("build log");
  if (frame == 13) filtered = ui.MenuCount() >= 1 && ui.MenuCount() < 6 && has("Build Log") ? 1 : 0;
  if (frame == 14) key(bdg::Key::Enter);
  if (frame == 16) { ran = !ui.MenuOpen() && tab("buildlog") ? 1 : 0; tabbed = tab("buildlog") ? 1 : 0; }
  if (frame == 18) key(bdg::Key::K, true);
  if (frame == 20) type("cube");
  if (frame == 22) cube = has("GameObject › ") && has("큐브") ? 1 : 0;
  if (frame == 23) key(bdg::Key::Escape);
  if (frame == 25) closed = !ui.MenuOpen() ? 1 : 0;
  if (frame == 26) key(bdg::Key::K, true);
  if (frame == 28) type("palette probe");
  if (frame == 30) asset = has("에셋 › Scripts/PaletteProbe.lua") ? 1 : 0;
  if (frame == 31) key(bdg::Key::Escape);
  if (frame == 33) key(bdg::Key::K, true);
  if (frame == 35) type("heroseven");
  if (frame == 37) object = has("오브젝트 › HeroSeven") ? 1 : 0;
  if (frame == 38) key(bdg::Key::Enter);
  if (frame == 40) object = object && m->Selected() == "hero7" ? 1 : 0;
  if (frame == 42) key(bdg::Key::Slash, false, true);
  if (frame == 44) {
    sheet = ui.MenuOpen() && has("실행 취소") && has("플레이 / 정지") ? 1 : 0;
    bool keys = false;
    for (size_t i = 0; i < ui.MenuCount(); ++i) keys = keys || (ui.MenuLabel(i) == "실행 취소" && ui.MenuKeys(i).find("Ctrl+Z") != std::string::npos);
    sheet = sheet && keys ? 1 : 0;
  }
  if (frame == 46) key(bdg::Key::Escape);
  if (frame == 48) key(bdg::Key::Z, true);
  if (frame == 50) {
    const bdg::Widget* msg = ui.Find("status.msg");
    undone = msg && msg->text.rfind("실행 취소: ", 0) == 0 && m->scene.Find("hero7") == nullptr ? 1 : 0; // the status bar says what was undone
    const bdg::Widget* hint = ui.Find("status.hint");
    hinted = hint && hint->text.find("명령 팔레트") != std::string::npos ? 1 : 0;                           // and names the palette key
  }
  static size_t before = 0;
  if (frame == 52) {
    m->SetSelection({}); // nothing selected: the Inspector offers what to do next
    before = m->scene.Roots().size();
  }
  if (frame == 55) {
    bdg::Widget* b = ui.Find("insp.empty.cube");
    if (b && b->w > 0) {
      const float cx = b->x + b->w * 0.5f, cy = b->y + b->h * 0.5f, sc = ui.Scale();
      e->window.InjectEvent({T::MouseMove, cx * sc, cy * sc, 0});
      e->window.InjectEvent({T::MouseDown, cx * sc, cy * sc, 1});
      e->window.InjectEvent({T::MouseUp, cx * sc, cy * sc, 1});
    }
  }
  if (frame == 58) emptied = m->scene.Roots().size() == before + 1 && !m->Selected().empty() ? 1 : 0;
  if (frame == 60) { // the empty Inspector's cube is selected; a Lua script from the Project panel dropped on a Hierarchy row attaches to it
    bdg::Widget* row = ui.Find("h." + m->Selected());
    bdg::Widget dropped;
    dropped.id = "p.item.Scripts/PaletteProbe.lua";
    if (row && row->onDrop) row->onDrop(dropped);
  }
  if (frame == 62) { // a script file named like a component, dropped on the Inspector: that component is added to the selected object
    bdg::Widget* insp = ui.Find("inspector");
    bdg::Widget dropped;
    dropped.id = "p.item.Scripts/Health.cs";
    if (insp && insp->onDrop) insp->onDrop(dropped);
  }
  if (frame == 64) {
    bdg::SceneObject* o = m->scene.Find(m->Selected());
    csDrop = o && o->Find("Health") ? 1 : 0;
    const bdg::Component* c = o ? o->Find("LuaBehaviour") : nullptr;
    std::string script;
    if (c) bdg::Registry::Get(c->data, *c->type, "script", script);
    luaDrop = c && script.find("PaletteProbe.lua") != std::string::npos ? 1 : 0;
  }
  if (frame == 66) { // an emptied scene: the Hierarchy offers to create the first object
    const std::vector<std::string> roots = m->scene.Roots();
    for (const std::string& id : roots) {
      bdg::Command del;
      del.name = "del";
      del.target = id;
      std::string err;
      m->bus.Execute(del, &err);
    }
  }
  if (frame == 70) hEmpty = m->scene.Roots().empty() && ui.Find("h.empty.cube") ? 1 : 0;
  if (frame == 72) {
    bdg::LogInfo("palette test: opened={} filtered={} ran={} cube={} asset={} object={} closed={} sheet={} tab={} undo={} hint={} empty={} lua={} hempty={} tabs={} cs={}", found, filtered, ran, cube, asset,
                 object, closed ? 1 : 0, sheet, tabbed, undone, hinted, emptied, luaDrop, hEmpty, tabsOk, csDrop);
  }
}
}
BDG_EDITOR_TEST("BDG_PALETTE_TEST", InjectPaletteTest, nullptr)

// Scripted check of the Game view's error toast (UI polish batch 4; BDG_TOAST_TEST=1): an error logged while playing shows a red
// toast with the count over the Game view, a click on it opens the Console tab, and the toast goes away when Play stops.
namespace {
void InjectToastTest(bdg_engine* e, int frame, float scale) {
  using T = bdg::InputEvent::Type;
  static int shown = 0, clicked = 0, counted = 0, gone = 0;
  if (!e->model || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  if (frame == 3) TogglePlay(e);
  if (frame == 6) bdg::LogError("toast probe: Scripts/Probe.lua:3: boom");
  if (frame == 9) {
    shown = e->toast[2] > 0 ? 1 : 0;
    counted = e->console.ErrorsSince(e->playLogBase) == 1 ? 1 : 0;
    if (shown) {
      const float cx = (e->toast[0] + e->toast[2] * 0.5f) * scale, cy = (e->toast[1] + e->toast[3] * 0.5f) * scale;
      e->window.InjectEvent({T::MouseMove, cx, cy, 0});
      e->window.InjectEvent({T::MouseDown, cx, cy, 1});
      e->window.InjectEvent({T::MouseUp, cx, cy, 1});
    }
  }
  if (frame == 12) {
    bdg::Widget* dw = ui.Find("dock");
    const int leaf = dw && dw->dock ? dw->dock->FindLeaf("console") : -1;
    clicked = leaf >= 0 && dw->dock->nodes[(size_t)leaf].tabs[(size_t)dw->dock->nodes[(size_t)leaf].sel] == "console" ? 1 : 0;
    TogglePlay(e);
  }
  if (frame == 15) gone = e->toast[2] == 0 && !e->play.Playing() ? 1 : 0;
  if (frame == 16) bdg::LogInfo("toast test: shown={} count={} clicked={} gone={}", shown, counted, clicked, gone);
}
}
BDG_EDITOR_TEST("BDG_TOAST_TEST", InjectToastTest, nullptr)

// Scripted check of opening broken graphs (queue 5-1b; BDG_GRAPHSAFE_TEST=1 with BDG_ASSETS=<a project's Assets>, --frames 30): a truncated
// graph with a circle, an unknown op and a garbage line opens with those nodes red, an edit + save keeps the bad lines (and a .bak),
// a binary file named .graph opens as red lines, and a graph whose last open crashed (its .opening marker) opens read-only.
#include "Graph/GraphDoc.h"
namespace gsafe {
std::string opened = "-", saved = "-", binary = "-", safe = "-";
}
void InjectGraphSafeTest(bdg_engine* e, int frame, float) {
  using namespace gsafe;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  const std::string root = m->assets->Root();
  auto put = [&](const std::string& name, const std::string& text) {
    if (std::FILE* f = bdg::OpenU8(root + "/" + name, "wb")) { std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
  };
  auto read = [&](const std::string& name) {
    std::string t;
    bdg::ReadTextU8(root + "/" + name, t);
    return t;
  };
  static const std::string broken =
      "{\"v\":1,\"class\":\"Test\",\"future\":1}\n"
      "{\"id\":\"up\",\"op\":\"Event.Update\",\"pos\":[0,0]}\n"
      "{\"id\":\"a\",\"op\":\"Log\",\"after\":\"b\",\"in\":{\"text\":\"'a'\"},\"pos\":[200,0]}\n"
      "{\"id\":\"b\",\"op\":\"Log\",\"after\":\"a\",\"in\":{\"text\":\"'b'\"},\"pos\":[400,0]}\n"
      "{\"id\":\"c\",\"op\":\"No.Such.Node\",\"after\":\"up\",\"pos\":[200,100]}\n"
      "{\"id\":\"d\",\"op\":\"Log\",\"after\":\"up\",\"in\":{\"text\":\"'ok'\"},\"pos\":[200,200]}\n"
      "{\"id\":\"e\",\"op\":\"Log\",\"after\":\"d\",\"in\":{\"text\":\"'cut off\n";
  if (frame == 3) {
    put("broken.graph", broken);
    put("binary.graph", std::string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x10", 20));
    put("crashed.graph", "{\"v\":1}\n{\"id\":\"up\",\"op\":\"Event.Update\"}\n");
    put("crashed.graph.opening", "x");
    m->assets->Refresh();
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
  }
  if (frame == 5) e->graphEditor.Open(*m, "broken.graph");
  if (frame == 8) {
    const bdg::GraphDoc* d = bdg::GraphDocs::Instance().Get("broken.graph");
    opened = d && e->graphEditor.ErrorNodes() == 4 && d->graph->nodes.size() == 6 && !d->safeMode ? "1" : std::format("0(red {} nodes {})", e->graphEditor.ErrorNodes(), d ? d->graph->nodes.size() : 0);
    // edit a good node (move d) through the bus and save
    if (d)
      if (const bdg::GraphNode* n = d->graph->Find("d")) {
        bdg::GraphNode moved = *n;
        moved.x += 40;
        std::string err;
        m->bus.Execute(bdg::GraphDocs::Edit("broken.graph", "d", bdg::Graph::NodeLine(moved)), &err);
      }
    std::string err;
    bdg::GraphDocs::Instance().Save("broken.graph", &err);
  }
  if (frame == 10) {
    const std::string now = read("broken.graph"), bak = read("broken.graph.bak");
    saved = bak == broken && now.find("\"future\":1") != std::string::npos && now.find("'cut off") != std::string::npos && now.find("[240,200]") != std::string::npos ? "1" : "0";
    e->graphEditor.Open(*m, "binary.graph");
  }
  if (frame == 13) {
    binary = e->graphEditor.DocKey() == "binary.graph" && e->graphEditor.ErrorNodes() > 0 ? "1" : "0";
    e->graphEditor.Open(*m, "crashed.graph");
  }
  if (frame == 16) {
    const bdg::GraphDoc* d = bdg::GraphDocs::Instance().Get("crashed.graph");
    std::string err;
    const bool refused = !m->bus.Execute(bdg::GraphDocs::Edit("crashed.graph", "up", ""), &err);
    safe = d && d->safeMode && refused && !std::filesystem::exists(bdg::PathU8(root + "/crashed.graph.opening")) ? "1" : "0";
    bdg::LogInfo("graphsafe test: opened={} saved={} binary={} safe={}", opened, saved, binary, safe);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_GRAPHSAFE_TEST", InjectGraphSafeTest, nullptr)
