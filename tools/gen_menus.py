"""Generates the menu screens of the game templates (1.0 game basics): PauseMenu, SettingsMenu, SaveMenu as .ui files
(UI prefabs: JSONL) and the Lua controller Menus.lua, for the FPS and third-person templates. The files in Templates/ are
the result; edit them in the UI designer, or change this script and run it again (python tools/gen_menus.py).
"""
import io
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ACTION_KO = {'Jump': '점프', 'Sprint': '달리기', 'Fire': '쏘기', 'Reload': '재장전', 'Wave': '손 흔들기', 'Pause': '일시정지 메뉴'}
TEMPLATES = {
    'fps': {'actions': ['Jump', 'Sprint', 'Fire', 'Reload', 'Pause'], 'main_menu': True, 'style': 'clean'},
    'thirdperson': {'actions': ['Jump', 'Sprint', 'Wave', 'Pause'], 'main_menu': False, 'style': 'action'},
}
PANEL = [0.12, 0.14, 0.2, 0.96]
BTN = [0.3, 0.3, 0.38, 1]
GOOD = [0.25, 0.55, 0.35, 1]
GOLD = [1, 0.85, 0.5, 1]


STYLE = None  # the .uistyle of the template being written (None: the menus' own flat colours)


class Screen:
    def __init__(self, name, order, match=0.5):
        root = {"id": "root", "name": name, "UICanvas": {"order": order}}
        if STYLE:
            root["UICanvas"]["matchHeight"] = match  # fits a portrait screen too
            root["UILook"] = {"style": STYLE}
        self.lines = [{"v": 1, "defaults": "1.0", "prefab": name}, root]

    def add(self, id, name, parent, kind, **f):
        el = {"kind": kind}
        el.update(f)
        if kind == 'Dropdown':
            el.setdefault('value', 0)  # the element's own default (1) is past a one-entry list
        line = {"id": id, "parent": "@" + parent, "name": name, "UIElement": el}
        if STYLE:
            if id == 'shade':
                el['kind'] = 'Image'  # a plain dim: no panel look
            elif kind == 'Panel' and el.get('color') == [0, 0, 0, 0]:
                el['kind'] = 'Spacer'  # a page that only holds its children
                del el['color']
            elif kind == 'Panel' and el.get('color') == PANEL:
                del el['color'], el['cornerRadius']
                line["UIMotion"] = {"appear": "Pop", "duration": 0.22}
            elif kind == 'Button':
                if el.get('color') not in (GOOD, BTN):
                    line["UILook"] = {"styleClass": "danger"}
                el.pop('color', None)
                el.pop('cornerRadius', None)
                if id in ('quit',):
                    line["UILook"] = {"styleClass": "danger"}
                line["UIMotion"] = {"hoverScale": 1.05, "selectedScale": 1.05, "pressedScale": 0.96}
            elif kind == 'Text' and el.get('textColor') == GOLD:
                del el['textColor']
                line["UILook"] = {"styleClass": "title"}
        self.lines.append(line)

    def text(self, id, parent, x, y, w, h, text, size=32, align='Left', color=None):
        self.add(id, id, parent, 'Text', anchor='TopLeft', position=[x, y], size=[w, h], text=text, fontSize=size, align=align, textColor=color or [1, 1, 1, 1])

    def button(self, id, parent, x, y, w, h, text, on_click, color=None, size=30):
        self.add(id, id, parent, 'Button', anchor='TopLeft', position=[x, y], size=[w, h], text=text, fontSize=size, color=color or BTN, cornerRadius=10, onClick=on_click)

    def dump(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        io.open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(json.dumps(l, ensure_ascii=False, separators=(',', ':')) for l in self.lines) + '\n')


def pause_menu(main_menu):
    s = Screen('PauseMenu', 11)
    n = 5 if main_menu else 4
    h = 64 + 80 + n * 80 + n * 20 + 20
    s.add('shade', 'shade', 'root', 'Panel', anchor='Stretch', position=[0, 0], size=[0, 0], color=[0, 0, 0, 0.5])
    s.add('box', 'menu', 'root', 'Panel', anchor='Center', size=[520, h], color=PANEL, cornerRadius=16, layout='Vertical', spacing=20, padding=32)
    s.add('title', 'title', 'box', 'Text', size=[456, 80], text='일시정지', fontSize=56, textColor=GOLD)

    def b(id, text, ev, color=None):
        s.add(id, id, 'box', 'Button', size=[456, 80], text=text, fontSize=40, color=color or BTN, cornerRadius=12, onClick=ev)
    b('resume', '계속', 'Menus:OnResume', GOOD)
    b('settings', '설정', 'Menus:OnOpenSettings')
    b('saves', '저장 / 불러오기', 'Menus:OnOpenSaves')
    if main_menu:
        b('main', '처음 화면', 'Menus:OnMainMenu')
    b('quit', '종료', 'Menus:OnQuit')
    return s


def settings_menu(actions):
    s = Screen('SettingsMenu', 12, 0.25)
    s.add('shade', 'shade', 'root', 'Panel', anchor='Stretch', position=[0, 0], size=[0, 0], color=[0, 0, 0, 0.6])
    s.add('box', 'set_box', 'root', 'Panel', anchor='Center', size=[1160, 860], color=PANEL, cornerRadius=18)
    s.text('t', 'box', 40, 24, 600, 70, '설정', 52, color=GOLD)
    tabs = [('graphics', '그래픽'), ('audio', '오디오'), ('controls', '조작'), ('language', '언어'), ('access', '접근성')]
    for i, (key, label) in enumerate(tabs):
        s.button('tabbtn_' + key, 'box', 40 + i * 214, 104, 200, 60, label, 'Menus:OnTab_' + key, size=30)
    row = lambda i: 20 + i * 84  # noqa: E731

    def tab(key):
        s.add('tab_' + key, 'set_tab_' + key, 'box', 'Panel', anchor='TopLeft', position=[40, 190], size=[1080, 520], color=[0, 0, 0, 0], visible=(key == 'graphics'))
        return 'tab_' + key

    def label(parent, i, text):
        s.text(f'{parent}_l{i}', parent, 10, row(i) + 8, 400, 48, text, 32)

    # graphics
    row = lambda i: 4 + i * 64  # noqa: E731  (eight lines in this tab)
    g = tab('graphics')
    label(g, 0, '화질')
    s.add('set_quality', 'set_quality', g, 'Dropdown', anchor='TopLeft', position=[440, row(0)], size=[420, 56], options='자동|최소|낮음|보통|높음|최고', onChanged='Menus:OnQuality', fontSize=30)
    label(g, 1, '해상도')
    s.add('set_resolution', 'set_resolution', g, 'Dropdown', anchor='TopLeft', position=[440, row(1)], size=[420, 56], options='1920x1080', onChanged='Menus:OnResolution', fontSize=30)
    label(g, 2, '화면 모드')
    s.add('set_windowmode', 'set_windowmode', g, 'Dropdown', anchor='TopLeft', position=[440, row(2)], size=[420, 56], options='창 모드|전체 창|전체 화면', onChanged='Menus:OnWindowMode', fontSize=30)
    label(g, 3, '수직 동기화')
    s.add('set_vsync', 'set_vsync', g, 'Toggle', anchor='TopLeft', position=[440, row(3)], size=[200, 56], text='', value=1, onChanged='Menus:OnVsync', fontSize=30)
    label(g, 4, '프레임 제한')
    s.add('set_framelimit', 'set_framelimit', g, 'Dropdown', anchor='TopLeft', position=[440, row(4)], size=[420, 56], options='제한 없음|30|60|120|144|240', onChanged='Menus:OnFrameLimit', fontSize=30)
    for i, (key, ko) in enumerate([('rayshadows', '광선 그림자'), ('rayreflections', '광선 반사'), ('rayindirect', '광선 간접광')]):
        label(g, 5 + i, ko)
        s.add('set_' + key, 'set_' + key, g, 'Dropdown', anchor='TopLeft', position=[440, row(5 + i)], size=[420, 56], options='프로젝트 설정|켬|끔', onChanged='Menus:On_' + key, fontSize=30)
    row = lambda i: 20 + i * 84  # noqa: E731
    # audio
    a = tab('audio')
    for i, (key, ko) in enumerate([('master', '전체 음량'), ('music', '음악'), ('effects', '효과음'), ('voice', '음성')]):
        label(a, i, ko)
        s.add('set_' + key, 'set_' + key, a, 'Slider', anchor='TopLeft', position=[440, row(i) + 8], size=[420, 40], value=1, onChanged='Menus:OnVolume_' + key)
    # controls
    c = tab('controls')
    for i, act in enumerate(actions):
        label(c, i, ACTION_KO.get(act, act))
        s.button('set_key_' + act, c, 440, row(i) - 4 + 4, 300, 56, '', 'Menus:OnRebind_' + act, size=30)
    n = len(actions)
    label(c, n, '마우스 감도')
    s.add('set_sens', 'set_sens', c, 'Slider', anchor='TopLeft', position=[440, row(n) + 8], size=[420, 40], value=0.2, onChanged='Menus:OnSensitivity')
    s.text('c_inv', c, 10, row(n + 1) + 8, 400, 48, '위아래 반전', 32)
    s.add('set_invert', 'set_invert', c, 'Toggle', anchor='TopLeft', position=[440, row(n + 1)], size=[200, 56], text='', value=0, onChanged='Menus:OnInvert', fontSize=30)
    s.text('set_conflict', c, 10, row(n + 2) + 4, 1040, 48, '', 28, color=[1, 0.6, 0.3, 1])
    # language
    l = tab('language')
    label(l, 0, '언어')
    s.add('set_language', 'set_language', l, 'Dropdown', anchor='TopLeft', position=[440, row(0)], size=[420, 56], options='한국어|English', onChanged='Menus:OnLanguage', fontSize=30)
    # accessibility
    x = tab('access')
    label(x, 0, '자막 크기')
    s.add('set_subtitle', 'set_subtitle', x, 'Slider', anchor='TopLeft', position=[440, row(0) + 8], size=[420, 40], value=0.2, onChanged='Menus:OnSubtitleSize')
    label(x, 1, '색약 필터')
    s.add('set_colorblind', 'set_colorblind', x, 'Dropdown', anchor='TopLeft', position=[440, row(1)], size=[420, 56], options='없음|적색약|녹색약|청색약', onChanged='Menus:OnColorBlind', fontSize=30)
    label(x, 2, '화면 글자 크기')
    s.add('set_uiscale', 'set_uiscale', x, 'Slider', anchor='TopLeft', position=[440, row(2) + 8], size=[420, 40], value=0.2, onChanged='Menus:OnUiScale')
    # bottom
    s.button('set_save', 'box', 40, 760, 300, 70, '적용하고 저장', 'Menus:OnSettingsSave', GOOD, 32)
    s.button('set_reset', 'box', 360, 760, 300, 70, '기본값', 'Menus:OnSettingsReset', size=32)
    s.button('set_close', 'box', 820, 760, 300, 70, '닫기', 'Menus:OnCloseSettings', size=32)
    return s


def save_menu():
    s = Screen('SaveMenu', 12, 0.25)  # a wide window: follow the width more
    s.add('shade', 'shade', 'root', 'Panel', anchor='Stretch', position=[0, 0], size=[0, 0], color=[0, 0, 0, 0.6])
    s.add('box', 'save_box', 'root', 'Panel', anchor='Center', size=[1200, 760], color=PANEL, cornerRadius=18)
    s.text('t', 'box', 40, 24, 700, 70, '저장 / 불러오기', 52, color=GOLD)
    for i in range(1, 6):
        y = 120 + (i - 1) * 104
        s.add(f'slot{i}', f'save_slot_{i}', 'box', 'Panel', anchor='TopLeft', position=[40, y], size=[1120, 92], color=[1, 1, 1, 0.06], cornerRadius=10)
        s.text(f'save_info_{i}', f'slot{i}', 24, 22, 620, 48, f'슬롯 {i}', 30)
        s.button(f'savebtn{i}', f'slot{i}', 660, 14, 140, 64, '저장', f'Menus:OnSave{i}', GOOD, 28)
        s.button(f'loadbtn{i}', f'slot{i}', 816, 14, 140, 64, '불러오기', f'Menus:OnLoad{i}', size=26)
        s.button(f'delbtn{i}', f'slot{i}', 972, 14, 124, 64, '삭제', f'Menus:OnDelete{i}', [0.5, 0.25, 0.25, 1], 28)
    s.text('save_status', 'box', 40, 650, 800, 48, '', 28, color=[0.8, 0.9, 1, 1])
    s.button('save_close', 'box', 880, 666, 280, 70, '닫기', 'Menus:OnCloseSaves', size=32)
    return s


LUA = r'''-- The game menus (made with the UI designer: Assets/UI/*.ui; generated by tools/gen_menus.py, edit freely).
-- Buttons name "Menus:OnSomething" as onClick / onChanged; those call the functions below. P / Start opens the pause menu;
-- arrow keys, d-pad + Enter / A move and press; the settings are per player (Settings.*) and saved when you press the
-- save button; the save slots use Save.* (the player's position here: put your own game data in).
local QUALITY = { "Auto", "Potato", "Low", "Medium", "High", "Ultra" }
local MODES = { "Windowed", "Borderless", "Fullscreen" }
local LIMITS = { 0, 30, 60, 120, 144, 240 }
local LANGS = { "ko", "en" }
local BLIND = { "None", "Protanopia", "Deuteranopia", "Tritanopia" }
local RAY_MODES = { "Default", "On", "Off" }
local RAYS = { rayshadows = "graphics.rayShadows", rayreflections = "graphics.rayReflections", rayindirect = "graphics.rayIndirect" }
local ACTIONS = __ACTIONS__
local ACTION_KO = { Jump = "점프", Sprint = "달리기", Fire = "쏘기", Reload = "재장전", Wave = "손 흔들기", Pause = "일시정지 메뉴" }

local function index(list, value)
  for i, v in ipairs(list) do if v == value then return i end end
  return 1
end
local function el(kind, name) return UI[kind](name) end
local function lerp01(v, lo, hi) return (v - lo) / (hi - lo) end

local M = Behaviour { rebinding = "" }

-- ---- the pause menu and screens
function M.OnResume(self) UI.Close("PauseMenu") end
function M.OnOpenSettings(self)
  UI.Close("PauseMenu")
  UI.Open("SettingsMenu")
  self:RefreshSettings()
end
function M.OnOpenSaves(self)
  UI.Close("PauseMenu")
  UI.Open("SaveMenu")
  self:RefreshSlots("")
end
function M.OnCloseSettings(self)
  UI.Close("SettingsMenu")
  UI.Open("PauseMenu")
end
function M.OnCloseSaves(self)
  UI.Close("SaveMenu")
  UI.Open("PauseMenu")
end
function M.OnPlay(self) UI.Close("MainMenu") end
function M.OnMainMenu(self)
  UI.Close("PauseMenu")
  UI.Open("MainMenu")
end
function M.OnQuit(self) Game.Quit() end

-- ---- settings
function M.RefreshSettings(self)
  el("Dropdown", "set_quality").value = index(QUALITY, Settings.Get("graphics.quality") ) - 1
  local res = Settings.Resolutions()
  self.resolutions = res -- the list shown: it starts with the window's size, which choosing changes
  el("Dropdown", "set_resolution").options = table.concat(res, "|")
  el("Dropdown", "set_resolution").value = index(res, Settings.Get("graphics.resolution")) - 1
  el("Dropdown", "set_windowmode").value = index(MODES, Settings.Get("graphics.windowMode")) - 1
  el("Toggle", "set_vsync").value = Settings.Get("graphics.vsync") and 1 or 0
  el("Dropdown", "set_framelimit").value = index(LIMITS, Settings.Get("graphics.frameLimit")) - 1
  for name, key in pairs(RAYS) do
    local box = el("Dropdown", "set_" .. name)
    box.value = index(RAY_MODES, Settings.Get(key)) - 1
    box.interactable = Settings.IsSupported(key) -- grey on a GPU without ray tracing
  end
  el("Slider", "set_master").value = Settings.Get("audio.master")
  el("Slider", "set_music").value = Settings.Get("audio.music")
  el("Slider", "set_effects").value = Settings.Get("audio.effects")
  el("Slider", "set_voice").value = Settings.Get("audio.voice")
  for _, a in ipairs(ACTIONS) do self:ShowKey(a) end
  el("Slider", "set_sens").value = lerp01(Settings.Get("controls.sensitivity"), 0.1, 5)
  el("Toggle", "set_invert").value = Settings.Get("controls.invertY") and 1 or 0
  el("Dropdown", "set_language").value = index(LANGS, Settings.Get("language")) - 1
  el("Slider", "set_subtitle").value = lerp01(Settings.Get("access.subtitleSize"), 0.5, 3)
  el("Dropdown", "set_colorblind").value = index(BLIND, Settings.Get("access.colorBlind")) - 1
  el("Slider", "set_uiscale").value = lerp01(Settings.Get("access.uiScale"), 0.75, 2)
end
local function same(a, b) return math.abs(a - b) < 0.0005 end
local function setNum(key, v)
  if not same(Settings.Get(key), v) then
    Settings.Set(key, v)
    Settings.Apply()
  end
end
local function setStr(key, v)
  if Settings.Get(key) ~= v then
    Settings.Set(key, v)
    Settings.Apply()
  end
end
local function pick(info, list) return list[math.floor(info.value + 0.5) + 1] or list[1] end

function M.OnQuality(self, info) setStr("graphics.quality", pick(info, QUALITY)) end
function M.OnResolution(self, info) setStr("graphics.resolution", pick(info, self.resolutions or Settings.Resolutions())) end
for name, key in pairs(RAYS) do
  M["On_" .. name] = function(self, info) setStr(key, pick(info, RAY_MODES)) end
end
function M.OnWindowMode(self, info) setStr("graphics.windowMode", pick(info, MODES)) end
function M.OnVsync(self, info)
  if Settings.Get("graphics.vsync") ~= (info.value >= 0.5) then
    Settings.Set("graphics.vsync", info.value >= 0.5)
    Settings.Apply()
  end
end
function M.OnFrameLimit(self, info) setNum("graphics.frameLimit", pick(info, LIMITS)) end
for _, key in ipairs({ "master", "music", "effects", "voice" }) do
  M["OnVolume_" .. key] = function(self, info) setNum("audio." .. key, info.value) end
end
function M.OnSensitivity(self, info) setNum("controls.sensitivity", 0.1 + info.value * 4.9) end
function M.OnInvert(self, info)
  if Settings.Get("controls.invertY") ~= (info.value >= 0.5) then Settings.Set("controls.invertY", info.value >= 0.5) end
end
function M.OnLanguage(self, info) setStr("language", pick(info, LANGS)) end
function M.OnSubtitleSize(self, info) setNum("access.subtitleSize", 0.5 + info.value * 2.5) end
function M.OnColorBlind(self, info) setStr("access.colorBlind", pick(info, BLIND)) end
function M.OnUiScale(self, info) setNum("access.uiScale", 0.75 + info.value * 1.25) end
function M.OnSettingsSave(self)
  Settings.Apply()
  Settings.Save()
  Subtitle.Show("설정을 저장했습니다", 2)
end
function M.OnSettingsReset(self)
  Settings.Reset()
  Settings.Apply()
  for _, a in ipairs(ACTIONS) do Settings.ResetKeys(a) end
  self:RefreshSettings()
end
for _, key in ipairs({ "graphics", "audio", "controls", "language", "access" }) do
  M["OnTab_" .. key] = function(self)
    for _, other in ipairs({ "graphics", "audio", "controls", "language", "access" }) do
      el("Panel", "set_tab_" .. other).visible = (other == key)
    end
  end
end

-- ---- key rebinding: click a key button, press the new key (Escape cancels); a key another action uses is warned about
function M.ShowKey(self, action)
  local keys = Settings.Keys(action)
  el("Button", "set_key_" .. action).text = keys[1] or "-"
end
for _, a in ipairs(ACTIONS) do
  M["OnRebind_" .. a] = function(self)
    if self.rebinding ~= "" then Settings.RebindCancel() self:ShowKey(self.rebinding) end
    self.rebinding = a
    Settings.Rebind(a)
    el("Button", "set_key_" .. a).text = "키를 누르세요..."
    el("Text", "set_conflict").text = ""
  end
end

-- ---- save slots
local function stamp(iso) return iso:sub(1, 10) .. " " .. iso:sub(12, 16) end
function M.RefreshSlots(self, note)
  for i = 1, 5 do
    local info = Save.Info("slot" .. i)
    el("Text", "save_info_" .. i).text = info == "" and ("슬롯 " .. i .. " - 비어 있음") or ("슬롯 " .. i .. " - " .. stamp(info))
  end
  el("Text", "save_status").text = note
end
local function player() return Game.Find("Player") or Game.Find("Hero") end
for i = 1, 5 do
  M["OnSave" .. i] = function(self)
    local p = player()
    if p then Save.Set("position", p.transform.position) end
    Save.Set("slot", i)
    Save.WriteAs("slot" .. i)
    self:RefreshSlots("슬롯 " .. i .. "에 저장했습니다")
  end
  M["OnLoad" .. i] = function(self)
    if Save.Load("slot" .. i) then
      local p, pos = player(), Save.Get("position")
      if p and pos then p.transform.position = Vector3(pos[1], pos[2], pos[3]) end
      self:RefreshSlots("슬롯 " .. i .. "을 불러왔습니다")
    else
      self:RefreshSlots("슬롯 " .. i .. "은 비어 있습니다")
    end
  end
  M["OnDelete" .. i] = function(self)
    Save.Delete("slot" .. i)
    self:RefreshSlots("슬롯 " .. i .. "을 지웠습니다")
  end
end

function M.Update(self, dt)
  if Input.Pressed("Pause") and self.rebinding == "" then
    if UI.IsOpen("SettingsMenu") then self:OnCloseSettings()
    elseif UI.IsOpen("SaveMenu") then self:OnCloseSaves()
    elseif UI.IsOpen("PauseMenu") then UI.Close("PauseMenu")
    else UI.Open("PauseMenu") end
  end
  if self.rebinding ~= "" then
    local waiting, key = Settings.RebindState()
    if not waiting then
      local a = self.rebinding
      self.rebinding = ""
      if key ~= "" then
        local conflicts = Settings.RebindCommit(a)
        if #conflicts > 0 then
          local names = {}
          for _, c in ipairs(conflicts) do names[#names + 1] = ACTION_KO[c] or c end
          el("Text", "set_conflict").text = "주의: " .. key .. " 키는 이미 " .. table.concat(names, ", ") .. "에 쓰입니다"
        end
      end
      self:ShowKey(a)
    end
  end
end

return M
'''


def main():
    global STYLE
    for tname, t in TEMPLATES.items():
        STYLE = t.get('style')
        d = os.path.join(ROOT, 'Templates', tname, 'Assets')
        pause_menu(t['main_menu']).dump(os.path.join(d, 'UI', 'PauseMenu.ui'))
        settings_menu(t['actions']).dump(os.path.join(d, 'UI', 'SettingsMenu.ui'))
        save_menu().dump(os.path.join(d, 'UI', 'SaveMenu.ui'))
        lua = LUA.replace('__ACTIONS__', '{ ' + ', '.join('"%s"' % a for a in t['actions']) + ' }')
        os.makedirs(os.path.join(d, 'Game'), exist_ok=True)
        io.open(os.path.join(d, 'Game', 'Menus.lua'), 'w', encoding='utf-8', newline='\n').write(lua)
        print('wrote', tname)


if __name__ == '__main__':
    main()
