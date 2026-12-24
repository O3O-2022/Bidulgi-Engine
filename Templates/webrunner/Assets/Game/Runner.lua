-- The whole game: run, jump, coins, a saved best score, restart after a fall. Lua, so it also runs in the browser
-- (bdg build --platform web). Keys: A/D or arrows run, Space/W/Up jump. Touch: ◀ and ▶ start running that way (tap the
-- same button again to stop), 점프 jumps.
-- The platforms are the Ground/Step/Float cubes of the scene; keep this list in step with them (x1, x2, top).
local PLATFORMS = { { -8, 6, 0 }, { 9, 16, 0 }, { 12, 14, 2.5 }, { 19, 32, 0 }, { 23, 26, 2.5 } }
local COINS = 10
local SPEED, GRAVITY, JUMP, HALF_W, HEIGHT, FALL_Y = 6, -28, 11.5, 0.4, 1.2, -8

local M = Behaviour {}

local function reset(self)
  self.x, self.y, self.vy, self.score, self.grounded = 0, 0.6, 0, 0, false
  self.touchDir = 0
  for i = 1, COINS do self.coins[i].taken = false end
  Debug.Log("runner: restart")
end

function M.Start(self)
  Input.EnableContext("Play", true)
  self.coins = {}
  for i = 1, COINS do
    local go = Game.Find("coin" .. i)
    self.coins[i] = { go = go, pos = go.transform.position, taken = false }
  end
  self.camera = Game.Find("camera")
  Save.Load("main")
  self.best = Save.Get("best", 0)
  Debug.Log("runner: best score " .. self.best)
  reset(self)
end

local function jump(self)
  if self.grounded then
    self.vy = JUMP
    self.grounded = false
    Audio.Play("Jump.wav")
    Debug.Log("runner: jump")
  end
end

-- the touch buttons (onClick "Hero:OnLeft" ...): ◀ ▶ set the run direction (tap again to stop), 점프 jumps
function M.OnLeft(self) self.touchDir = self.touchDir == -1 and 0 or -1 end
function M.OnRight(self) self.touchDir = self.touchDir == 1 and 0 or 1 end
function M.OnJump(self) jump(self) end

function M.Update(self, dt)
  dt = math.min(dt, 0.05)
  if Input.Pressed("Jump") then jump(self) end

  local dir = 0
  if Input.Down("Left") then dir = dir - 1 end
  if Input.Down("Right") then dir = dir + 1 end
  if dir == 0 then dir = self.touchDir else self.touchDir = 0 end
  self.x = self.x + dir * SPEED * dt

  -- fall, then land on the top of a platform we pass through
  local prevBottom = self.y - HEIGHT / 2
  self.vy = self.vy + GRAVITY * dt
  self.y = self.y + self.vy * dt
  local bottom = self.y - HEIGHT / 2
  self.grounded = false
  if self.vy <= 0 then
    for _, p in ipairs(PLATFORMS) do
      if self.x > p[1] - HALF_W and self.x < p[2] + HALF_W and prevBottom >= p[3] - 0.05 and bottom <= p[3] then
        self.y = p[3] + HEIGHT / 2
        self.vy = 0
        self.grounded = true
        break
      end
    end
  end
  if self.y < FALL_Y then reset(self) end

  self.transform.position = Vector3(self.x, self.y, 0)
  self.camera.transform.position = Vector3(self.x, 3, 14)

  -- coins: touch = collect; they spin until then
  for i = 1, COINS do
    local c = self.coins[i]
    if not c.taken then
      local dx, dy = c.pos.x - self.x, c.pos.y - self.y
      if dx * dx + dy * dy < 0.8 then
        c.taken = true
        c.go.transform.position = Vector3(c.pos.x, -100, 0)
        self.score = self.score + 1
        Audio.Play("Coin.wav")
        Debug.Log("runner: coin " .. self.score)
        if self.score > self.best then
          self.best = self.score
          Save.Set("best", self.best)
          Save.Write()
          Debug.Log("runner: best " .. self.best)
        end
      else
        c.go.transform.rotation = Vector3(0, (c.go.transform.rotation.y or 0) + 180 * dt, 0)
      end
    end
  end
  UI.Text("score").text = "점수 " .. self.score
  UI.Text("best").text = "최고 " .. self.best
end

return M
