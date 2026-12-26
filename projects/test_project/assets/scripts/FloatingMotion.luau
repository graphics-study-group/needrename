local FloatingMotion = {}

FloatingMotion.Properties = {
    amplitude = { kind = "number", default = 1 },
    frequency = { kind = "number", default = 1 }, -- cycles per second
    enabled = { kind = "bool", default = true },
    direction = { kind = "vector", default = vector.create(0, 0, 1) },
}

type Motion = {
    gameObject: Engine_GameObject,
    amplitude: number,
    frequency: number,
    enabled: boolean,
    direction: vector,
    origin: vector,
    phase: number,
}

function FloatingMotion.OnStart(self: Motion)
    self.origin = self.gameObject:GetTransform():GetPosition()
    self.phase = 0
end

function FloatingMotion.OnUpdate(self: Motion)
    if not self.enabled then
        return
    end

    self.phase = (self.phase + self.frequency * Engine.GetDeltaTime()) % 1
    local offset = self.amplitude * math.sin(2 * math.pi * self.phase)
    self.gameObject:GetTransformRef():SetPosition(self.origin + self.direction * offset)
end

return FloatingMotion
