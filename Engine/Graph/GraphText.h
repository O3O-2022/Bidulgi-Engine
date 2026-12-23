#pragma once
// GX-3: a graph read as sentences (Docs/features/graph-sentences.md). The graph file stays the only source: these lines are
// made from it each time, and the editor writes a change back as the same node edits the graph editor makes (a value, a
// variable's name, a comparison kind). What a sentence cannot say is not hidden: its line holds a "그래프에서 보기" link.
//
//   매 프레임                                   <- an event (a header line, indent 0)
//     만약 [Health] 가 [20] [보다 작으면]         <- Branch whose cond is a comparison node: three chips
//       Player.Flee 를 실행, speed는 [Speed] [×] [1.5]
//     아니면
//       …
#include "Graph/Graph.h"
#include <string>
#include <utility>
#include <vector>

namespace bdg {

struct SentenceSeg {
  enum Kind {
    Text,    // words
    Value,   // an input's expression (a number, a variable, a formula): edited in place -> node.pin
    Var,     // the name of a variable: a Value that is one
    Compare, // an operator node's kind (< > == + * ...): a menu of its siblings -> node
    Link     // "그래프에서 보기": the node cannot be said as a sentence; a click shows it in the graph
  };
  Kind kind = Text;
  std::string text;      // what is shown
  std::string node, pin; // Value / Var: the input that holds it; Compare: the operator node; Link: the node to show
};

struct SentenceLine {
  int indent = 0;
  std::string node; // the node this line is about ("" = none: a header or a note)
  std::vector<SentenceSeg> segs;
  bool header = false; // an event or a section title
};

// Every node of the graph is in the result, as a sentence or as a Link line: events and what follows them, then
// "이어지지 않은 노드" for exec nodes no event reaches, and the value nodes nothing reads.
std::vector<SentenceLine> GraphSentences(const Graph& g);
std::string SentenceText(const SentenceLine& line); // the line as plain text ("만약 Health 가 20 보다 작으면")
std::string GraphEventTitle(const std::string& op);  // "Event.Update" -> "매 프레임"
// The operators a comparison / arithmetic chip can become, with the words each one takes there ("보다 작으면").
struct CompareChoice { std::string op, symbol, words; };
std::vector<CompareChoice> GraphCompareChoices(const std::string& op); // empty: not a chip
// One line of the overview (left panel): events with the node count of what they start, and the variables with their defaults.
struct OverviewRow { std::string kind, node, title, detail; int count = 0; }; // kind: "event" / "var"; node: the event's id
std::vector<OverviewRow> GraphOverview(const Graph& g);

} // namespace bdg
