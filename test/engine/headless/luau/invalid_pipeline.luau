--!strict
local function invalid(cmd: RenderCommandTable)
    cmd:DrawFullscreen(1, {})
    cmd:DrawFullscreen("res://reader.asset", "texture")
    cmd:DrawFullscreen("res://reader.asset", true)
end
return invalid
