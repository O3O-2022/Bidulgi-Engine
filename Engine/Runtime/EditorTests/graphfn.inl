// Graph functions in the editor (BDG_GRAPH_FN_TEST=1, run in a project made by `bdg new <dir>`, --frames 112): two
// nodes folded into a function (one undo step), the game runs it, inputs and outputs are added and renamed, a function
// is renamed and deleted, and the function's view with its Details has nothing overlapping.
void InjectGraphFnTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::GraphEditor& g = e->graphEditor;
  static int collapse = 0, undo = 0, run = 0, params = 0, rename = 0, remove = 0, warns = 0;
  static std::string fn;
  auto node = [&](const std::string& id) -> const bdg::GraphNode* { return g.Doc() ? g.Doc()->graph->Find(id) : nullptr; };
  auto errors = [&] {
    int n = 0;
    for (const bdg::GraphNode& x : g.Doc()->graph->nodes) {
      n += x.error.empty() ? 0 : 1;
      if (!x.error.empty()) bdg::LogInfo("graph fn test: node {}: {}", x.id, x.error);
    }
    return n;
  };
  if (frame == 3) {
    const std::string dir = e->assets.Root() + "/Graphs";
    std::filesystem::create_directories(bdg::PathU8(dir));
    std::ofstream f(bdg::PathU8(dir + "/Fn.graph"), std::ios::binary);
    f << R"({"v":1,"vars":{"hp":{"type":"float","default":10},"got":{"type":"float","default":0}}})" "\n"
         R"({"id":"go","op":"Event.Start","pos":[0,0]})" "\n"
         R"({"id":"a","op":"Set","after":"go","in":{"var":"hp","value":"hp+1"},"pos":[260,0]})" "\n"
         R"({"id":"b","op":"Set","after":"a","in":{"var":"got","value":"hp*2"},"pos":[520,0]})" "\n"
         R"({"id":"l","op":"Log","after":"b","in":{"text":"got"},"pos":[780,0]})" "\n";
    f.close();
    std::string err;
    m->bus.Execute(bdg::Command{"add", "", R"({"id":"fnobj","name":"Fn"})"}, &err);
    m->bus.Execute(bdg::Command{"addcomp", "fnobj", R"({"type":"GraphBehaviour","value":{"graph":"Graphs/Fn.graph"}})"}, &err);
  }
  if (frame == 5) {
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
    e->assets.Refresh();
    g.Open(*m, "Graphs/Fn.graph");
  }
  if (frame == 10) {
    g.SelectNode("a");
    const_cast<std::set<std::string>&>(g.Selected()).insert("b");
    std::string why;
    fn = g.Collapse(*m, &why);
    const bdg::GraphNode* a = node("a");
    collapse = !fn.empty() && a && a->fn == fn && errors() == 0;
    if (!collapse) bdg::LogInfo("graph fn test: collapse '{}' {}", fn, why);
  }
  if (frame == 12) {
    m->bus.Undo();
    undo = node("a") && node("a")->fn.empty() && node("a")->after == "go" && g.Doc()->graph->functions.empty() && g.Doc()->graph->nodes.size() == 4;
    m->bus.Redo();
    undo = undo && node("a") && node("a")->fn == fn;
    g.Save(*m);
  }
  if (frame == 16) TogglePlay(e);
  if (frame == 30) {
    const std::string vars = e->play.Graphs().VarsJson("fnobj");
    run = vars == R"({"got":22,"hp":11})";
    if (!run) bdg::LogInfo("graph fn test: vars {}", vars);
    TogglePlay(e);
  }
  if (frame == 34) {
    const std::string made = g.CreateFunction(*m, "Heal");
    const std::string in = g.AddParam(*m, made, 0), out = g.AddParam(*m, made, 1);
    bool ok = made == "Heal" && in == "a2" && out == "result"; // "a" is a node's name already
    ok = ok && g.SetParam(*m, made, 0, in, "amount", {}) && g.SetParam(*m, made, 0, "amount", {}, "int");
    const bdg::GraphFunctionDecl* d = g.Doc()->graph->FindFunction("Heal");
    params = ok && d && d->in.size() == 1 && d->in[0].name == "amount" && d->in[0].type == "int" && d->out.size() == 1 && errors() == 0;
    g.EnterFunction({});
    const std::string call = g.AddNode(*m, "Call.Heal", 260, 200);
    rename = g.RenameFunction(*m, "Heal", "Cure") && node(call) && node(call)->op == "Call.Cure" && g.CallsOf("Cure") == 1 && errors() == 0;
    remove = !g.DeleteFunction(*m, "Cure");
    g.SelectNode(call);
    g.DeleteSelected(*m);
    remove = remove && g.DeleteFunction(*m, "Cure") && !g.Doc()->graph->FindFunction("Cure") && errors() == 0;
  }
  if (frame == 36) { // a Branch whose false side goes nowhere: a warning; "반환에 잇기" clears it in one undo step
    const std::string made = g.CreateFunction(*m, "Check");
    const std::string br = g.AddNode(*m, "Branch", 200, 120);
    const bdg::GraphNode* ret = g.Doc()->graph->ReturnOf(made);
    const std::string entry = ret ? ret->after : std::string(), retId = ret ? ret->id : std::string();
    bool ok = !entry.empty() && g.ConnectExec(*m, entry, "then", br) && g.ConnectExec(*m, br, "true", retId);
    ok = ok && node(br) && node(br)->deadPin == "false" && !node(br)->warning.empty() && errors() == 0;
    ok = ok && g.ConnectToReturn(*m, br, "false") && node(br)->warning.empty() && g.Doc()->graph->warnings.empty();
    m->bus.Undo();
    warns = ok && node(br) && !node(br)->warning.empty();
    if (!warns) bdg::LogInfo("graph fn test: warning br='{}' entry='{}' pin '{}'", br, entry, node(br) ? node(br)->deadPin : std::string("?"));
  }
  if (frame == 38) {
    g.EnterFunction(fn);
    const_cast<std::set<std::string>&>(g.Selected()).clear();
  }
  if (frame == 66)
    bdg::LogInfo("graph fn test: collapse={} undo={} run={} params={} rename={} delete={} warning={} view={} clash={}", collapse, undo, run, params, rename, remove, warns,
                 g.Function() == fn && g.VisibleNodes() == 4, g.Clashes(*e->editor) + g.DetailsClashes(*e->editor));
  // the run history of a function called twice: the stop line names the call, the path brackets each call
  static int stop = 0, path = 0;
  bdg::GraphTrace& t = e->graphTrace;
  if (frame == 72) {
    std::ofstream f(bdg::PathU8(e->assets.Root() + "/Graphs/Twice.graph"), std::ios::binary);
    f << R"({"v":1,"vars":{"total":{"type":"float","default":0}},"functions":{"Add":{"in":{"amount":{"type":"float","default":1}}}}})" "\n"
         R"({"id":"up","op":"Event.Update"})" "\n"
         R"({"id":"a","op":"Call.Add","after":"up","in":{"amount":5}})" "\n"
         R"({"id":"b","op":"Call.Add","after":"a"})" "\n"
         R"({"id":"in","op":"Fn.Entry","fn":"Add"})" "\n"
         R"({"id":"add","op":"Set","fn":"Add","after":"in","in":{"var":"total","value":"total+amount"}})" "\n"
         R"({"id":"ret","op":"Fn.Return","fn":"Add","after":"add"})" "\n";
    f.close();
    std::string err;
    m->bus.Execute(bdg::Command{"add", "", R"({"id":"twice","name":"Twice"})"}, &err);
    m->bus.Execute(bdg::Command{"addcomp", "twice", R"({"type":"GraphBehaviour","value":{"graph":"Graphs/Twice.graph"}})"}, &err);
    e->assets.Refresh();
    m->Select("twice");
    t.Clear();
    t.object = "twice";
    t.breakpoints = {"add"};
    TogglePlay(e);
  }
  if (frame == 84) {
    const bdg::Widget* l = e->editor->Find("graphhistory.stop");
    stop = l && l->text.find("add (호출: a)") != std::string::npos;
    if (!stop) bdg::LogInfo("graph fn test: stop '{}'", l ? l->text : std::string("?"));
    t.breakpoints.clear();
    GraphContinue(e);
  }
  if (frame == 110) {
    const bdg::Widget* l = e->editor->Find("graphhistory.path");
    path = l && l->text.find("a 안[") != std::string::npos && l->text.find("b 안[") != std::string::npos;
    bdg::LogInfo("graph fn test: history stop={} path={} '{}'", stop, path, l ? l->text : std::string("?"));
    TogglePlay(e);
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_FN_TEST", InjectGraphFnTest, nullptr)
