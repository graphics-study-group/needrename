#include "ScriptSystem.h"
#include "Component/ScriptComponent.h"

namespace Engine {
    ScriptEnvironment &ScriptSystem::Game() {
        if (!m_game) m_game = std::make_unique<ScriptEnvironment>(m_systems, ScriptEnvironmentKind::Game, m_cache);
        return *m_game;
    }

    ScriptEnvironment *ScriptSystem::ActiveGame() {
        return m_playing ? &Game() : nullptr;
    }

    ScriptEnvironment &ScriptSystem::Pipeline() {
        if (!m_pipeline)
            m_pipeline = std::make_unique<ScriptEnvironment>(m_systems, ScriptEnvironmentKind::Pipeline, m_cache);
        return *m_pipeline;
    }

    ScriptEnvironment &ScriptSystem::Inspection() {
        if (m_playing) return Game();
        if (!m_editor)
            m_editor = std::make_unique<ScriptEnvironment>(m_systems, ScriptEnvironmentKind::Inspection, m_cache);
        return *m_editor;
    }

    void ScriptSystem::BeginPlay() {
        if (m_playing) return;
        m_playing = true;
        for (auto handle : m_components) {
            if (auto *script = dynamic_cast<ScriptComponent *>(handle.GetComponent())) script->PrepareInstance();
        }
    }

    void ScriptSystem::EndPlay() {
        if (!m_playing) return;
        // A script can enqueue scene commands during OnStop. Resolve each handle afresh.
        const auto components = m_components;
        for (auto handle : components) {
            if (auto *script = dynamic_cast<ScriptComponent *>(handle.GetComponent())) script->StopInstance();
        }
        m_playing = false;
        m_game.reset();
    }
} // namespace Engine
