// AI-2: behavior trees (Docs/features/behavior-tree.md).
#include "AI/BehaviorTree.h"
#include "AI/BtGraphDoc.h"
#include "bdg_test.h"
#include <map>
#include <string>
#include <vector>

using namespace bdg::bt;

namespace {
// Tasks named by their "name": each answers what the test set for it (default Running until told).
struct Fake : Host {
  std::map<std::string, Result> answer;
  std::vector<std::string> log;
  int served = 0;
  Result Of(const Node& n) { return answer.count(n.id) ? answer[n.id] : Result::Running; }
  Result Start(const Node& n, Blackboard&) override {
    log.push_back("start " + n.id);
    return Of(n);
  }
  Result Tick(const Node& n, Blackboard&, float) override { return Of(n); }
  void Abort(const Node& n, Blackboard&) override { log.push_back("abort " + n.id); }
  void Serve(const Node&, const Service&, Blackboard&) override { ++served; }
  std::string Log() {
    std::string s;
    for (const std::string& l : log) s += l + ";";
    log.clear();
    return s;
  }
};

const char* kGuard = R"({"v":1,"keys":{"target":{"type":"object"},"ammo":{"type":"number","value":3}}}
{"id":"root","type":"Selector"}
{"id":"fight","type":"Sequence","parent":"root","if":[{"type":"Blackboard","key":"target","op":"set","abort":"both"}]}
{"id":"chase","type":"Move","parent":"fight"}
{"id":"hit","type":"Attack","parent":"fight"}
{"id":"patrol","type":"Move","parent":"root"}
)";
}

TEST_CASE("bt: a file is read with its keys, nodes and order") {
  const Tree t = Tree::Parse(kGuard);
  CHECK(t.problems.empty());
  CHECK_EQ(t.nodes.size(), size_t(5));
  CHECK_EQ(t.nodes[t.root].id, std::string("root"));
  CHECK_EQ(t.nodes[t.root].children.size(), size_t(2));
  CHECK_EQ(t.defaults.at("ammo").number, 3.0);
  CHECK(!t.defaults.at("target").Set());
  CHECK(t.nodes[t.Find("fight")].decorators[0].abort == Abort::Both);
}

TEST_CASE("bt: broken lines are reported, not run") {
  const Tree t = Tree::Parse("{\"v\":1}\n{\"id\":\"root\",\"type\":\"Sequence\"}\n{\"id\":\"x\",\"type\":\"Wait\",\"parent\":\"nobody\"}\nnot json\n");
  CHECK(t.problems.size() >= 2);
  CHECK_EQ(t.nodes[t.root].children.size(), size_t(0));
}

TEST_CASE("bt: the patrol runs until a target appears, which interrupts it") {
  const Tree t = Tree::Parse(kGuard);
  Fake host;
  Runner r;
  r.Begin(t);
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("start patrol;"));
  CHECK_EQ(r.ActivePath(t).back(), std::string("patrol"));
  r.Board()["target"] = Value::Of(std::string("g7"));
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("abort patrol;start chase;"));
  CHECK_EQ(r.ActivePath(t).size(), size_t(3));
  host.answer["chase"] = Result::Success;
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("start hit;"));
  r.Board()["target"] = Value::Of(std::string()); // lost: the whole branch stops
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("abort hit;start patrol;"));
}

TEST_CASE("bt: a failing step leaves the sequence and the selector goes on") {
  const Tree t = Tree::Parse(kGuard);
  Fake host;
  host.answer["chase"] = Result::Failure;
  Runner r;
  r.Begin(t);
  r.Board()["target"] = Value::Of(std::string("g7"));
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("start chase;start patrol;"));
  r.Tick(t, host, 0.1f); // a branch that just failed is not restarted by its own "lower" abort
  CHECK_EQ(host.Log(), std::string(""));
}

TEST_CASE("bt: wait, loop, invert and cooldown") {
  const Tree t = Tree::Parse(R"({"v":1,"keys":{"n":{"type":"number"}}}
{"id":"root","type":"Sequence"}
{"id":"w","type":"Wait","parent":"root","seconds":1}
{"id":"two","type":"Sequence","parent":"root","if":[{"type":"Loop","count":2}]}
{"id":"a","type":"Do","parent":"two"}
{"id":"not","type":"Do2","parent":"root","if":[{"type":"Invert"}]}
{"id":"rare","type":"Do3","parent":"root","if":[{"type":"Cooldown","seconds":5},{"type":"Succeed"}]}
)");
  CHECK(t.problems.empty());
  Fake host;
  host.answer = {{"a", Result::Success}, {"not", Result::Failure}, {"rare", Result::Success}};
  Runner r;
  r.Begin(t);
  r.Tick(t, host, 0.5f); // the wait starts
  r.Tick(t, host, 0.5f);
  CHECK_EQ(host.Log(), std::string(""));
  r.Tick(t, host, 0.6f);
  CHECK_EQ(host.Log(), std::string("start a;start a;start not;start rare;"));
  r.Tick(t, host, 1.1f); // next round: the wait again
  r.Tick(t, host, 1.1f);
  CHECK_EQ(host.Log(), std::string("start a;start a;start not;")); // rare still cooling down, counted as success
}

TEST_CASE("bt: a time limit fails a task that takes too long, services run while their branch does") {
  const Tree t = Tree::Parse(R"({"v":1}
{"id":"root","type":"Selector"}
{"id":"slow","type":"Do","parent":"root","if":[{"type":"TimeLimit","seconds":1}],"services":[{"type":"Look","interval":0.25}]}
{"id":"other","type":"Do2","parent":"root"}
)");
  Fake host;
  Runner r;
  r.Begin(t);
  for (int i = 0; i < 8; ++i) r.Tick(t, host, 0.1f);
  CHECK(host.served >= 3);
  CHECK_EQ(host.Log(), std::string("start slow;"));
  for (int i = 0; i < 5; ++i) r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("abort slow;start other;"));
}

TEST_CASE("bt: comparing numbers and stopping") {
  const Tree t = Tree::Parse(R"({"v":1,"keys":{"hp":{"type":"number","value":100}}}
{"id":"root","type":"Selector"}
{"id":"flee","type":"Do","parent":"root","if":[{"type":"Blackboard","key":"hp","op":"<","value":30,"abort":"lower"}]}
{"id":"idle","type":"Do2","parent":"root"}
)");
  Fake host;
  Runner r;
  r.Begin(t);
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("start idle;"));
  r.Board()["hp"] = Value::Of(10.0);
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string("abort idle;start flee;"));
  r.Board()["hp"] = Value::Of(100.0); // abort "lower" only: its own run goes on
  r.Tick(t, host, 0.1f);
  CHECK_EQ(host.Log(), std::string(""));
  r.Stop(t, host);
  CHECK_EQ(host.Log(), std::string("abort flee;"));
  CHECK(r.ActivePath(t).empty());
}

TEST_CASE("bt: the editor's picture of a tree writes the same tree back") {
  std::string preamble;
  const auto g = bdg::BtTextToGraph(kGuard, &preamble);
  CHECK_EQ(g->nodes.size(), size_t(5));
  CHECK_EQ(bdg::CheckBtGraph(*g), 0);
  const Tree a = Tree::Parse(kGuard), b = Tree::Parse(bdg::GraphToBtText(*g, preamble));
  CHECK(b.problems.empty());
  CHECK_EQ(a.nodes.size(), b.nodes.size());
  for (size_t i = 0; i < a.nodes.size(); ++i) {
    CHECK_EQ(a.nodes[i].id, b.nodes[i].id);
    CHECK_EQ(a.nodes[i].parent, b.nodes[i].parent);
  }
  CHECK(b.nodes[b.Find("fight")].decorators.size() == 1 && b.nodes[b.Find("fight")].decorators[0].abort == Abort::Both);
  CHECK_EQ(b.defaults.at("ammo").number, 3.0);
  // dragged above its sibling, a child runs first
  g->Find("patrol")->y = g->Find("fight")->y - 100;
  const Tree c = Tree::Parse(bdg::GraphToBtText(*g, preamble));
  CHECK_EQ(c.nodes[c.nodes[c.root].children[0]].id, std::string("patrol"));
  g->Find("hit")->after = "chase"; // a task cannot have children
  CHECK_EQ(bdg::CheckBtGraph(*g), 1);
}
