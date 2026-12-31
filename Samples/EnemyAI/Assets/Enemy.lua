-- The guard's part of the behavior tree (Assets/Enemy.btree): the "Attack" task and what it says.
local M = Behaviour {}

function M.Start(self)
  self.lost = false
  print("enemy: patrolling")
end

function M.OnTargetSeen(self) print("enemy: sees the player, chasing") end
function M.OnNoiseHeard(self) print("enemy: heard something") end
function M.OnTargetLost(self)
  self.lost = true
  print("enemy: lost the player")
end
function M.OnNavArrived(self)
  if self.lost and AI.Target(self.gameObject) == nil then
    self.lost = false
    print("enemy: back on patrol")
  end
end

-- the tree's "Script" task named Attack: it ends when BT.Finish is called
function M.Attack(self)
  print("enemy: attack")
  wait(0.3) -- the swing: the player can still get away
  local player = Game.Find("Player")
  if Vector3.Distance(self.transform.position, player.transform.position) < 2.6 then Events.Emit("PlayerHit") end
  wait(0.3)
  BT.Finish(self.gameObject, true)
end

-- a debug window (left out of a Shipping build): what the guard is doing, and a few knobs
function M.OnGUI(self)
  GUI.Window("enemy", "적 (디버그)", 24, 150, 280, function()
    local tree, eyes, nav = self:Get("BehaviorTree"), self:Get("AIPerception"), self:Get("NavAgent")
    GUI.Label("행동: " .. tree.running)
    GUI.Label(eyes.canSee and "플레이어가 보임" or "안 보임")
    local speed = nav.speed
    local chosen = GUI.Slider("속도", speed, 0, 6)
    if chosen ~= speed then nav.speed = chosen end
    local thinking = tree.enabled
    if GUI.Toggle("생각하기", thinking) ~= thinking then tree.enabled = not thinking end
    GUI.Horizontal(function()
      if GUI.Button("소리 내기") then AI.MakeNoise(self.transform.position, 1) end
      if GUI.Button("잊기") then eyes:Forget() end
    end)
  end, { debug = true })
end

return M
