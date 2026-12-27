--!strict
local Script = require("engine://Script")
local FloatingMotion = require("res://scripts/FloatingMotion")
local properties = {speed = Engine.Property.Number(1)}

local function invalid(self: Script.Behaviour<typeof(properties)>)
    self.speed = "fast"
    self.gameObject.transform = self.gameObject.transform
    local peer = self:GetScript(FloatingMotion)
    if peer then
        peer:Reset()
        peer.phase = 0
        peer:OnStart()
    end
end
return invalid
