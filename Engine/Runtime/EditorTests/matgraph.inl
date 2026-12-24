// Material graph on the GPU (BDG_MATGRAPH_TEST=1, --frames 20): the scene shader with each node of the library as the surface
// (Renderer3D::CompileSurface, the real driver), the example graph, and a broken surface that must be refused. The unit test checks
// the text; this checks that the GLSL compiles and links.
void InjectMatGraphTest(bdg_engine* e, int frame, float) {
  static bool done = false;
  if (done || frame < 5 || !e->r3d) return;
  done = true;
  int nodes = 0, bad = 0;
  std::string log;
  auto compile = [&](const std::string& text, const char* what) {
    bdg::MatGraph g;
    std::string err;
    if (!bdg::ParseMatGraph(text, g, &err)) { bdg::LogError("matgraph test: {}: {}", what, err); ++bad; return; }
    bdg::FreezeBeat(); // (a software GL driver takes a while per shader; this is work, not a freeze)
    const bdg::MatCompiled c = bdg::CompileMatGraph(g);
    if (!c.ok) { bdg::LogError("matgraph test: {}: {}", what, c.errors.empty() ? "?" : c.errors[0].message); ++bad; return; }
    if (!e->r3d->CompileSurface(c.surfaceFn, &log)) { bdg::LogError("matgraph test: {} does not compile on the GPU", what); ++bad; }
  };
  const bool standard = e->r3d->CompileSurface(bdg::Renderer3D::DefaultSurfaceFn());
  for (const bdg::MatNodeSpec& spec : bdg::MaterialNodeLibrary()) {
    std::string text = "{\"param\":\"Tex\",\"type\":\"texture\",\"value\":\"a.png\"}\n{\"id\":\"n\",\"node\":\"" + spec.name + "\"", in;
    for (const bdg::MatNodeSpec::In& i : spec.in)
      if (i.type == bdg::MatType::Texture) in += std::string(in.empty() ? "" : ",") + "\"" + i.pin + "\":\"Tex\"";
    if (!in.empty()) text += ",\"in\":{" + in + "}";
    text += "}\n";
    compile(text + "{\"out\":\"BaseColor\",\"from\":\"n\"}\n{\"out\":\"Opacity\",\"from\":\"n\"}\n{\"out\":\"Normal\",\"from\":\"n\"}\n", spec.name.c_str());
    ++nodes;
  }
  compile("{\"param\":\"Tint\",\"type\":\"color\",\"value\":\"#b8b2a6\"}\n{\"param\":\"Albedo\",\"type\":\"texture\",\"value\":\"a.png\"}\n"
          "{\"id\":\"t\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"Albedo\"}}\n{\"id\":\"c\",\"node\":\"Multiply\",\"in\":{\"a\":\"t.rgb\",\"b\":\"Tint\"}}\n"
          "{\"out\":\"BaseColor\",\"from\":\"c\"}\n{\"out\":\"Roughness\",\"from\":0.7}\n{\"out\":\"Metallic\",\"from\":0.1}\n{\"out\":\"Emissive\",\"from\":[0.1,0.2,0.3]}\n", "example");
  const bool refused = !e->r3d->CompileSurface("Surface EvalSurface() { this is not GLSL }");
  bdg::LogInfo("matgraph test: standard={} nodes={} bad={} refused={}", standard ? 1 : 0, nodes, bad, refused ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_MATGRAPH_TEST", InjectMatGraphTest, nullptr)
