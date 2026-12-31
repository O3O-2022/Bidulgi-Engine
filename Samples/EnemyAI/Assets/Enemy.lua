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

return M
