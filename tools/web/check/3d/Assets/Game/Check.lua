-- tools/web/check.ps1: keys, mouse, touch, sound and saves, reported as "CHK ..." lines on the console.
local M = Behaviour {}
local frames, jumps, fires, xs = 0, 0, 0, 0
function M.Start(self)
  Input.EnableContext("Play", true)
  self.loaded = Save.Load("main")
  self.saved = Save.Get("count", 0)
  Audio.Play("beep.wav", nil, 1.0, 1.0, nil, true)
  Debug.Log(string.format("CHK start loaded=%s saved=%d", tostring(self.loaded), self.saved))
end
function M.Update(self, dt)
  frames = frames + 1
  local dir = 0
  if Input.Down("Right") then dir = dir + 1 end
  if Input.Down("Left") then dir = dir - 1 end
  xs = xs + dir * 3 * dt
  self.transform.position = Vector3(xs, 0.5, 0)
  if Input.Pressed("Jump") then
    jumps = jumps + 1
    self.saved = self.saved + 1
    Save.Set("count", self.saved)
    Save.Write()
  end
  if Input.Pressed("Fire") then fires = fires + 1 end
  local text = string.format("x %.2f jumps %d fires %d saved %d", xs, jumps, fires, self.saved)
  UI.Text("hud_text").text = text
  if frames % 20 == 0 then Debug.Log(string.format("CHK x=%.2f jumps=%d fires=%d saved=%d", xs, jumps, fires, self.saved)) end
end
return M
