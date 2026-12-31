-- Pixel hop: run, jump, collect coins on a tile level. All Lua, so the same files run on the desktop and in the browser.
-- Keys: A/D or arrows run, Space/W/Up jump. Touch: hold ◀ ▶ to run, 점프 jumps (UI.Button(...).down / .clicked).
-- The level is the Ground Tilemap: this script reads its chunks (16 x 16 letters, top row first) and treats every
-- painted tile as solid, so paint with the Tilemap tool in the Scene view and the hero collides with what you painted.
local SPEED, GRAVITY, JUMP, HALF_W, HEIGHT, FALL_Y = 6, -30, 11.5, 0.34, 0.9, -8
local COINS = 10

local M = Behaviour {}

-- the tiles: solid[x .. "," .. y] = true for every painted cell (tile (x, y) covers x..x+1, y..y+1)
local function readLevel()
  local solid = {}
  local chunks = Game.Find("Ground"):Get("Tilemap").chunks
  for _, c in ipairs(chunks) do
    for r, row in ipairs(c.rows) do
      for k = 1, #row do
        if row:sub(k, k) ~= "." then solid[(c.x * 16 + k - 1) .. "," .. (c.y * 16 + 16 - r)] = true end
      end
    end
  end
  return solid
end

local function blocked(self, x, y)
  -- any solid tile inside the hero's box (feet at y, HEIGHT tall, 2 * HALF_W wide)
  for tx = math.floor(x - HALF_W), math.floor(x + HALF_W) do
    for ty = math.floor(y + 0.001), math.floor(y + HEIGHT - 0.001) do
      if self.solid[tx .. "," .. ty] then return true end
    end
  end
  return false
end

local function reset(self)
  self.x, self.y, self.vy, self.score, self.grounded, self.facing = 1.5, 1.2, 0, 0, false, 1
  for i = 1, COINS do self.coins[i].taken = false; self.coins[i].go.transform.position = self.coins[i].pos end
  Debug.Log("hop: restart")
end

function M.Start(self)
  Input.EnableContext("Play", true)
  self.solid = readLevel()
  self.sprite = Game.Find("Hero"):Get("Sprite")
  self.anim = Game.Find("Hero"):Get("SpriteAnimator")
  self.camera = Game.Find("camera")
  self.coins = {}
  for i = 1, COINS do
    local go = Game.Find("coin" .. i)
    self.coins[i] = { go = go, pos = go.transform.position, taken = false }
  end
  Save.Load("main")
  self.best = Save.Get("best", 0)
  self.state = ""
  reset(self)
  Debug.Log("hop: level read, best " .. self.best)
end

local function jump(self)
  if self.grounded then
    self.vy = JUMP
    self.grounded = false
    Audio.Play("Jump.wav")
    Debug.Log("hop: jump")
  end
end

function M.Update(self, dt)
  dt = math.min(dt, 0.05)
  if Input.Pressed("Jump") or UI.Button("btnJump").clicked then jump(self) end
  local dir = 0
  if Input.Down("Left") or UI.Button("btnLeft").down then dir = dir - 1 end
  if Input.Down("Right") or UI.Button("btnRight").down then dir = dir + 1 end
  if dir ~= 0 then self.facing = dir end

  -- move along x, then along y; a blocked step stops at the tile
  local nx = self.x + dir * SPEED * dt
  if not blocked(self, nx, self.y) then self.x = nx end
  self.vy = self.vy + GRAVITY * dt
  local ny = self.y + self.vy * dt
  if blocked(self, self.x, ny) then
    if self.vy < 0 then self.y = math.floor(ny + 0.001) + 1 end -- land on the top of the tile
    self.vy = 0
  else
    self.y = ny
  end
  -- standing: a tile just below the feet (a probe, so a very short frame cannot hover a hair above the tile and miss the jump)
  self.grounded = self.vy <= 0 and blocked(self, self.x, self.y - 0.02)
  if self.y < FALL_Y then reset(self) end

  self.transform.position = Vector3(self.x, self.y, 0)
  self.camera.transform.position = Vector3(math.max(self.x, 10.7), 5, 10)

  -- the picture: which clip, and which way it looks
  local state = not self.grounded and (self.vy > 0 and "Jump" or "Fall") or (dir ~= 0 and "Run" or "Idle")
  if state ~= self.state then
    self.state = state
    self.anim:Play(state)
  end
  self.sprite.flipX = self.facing < 0

  -- coins: touch = collect
  for i = 1, COINS do
    local c = self.coins[i]
    if not c.taken then
      local dx, dy = c.pos.x - self.x, c.pos.y - (self.y + HEIGHT / 2)
      if dx * dx + dy * dy < 0.7 then
        c.taken = true
        c.go.transform.position = Vector3(c.pos.x, -100, 0)
        self.score = self.score + 1
        Audio.Play("Coin.wav")
        Debug.Log("hop: coin " .. self.score)
        if self.score > self.best then
          self.best = self.score
          Save.Set("best", self.best)
          Save.Write()
          Debug.Log("hop: best " .. self.best)
        end
      end
    end
  end
  UI.Text("score").text = "점수 " .. self.score
  UI.Text("best").text = "최고 " .. self.best
end

return M
