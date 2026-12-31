// ANIM-8 morph targets (BDG_MORPH_TEST=1, --frames 40). CI makes a project with two glTF quads that have blend shapes "Smile" (the top
// edge moves up by half a unit at weight 1) and "Wide": "stat" (no skin) and "skin" (a joint skins it); each has a MorphTargets component:
//   rest     with no weight set the file's own weights show: Smile 0.5, the quad is 0.25 taller than modelled
//   weights  Smile 0 shows the quad as modelled, Smile 1 half a unit taller: read from the rendered picture, static and skinned alike
//   names    the component lists the model's shapes by itself, in the file's order
//   undo     a weight changed through the Inspector's command is one undo step
//   cost     a plain cube costs nothing (no morph instance), and weights that do not change upload nothing
//   clip     while playing, an Animator whose clip has a weights channel writes the weights into the MorphTargets (and moves the picture)
namespace edtest_morph {
std::string rest = "?", weights = "?", names = "?", undo = "?", cost = "?", clip = "?", clip2 = "?", fbx = "?";
}
void InjectMorphTest(bdg_engine* e, int frame, float) {
  using namespace edtest_morph;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  const float s = e->editor->Scale();
  auto morph = [&](const char* id) -> bdg::MorphTargets* {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("MorphTargets") : nullptr;
    return c ? static_cast<bdg::MorphTargets*>(c->data) : nullptr;
  };
  // is the picture "something" (not the sky) at a world point? the average colour of a small patch, as the last frame drew it
  auto pixel = [&](glm::vec3 world) {
    glm::vec3 sum(0);
    float x = 0, y = 0;
    if (!sv->ProjectUI(world, x, y)) return sum;
    int32_t w = 0, h = 0;
    e->window.GetDrawableSize(w, h);
    std::vector<uint8_t> px;
    e->rhi.ReadPixels(w, h, px);
    int n = 0;
    for (int dy = -2; dy <= 2; ++dy)
      for (int dx = -2; dx <= 2; ++dx) {
        const int X = (int)(x * s) + dx, Y = h - 1 - ((int)(y * s) + dy);
        if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
        const uint8_t* p = &px[((size_t)Y * w + X) * 4];
        sum += glm::vec3(p[0], p[1], p[2]);
        ++n;
      }
    return n ? sum / (float)n : sum;
  };
  // two points above the quad as modelled (its top edge is y = 1): 1.15 is inside once Smile > 0.3, 1.4 only once Smile > 0.8
  auto filled = [&](float x, float y) {
    const glm::vec3 sky = pixel({x + 0.5f, -0.4f, 0.f}); // empty background below the quads
    return glm::length(pixel({x, y, 0.f}) - sky) > 40.f;
  };
  static bool lowStat, highStat, lowSkin, highSkin;
  if (frame == 1) {
    sv->camera.twoD = true;
    sv->camera.yaw = sv->camera.pitch = 0;
    sv->camera.pivot = {1.2f, 0.8f, 0.f};
    sv->camera.distance = 5.f;
    sv->showGrid = false;
    sv->iconSize = 0;
    m->ClearSelection(); // no camera frustum or gizmo lines over the quads
  }
  if (frame == 6) {
    bdg::MorphTargets* a = morph("stat");
    names = a && a->names == std::vector<std::string>{"Smile", "Wide"} && a->values.size() == 2 && std::fabs(a->values[0] - 0.5f) < 1e-6f ? "1" : "0";
    lowStat = filled(0.5f, 1.15f);
    highStat = filled(0.5f, 1.4f);
    lowSkin = filled(2.0f, 1.15f);
    highSkin = filled(2.0f, 1.4f);
    rest = lowStat && !highStat && lowSkin && !highSkin ? "1" : std::format("0(stat {} {} skin {} {})", lowStat, highStat, lowSkin, highSkin);
    morph("stat")->SetWeight("Smile", 0.f);
    morph("skin")->SetWeight("Smile", 0.f);
  }
  static bool a0, a1, b0, b1;
  if (frame == 10) {
    a0 = filled(0.5f, 1.15f);
    a1 = filled(2.0f, 1.15f);
    morph("stat")->SetWeight("Smile", 1.f);
    morph("skin")->SetWeight("Smile", 1.f);
  }
  if (frame == 14) {
    b0 = filled(0.5f, 1.4f);
    b1 = filled(2.0f, 1.4f);
    weights = !a0 && !a1 && b0 && b1 ? "1" : std::format("0(smile 0: {} {}, smile 1: {} {})", a0, a1, b0, b1);
  }
  static size_t uploads = 0;
  if (frame == 16) uploads = sv->MorphUploads();
  if (frame == 22) cost = sv->MorphInstances() == 5 && sv->MorphUploads() == uploads ? "1" : std::format("0(instances {} uploads {} -> {})", sv->MorphInstances(), uploads, sv->MorphUploads());
  if (frame == 24) { // one command, one undo step
    bdg::Command c;
    c.name = "set";
    c.target = "stat";
    c.args = R"({"path":"MorphTargets.values","value":[0.25,0.75]})";
    std::string err;
    const bool ok = m->bus.Execute(c, &err);
    const auto* mt = morph("stat");
    const bool set = ok && mt && std::fabs(mt->values[0] - 0.25f) < 1e-6f && std::fabs(mt->values[1] - 0.75f) < 1e-6f;
    m->bus.Undo();
    undo = set && mt && std::fabs(morph("stat")->values[0] - 1.f) < 1e-6f ? "1" : std::format("0(set {} after undo {})", set, morph("stat") ? morph("stat")->values[0] : -1.f);
  }
  static bool driven = false, driven2 = false, played = false;
  if (frame == 30) { TogglePlay(e); played = true; } // the clip "Talk" of "talk" has a weights channel 0 -> 1 over a second
  if (frame > 32 && frame < 54 && played) {
    const auto* mt = morph("talk");
    if (mt && mt->values.size() == 2 && std::fabs(mt->values[0] - 0.5f) > 0.02f) driven = true; // the file's rest weight is 0.5; the clip moves it
    const auto* mt2 = morph("talk2"); // the same without a skeleton: a plain mesh with blend shapes and a weights clip
    if (mt2 && mt2->values.size() == 2 && std::fabs(mt2->values[1] - 0.f) > 0.02f) driven2 = true;
  }
  if (frame == 54) {
    TogglePlay(e);
    clip = driven ? "1" : "0";
    clip2 = driven2 ? "1" : "0";
    const auto* f = morph("fbx"); // an FBX blend shape deformer: the names, the rest weight (DeformPercent 50)
    fbx = f && f->names == std::vector<std::string>{"Smile", "Wide", "Fold"} && f->values.size() == 3 && std::fabs(f->values[0] - 0.5f) < 1e-4f ? "1" : std::format("0({} names)", f ? f->names.size() : 0);
  }
}
void ReportMorphTest(bdg_engine*) {
  using namespace edtest_morph;
  bdg::LogInfo("morph test: rest={} weights={} names={} undo={} cost={} clip={} clip2={} fbx={}", rest, weights, names, undo, cost, clip, clip2, fbx);
}
BDG_EDITOR_TEST("BDG_MORPH_TEST", InjectMorphTest, ReportMorphTest)
