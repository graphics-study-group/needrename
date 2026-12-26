#include "ScriptComponent.h"

#include <SDL3/SDL.h>

#include <Framework/World/Scene.h>

namespace Engine {
    /** @brief Attach the script component to its owning game object. */
    ScriptComponent::ScriptComponent(const GameObject &parent) : Component(parent) {
    }

    /** @brief Release the script instance and its asset. */
    ScriptComponent::~ScriptComponent() = default;

    void ScriptComponent::OnDestroy() {
        StopInstance();
        const auto id = GetHandle();
        std::erase_if(GetSystem<ScriptSystem>().m_components, [id](auto other) {
            return id.GetID() == other.GetID() && id.GetSceneID() == other.GetSceneID();
        });
        if (m_script_asset.IsAcquired()) m_script_asset.Release();
    }

    void ScriptComponent::StopInstance() {
        m_failed = false;
        const bool started = m_started;
        m_started = false;
        m_running = false;
        if (m_instance == ScriptInstance{}) {
            return;
        }
        if (auto *runtime = GetSystem<ScriptSystem>().ActiveGame()) {
            runtime->DestroyInstance(m_instance, started);
        }
        m_instance = ScriptInstance{};
    }

    /** @brief Create the instance when a script asset is assigned. */
    void ScriptComponent::Awake() {
        GetSystem<ScriptSystem>().m_components.push_back(GetHandle());
        if (!m_script_asset.IsValid()) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_APPLICATION,
                "[script] component on '%s' has no script asset assigned",
                GetParentGameObject() != nullptr ? GetParentGameObject()->m_name.c_str() : "<unnamed>"
            );
            return;
        }
        if (auto *asset = m_script_asset.as<ScriptAsset>()) m_class_name = asset->m_name;
        PrepareInstance();
    }

    void ScriptComponent::PrepareInstance() {
        if (m_script_asset.IsValid() && m_instance == ScriptInstance{} && GetSystem<ScriptSystem>().ActiveGame())
            Instantiate();
    }

    /** @brief Start the instance through OnStart. */
    void ScriptComponent::Init() {
        if (m_instance == ScriptInstance{} || m_failed) {
            return;
        }
        auto *runtime = GetSystem<ScriptSystem>().ActiveGame();
        if (runtime == nullptr || m_started) return;
        m_started = true;
        m_running = runtime->CallCallback(m_instance, "OnStart");
        m_failed = !m_running;
    }

    /** @brief Run OnUpdate and suspend callbacks on failure. */
    void ScriptComponent::Tick() {
        if (!m_running) return;
        if (m_instance == ScriptInstance{} || m_failed) {
            return;
        }
        auto *runtime = GetSystem<ScriptSystem>().ActiveGame();
        if (runtime == nullptr) {
            return;
        }
        if (!runtime->CallCallback(m_instance, "OnUpdate")) {
            m_failed = true;
        }
    }

    /** @brief Check whether the instance can receive callbacks. */
    bool ScriptComponent::IsRunning() const noexcept {
        return m_running && m_instance != ScriptInstance{} && !m_failed;
    }

    /** @brief Return the class name associated with the component. */
    const std::string &ScriptComponent::GetScriptClassName() const noexcept {
        return m_class_name;
    }

    /** @brief Return the runtime handle for this instance. */
    ScriptInstance ScriptComponent::GetInstanceHandle() const noexcept {
        return m_instance;
    }

    /** @brief Read the property schema of the assigned asset. */
    const std::vector<ScriptPropertyDeclaration> &ScriptComponent::GetDeclaredProperties() const noexcept {
        static const std::vector<ScriptPropertyDeclaration> EMPTY{};
        if (!m_script_asset.IsValid()) return EMPTY;
        const ScriptAsset *asset = m_script_asset.cas<ScriptAsset>();
        if (asset == nullptr) {
            return EMPTY;
        }
        return GetSystem<ScriptSystem>().Inspection().Properties(*asset);
    }

    /** @brief Check whether a script failure disabled the component. */
    bool ScriptComponent::IsDisabledByError() const noexcept {
        return m_failed;
    }

    /** @brief Validate and store an override, then update any live instance. */
    ScriptPropertyValue ScriptComponent::DisplayedValue(const ScriptPropertyDeclaration &property) const {
        ScriptPropertyValue value;
        if (m_instance != ScriptInstance{}
            && GetSystem<ScriptSystem>().Game().ReadProperty(m_instance, property, value))
            return value;
        const auto *stored = m_properties.Find(property.name);
        return stored && property.Accepts(*stored) ? *stored : property.default_value;
    }

    void ScriptComponent::ResetProperty(const ScriptPropertyDeclaration &property) {
        if (!GetSystem<ScriptSystem>().IsPlaying()) {
            m_properties.Remove(property.name);
            return;
        }
        const auto *stored = m_properties.Find(property.name);
        SetProperty(property.name, stored && property.Accepts(*stored) ? *stored : property.default_value);
    }

    bool ScriptComponent::SetProperty(const std::string &name, const ScriptPropertyValue &value) {
        const auto &declarations = GetDeclaredProperties();
        const auto declaration =
            std::find_if(declarations.begin(), declarations.end(), [&name](const ScriptPropertyDeclaration &candidate) {
                return candidate.name == name;
            });
        if (declaration == declarations.end() || !declaration->Accepts(value)) {
            return false;
        }

        if (m_instance == ScriptInstance{}) {
            if (GetSystem<ScriptSystem>().IsPlaying()) return false;
            m_properties.Set(name, value);
            return true;
        }
        auto *runtime = GetSystem<ScriptSystem>().ActiveGame();
        return runtime != nullptr && runtime->PushProperty(m_instance, name, value);
    }

    /** @brief Create the runtime instance and record its class name. */
    void ScriptComponent::Instantiate() {
        auto *runtime = GetSystem<ScriptSystem>().ActiveGame();
        if (runtime == nullptr) {
            SDL_LogError(
                SDL_LOG_CATEGORY_APPLICATION, "[script] cannot instantiate a script component without script bindings"
            );
            m_failed = true;
            return;
        }

        auto *asset = m_script_asset.as<ScriptAsset>();
        if (asset == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] the assigned asset is not a ScriptAsset");
            m_failed = true;
            return;
        }

        m_instance = runtime->Instantiate(*asset, *this);
        if (m_instance == ScriptInstance{}) {
            m_failed = true;
            return;
        }
        m_class_name = asset->m_name;
    }
} // namespace Engine

#include "__generated__/ScriptComponent.h.inc"
