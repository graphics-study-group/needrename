#include <Asset/AssetRuntime.h>
#include <Core/Functional/Time.h>
#include <Framework/Input/Input.h>
#include <Render/RenderRuntime.h>
#include <Render/RenderSystem.h>

#include <SDL3/SDL.h>

#include <Asset/AssetManager/AssetManager.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/Script/Asset/ScriptAsset.h>
#include <Framework/Script/Component/ScriptComponent.h>
#include <Framework/Script/ScriptSystem.h>
#include <Framework/World/Scene.h>
#include <Framework/World/WorldSystem.h>

#include <cassert>
#include <iostream>
#include <string>

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "script_runtime_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    ScriptAsset *MakeScript(AssetManager &asset_manager, const std::string &name, const std::string &source) {
        auto *asset = asset_manager.CreateAsset<ScriptAsset>();
        asset->m_name = name;
        asset->SetSource(source);
        return asset;
    }

    ScriptComponent *AddScriptComponent(
        Scene &scene, GameObject &game_object, ScriptAsset &asset, const ScriptPropertyBag &properties = {}
    ) {
        ScriptComponent &component = scene.CreateComponent<ScriptComponent>(game_object);
        component.m_script_asset = AssetRef(&asset);
        component.m_properties = properties;
        return &component;
    }

    const char *PROBE_SOURCE = R"LUAU(
local Probe = {}

Probe.Properties = {
    speed = { kind = "number", default = 1 },
    label = { kind = "string", default = "probe" },
    mode = { kind = "enum", default = "Slow" },
}

function Probe:OnStart()
    assert(self:GetComponent(Engine.ScriptComponent))
    assert(#self:GetComponents(Engine.ScriptComponent) >= 1)
    assert(not pcall(function() self:GetComponent("Engine::ScriptComponent") end))
    assert(type(Engine.Input.IsKeyDown(Engine.Key.W)) == "boolean")
    assert(self.gameObject.m_name == nil and self.gameObject.GetTransformRef == nil)
    assert(not pcall(function() self.gameObject.transform = {} end))
    assert(not pcall(function() self.gameObject.transform.position = "no" end))
    self.starts = (self.starts or 0) + 1
    self.gameObject.name = "started:" .. self.label
    -- A nil handle clears the parent.
    self.gameObject:SetParent(nil)
end

function Probe:OnUpdate()
    self.updates = (self.updates or 0) + 1
    self.gameObject.name = string.format("%s|%d|%g", self.label, self.updates, self.speed)
end

function Probe:OnScriptCall(text)
    self.called = (self.called or 0) + 1
    self.gameObject.name = "called:" .. tostring(text)
end

function Probe:OnStop()
    self.gameObject.name = "stopped"
end

Probe.Public = { OnScriptCall = Probe.OnScriptCall }
return Probe
)LUAU";

    const char *MOTION_SOURCE = R"LUAU(
local Motion = {}

function Motion:OnUpdate()
    local transform = self.gameObject.transform
    transform.position = transform.position + vector.create(0, 0, Engine.Time.GetDeltaTime())
end

return Motion
)LUAU";

    const char *FAILER_SOURCE = R"LUAU(
local Failer = {}

function Failer:OnUpdate()
    error("intentional failure")
end

return Failer
)LUAU";

    const char *OBSERVER_SOURCE = R"LUAU(
local Observer = {}

Observer.Properties = {
    target = { kind = "object", default = nil },
}

function Observer:OnUpdate()
    local name = nil
    if self.target ~= nil then
        name = self.target.name
    end
    if name == nil then
        self.gameObject.name = "target-gone"
    else
        self.gameObject.name = name
    end
end

return Observer
)LUAU";

    const char *DEAD_CALLER_SOURCE = R"LUAU(
local DeadCaller = {}

DeadCaller.Properties = {
    target = { kind = "object", default = nil },
}

function DeadCaller:OnUpdate()
    -- Expired proxies return nil for fields and report method calls as errors.
    local transform = self.target:GetParent() or self.target.transform
    self.gameObject.name = tostring(transform ~= nil)
end

return DeadCaller
)LUAU";
} // namespace

int main() {
    {
        MainClass early;
        StartupOptions options{};
        options.instantQuit = true;
        early.Initialize(&options, SDL_INIT_VIDEO);
        early.Shutdown();
        Check(!early.TryGetSystem<WorldSystem>(), "early quit creates no world");
    }
    {
        MainClass partial;
        StartupOptions options{};
        options.headless = true;
        options.resol_x = 0;
        bool failed = false;
        try {
            partial.Initialize(&options, SDL_INIT_VIDEO);
        } catch (const std::logic_error &) {
            failed = true;
        }
        Check(
            failed && !partial.TryGetSystem<RenderSystem>() && !partial.TryGetSystem<AssetManager>()
                && !GetAssetRuntime().asset_manager && !GetRenderRuntime().render_system,
            "invalid headless extent unwinds a partially created renderer and its dependencies"
        );
    }
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Runtime Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);

    auto world = main_class->TryGetSystem<WorldSystem>();
    Scene &scene = world->GetMainSceneRef();
    auto renderer = &main_class->GetSystem<RenderSystem>();
    Check(&main_class->GetSystem<WorldSystem>() == world, "required and optional world access agree across DLLs");
    auto &temporary = world->CreateScene();
    Check(
        &temporary.GetSystem<RenderSystem>() == renderer && !temporary.IsRenderingEnabled()
            && !temporary.GetPhysicsScene(),
        "import scene borrows systems without enabling rendering or physics"
    );
    AssetManager &asset_manager = main_class->GetSystem<AssetManager>();

    ScriptAsset *probe_asset = MakeScript(asset_manager, "probe", PROBE_SOURCE);
    Check(
        main_class->GetSystem<ScriptSystem>().Game().Properties(*probe_asset).size() == 3,
        "the probe declares three properties"
    );

    GameObject &game_object = scene.CreateGameObject();
    game_object.m_name = "subject";
    ScriptComponent *probe = AddScriptComponent(scene, game_object, *probe_asset);
    const ComponentHandle probe_handle = probe->GetHandle();
    scene.FlushCmdQueue();
    Check(
        !probe->TryGetSystem<Input>() && &probe->GetSystem<RenderSystem>() == renderer,
        "headless component resolves its scene services"
    );
    Check(!probe->IsRunning(), "Awake prepares an instance without starting it");
    scene.ProcessEvents();
    Check(probe->IsRunning(), "Init transitions the instance to running");
    Check(game_object.m_name == "started:probe", "the start callback ran once with the declared default");

    for (int i = 0; i < 3; i++) {
        scene.AddTickEvent();
        scene.ProcessEvents();
    }
    Check(game_object.m_name == "probe|3|1", "the update callback ran once per frame with the property value");

    Check(probe->SetProperty("speed", ScriptPropertyValue::MakeNumber(10)), "a number property is accepted");
    Check(!probe->SetProperty("speed", ScriptPropertyValue::MakeString("nope")), "a mismatched value is rejected");
    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(game_object.m_name == "probe|4|10", "the pushed value reaches the running instance on its next update");

    // An update error disables only the failing instance.
    ScriptAsset *failer_asset = MakeScript(asset_manager, "failer", FAILER_SOURCE);
    GameObject &failing_object = scene.CreateGameObject();
    failing_object.m_name = "failing";
    ScriptComponent *failer = AddScriptComponent(scene, failing_object, *failer_asset);
    const ComponentHandle failer_handle = failer->GetHandle();
    scene.FlushCmdQueue();

    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(failer->IsDisabledByError(), "a throwing update disables that instance");
    Check(probe->IsRunning(), "other script instances keep running");

    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(game_object.m_name == "probe|6|10", "the healthy instance kept updating after the failure");

    {
        auto &sibling_owner = scene.CreateGameObject();
        auto *sibling = AddScriptComponent(scene, sibling_owner, *probe_asset);
        scene.FlushCmdQueue();
        scene.ProcessEvents();
        Check(sibling->IsRunning(), "two instances share the same source");
        const auto untouched = sibling_owner.m_name;
        ScriptEnvironment &runtime = main_class->GetSystem<ScriptSystem>().Game();
        Check(runtime.CallPublic(*probe, "OnScriptCall", {std::string("ping")}), "public call");
        Check(game_object.m_name == "called:ping", "argument values reach the script faithfully");
        Check(sibling_owner.m_name == untouched, "only the addressed instance receives the call");
        Check(!runtime.CallPublic(*probe, "OnStart", {}), "lifecycle methods are private");
    }

    ScriptAsset *observer_asset = MakeScript(asset_manager, "observer", OBSERVER_SOURCE);
    ScriptAsset *dead_caller_asset = MakeScript(asset_manager, "dead_caller", DEAD_CALLER_SOURCE);

    GameObject &target_object = scene.CreateGameObject();
    target_object.m_name = "target";
    const ObjectHandle target_handle = target_object.GetHandle();

    GameObject &watching_object = scene.CreateGameObject();
    watching_object.m_name = "watching";
    ScriptPropertyBag observer_bag{};
    observer_bag.Set("target", ScriptPropertyValue::MakeObjectHandle(target_handle));
    ScriptComponent *observer = AddScriptComponent(scene, watching_object, *observer_asset, observer_bag);

    GameObject &calling_object = scene.CreateGameObject();
    calling_object.m_name = "calling";
    ScriptPropertyBag caller_bag{};
    caller_bag.Set("target", ScriptPropertyValue::MakeObjectHandle(target_handle));
    ScriptComponent *dead_caller = AddScriptComponent(scene, calling_object, *dead_caller_asset, caller_bag);

    scene.FlushCmdQueue();
    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(watching_object.m_name == "target", "a proxy property reads the live target");
    Check(calling_object.m_name == "true", "a method call on a live object returns its result");
    Check(dead_caller->IsRunning(), "the caller is still healthy while its target lives");

    scene.RemoveGameObject(target_handle);
    scene.FlushCmdQueue();

    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(watching_object.m_name == "target-gone", "a destroyed target reads as nil");
    Check(dead_caller->IsDisabledByError(), "a method call on a destroyed target is contained per instance");
    Check(observer->IsRunning(), "the observer (a read-only user) stays enabled");

    GameObject &stopping_object = scene.CreateGameObject();
    stopping_object.m_name = "stopping";
    ScriptComponent *stopping = AddScriptComponent(scene, stopping_object, *probe_asset);
    const ComponentHandle stopping_handle = stopping->GetHandle();
    scene.FlushCmdQueue();
    scene.ProcessEvents();

    scene.RemoveComponent(stopping_handle);
    scene.FlushCmdQueue();
    Check(stopping_object.m_name == "stopped", "destruction runs the stop callback with a live VM");

    GameObject &moving = scene.CreateGameObject();
    moving.GetTransformRef().SetPosition({1.0f, 2.0f, 0.0f});
    auto *motion_asset = MakeScript(asset_manager, "motion", MOTION_SOURCE);
    auto *motion = AddScriptComponent(scene, moving, *motion_asset);
    scene.FlushCmdQueue();
    auto &time = main_class->GetSystem<TimeSystem>();
    time.NextFrame();
    scene.AddTickEvent();
    scene.ProcessEvents();
    Check(motion->IsRunning(), "the transform and frame time bindings are callable");
    Check(
        moving.GetTransform().GetPosition() == glm::vec3(1.0f, 2.0f, time.GetDeltaTimeInSeconds()),
        "SetPosition writes the current frame delta in seconds through the live transform"
    );

    // Startup failure must not skip cleanup or cause a second start.
    auto &failed_owner = scene.CreateGameObject();
    auto *failed_asset = MakeScript(asset_manager, "failed_start", R"(
        return {
            OnStart = function(self) self.gameObject.name = "attempt" error("expected startup failure") end,
            OnStop = function(self) self.gameObject.name ..= "|stop" end,
        }
    )");
    auto *failed_script = AddScriptComponent(scene, failed_owner, *failed_asset);
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    Check(failed_script->IsDisabledByError(), "startup failure disables only that instance");
    scene.RemoveComponent(failed_script->GetHandle());
    scene.FlushCmdQueue();
    Check(failed_owner.m_name == "attempt|stop", "failed startup receives one stop before handle removal");

    // Leave active instances for world shutdown.
    auto lifetime = main_class->GetSystem<ScriptSystem>().Game().Lifetime();

    main_class->Shutdown();
    main_class->Shutdown();
    Check(lifetime.expired() && !main_class->TryGetSystem<ScriptSystem>(), "bindings and VM retired");
    Check(!main_class->TryGetSystem<WorldSystem>() && !main_class->TryGetSystem<RenderSystem>(), "systems retired");
    Check(!GetRenderRuntime().render_system && !GetAssetRuntime().asset_manager, "runtime contexts retired");

    MainClass failed_host;
    bool registration_failed = false;
    try {
        failed_host.Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO, 0, [&] {
            Check(!failed_host.TryGetSystem<ScriptSystem>(), "registration precedes VM creation");
            throw std::runtime_error("application registration failed");
        });
    } catch (const std::runtime_error &error) {
        registration_failed = std::string(error.what()) == "application registration failed";
    }
    Check(
        registration_failed && !failed_host.TryGetSystem<ScriptSystem>() && !failed_host.TryGetSystem<RenderSystem>()
            && !GetAssetRuntime().asset_manager,
        "failed host registration rolls back dependencies"
    );

    (void)failer_handle;
    (void)probe_handle;

    if (g_failures != 0) {
        std::cerr << "script_runtime_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "script_runtime_test PASSED" << std::endl;
    return 0;
}
