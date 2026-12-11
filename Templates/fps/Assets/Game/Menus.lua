-- The menus (Assets/UI/MainMenu.ui, PauseMenu.ui, made in the UI Designer): buttons name "Menus:OnPlay" etc. as their
-- onClick, which calls these functions. P or the pad's Start opens / closes the pause menu; arrow keys / d-pad + Enter / A
-- move and press in a menu. UI.Open("MainMenu") shows the first screen (from the pause menu's "처음 화면").
return Behaviour {
  OnPlay = function(self) UI.Close("MainMenu") end,
  OnResume = function(self) UI.Close("PauseMenu") end,
  OnMainMenu = function(self)
    UI.Close("PauseMenu")
    UI.Open("MainMenu")
  end,
  OnQuit = function(self) print("quit pressed (a built game would exit here)") end,
  Update = function(self, dt)
    if Input.Pressed("Pause") then
      if UI.IsOpen("PauseMenu") then UI.Close("PauseMenu") else UI.Open("PauseMenu") end
    end
  end,
}
