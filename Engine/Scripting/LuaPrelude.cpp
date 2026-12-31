#include "Scripting/LuaRunner.h"

namespace bdg {

// The easy API for Lua (queue 5-3b). Names follow the C# API (Scripting/Bidulgi.Scripting/*.cs): Game, Audio, Physics,
// Input, UI, Vector3, GameObject members (Get, Has, Call, Children, Destroy, name, transform), component fields and
// functions by name (`go:Get("Animator"):PlayMontage("Attack", 1, "")`). Everything goes through __req, the same JSON
// request channel C# uses (Scripting/ScriptApi.h), so a Lua edit is a command like any other: it undoes and logs.
// `bdg check-api` (tools/check_api_names.py) keeps the names in step with the C# side.
const char* LuaPreludeSource() {
  return R"LUA(
Vector3 = {}
Vector3.__index = Vector3
local function V(x, y, z) return setmetatable({ x = x or 0, y = y or 0, z = z or 0 }, Vector3) end
Vector3.new = V
setmetatable(Vector3, { __call = function(_, x, y, z) return V(x, y, z) end })
Vector3.zero = V(0, 0, 0)
Vector3.one = V(1, 1, 1)
Vector3.up = V(0, 1, 0)
Vector3.forward = V(0, 0, 1)
Vector3.right = V(1, 0, 0)
Vector3.__add = function(a, b) return V(a.x + b.x, a.y + b.y, a.z + b.z) end
Vector3.__sub = function(a, b) return V(a.x - b.x, a.y - b.y, a.z - b.z) end
Vector3.__unm = function(a) return V(-a.x, -a.y, -a.z) end
Vector3.__eq = function(a, b) return a.x == b.x and a.y == b.y and a.z == b.z end
Vector3.__mul = function(a, b)
  if type(a) == "number" then return V(a * b.x, a * b.y, a * b.z) end
  if type(b) == "number" then return V(a.x * b, a.y * b, a.z * b) end
  return V(a.x * b.x, a.y * b.y, a.z * b.z)
end
Vector3.__div = function(a, b) return V(a.x / b, a.y / b, a.z / b) end
Vector3.__tostring = function(a) return "(" .. a.x .. ", " .. a.y .. ", " .. a.z .. ")" end
function Vector3.Dot(a, b) return a.x * b.x + a.y * b.y + a.z * b.z end
function Vector3.Length(a) return math.sqrt(a.x * a.x + a.y * a.y + a.z * a.z) end
function Vector3.Distance(a, b) return Vector3.Length(a - b) end
function Vector3.Normalized(a)
  local l = Vector3.Length(a)
  if l == 0 then return V(0, 0, 0) end
  return a / l
end
function Vector3.Lerp(a, b, t) return a + (b - a) * t end

local req = __req
local function tovec(v)
  if type(v) == "table" and #v == 3 and type(v[1]) == "number" then return V(v[1], v[2], v[3]) end
  return v
end
local function call(op, t)
  t.op = op
  local ok, v = req(t)
  if not ok then error(v, 3) end
  return v
end

local objects = setmetatable({}, { __mode = "v" })
local GOm = {}
local GOmeta = {}
local function component(id, typ)
  return setmetatable({}, {
    __index = function(_, k)
      local ok, v = req({ op = "get", target = id, path = typ .. "." .. k })
      if ok then return tovec(v) end
      return function(_, ...) return tovec(call("call", { target = id, type = typ, ["function"] = k, args = { ... } })) end
    end,
    __newindex = function(_, k, v) call("set", { target = id, path = typ .. "." .. k, value = v }) end,
  })
end
local function transformOf(id)
  local c = component(id, "Transform")
  return setmetatable({}, {
    __index = function(_, k)
      if k == "Translate" then
        return function(_, d) c.position = c.position + d end
      end
      return c[k]
    end,
    __newindex = function(_, k, v) c[k] = v end,
  })
end
local function obj(id)
  if id == nil or id == "" then return nil end
  local o = objects[id]
  if o then return o end
  o = setmetatable({ id = id }, GOmeta)
  objects[id] = o
  return o
end
GOmeta.__index = function(t, k)
  if k == "name" then return call("name", { target = t.id }) end
  if k == "transform" then return transformOf(t.id) end
  if k == "IsValid" then return pcall(call, "name", { target = t.id }) end
  return GOm[k]
end
GOmeta.__newindex = function(t, k, v)
  if k == "name" then call("rename", { target = t.id, name = v }) else rawset(t, k, v) end
end
GOmeta.__eq = function(a, b) return rawget(a, "id") == rawget(b, "id") end
GOmeta.__tostring = function(t) return "GameObject(" .. t.id .. ")" end
function GOm.Get(self, typ)
  if call("has", { target = self.id, type = typ }) then return component(self.id, typ) end
  return nil
end
function GOm.Has(self, typ) return call("has", { target = self.id, type = typ }) end
function GOm.Call(self, typ, fn, ...) return call("call", { target = self.id, type = typ, ["function"] = fn, args = { ... } }) end
function GOm.Children(self, deep)
  local out = {}
  for _, id in ipairs(call("children", { target = self.id, deep = deep or false })) do out[#out + 1] = obj(id) end
  return out
end
__obj = obj

local timers = {}
local now = 0
Game = {}
function Game.Find(nameOrId) return obj(call("find", { name = nameOrId })) end
function Game.FindAll(name)
  local out = {}
  for _, row in ipairs(call("findall", { name = name or "" })) do out[#out + 1] = obj(row.id) end
  return out
end
function Game.Spawn(original, position, rotation, parent)
  local src = type(original) == "table" and original.id or nil
  local name = type(original) == "string" and original or ""
  return obj(call("spawn", { source = src, name = name, position = position, rotation = rotation, parent = parent and parent.id or "" }))
end
-- GFX-14: a decal laid on a surface: Game.SpawnDecal(hit.point, hit.normal, 0.4, "M_BulletHole", 20). It fades and goes after `lifetime` seconds (0 = stays).
function Game.SpawnDecal(position, normal, size, material, lifetime)
  local life = lifetime or 0
  local go = obj(call("decal.spawn", { position = position, normal = normal, size = size or 0.5, material = material or "", lifetime = life }))
  if life > 0 then Game.Destroy(go, life + 1.0) end
  return go
end
function Game.Destroy(go, after)
  if after and after > 0 then
    Game.After(after, function() call("destroy", { target = go.id }) end)
  else
    call("destroy", { target = go.id })
  end
end
function Game.After(seconds, action)
  local t = { at = now + seconds, every = 0, action = action, live = true }
  timers[#timers + 1] = t
  return { Cancel = function() t.live = false end }
end
function Game.Every(seconds, action, first)
  local t = { at = now + (first or seconds), every = seconds, action = action, live = true }
  timers[#timers + 1] = t
  return { Cancel = function() t.live = false end }
end
function __tick(dt)
  now = now + dt
  local i = 1
  while i <= #timers do
    local t = timers[i]
    if not t.live then
      table.remove(timers, i)
    elseif now >= t.at then
      if t.every > 0 then
        t.at = t.at + t.every
        i = i + 1
      else
        t.live = false
        table.remove(timers, i)
      end
      local ok, err = pcall(t.action)
      if not ok then __logerr(tostring(err)) end
    else
      i = i + 1
    end
  end
end

Audio = {}
local Sound = {}
Sound.__index = Sound
function Sound.Stop(self) call("audio.stop", { id = self.id }) end
function Sound.IsPlaying(self) return call("audio.playing", { id = self.id }) end
function Audio.Play(clip, at, volume, pitch, group, loop)
  local id = call("audio.play", { clip = clip, at = at, volume = volume or 1, pitch = pitch or 1, group = group or "Effects", loop = loop or false })
  return setmetatable({ id = id }, Sound)
end
function Audio.SetGroupVolume(group, volume) call("audio.volume", { group = group, volume = volume }) end
function Audio.GroupVolume(group) return call("audio.volume", { group = group }) end
function Audio.StopAll() call("audio.stopall", {}) end

)LUA" // one literal may hold 16380 bytes at most (MSVC C2026)
         R"LUA(
Vfx = {}
local Effect = {}
Effect.__index = Effect
function Effect.Stop(self, clear) call("vfx.stop", { id = self.id, clear = clear or false }) end
function Effect.Set(self, name, value) call("vfx.set", { effect = self.id, name = name, value = value }) return self end
function Vfx.Play(effect, position, rotation, seed)
  local id = call("vfx.play", { effect = effect, at = position, rotation = rotation, seed = seed or 0 })
  return setmetatable({ id = id }, Effect)
end
-- target: an effect from Vfx.Play, or an object with a ParticleSystem
function Vfx.Set(target, name, value) call("vfx.set", { effect = target.id, name = name, value = value }) end

-- AI-1: orders for a NavAgent; the object gets OnNavArrived / OnNavFailed
Nav = {}
function Nav.MoveTo(go, position) call("nav.moveto", { target = go.id, position = position }) end
function Nav.Follow(go, other) call("nav.follow", { target = go.id, other = type(other) == "string" and other or other.id }) end
function Nav.Stop(go) call("nav.stop", { target = go.id }) end
function Nav.Status(go) return call("nav.status", { target = go.id }).status end
function Nav.Remaining(go) return call("nav.remaining", { target = go.id }).remaining end
-- the way between two points: a list of vectors, or nil when there is none
function Nav.Path(from, to)
  local r = call("nav.path", { from = from, to = to })
  if not r.reachable then return nil end
  local out = {}
  for i, p in ipairs(r.points) do out[i] = tovec(p) end
  return out, r.length
end

-- AI-2: the blackboard of a behavior tree, and the end of a "Script" task
BT = {}
function BT.Finish(go, success) call("bt.finish", { target = go.id, success = success ~= false }) end
function BT.Set(go, key, value)
  if type(value) == "table" and value.id then value = value.id end
  call("bt.set", { target = go.id, key = key, value = value })
end
function BT.Get(go, key) return tovec(call("bt.get", { target = go.id, key = key }).value) end

-- AI-3: noises enemies can hear, and what a perception knows
AI = {}
function AI.MakeNoise(position, loudness, source)
  call("ai.noise", { position = position, loudness = loudness or 1, source = source and source.id or "" })
end
function AI.CanSee(go, other) return call("ai.cansee", { target = go.id, other = other.id }).value end
function AI.Target(go) return obj(call("ai.target", { target = go.id }).value) end

)LUA"
         R"LUA(
-- GUI-5 OnGUI: the calls are collected and go to the engine in one request; what was clicked or changed comes back
-- the next frame (Docs/features/on-gui.md). Ids: the window's, then the key or the label, numbered when repeated.
GUI = {}
do
  local cmds, seen, path, news, debugOn
  local function add(kind, label, key, value, a, b, items, rect)
    if not cmds then error("GUI." .. kind .. ": only inside OnGUI", 3) end
    local base = path .. "/" .. (key or (kind .. ":" .. tostring(label)))
    local n = (seen[base] or 0) + 1
    seen[base] = n
    local id = n == 1 and base or (base .. "#" .. n)
    cmds[#cmds + 1] = { kind, id, label or "", value or 0, a or 0, b or 0, items or false, rect or false }
    return id, news[id]
  end
  local function opt(o) if type(o) == "string" then return { key = o } end return o or {} end
  local function box(o) return o.rect and { o.rect[1], o.rect[2], o.rect[3], o.rect[4] } end
  local function control(kind, label, o, value, a, b, items)
    o = opt(o)
    local _, r = add(kind, label, o.key, value, a, b, items, box(o))
    return r
  end
  local function group(kind, key, fn, a)
    local id = add(kind, "", key, 0, a)
    local outer = path
    path = id
    fn()
    path = outer
    cmds[#cmds + 1] = { "end" }
  end
  function GUI.Window(key, title, x, y, width, fn, o)
    o = opt(o)
    if o.debug and not debugOn then return end
    local id = add("win", title, key, o.debug and 1 or 0, x, y, nil, { 0, 0, width or 0, o.height or 0 })
    local outer = path
    path = id
    fn()
    path = outer
    cmds[#cmds + 1] = { "end" }
  end
  function GUI.Horizontal(fn) group("h", nil, fn) end
  function GUI.Vertical(fn) group("v", nil, fn) end
  function GUI.Scroll(key, height, fn) group("scroll", key, fn, height) end
  function GUI.Label(text, o) control("label", tostring(text), opt(o).key and o or { key = "label", rect = opt(o).rect }) end
  function GUI.Button(label, o) return control("button", label, o) == true end
  function GUI.RepeatButton(label, o) return control("repeat", label, o) == true end
  function GUI.Toggle(label, value, o)
    local r = control("toggle", label, o, value and 1 or 0)
    if r == nil then return value end
    return r
  end
  function GUI.Slider(label, value, min, max, o) return control("slider", label, o, value, min, max) or value end
  function GUI.TextField(key, text, o)
    o = opt(o)
    local _, r = add("field", text, key, 0, 0, 0, nil, box(o))
    return r or text
  end
  function GUI.TextArea(key, text, lines, o)
    o = opt(o)
    local _, r = add("area", text, key, 0, lines or 3, 0, nil, box(o))
    return r or text
  end
  -- the chosen index counts from 1, as Lua's lists do
  function GUI.Toolbar(key, selected, items, o)
    o = opt(o)
    local _, r = add("toolbar", "", key, selected - 1, 0, 0, items, box(o))
    return r and r + 1 or selected
  end
  function GUI.SelectionGrid(key, selected, items, columns, o)
    o = opt(o)
    local _, r = add("grid", "", key, selected - 1, columns or 2, 0, items, box(o))
    return r and r + 1 or selected
  end
  function GUI.ProgressBar(fraction, label, o) control("progress", label or "", opt(o).key and o or { key = "progress", rect = opt(o).rect }, fraction) end
  function GUI.Image(path_, width, height, o) control("image", path_, o, 0, width, height) end
  function GUI.Space(pixels) add("space", "", nil, 0, pixels or 8) end

  function __ongui(self, owner)
    local state = call("gui.take", { owner = owner })
    cmds, seen, path, news, debugOn = {}, {}, "", state.r, state.debug
    local ok, err = pcall(self.OnGUI, self)
    local list = cmds
    cmds = nil
    if #list > 0 then call("gui.submit", { owner = owner, cmds = list }) end
    if not ok then error(err, 0) end
  end
end

Physics = {}
function Physics.Raycast(origin, direction, maxDistance, ...)
  local ignore = {}
  for _, g in ipairs({ ... }) do ignore[#ignore + 1] = g.id end
  local r = call("raycast", { origin = origin, dir = direction, max = maxDistance or 1000, ignore = ignore, triggers = false })
  if r == nil then return nil end
  return { object = obj(r.id), point = tovec(r.point), normal = tovec(r.normal), distance = r.distance }
end
function Physics.OverlapSphere(center, radius, name, triggers)
  local out = {}
  for _, id in ipairs(call("overlap", { center = center, radius = radius, triggers = triggers or false })) do
    local o = obj(id)
    if name == nil or o.name == name then out[#out + 1] = o end
  end
  return out
end

Input = {}
function Input.Action(name) return call("input", { action = name }) end
function Input.Pressed(action) return Input.Action(action).pressed == true end
function Input.Released(action) return Input.Action(action).released == true end
function Input.Down(action) return Input.Action(action).down == true end
function Input.Value(action) return Input.Action(action).value end
function Input.EnableContext(name, on) call("inputcontext", { name = name, on = on ~= false }) end

UI = {}
local uiSeenClicks = {}
for _, kind in ipairs({ "Text", "Button", "Image", "Panel", "Bar", "Toggle", "Slider", "Input", "Dropdown", "ScrollView", "SpinBox", "Selector", "Radio", "Tabs", "Menu", "Dialog", "List" }) do
  UI[kind] = function(name)
    local g = Game.Find(name)
    if g == nil then error("UI." .. kind .. ": no object named " .. name, 2) end
    local id = g.id
    local c = component(id, "UIElement")
    -- clicked: true once per click (reading it takes the click, like C#); down / held: the button is held now; hovered
    return setmetatable({}, {
      __index = function(_, k)
        if k == "clicked" then
          local n, was = c.clicks, uiSeenClicks[id] or 0
          uiSeenClicks[id] = n
          return n > was
        end
        if k == "down" or k == "held" then return c.pressed == true end
        if k == "items" then return component(id, "UIList").items end
        if k == "index" then return math.floor(c.value + 0.5) end
        return c[k]
      end,
      __newindex = function(_, k, v)
        if k == "items" then component(id, "UIList").items = type(v) == "table" and table.concat(v, "\n") or v
        elseif k == "index" then c.value = v
        else c[k] = v end
      end,
    })
  end
end

Debug = {}
function Debug.Log(message) call("log", { level = "info", text = tostring(message) }) end
function Debug.LogWarning(message) call("log", { level = "warn", text = tostring(message) }) end
function Debug.LogError(message) call("log", { level = "error", text = tostring(message) }) end
local function draw(op, t, color, duration)
  t.color = color
  t.duration = duration or 0
  call(op, t)
end
function Debug.DrawLine(from, to, color, duration) draw("debug.line", { from = from, to = to }, color, duration) end
function Debug.DrawRay(origin, direction, length, color, duration) draw("debug.ray", { origin = origin, dir = direction, length = length or 10 }, color, duration) end
function Debug.DrawArrow(from, to, color, duration) draw("debug.arrow", { from = from, to = to }, color, duration) end
function Debug.DrawBox(center, size, color, duration) draw("debug.box", { center = center, size = size }, color, duration) end
function Debug.DrawSphere(center, radius, color, duration) draw("debug.sphere", { center = center, radius = radius }, color, duration) end
function Debug.DrawCapsule(from, to, radius, color, duration) draw("debug.capsule", { from = from, to = to, radius = radius }, color, duration) end
function Debug.DrawText(at, text, color, duration) draw("debug.text", { at = at, text = text }, color, duration) end

Settings = {}
function Settings.Get(key, fallback)
  local ok, v = req({ op = "settings.get", key = key })
  if ok then return v end
  return fallback
end
function Settings.Set(key, value) call("settings.set", { key = key, value = value }) end
function Settings.Apply() call("settings.apply", {}) end
function Settings.IsSupported(key) return call("settings.supported", { key = key }) == true end
function Settings.Save() return call("settings.save", {}) end
function Settings.Reset() call("settings.reset", {}) end
function Settings.Resolutions() return call("settings.resolutions", {}) end
function Settings.Choices(key) return call("settings.choices", { key = key }) end
function Settings.Rebind(action) call("rebind.begin", { action = action }) end
function Settings.RebindCancel() call("rebind.cancel", {}) end
function Settings.RebindState()
  local s = call("rebind.state", {})
  return s.waiting, s.key
end
function Settings.RebindCommit(action) return call("rebind.commit", { action = action }).conflicts end
function Settings.Keys(action) return call("rebind.keys", { action = action }) end
function Settings.ResetKeys(action) call("rebind.reset", { action = action }) end

Subtitle = {}
function Subtitle.Show(text, seconds) call("subtitle.show", { text = text, seconds = seconds or 3 }) end
function Subtitle.Hide() call("subtitle.hide", {}) end

function Game.Quit() call("game.quit", {}) end

Save = {}
local saveData = {}
local saveSlot = "main"
function Save.Get(key, fallback)
  local v = saveData[key]
  if v == nil then return fallback end
  return v
end
function Save.Has(key) return saveData[key] ~= nil end
function Save.Set(key, value) saveData[key] = value end
function Save.Remove(key) saveData[key] = nil end
function Save.Clear() saveData = {} end
function Save.Write() return call("save.write", { slot = saveSlot, data = saveData }) ~= nil end
function Save.WriteAs(slot)
  saveSlot = slot
  return Save.Write()
end
function Save.Load(slot)
  slot = slot or "main"
  local v = call("save.read", { slot = slot })
  if v == nil then return false end
  saveData = v
  saveSlot = slot
  return true
end
function Save.Exists(slot)
  for _, s in ipairs(call("save.list", {})) do if s == slot then return true end end
  return false
end
function Save.Delete(slot) call("save.delete", { slot = slot }) end
function Save.Slots() return call("save.list", {}) end
function Save.Info(slot) return call("save.info", { slot = slot }) end

function UI.Open(screen) return obj(call("ui.open", { name = screen })) end
function UI.Close(screen) return call("ui.close", { name = screen }) end
function UI.IsOpen(screen) return call("ui.isopen", { name = screen }) end

-- 4-6b waiting, the same rules as C# await and C++ BTask (Docs/architecture/scripting.md#기다리기): game time (pause,
-- time scale, step), checked after Update, never finished in the frame it started, cancelled when the object is
-- destroyed, its LuaBehaviour disabled, its script reloaded or Play stops. Waits work inside a coroutine: Start, Awake,
-- OnEnable and event methods are one; in Update use self:StartCoroutine(function() ... end).
local waits = {}
local owners = setmetatable({}, { __mode = "k" }) -- coroutine -> object id
local frame = 0
local function park(w, what)
  if not coroutine.isyieldable() then
    error(what .. "() waits only inside a coroutine: Start, an event method or self:StartCoroutine(function() ... end), not Update", 3)
  end
  local co = coroutine.running()
  w.co = co
  w.owner = owners[co] or ""
  w.frame = frame
  waits[#waits + 1] = w
  return coroutine.yield()
end
function Game.Wait(seconds) return park({ at = now + (seconds or 0) }, "wait") end
function Game.NextFrame() return park({}, "nextFrame") end
function Game.WaitUntil(condition) return park({ cond = condition }, "waitUntil") end
function Game.WaitForEvent(name) return park({ event = name, seen = call("events.count", { name = name }) or 0 }, "waitForEvent") end
wait, nextFrame, waitUntil, waitForEvent = Game.Wait, Game.NextFrame, Game.WaitUntil, Game.WaitForEvent
Ragdoll = {} -- 7-1b: the same names as C# and the graph's Api.Ragdoll nodes
function Ragdoll.Enable(go) call("ragdoll.enable", { target = go.id }) end
function Ragdoll.Disable(go) call("ragdoll.disable", { target = go.id }) end
function Ragdoll.BlendTo(go, weight, seconds) call("ragdoll.blend", { target = go.id, weight = weight, seconds = seconds or 0.2 }) end
function Ragdoll.Hit(go, bone, impulse) call("ragdoll.hit", { target = go.id, bone = bone, impulse = impulse }) end
Events = {}
function Events.Emit(name) call("events.emit", { name = name }) end
function Events.Send(name) call("events.emit", { name = name }) end
local function begin(owner, fn, ...)
  local co = coroutine.create(fn)
  owners[co] = owner
  local ok, err = coroutine.resume(co, ...)
  if not ok then error(err, 0) end
  return co
end
local function StartCoroutine(self, fn, ...) return begin(self.object and self.object.id or "", fn, ...) end
function __invoke(fn, self, ...) begin(self and self.object and self.object.id or "", fn, self, ...) end
function __waits()
  local due = {}
  local i = 1
  while i <= #waits do
    local w = waits[i]
    local ready = false
    if w.frame < frame then
      if w.at then ready = now >= w.at
      elseif w.cond then
        local ok, r = pcall(w.cond)
        if not ok then __logerr(tostring(r)) end
        ready = ok and r and true or false
      elseif w.event then ready = (call("events.count", { name = w.event }) or 0) > w.seen
      else ready = true end
    end
    if ready then
      table.remove(waits, i)
      due[#due + 1] = w
    else
      i = i + 1
    end
  end
  for _, w in ipairs(due) do
    if not w.dead then
      local ok, err = coroutine.resume(w.co)
      if not ok then __logerr(tostring(err)) end
    end
  end
  frame = frame + 1 -- after the resumes: what they start waiting for counts from this frame
end
function __cancelwaits(owner)
  local n = 0
  for i = #waits, 1, -1 do
    if waits[i].owner == owner then
      waits[i].dead = true
      table.remove(waits, i)
      n = n + 1
    end
  end
  return n
end
function __waitcount() return #waits end

function Behaviour(class)
  class.__behaviour = true
  if class.StartCoroutine == nil then class.StartCoroutine = StartCoroutine end
  if class.Get == nil then class.Get = function(self, typ) return self.gameObject:Get(typ) end end -- self:Get("Rigidbody")
  if class.GetInChildren == nil then
    class.GetInChildren = function(self, typ) -- this object first, then everything below it
      local c = self.gameObject:Get(typ)
      if c then return c end
      for _, o in ipairs(self.gameObject:Children(true)) do
        c = o:Get(typ)
        if c then return c end
      end
      return nil
    end
  end
  return class
end
local function deepcopy(v)
  if type(v) ~= "table" then return v end
  local c = {}
  for k, x in pairs(v) do c[k] = deepcopy(x) end
  return c
end
function __newself(class, id)
  local self = setmetatable({}, { __index = class })
  for k, v in pairs(class) do
    if type(v) ~= "function" and k ~= "__behaviour" then self[k] = deepcopy(v) end
  end
  self.object = obj(id)
  self.gameObject = self.object
  self.transform = self.object.transform
  return self
end
function __reload(self, class)
  setmetatable(self, { __index = class })
  for k, v in pairs(class) do
    if type(v) ~= "function" and k ~= "__behaviour" and rawget(self, k) == nil then self[k] = deepcopy(v) end
  end
end
function __fixevent(info)
  if type(info) ~= "table" then return info end
  if type(info.other) == "string" then info.other = obj(info.other) end
  info.point = tovec(info.point)
  info.normal = tovec(info.normal)
  return info
end
)LUA";
}

} // namespace bdg
