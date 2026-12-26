--!strict
local Script = require("engine://Script")
local FloatingMotion = {}

FloatingMotion.Properties = {
    amplitude = Engine.Property.Number(1),
    frequency = Engine.Property.Number(1),
    enabled = Engine.Property.Boolean(true),
    direction = Engine.Property.Vector(vector.create(0, 0, 1)),
}

type Motion = Script.Behaviour<typeof(FloatingMotion.Properties)> & {
    origin: vector,
    phase: number,
}

function FloatingMotion.OnStart(self: Motion)
    self.origin = self.gameObject.transform.position
    self.phase = 0
end

function FloatingMotion.OnUpdate(self: Motion)
    if not self.enabled then
        return
    end

    self.phase = (self.phase + self.frequency * Engine.Time.GetDeltaTime()) % 1
    local offset = self.amplitude * math.sin(2 * math.pi * self.phase)
    self.gameObject.transform.position = self.origin + self.direction * offset
end

return FloatingMotion
