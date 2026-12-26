--!strict
-- Transform declaration records into the fields actually injected on an instance.
export type function PropertiesOf(schema)
    local result = types.newtable()
    for key, prop in schema:properties() do
        result:setproperty(key, prop.read:readproperty(types.singleton("default")))
    end
    return result
end

export type function PublicOf(schema)
    local result = types.newtable()
    for key, prop in schema:properties() do
        local fn = prop.read
        if fn:is("table") then
            local value = fn:readproperty(types.singleton("get")):returns().head[1]
            if fn:readproperty(types.singleton("set")) then
                result:setproperty(key, value)
            else
                result:setreadproperty(key, value)
            end
        else
            local params, returns = fn:parameters(), fn:returns()
            local proxy = types.newfunction()
            params.head[1] = types.unknown
            proxy:setparameters(params.head, params.tail)
            proxy:setreturns(returns.head, returns.tail)
            result:setreadproperty(key, proxy)
        end
    end
    return result
end

type Queries = {
    GetScript: <T>(Queries, {read Public: T}) -> T?,
    GetScripts: <T>(Queries, {read Public: T}) -> {T},
}
export type Behaviour<P> = ScriptBehaviour & Queries & PropertiesOf<P>

local function Expose<T>(members: T): PublicOf<T>
    return members :: any
end

local function ReadOnly<S, V>(get: (S) -> V): {get: (S) -> V}
    return {get = get}
end

local function Property<S, V>(spec: {get: (S) -> V, set: (S, V) -> ()})
    return spec
end

return table.freeze({Expose = Expose, ReadOnly = ReadOnly, Property = Property})
