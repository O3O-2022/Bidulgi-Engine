// QUEUE 5-4: Python editor tools with the Python installed on this PC (BDG_PYTOOLS_TEST=1, BDG_ASSETS =
// <scratch project>/Assets, --frames 40). The test writes <project>/Tools/a.py and checks:
//   (at a narrow size the box lies over the Scene view and the menu is behind menu.more: run both)
//   ask      nothing of the script ran before the question was answered (with a real click)
//   menu     @bdg.menu items are in the Tools menu; a real click runs one and the objects appear
//   undo     what "with bdg.undo()" did is one undo step
//   validator its problem is in the Problems tab
//   error    an exception is logged with file and line
//   limit    an endless loop is stopped by the time limit, and by the stop button
//   reload   a script added while the editor runs shows up; open: the error line resolves to the file
//   missing  without Python nothing runs (and the editor says so)
// Without an installed Python the report says python=0 and the rest is skipped.
namespace edtest_pytools {
int python = -1, ask = 0, menu = 0, undo = 0, validator = 0, error = 0, limit = 0, stop = 0, missing = 0, reload = 0, open = 0;
bool narrow = false;
std::filesystem::path root;
uint64_t logMark = 0;
size_t depth = 0;

template <class F> bool Wait(bdg_engine* e, F done, double seconds = 15) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
  for (;;) {
    TickPyTools(e);
    if (done()) return true;
    if (std::chrono::steady_clock::now() > end) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}
bool Logged(const std::string& part) {
  for (const bdg::LogLine& l : bdg::LogHistory(logMark))
    if (l.text.find(part) != std::string::npos) return true;
  return false;
}
int Markers(bdg_engine* e) {
  int n = 0;
  std::vector<std::string> stack(e->model->scene.Roots().begin(), e->model->scene.Roots().end());
  while (!stack.empty()) {
    const bdg::SceneObject* o = e->model->scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    n += o->name == "PyMarker";
    stack.insert(stack.end(), o->children.begin(), o->children.end());
  }
  return n;
}
} // namespace edtest_pytools

void InjectPyToolsTest(bdg_engine* e, int frame, float scale) {
  using namespace edtest_pytools;
  if (!e->model || !e->editor || python == 0) return;
  bdg::PyTools& py = e->pyTools;
  auto click = [&](float x, float y) {
    using T = bdg::InputEvent::Type;
    for (T type : {T::MouseMove, T::MouseDown, T::MouseUp}) e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, 1});
  };
  auto clickWidget = [&](const char* id) {
    if (bdg::Widget* w = e->editor->Find(id); w && !w->hidden) click(w->x + w->w * 0.5f, w->y + w->h * 0.5f);
    else bdg::LogWarn("pytools test: no {}", id);
  };
  if (frame == 2) {
    python = py.PythonFound() ? 1 : 0;
    if (!python) return;
    root = bdg::PathU8(e->assets.Root()).parent_path();
    std::error_code ec;
    std::filesystem::create_directories(root / "Tools", ec);
    std::filesystem::remove(root / "trust.txt", ec);
    std::filesystem::remove(root / "ran.txt", ec);
    _wputenv_s(L"BDG_PY_TRUST", (root / "trust.txt").wstring().c_str());
    std::ofstream(root / "Tools" / "a.py", std::ios::binary) << R"(import os
import bdg
open(os.path.join(os.path.dirname(__file__), "..", "ran.txt"), "w").write("imported")

@bdg.menu("Tools/Make markers")
def make():
    with bdg.undo("Make markers"):
        for i in range(2):
            go = bdg.spawn("PyMarker", [i, 0, 0])
        assert len(bdg.find_all("PyMarker")) == 2
        assert go.get("pos")[0] == 1
        go.set("Transform.position", [5, 0, 0])

@bdg.menu("Tools/Break")
def broken():
    return 1 / 0

@bdg.menu("Tools/Loop")
def loop():
    while True:
        pass

@bdg.validator
def markers():
    return [bdg.problem("a marker is left", "not for the game", go) for go in bdg.find_all("PyMarker")[:1]]
)";
    ask = Wait(e, [&] { return py.State() == bdg::PyTools::Trust::Ask; });
  }
  if (python != 1) return;
  if (frame == 6) {
    ask = ask && !std::filesystem::exists(root / "ran.txt") && py.Menus().empty() && !py.Run("Tools/Make markers");
    clickWidget("py.allow");
  }
  if (frame == 10) {
    const bool listed = Wait(e, [&] { return py.Menus().size() == 3; });
    ask = ask && listed && std::filesystem::exists(root / "ran.txt");
  }
  if (frame == 13) {
    depth = e->model->bus.UndoDepth();
    const bdg::Widget* tools = e->editor->Find("menu.tools");
    narrow = !tools || tools->hidden; // a narrow window keeps the menus behind one button, Tools as a submenu
    clickWidget(narrow ? "menu.more" : "menu.tools");
  }
  auto clickItem = [&](const std::string& label) {
    const auto& items = e->editor->Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (float x, y, w, h; items[i].label.starts_with(label) && e->editor->MenuItemRect(i, x, y, w, h)) {
        click(x + w * 0.5f, y + h * 0.5f);
        return;
      }
    bdg::LogWarn("pytools test: no menu item {}", label);
  };
  if (frame == 15 && narrow) clickItem("Tools");
  if (frame == 17) clickItem("Make markers");
  if (frame == 19) {
    Wait(e, [&] { return !py.Busy() || py.Running().empty(); });
    menu = Markers(e) == 2;
    const bool one = e->model->bus.UndoDepth() == depth + 1;
    e->model->bus.Undo();
    undo = menu && one && Markers(e) == 0;
    e->model->bus.Redo();
    validator = Wait(e, [&] {
      for (const bdg::Problem& p : py.Problems())
        if (p.what == "a marker is left" && !p.target.empty()) return true;
      return false;
    });
  }
  if (frame == 23) {
    bool listed = false;
    for (const bdg::Problem& p : e->problems.Problems()) listed = listed || p.kind == "python";
    validator = validator && listed;
    logMark = bdg::LogLatestSeq();
    if (py.Run("Tools/Break")) Wait(e, [&] { return py.Running().empty(); });
    error = Logged("Tools/a.py:16: ZeroDivisionError");
    std::string name; // what a click on that Console line opens
    int line = 0;
    open = bdg::ConsoleView::FindSource("python: Tools/a.py:16: ZeroDivisionError", name, line) && line == 16 && e->console.resolve &&
           !e->console.resolve(name).empty();
    logMark = bdg::LogLatestSeq();
    py.SetTimeLimit(1500);
    if (py.Run("Tools/Loop")) limit = Wait(e, [&] { return py.Running().empty(); }, 10) && Logged("시간 제한");
    py.SetTimeLimit(30000);
    if (py.Run("Tools/Loop")) {
      Wait(e, [] { return false; }, 0.5);
      stop = !py.Running().empty();
    }
  }
  if (frame == 26) clickWidget("py.stop");
  if (frame == 29) {
    stop = stop && py.Running().empty();
    py.SetPython("none");
    missing = !py.PythonFound() && !py.Run("Tools/Break");
    py.SetPython("");
    std::ofstream(root / "Tools" / "b.py", std::ios::binary) << "import bdg\n\n@bdg.menu(\"Tools/Added later\")\ndef added():\n    pass\n";
    reload = Wait(e, [&] { return py.Menus().size() == 4; });
  }
}
void ReportPyToolsTest(bdg_engine*) {
  using namespace edtest_pytools;
  bdg::LogInfo("pytools test: python={} ask={} menu={} undo={} validator={} error={} limit={} stop={} missing={} reload={} open={}", python, ask, menu, undo,
               validator, error, limit, stop, missing, reload, open);
}
BDG_EDITOR_TEST("BDG_PYTOOLS_TEST", InjectPyToolsTest, ReportPyToolsTest)
