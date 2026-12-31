-- WASD moves, Space shouts. Left alone for 2 seconds the player runs a demo: walk up, shout, get chased, run off.
local SPEED, DEMO_SPEED = 5, 7.5
local DEMO = { -- { x, z, seconds to stay there, shout on arrival }
  { 2, 0, 0, false }, { -3, 0, 2.5, true }, { 2, 0, 0, false }, { 13, 0, 0, false }, { 13, -8, 0, false }, { 6, -8, 60, false },
}

local M = Behaviour {}

function M.Start(self)
  self.hp, self.time, self.demo, self.point, self.stay = 100, 0, false, 1, 0
  self.byHand = false
  self.home = self.transform.position
  while true do
    waitForEvent("PlayerHit")
    self.hp = self.hp - 20
    print("player: hit, hp " .. self.hp)
    if self.hp <= 0 then
      print("player: down, back to the start")
      self.hp = 100
      self.transform.position = self.home
      self.point, self.stay = 1, 0
    end
    UI.Text("hp").text = "HP " .. self.hp
  end
end

function M.Update(self, dt)
  local move = Input.Value("Move")
  local x, z = move[1], -move[2]
  if x ~= 0 or z ~= 0 or Input.Pressed("Jump") then self.byHand, self.demo = true, false end
  if Input.Pressed("Jump") then AI.MakeNoise(self.transform.position, 1, self.gameObject) end
  self.time = self.time + dt
  if not self.byHand and not self.demo and self.time > 2 then
    self.demo = true
    print("player: demo starts")
  end
  local speed = SPEED
  if self.demo and DEMO[self.point] then
    local p = DEMO[self.point]
    local here = self.transform.position
    local dx, dz = p[1] - here.x, p[2] - here.z
    local far = math.sqrt(dx * dx + dz * dz)
    if far > 0.3 then
      x, z, speed = dx / far, dz / far, DEMO_SPEED
    else
      x, z = 0, 0
      if self.stay == 0 and p[4] then
        print("player: shouts")
        AI.MakeNoise(here, 1, self.gameObject)
      end
      self.stay = self.stay + dt
      if self.stay >= p[3] then self.point, self.stay = self.point + 1, 0 end
    end
  end
  local body = self.gameObject:Get("Rigidbody")
  body.velocity = Vector3(x * speed, body.velocity.y, z * speed)
end

return M
