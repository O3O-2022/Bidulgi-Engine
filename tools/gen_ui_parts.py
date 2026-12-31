"""Writes Engine/GameUI/UIParts.cpp / .h: the finished UI parts (GUI-4) as scene-object lines. The template
generators import PARTS from here. Run: python -X utf8 tools/gen_ui_parts.py"""
import os
import json

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def E(id, parent, name, el, **comps):
    d = {"id": id, "parent": parent, "name": name, "UIElement": el}
    d.update({k: v for k, v in comps.items()})
    return d
def canvas(id, name, style="action", order=10, back=True, pause=False, visible=True, **extra):
    c = {"referenceSize": [1920, 1080], "matchHeight": 0.5, "order": order, "closeOnBack": back, "pausesGame": pause, "visible": visible}
    c.update(extra)
    return {"id": id, "parent": "", "name": name, "UICanvas": c, "UILook": {"style": style}}
def shade(parent):  # the dim behind a full screen
    return E("shade", parent, "shade", {"kind": "Image", "anchor": "Stretch", "position": [0, 0], "size": [0, 0], "color": [0, 0, 0, 0.55]},
             UILook={"corners": [0, 0, 0, 0]},
             UIMotion={"appear": "Fade", "duration": 0.2})
def button(id, parent, name, text, y, click, delay=0.0, w=460, cls="", anchor="Top"):
    el = {"kind": "Button", "anchor": anchor, "position": [0, y], "size": [w, 84], "text": text, "fontSize": 38, "onClick": click}
    d = E(id, parent, name, el, UIMotion={"appear": "FromBottom", "duration": 0.28, "delay": delay, "distance": 60, "ease": "Back",
                                          "hoverScale": 1.07, "selectedScale": 1.07, "pressedScale": 0.95, "stateTime": 0.08})
    if cls: d["UILook"] = {"styleClass": cls}
    return d
def text(id, parent, name, value, pos, size, fs, anchor="Top", cls="", align="Center", **motion):
    d = E(id, parent, name, {"kind": "Text", "anchor": anchor, "position": pos, "size": size, "text": value, "fontSize": fs, "align": align})
    if cls: d["UILook"] = {"styleClass": cls}
    if motion: d["UIMotion"] = motion
    return d
def box(id, parent, name, size, **kw):
    d = E(id, parent, name, {"kind": "Panel", "anchor": "Center", "position": [0, 0], "size": size}, UIMotion={"appear": "Pop", "disappear": "Fade", "duration": 0.22})
    d.update(kw)
    return d

parts = {}
parts["HealthBar"] = [
    E("hp", "*", "health", {"kind": "ProgressBar", "anchor": "TopLeft", "position": [48, 48], "size": [520, 40], "value": 1.0},
      UILook={"style": "action"}, UIMotion={"ghost": True, "shake": 10}),
    E("mp", "*", "stamina", {"kind": "ProgressBar", "anchor": "TopLeft", "position": [48, 96], "size": [380, 22], "value": 1.0, "fillColor": [0.2, 0.55, 1, 1]},
      UILook={"style": "action", "fillGradientColor": [0.4, 0.9, 1, 1], "outlineWidth": 2, "fillPadding": 3}, UIMotion={"valueTime": 0.15}),
]
parts["BossBar"] = [
    E("boss", "*", "boss", {"kind": "Spacer", "anchor": "Top", "position": [0, 130], "size": [860, 96]},
      UILook={"style": "action"},
      UIMotion={"appear": "FromTop", "disappear": "Fade", "duration": 0.45, "distance": 140, "ease": "Back"}),
    text("bossname", "boss", "bossName", "BOSS", [0, 0], [860, 52], 40, cls="title"),
    E("bosshp", "boss", "bossHealth", {"kind": "ProgressBar", "anchor": "Bottom", "position": [0, 0], "size": [860, 34], "value": 1.0},
      UIMotion={"ghost": True, "ghostDelay": 0.7, "shake": 8}),
]
parts["Combo"] = [
    E("combo", "*", "combo", {"kind": "Text", "anchor": "TopRight", "position": [-60, 270], "size": [420, 150], "text": "12 HIT", "align": "Right"},
      UILook={"style": "action", "styleClass": "combo"}, UIMotion={"appear": "Pop", "disappear": "Fade", "duration": 0.18, "bump": 0.35}),
]
parts["TitleScreen"] = [
    canvas("root", "TitleScreen", back=False, pause=True),
    E("bg", "root", "bg", {"kind": "Image", "anchor": "Stretch", "position": [0, 0], "size": [0, 0], "color": [0.05, 0.04, 0.1, 1]},
      UILook={"gradient": True, "gradientColor": [0.28, 0.08, 0.07, 1], "corners": [0, 0, 0, 0]}),
    text("title", "root", "title", "GAME TITLE", [0, 170], [860, 170], 130, cls="title", appear="Pop", duration=0.5),
    button("start", "root", "startButton", "게임 시작", 500, "hide:TitleScreen", 0.1),
    button("opts", "root", "optionsButton", "설정", 600, "show:SettingsScreen", 0.17),
    button("quit", "root", "quitButton", "끝내기", 700, "quit", 0.24, cls="danger"),
    E("hints", "root", "hints", {"kind": "Hints", "anchor": "BottomRight", "position": [-40, -30], "size": [500, 52], "options": "A:선택|B:뒤로", "fontSize": 28}),
]
parts["PauseMenu"] = [
    canvas("root", "PauseMenu", order=20, pause=True, visible=False),
    shade("root"),
    box("panel", "root", "panel", [620, 520]),
    text("t", "panel", "pauseTitle", "일시 정지", [0, 36], [560, 100], 64, cls="title"),
    button("resume", "panel", "resumeButton", "이어 하기", 180, "hide:PauseMenu", 0.05),
    button("opts", "panel", "pauseOptions", "설정", 290, "show:SettingsScreen", 0.1),
    button("quit", "panel", "pauseQuit", "타이틀로", 400, "hide:PauseMenu;show:TitleScreen", 0.15, cls="danger"),
]
def row(id, parent, name, label, y, widget):
    h = 54 if parent == "p2" else 60
    return [text(id + "l", parent, name + "Label", label, [40, y], [250, h], 30, anchor="TopLeft", align="Left"),
            E(id, parent, name, dict({"anchor": "TopLeft", "position": [300, y], "size": [480, h]}, **widget[0]), **widget[1])]
settings = [
    canvas("root", "SettingsScreen", order=30, pause=True, visible=False),
    shade("root"),
    box("panel", "root", "panel", [860, 760]),
    text("t", "panel", "settingsTitle", "설정", [0, 20], [800, 80], 52, cls="title"),
    E("tabs", "panel", "settingsTabs", {"kind": "Tabs", "anchor": "Top", "position": [0, 118], "size": [820, 500], "options": "소리|화면|조작", "value": 0, "fontSize": 30}),
    E("p1", "tabs", "soundPage", {"kind": "Spacer", "anchor": "Stretch", "position": [0, 0], "size": [0, 0]}),
    E("p2", "tabs", "screenPage", {"kind": "Spacer", "anchor": "Stretch", "position": [0, 0], "size": [0, 0]}),
    E("p3", "tabs", "controlPage", {"kind": "Spacer", "anchor": "Stretch", "position": [0, 0], "size": [0, 0]}),
]
for k, (n, label, key) in enumerate((("master", "전체", "audio.master"), ("music", "음악", "audio.music"), ("effects", "효과음", "audio.effects"), ("voice", "목소리", "audio.voice"))):
    settings += row(n, "p1", n + "Volume", label, 30 + k * 90, ({"kind": "Slider", "value": 1.0, "bind": "settings:" + key}, {}))
settings += row("quality", "p2", "quality", "화질", 6, ({"kind": "Selector", "options": "Auto|Potato|Low|Medium|High|Ultra", "fontSize": 30, "bind": "settings:graphics.quality"}, {}))
settings += row("winmode", "p2", "windowMode", "창 모드", 66, ({"kind": "Selector", "options": "Windowed|Borderless|Fullscreen", "fontSize": 30, "bind": "settings:graphics.windowMode"}, {}))
settings += row("vsync", "p2", "vsync", "수직 동기", 126, ({"kind": "Toggle", "text": "", "bind": "settings:graphics.vsync"}, {}))
settings += row("uiscale", "p2", "uiScale", "UI 크기", 186, ({"kind": "SpinBox", "value": 1.0, "fontSize": 30, "bind": "settings:access.uiScale"}, {"UIRange": {"min": 0.75, "max": 2, "step": 0.25}}))
for k, (n, label, key) in enumerate((("rayshadows", "광선 그림자", "rayShadows"), ("rayreflect", "광선 반사", "rayReflections"), ("rayindirect", "광선 간접광", "rayIndirect"))):
    settings += row(n, "p2", n, label, 246 + k * 60, ({"kind": "Selector", "options": "Default|On|Off", "fontSize": 30, "bind": "settings:graphics." + key}, {}))
for k, (n, label, action) in enumerate((("bjump", "점프", "Jump"), ("battack", "공격", "Fire"), ("binteract", "상호작용", "Interact"))):
    settings += row(n, "p3", n, label, 30 + k * 90, ({"kind": "KeyBind", "text": action, "fontSize": 30}, {}))
settings.append(button("done", "panel", "settingsDone", "확인", 650, "hide:SettingsScreen", w=360))
parts["SettingsScreen"] = settings
parts["Inventory"] = [
    canvas("root", "Inventory", order=15, pause=True, visible=False),
    shade("root"),
    box("panel", "root", "panel", [860, 740]),
    text("t", "panel", "inventoryTitle", "가방", [0, 20], [800, 80], 52, cls="title"),
    E("grid", "panel", "items", {"kind": "TileView", "anchor": "Top", "position": [0, 120], "size": [800, 400], "value": 0, "fontSize": 26},
      UIList={"items": "회복약|shape:potion|3\n마나약|shape:mana|2\n귀환석|shape:gem|1\n폭탄|shape:bomb|5\n열쇠|shape:key|1\n지도|shape:map\n횃불|shape:torch|8\n금화|shape:coin|240", "itemHeight": 190, "tileWidth": 200}),
    text("info", "panel", "itemInfo", "아이템을 고르세요", [0, 535], [800, 60], 30),
    button("close", "panel", "inventoryClose", "닫기", 600, "hide:Inventory", w=320),
]
parts["Dialogue"] = [
    canvas("root", "Dialogue", order=12, back=False, pause=True, visible=False),
    E("box", "root", "dialogueBox", {"kind": "Panel", "anchor": "Bottom", "position": [0, -40], "size": [880, 300]},
      UIMotion={"appear": "FromBottom", "disappear": "Fade", "duration": 0.3, "distance": 120}),
    text("who", "box", "speaker", "이름", [32, 14], [400, 56], 40, anchor="TopLeft", align="Left", cls="title"),
    E("line", "box", "line", {"kind": "RichText", "anchor": "TopLeft", "position": [24, 80], "size": [832, 190], "fontSize": 34, "align": "Left",
                              "text": "안녕! 눌러서 <color=#ffcc55>다음 말</color>을 들어 봐."},
      UIList={"items": "안녕! 눌러서 <color=#ffcc55>다음 말</color>을 들어 봐.\n줄마다 한 마디씩 보여 줘.\n마지막 말 다음에는 창이 닫혀."}),
    text("next", "box", "nextMark", "▼", [-30, -16], [60, 40], 28, anchor="BottomRight"),
]
parts["Result"] = [
    canvas("root", "Result", order=25, back=False, pause=True, visible=False),
    shade("root"),
    box("panel", "root", "panel", [760, 620]),
    text("t", "panel", "resultTitle", "승리!", [0, 30], [700, 120], 96, cls="title", appear="Pop", duration=0.45, delay=0.15),
    text("score", "panel", "resultScore", "점수 12,400", [0, 190], [700, 70], 48, appear="FromLeft", duration=0.3, delay=0.35),
    text("time", "panel", "resultTime", "시간 02:31", [0, 262], [700, 56], 36, appear="FromLeft", duration=0.3, delay=0.45),
    button("again", "panel", "againButton", "다시 하기", 360, "hide:Result", 0.55),
    button("home", "panel", "homeButton", "타이틀로", 470, "hide:Result;show:TitleScreen", 0.62, cls="danger"),
]
def write():
    out = ['// The finished parts of the UI Designer palette (GUI-4), written as scene objects: a health bar, a boss bar, a combo',
           '// counter and whole screens (title, pause, settings, inventory, dialogue, result). "*" parents go into the canvas',
           '// they are dropped on; screens bring their own canvas. Made by drawing only (no images).',
           '#include "GameUI/UIParts.h"', '', 'namespace bdg {', 'const std::vector<UIPart>& UIParts() {', '  static const std::vector<UIPart> parts = {']
    for name, items in parts.items():
        lines = "\n".join(json.dumps(i, ensure_ascii=False, separators=(",", ":")) for i in items)
        chunks = [lines[k:k + 8000] for k in range(0, len(lines), 8000)]
        body = " ".join('R"J(' + c + ')J"' for c in chunks)
        out.append('      {"%s", %s},' % (name, body))
    out += ['  };', '  return parts;', '}', '} // namespace bdg', '']
    open(os.path.join(ROOT, 'Engine', 'GameUI', 'UIParts.cpp'), 'w', encoding='utf-8', newline='').write('\r\n'.join(out))
    open(os.path.join(ROOT, 'Engine', 'GameUI', 'UIParts.h'), 'w', encoding='utf-8', newline='').write('''#pragma once
    // Finished game UI parts (GUI-4, UIParts.cpp): one JSON object a line, as in a scene file.
    #include <string>
    #include <vector>

    namespace bdg {
    struct UIPart { const char* name; const char* lines; };
    const std::vector<UIPart>& UIParts();
    } // namespace bdg
    '''.replace('\n', '\r\n'))
    print({k: len(v) for k, v in parts.items()})


if __name__ == "__main__":
    write()
