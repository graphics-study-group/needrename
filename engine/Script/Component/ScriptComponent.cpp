#include "ScriptComponent.h"

#include <SDL3/SDL.h>

#include <Framework/World/Scene.h>

namespace Engine {
    ScriptComponent::ScriptComponent(const GameObject &parent) : Component(parent) {
    }

    ScriptComponent::~ScriptComponent() {
        if (m_instance == k_invalid_script_instance) {
            return;
        }
        // The VM outlives the world on purpose, so the stop callback still runs.
        if (auto *runtime = ScriptRuntime::TryGetInstance()) {
            runtime->DestroyInstance(m_instance);
        }
        m_instance = k_invalid_script_instance;

        // Release here rather than in a teardown virtual: the destructor is the
        // component machinery's teardown step.
        m_script_asset.Release();
    }

    void ScriptComponent::Awake() {
        if (!m_script_asset.IsValid()) {
            SDL_LogWarn(
                SDL_LOG_CATEGORY_APPLICATION,
                "[script] component on '%s' has no script asset assigned",
                GetParentGameObject() != nullptr ? GetParentGameObject()->m_name.c_str() : "<unnamed>"
            );
            return;
        }
        Instantiate();
    }

    void ScriptComponent::Init() {
        if (m_instance == k_invalid_script_instance || m_failed) {
            return;
        }
        auto *runtime = ScriptRuntime::TryGetInstance();
        if (runtime == nullptr) {
            return;
        }
        if (!runtime->CallCallback(m_instance, "OnStart")) {
            m_failed = true;
            return;
        }
        m_started = true;
    }

    void ScriptComponent::Tick() {
        if (m_instance == k_invalid_script_instance || m_failed) {
            return;
        }
        auto *runtime = ScriptRuntime::TryGetInstance();
        if (runtime == nullptr) {
            return;
        }
        if (!runtime->CallCallback(m_instance, "OnUpdate")) {
            // Per-instance containment: this instance stops, the loop and the other
            // instances keep going.
            m_failed = true;
        }
    }

    bool ScriptComponent::IsRunning() const noexcept {
        return m_instance != k_invalid_script_instance && !m_failed;
    }

    const std::string &ScriptComponent::GetScriptClassName() const noexcept {
        return m_class_name;
    }

    ScriptInstanceHandle ScriptComponent::GetInstanceHandle() const noexcept {
        return m_instance;
    }

    const std::vector<ScriptPropertyDeclaration> &ScriptComponent::GetDeclaredProperties() const noexcept {
        static const std::vector<ScriptPropertyDeclaration> EMPTY{};
        const ScriptAsset *asset = m_script_asset.cas<ScriptAsset>();
        if (asset == nullptr) {
            return EMPTY;
        }
        return asset->GetDeclaredProperties();
    }

    bool ScriptComponent::IsDisabledByError() const noexcept {
        return m_failed;
    }

    bool ScriptComponent::SetProperty(const std::string &name, const ScriptPropertyValue &value) {
        const auto &declarations = GetDeclaredProperties();
        const auto declaration =
            std::find_if(declarations.begin(), declarations.end(), [&name](const ScriptPropertyDeclaration &candidate) {
                return candidate.name == name;
            });
        if (declaration == declarations.end() || declaration->kind != value.kind) {
            return false;
        }

        m_properties.Set(name, value);
        if (m_instance == k_invalid_script_instance) {
            // No live instance: the value applies at the next instantiation.
            return true;
        }
        auto *runtime = ScriptRuntime::TryGetInstance();
        return runtime != nullptr && runtime->PushProperty(m_instance, name, value);
    }

    void ScriptComponent::Instantiate() {
        auto *runtime = ScriptRuntime::TryGetInstance();
        if (runtime == nullptr) {
            SDL_LogError(
                SDL_LOG_CATEGORY_APPLICATION,
                "[script] cannot instantiate a script component before ScriptRuntime::Initialize()"
            );
            m_failed = true;
            return;
        }

        // Eager acquisition, in the pattern the mesh components established: the
        // asset is loaded now, not when the first update happens.
        auto *asset = m_script_asset.as<ScriptAsset>();
        if (asset == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "[script] the assigned asset is not a ScriptAsset");
            m_failed = true;
            return;
        }

        m_instance = runtime->Instantiate(*asset, *this);
        if (m_instance == k_invalid_script_instance) {
            m_failed = true;
            return;
        }
        m_class_name = asset->m_class_name.empty() ? asset->m_name : asset->m_class_name;
    }
} // namespace Engine

#include "__generated__/ScriptComponent.h.inc"
