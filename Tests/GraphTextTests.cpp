// GX-3: a graph as sentences: every node is in the result, a change made through a sentence leaves the rest of the file as it was.
#include "Graph/Graph.h"
#include "Graph/GraphText.h"
#include "Scene/GraphLibrary.h"
#include "bdg_test.h"
#include <algorithm>
#include <set>

using namespace bdg;

namespace {
const char* kEnemy =
    "{\"v\":1,\"vars\":{\"Health\":{\"type\":\"float\",\"default\":100},\"Speed\":{\"type\":\"float\",\"default\":4.5}}}\n"
    R"({"id":"up","op":"Event.Update","pos":[0,0]})" "\n"
    R"({"id":"low","op":"Op.<","in":{"a":"Health","b":20},"pos":[0,150]})" "\n"
    R"({"id":"mul","op":"Op.*","in":{"a":"Speed","b":1.5},"pos":[200,250]})" "\n"
    R"({"id":"br","op":"Branch","after":"up","in":{"cond":"low"},"true":"flee","false":"idle","pos":[200,0]})" "\n"
    R"({"id":"flee","op":"Health.Damage","in":{"amount":"mul"},"pos":[460,0]})" "\n"
    R"({"id":"idle","op":"Set","in":{"var":"Speed","value":"Speed + 1"},"pos":[460,150]})" "\n"
    R"({"id":"say","op":"Log","after":"idle","in":{"text":"'hi'"},"pos":[460,300]})" "\n"
    R"({"id":"loose","op":"Log","in":{"text":"'alone'"},"pos":[0,400]})" "\n"
    R"({"id":"unused","op":"Op.+","in":{"a":1,"b":2},"pos":[0,500]})" "\n";

std::string AllText(const std::vector<SentenceLine>& lines) {
  std::string s;
  for (const SentenceLine& l : lines) s += std::string((size_t)l.indent * 2, ' ') + SentenceText(l) + "\n";
  return s;
}
bool Mentions(const std::vector<SentenceLine>& lines, const std::string& id) {
  for (const SentenceLine& l : lines) {
    if (l.node == id) return true;
    for (const SentenceSeg& s : l.segs)
      if (s.node == id) return true;
  }
  return false;
}
} // namespace

TEST_CASE("GX-3: a graph reads as sentences, with chips for what can be edited") {
  const auto g = Graph::Parse(kEnemy);
  const auto lines = GraphSentences(*g);
  const std::string text = AllText(lines);
  std::printf("%s", text.c_str());
  CHECK(text.find("매 프레임") != std::string::npos);
  CHECK(text.find("만약 Health 가 20 보다 작으면") != std::string::npos);
  CHECK(text.find("Health.Damage 를 실행, amount는 Speed × 1.5") != std::string::npos);
  CHECK(text.find("아니면") != std::string::npos);
  CHECK(text.find("변수 Speed 를 Speed + 1 로 정하기") != std::string::npos);
  CHECK(text.find("'hi' 를 로그에 남기기") != std::string::npos);
  CHECK(text.find("이어지지 않은 노드") != std::string::npos);
  // the chips point at the inputs that hold them: 20 is low.b, the comparison kind is the node low
  bool b20 = false, kind = false, var = false;
  for (const SentenceLine& l : lines)
    for (const SentenceSeg& s : l.segs) {
      b20 |= s.kind == SentenceSeg::Value && s.node == "low" && s.pin == "b" && s.text == "20";
      kind |= s.kind == SentenceSeg::Compare && s.node == "low";
      var |= s.kind == SentenceSeg::Var && s.node == "idle" && s.pin == "var";
    }
  CHECK(b20);
  CHECK(kind);
  CHECK(var);
}

TEST_CASE("GX-3: every node is in the sentences, and what cannot be said is a 그래프에서 보기 link") {
  std::string text = kEnemy;
  text += R"({"id":"odd","op":"Nonsense.Thing","after":"up","pos":[0,600]})" "\n"; // an unknown op: shown red in the graph
  text += "this line is not json\n";
  text += R"({"id":"note","op":"Note","in":{"text":"a note"},"pos":[0,0]})" "\n";
  const auto g = Graph::Parse(text);
  const auto lines = GraphSentences(*g);
  for (const GraphNode& n : g->nodes) {
    if (n.id.empty() || !n.raw.empty()) continue; // a line that was not even a node has no id to show
    CHECK(Mentions(lines, n.id));
  }
  bool link = false;
  for (const SentenceLine& l : lines)
    for (const SentenceSeg& s : l.segs) link |= s.kind == SentenceSeg::Link && s.node == "odd" && s.text == "그래프에서 보기";
  CHECK(link);
}

TEST_CASE("GX-3: every node the editor offers makes a sentence line (no crash, nothing missing)") {
  GraphNode probe;
  int made = 0;
  for (const GraphNodeDesc& d : BuildGraphNodeLibrary()) {
    const std::string text = "{\"v\":1}\n{\"id\":\"e\",\"op\":\"Event.Update\"}\n{\"id\":\"n\",\"op\":\"" + d.id + "\",\"after\":\"e\"}\n";
    const auto g = Graph::Parse(text);
    const auto lines = GraphSentences(*g);
    CHECK(Mentions(lines, "n"));
    ++made;
  }
  for (const GraphOpInfo& o : GraphOps()) {
    const auto g = Graph::Parse("{\"v\":1}\n{\"id\":\"e\",\"op\":\"Event.Update\"}\n{\"id\":\"v\",\"op\":\"" + o.op + "\",\"in\":{\"a\":1}}\n{\"id\":\"s\",\"op\":\"Set\",\"after\":\"e\",\"in\":{\"var\":\"x\",\"value\":\"v\"}}\n");
    const auto lines = GraphSentences(*g);
    CHECK(Mentions(lines, "v"));
    CHECK(Mentions(lines, "s"));
  }
  for (const GraphApiInfo& a : GraphApiNodes()) {
    const auto g = Graph::Parse("{\"v\":1}\n{\"id\":\"e\",\"op\":\"Event.Update\"}\n{\"id\":\"n\",\"op\":\"" + a.op + "\",\"after\":\"e\"}\n");
    CHECK(Mentions(GraphSentences(*g), "n"));
  }
  CHECK(made > 10);
}

TEST_CASE("GX-3: a change made through a sentence leaves the positions and everything else as they were") {
  const auto g = Graph::Parse(kEnemy);
  const std::string before = g->Write();
  // the same edit the sentence panel makes: low.b = 25 (a Value chip) and low's kind > (a Compare chip)
  GraphNode low = *g->Find("low");
  for (GraphNodeIn& i : low.in)
    if (i.pin == "b") i.text = "25";
  low.op = "Op.>";
  const auto choices = GraphCompareChoices("Op.<");
  CHECK(choices.size() == 6);
  CHECK(!GraphCompareChoices("Op.+").empty());
  CHECK(GraphCompareChoices("Op.Clamp").empty());
  const auto g2 = Graph::Parse(before);
  *g2->Find("low") = Graph::ParseNode(Graph::NodeLine(low));
  g2->Validate();
  const std::string after = g2->Write();
  const auto g3 = Graph::Parse(after); // opened again
  CHECK(g3->problems.empty());
  CHECK(g3->Find("low")->op == "Op.>");
  CHECK(g3->Find("low")->Input("b")->text == "25");
  CHECK(AllText(GraphSentences(*g3)).find("만약 Health 가 25 보다 크면") != std::string::npos);
  for (const GraphNode& n : g->nodes) { // every other node: the same line, the same place
    if (n.id == "low") continue;
    const GraphNode* m = g3->Find(n.id);
    CHECK(m != nullptr);
    if (m) CHECK(Graph::NodeLine(*m) == Graph::NodeLine(n));
    if (m) CHECK(m->x == n.x && m->y == n.y);
  }
  CHECK(g3->Find("low")->x == g->Find("low")->x);
  CHECK(g3->Find("low")->y == g->Find("low")->y);
}

TEST_CASE("GX-3: the overview lists events with their node counts and the variables") {
  const auto g = Graph::Parse(kEnemy);
  const auto rows = GraphOverview(*g);
  int events = 0, vars = 0;
  for (const OverviewRow& r : rows) {
    if (r.kind == "event") { ++events; CHECK(r.title == "매 프레임"); CHECK(r.count == 5); } // up, br, flee, idle, say
    if (r.kind == "var") { ++vars; CHECK(!r.title.empty()); }
  }
  CHECK_EQ(events, 1);
  CHECK_EQ(vars, 2);
}
