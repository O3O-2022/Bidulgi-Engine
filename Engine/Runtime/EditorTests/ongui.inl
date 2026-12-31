// Scripted editor check of OnGUI (GUI-5). Included by Engine.cpp with the other EditorTests files.

// BDG_ONGUI_TEST=1 (a new project; run with --frames 900): a Lua OnGUI with a window of controls (and a C# one) over
// the Game view. Real clicks and typing: button, toggle, slider, text field, toolbar; a press on a window does not
// fire the game's action (outside it does) and typing does not jump; a "debug" window goes in a Shipping build; a
// window of 200 controls takes under 1 ms a frame (scripts, layout, drawing). BDG_ONGUI_SHOT=1 stops with it showing.
namespace onguitest {
int draw = 0, click = 0, block = 0, toggle = 0, slider = 0, text = 0, toolbar = 0, through = 0, debugOut = 0, csharp = 0, many = 0;
double total = 0;
int samples = 0, step = 0, at = 0;
}
void InjectOnGuiTest(bdg_engine* e, int frame, float scale) {
  using namespace onguitest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !m->assets || !e->editor) return;
  using T = bdg::InputEvent::Type;
  bdg::OnGui& gui = bdg::OnGui::Instance();
  const auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("ongui test: {} {}: {}", name, target, err);
  };
  const auto mouse = [&](T type, float x, float y) { e->window.InjectEvent({type, x * scale, y * scale, type == T::MouseMove ? 0 : 1}); };
  const auto lua = [&](const char* field) { return e->play.Lua().Field("panel", field); };
  if (frame == 2) {
    std::ofstream(bdg::PathU8(e->assets.Root()) / "Panel.lua", std::ios::binary) << R"(local M = Behaviour { clicks = 0, on = false, speed = 5, name = "ab", tool = 1, fired = 0, jumps = 0, many = false }
function M.Update(self)
  if Input.Pressed("Fire") then self.fired = self.fired + 1 end
  if Input.Pressed("Jump") then self.jumps = self.jumps + 1 end
end
function M.OnGUI(self)
  GUI.Window("w", "OnGUI", 10, 40, 300, function()
    GUI.Label("clicks " .. self.clicks)
    if GUI.Button("Press") then self.clicks = self.clicks + 1 end
    self.on = GUI.Toggle("On", self.on)
    self.speed = GUI.Slider("speed", self.speed, 0, 10)
    self.name = GUI.TextField("name", self.name)
    self.tool = GUI.Toolbar("tool", self.tool, { "one", "two", "three" })
    GUI.ProgressBar(self.speed / 10, "speed")
    self.many = GUI.Toggle("Many", self.many)
  end)
  GUI.Window("d", "Debug", 320, 40, 180, function() GUI.Button("dbg") end, { debug = true })
  if self.many then
    GUI.Window("m", "200 controls", 20, 10, 960, function()
      for i = 1, 20 do
        GUI.Horizontal(function()
          for k = 1, 10 do
            if k % 3 == 0 then GUI.Toggle("t" .. k, false) elseif k % 3 == 1 then GUI.Button("b" .. k) else GUI.Label("row " .. i) end
          end
        end)
      end
    end)
  end
end
return M
)";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Basic3D);
    run("add", "", R"({"id":"panel","name":"Panel"})");
    run("addcomp", "panel", R"({"type":"LuaBehaviour","value":{"script":"Panel.lua"}})");
    if (bdg::Registry::Instance().Find("GuiProbe")) run("addcomp", "panel", R"({"type":"GuiProbe"})");
    m->ClearSelection();
  }
  if (frame == 6) {
    TogglePlay(e);
    at = frame;
    step = 1;
  }
  if (step == 0 || !e->play.Playing()) return;
  const int f = frame - at;
  const auto next = [&]() { ++step, at = frame; };
  // press at f == 1, release at f == 3, look at f == 8
  const auto clickOn = [&](const char* owner, const char* id, float dx = 0.5f) {
    bdg::OnGui::Rect r;
    if (!gui.Find(owner, id, r)) {
      if (f == 1) bdg::LogError("ongui test: no control {} {}", owner, id);
      return;
    }
    const float x = r.x + r.w * dx, y = r.y + r.h * 0.5f;
    if (f == 1) mouse(T::MouseMove, x, y), mouse(T::MouseDown, x, y);
    if (f == 3) mouse(T::MouseUp, x, y);
  };
  if (step == 1 && f > 20) {
    bdg::OnGui::Rect r;
    draw = gui.Find("panel", "/w/button:Press", r) && gui.Find("panel", "/d/button:dbg", r) ? 1 : 0;
    next();
  } else if (step == 2) {
    clickOn("panel", "/w/button:Press");
    if (f == 8) {
      click = lua("clicks") == "1" ? 1 : 0;
      block = lua("fired") == "0" ? 1 : 0;
      next();
    }
  } else if (step == 3) {
    clickOn("panel", "/w/toggle:On");
    if (f == 8) toggle = lua("on") == "true" ? 1 : 0, next();
  } else if (step == 4) {
    clickOn("panel", "/w/slider:speed", 0.999f);
    if (f == 8) slider = lua("speed") == "10" ? 1 : 0, next();
  } else if (step == 5) {
    clickOn("panel", "/w/name");
    if (f == 8) {
      bdg::InputEvent typed{T::Text};
      typed.text = "c";
      e->window.InjectEvent(typed);
      bdg::InputEvent key{T::KeyDown};
      key.key = bdg::Key::Space;
      e->window.InjectEvent(key);
    }
    if (f == 10) {
      bdg::InputEvent key{T::KeyUp};
      key.key = bdg::Key::Space;
      e->window.InjectEvent(key);
    }
    if (f == 16) {
      text = lua("name") == "\"abc\"" && lua("jumps") == "0" ? 1 : 0;
      if (!text) bdg::LogInfo("ongui test: name {} jumps {}", lua("name"), lua("jumps"));
      next();
    }
  } else if (step == 6) {
    clickOn("panel", "/w/tool", 0.9f);
    if (f == 8) toolbar = lua("tool") == "3" ? 1 : 0, next();
  } else if (step == 7) {
    bdg::Widget* game = e->editor->Find("game");
    if (game) {
      const float x = game->x + game->w * 0.6f, y = game->y + game->h * 0.85f; // beside every window
      if (f == 1) mouse(T::MouseMove, x, y), mouse(T::MouseDown, x, y);
      if (f == 3) mouse(T::MouseUp, x, y);
    }
    if (f == 8) {
      through = lua("fired") == "1" ? 1 : 0;
      gui.debugEnabled = false;
      next();
    }
  } else if (step == 8 && f > 5) {
    bdg::OnGui::Rect r;
    debugOut = !gui.Find("panel", "/d/button:dbg", r) && gui.Find("panel", "/w/button:Press", r) ? 1 : 0;
    gui.debugEnabled = true;
    next();
  } else if (step == 9) {
    if (!m->scene.Find("panel")->Find("GuiProbe")) csharp = 1, next();
    else {
      clickOn("panel:GuiProbe", "/c/button:Sharp");
      if (f == 8) csharp = e->play.Scripts().FieldsOf("panel").find("\"clicks\":1") != std::string::npos ? 1 : 0, next();
    }
  } else if (step == 10) {
    clickOn("panel", "/w/toggle:Many");
    if (f == 20) many = (int)gui.Controls(), next();
  } else if (step == 11) {
    total += e->play.GuiMs() + gui.UpdateMs() + gui.DrawMs();
    ++samples;
    if (std::getenv("BDG_ONGUI_SHOT")) {
      if (samples == 2) step = 100;
      return;
    }
    if (samples >= 120) {
      const double avg = total / samples;
      TogglePlay(e);
      bdg::LogInfo("ongui test: draw={} click={} block={} toggle={} slider={} text={} toolbar={} passthrough={} debug={} csharp={} many={} avg={:.3f}ms under1ms={} lua_errors={}",
                   draw, click, block, toggle, slider, text, toolbar, through, debugOut, csharp, many >= 200 ? 1 : 0, avg, avg < 1.0 ? 1 : 0,
                   e->play.Lua().Errors());
      e->quitNow = true;
    }
  }
}
void ReportOnGuiTest(bdg_engine* e) {
  using namespace onguitest;
  if (e->play.Playing() && step != 100)
    bdg::LogInfo("ongui test: stopped at step {}: draw={} click={} toggle={} slider={} text={}", step, draw, click, toggle, slider, text);
}
BDG_EDITOR_TEST("BDG_ONGUI_TEST", InjectOnGuiTest, ReportOnGuiTest)
