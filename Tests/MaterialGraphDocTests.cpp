// A .material file as a graph editor document: nodes, one output node, the other lines kept; the compile errors on nodes.
#include "Render3D/MaterialGraphDoc.h"
#include "bdg_test.h"

using namespace bdg;

namespace {
const char* kFile =
    "{\"material\":\"M_Rock\",\"domain\":\"surface\",\"shading\":\"lit\",\"blend\":\"opaque\"}\n"
    "{\"param\":\"BaseTint\",\"type\":\"color\",\"value\":\"#b8b2a6\",\"group\":\"Color\"}\n"
    "{\"param\":\"Rough\",\"type\":\"float\",\"value\":0.8,\"range\":[0,1]}\n"
    "{\"param\":\"Albedo\",\"type\":\"texture\",\"value\":\"Textures/Rock.png\"}\n"
    "{\"id\":\"t1\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"Albedo\",\"uv\":\"uv\"},\"pos\":[40,0]}\n"
    "{\"id\":\"c1\",\"node\":\"Multiply\",\"in\":{\"a\":\"t1.rgb\",\"b\":\"BaseTint\"},\"pos\":[300,20]}\n"
    "{\"out\":\"BaseColor\",\"from\":\"c1\"}\n"
    "{\"out\":\"Roughness\",\"from\":\"Rough\"}\n";
} // namespace

TEST_CASE("material graph document: nodes and outputs become graph nodes, the rest of the file is kept") {
  std::string pre;
  auto g = MaterialTextToGraph(kFile, &pre);
  CHECK(g->nodes.size() == 3); // t1, c1, out
  CHECK(g->Find("t1") && g->Find("t1")->op == "Mat.TextureSample" && g->Find("t1")->x == 40);
  CHECK(g->Find("c1") && g->Find("c1")->Input("b")->text == "BaseTint");
  const GraphNode* out = g->Find("out");
  CHECK(out && out->op == "Mat.Output" && out->Input("BaseColor")->text == "c1" && out->Input("Roughness")->text == "Rough");
  CHECK(pre.find("\"material\":\"M_Rock\"") != std::string::npos && pre.find("\"param\":\"Rough\"") != std::string::npos);
  CHECK(pre.find("\"node\"") == std::string::npos && pre.find("\"out\"") == std::string::npos);
  for (const GraphNode& n : g->nodes) CHECK(n.error.empty()); // Mat.* is a known op; its inputs are not script expressions
  CHECK(CheckMaterialGraph(*g, pre) == 0);
  // back to text: the same material (compile gives the same shader), the other lines untouched
  const std::string text = GraphToMaterialText(*g, pre);
  CHECK(text.rfind(pre, 0) == 0);
  MatGraph a, b;
  std::string err;
  CHECK(ParseMatGraph(kFile, a, &err) && ParseMatGraph(text, b, &err));
  CHECK(CompileMatGraph(a).hash == CompileMatGraph(b).hash && CompileMatGraph(a).hash != 0);
  CHECK(text.find("\"pos\":[300,20]") != std::string::npos); // positions survive
  // and once more: stable
  std::string pre2;
  CHECK(GraphToMaterialText(*MaterialTextToGraph(text, &pre2), pre2) == text);
}

TEST_CASE("material graph document: an error is shown on its node") {
  std::string pre;
  auto g = MaterialTextToGraph(kFile, &pre);
  GraphNode c = *g->Find("c1");
  for (GraphNodeIn& in : c.in)
    if (in.pin == "a") in.text = "ghost";
  *g->Find("c1") = c;
  g->Validate();
  CHECK(CheckMaterialGraph(*g, pre) >= 1);
  CHECK(g->Find("c1")->error.find("ghost") != std::string::npos);
  CHECK(g->Find("t1")->error.empty());
  // a circle between two nodes
  GraphNode t = *g->Find("t1");
  t.op = "Mat.Add";
  t.in.clear();
  t.in.push_back({"a", "c1", {}});
  *g->Find("t1") = t;
  GraphNode c2 = *g->Find("c1");
  c2.in.clear();
  c2.in.push_back({"a", "t1", {}});
  *g->Find("c1") = c2;
  g->Validate();
  CHECK(CheckMaterialGraph(*g, pre) >= 1);
  // a file without any graph: an output node alone
  auto empty = MaterialTextToGraph("{\"material\":\"M\"}\n", &pre);
  CHECK(empty->nodes.size() == 1 && empty->nodes[0].op == "Mat.Output");
  CHECK(IsMaterialOp("Mat.Add") && !IsMaterialOp("Event.Update"));
}
