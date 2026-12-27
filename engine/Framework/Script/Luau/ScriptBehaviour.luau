-- Native lookup is captured once during installation, before sealing the environment.
local lookup = ...
local Behaviour = {}

local function declaration(kind)
    return function(value, options)
        local spec = table.clone(options or {})
        spec.kind = kind
        spec.default = value
        return spec
    end
end

Engine.Property = table.freeze({
    Number = declaration("number"),
    Boolean = declaration("bool"),
    String = declaration("string"),
    Vector = declaration("vector"),
    Enum = declaration("enum"),
    GameObject = declaration("object"),
    Component = function(token) return {kind = "component", token = token} end,
    Asset = function(token) return {kind = "asset", token = token} end,
})

-- Resolve every operation, including a previously cached method. Never retain self.
local function publicProxy(resolve, members)
    return setmetatable({}, {
        __metatable = "Script",
        __index = function(_, key)
            local member = members[key]
            if type(member) == "function" then
                return function(_, ...)
                    local target = resolve()
                    return member(target, ...)
                end
            end
            assert(member and member.get, "unknown public property")
            return member.get(resolve())
        end,
        __newindex = function(_, key, value)
            local member = members[key]
            assert(type(member) == "table" and member.set, "private or read-only property")
            member.set(resolve(), value)
        end,
    })
end

function Behaviour:GetScripts(module)
    local results = lookup(self.gameObject, module)
    for index, resolve in results do
        results[index] = publicProxy(resolve, module.Public or {})
    end
    return results
end

function Behaviour:GetScript(module)
    local matches = self:GetScripts(module)
    assert(#matches <= 1, "ambiguous script, use GetScripts")
    return matches[1]
end

function Behaviour:GetComponent(token)
    return Engine.GetComponent(self.gameObject, token)
end

function Behaviour:GetComponents(token)
    return Engine.GetComponent(self.gameObject, token, true)
end

function Behaviour:Log(message)
    Engine.Log.Info(tostring(message))
end

return table.freeze(Behaviour)
