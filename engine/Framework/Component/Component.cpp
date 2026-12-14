#include "Component.h"
#include <AnnoRefl/serialization.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>

namespace Engine {
    Component::Component(const GameObject &parent) :
        m_parentGameObject(parent.GetHandle()), m_scene(parent.GetScene()) {
    }

    void Component::Awake() {
    }

    void Component::Init() {
    }

    void Component::Tick() {
    }

    ComponentHandle Component::GetHandle() const noexcept {
        return m_handle;
    }

    GameObject *Component::GetParentGameObject() const noexcept {
        if (!m_parentGameObject.IsValid()) return nullptr;
        return m_scene->GetGameObject(m_parentGameObject);
    }

    SystemManager &Component::GetSystems() const noexcept {
        return m_scene->GetSystems();
    }

    Scene *Component::GetScene() const noexcept {
        return m_scene;
    }

    bool Component::operator==(const Component &other) const noexcept {
        return this->m_handle == other.m_handle;
    }

    void Component::save_to_archive(AnnoRefl::Archive &archive) const {
        AnnoRefl::Json &json = *archive.m_cursor;
        AnnoRefl::Archive temp_archive(archive, &json["Component::m_handle"]);
        AnnoRefl::serialize(m_handle, temp_archive);
        this->_SERIALIZATION_SAVE_(archive);
    }

    void Component::load_from_archive(AnnoRefl::Archive &archive) {
        AnnoRefl::Json &json = *archive.m_cursor;
        AnnoRefl::Archive temp_archive(archive, &json["Component::m_handle"]);
        AnnoRefl::deserialize(m_handle, temp_archive);
        this->_SERIALIZATION_LOAD_(archive);
    }
} // namespace Engine

#include "__generated__/Component.h.inc"
