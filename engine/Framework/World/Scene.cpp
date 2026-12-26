#include "Scene.h"
#include "EventQueue.h"
#include <Core/Delegate/Delegate.h>
#include <Framework/Bridge/PhysicsAdaptor.h>
#include <Framework/Component/TransformComponent/TransformComponent.h>
#include <Framework/Object/GameObject.h>
#include <Framework/Scene/SceneAsset.h>
#include <Framework/World/WorldSystem.h>
#include <Physics/PhysicsScene.h>
#include <Physics/PhysicsSystem.h>

#include <AnnoRefl/Type.h>

#include <algorithm>
#include <unordered_set>

namespace Engine {
    Scene::Scene(SystemManager &systems, uint32_t sceneID, bool enable_rendering, bool enable_physics) :
        m_systems(systems), m_sceneID(sceneID), m_enable_rendering(enable_rendering), m_enable_physics(enable_physics) {
        m_event_queue = std::make_unique<EventQueue>(*this);
        if (enable_physics) {
            GetSystem<PhysicsSystem>().CreateScene(sceneID);
        }
    }

    Scene::~Scene() {
        // Component teardown needs both the parent object and the physics scene.
        for (auto &component : m_components) component->OnDestroy();
        ClearEventQueue();
        m_components.clear();
        m_game_objects.clear();
        m_go_map.clear();
        m_comp_map.clear();
        m_go_add_queue.clear();
        m_go_remove_queue.clear();
        m_comp_add_queue.clear();
        m_comp_remove_queue.clear();

        if (m_enable_physics) {
            if (auto *physics = TryGetSystem<PhysicsSystem>()) physics->DestroyScene(m_sceneID);
        }
    }

    uint32_t Scene::GetID() const noexcept {
        return m_sceneID;
    }

    ObjectHandle Scene::GetNullObjectHandle() const noexcept {
        return ObjectHandle{GetID(), 0};
    }
    ComponentHandle Scene::GetNullComponentHandle() const noexcept {
        return ComponentHandle{GetID(), 0};
    }

    GameObject &Scene::CreateGameObject() {
        auto go_ptr = std::unique_ptr<GameObject>(new GameObject(this));
        auto handle = NextAvailableGameObjectHandle();
        auto &ret = *go_ptr;
        go_ptr->m_handle = handle;
        m_go_map[handle] = go_ptr.get();
        auto &transform_component = go_ptr->template AddComponent<TransformComponent>();
        go_ptr->m_transformComponent = transform_component.m_handle;
        m_go_add_queue.push_back(std::move(go_ptr));
        return ret;
    }

    Component &Scene::CreateComponent(GameObject &parent, const AnnoRefl::Type &type) {
        auto comp_var = type.CreateInstance(parent);
        comp_var.SetNeedFree(false);
        return AddComponent(parent, static_cast<Component *>(comp_var.GetDataPtr()));
    }

    Component &Scene::AddComponent(GameObject &parent, Component *ptr) {
        auto objectHandle = parent.GetHandle();
        auto comp_ptr = std::unique_ptr<Component>(static_cast<Component *>(ptr));
        comp_ptr->m_scene = this;
        comp_ptr->m_parentGameObject = objectHandle;
        auto handle = NextAvailableComponentHandle();
        auto &ret = *comp_ptr;
        comp_ptr->m_handle = handle;
        m_comp_map[handle] = comp_ptr.get();
        if (auto obj = this->GetGameObject(objectHandle)) {
            obj->m_components.push_back(handle);
        }
        m_comp_add_queue.push_back(std::move(comp_ptr));
        return ret;
    }

    void Scene::RemoveGameObject(ObjectHandle handle) {
        m_go_remove_queue.push_back(handle);
    }

    void Scene::RemoveComponent(ComponentHandle handle) {
        m_comp_remove_queue.push_back(handle);
    }

    void Scene::FlushCmdQueue() {
        for (auto &go_ptr : m_go_add_queue) {
            m_game_objects.push_back(std::move(go_ptr));
        }
        m_go_add_queue.clear();
        // Expand removal queue to include all descendants for recursive subtree deletion.
        {
            std::unordered_set<uint32_t> queued;
            for (auto handle : m_go_remove_queue) {
                queued.insert(handle.GetID());
            }
            for (size_t i = 0; i < m_go_remove_queue.size(); ++i) {
                auto *go_ptr = this->GetGameObject(m_go_remove_queue[i]);
                if (go_ptr == nullptr) continue;
                for (auto child_handle : go_ptr->m_childGameObject) {
                    if (queued.insert(child_handle.GetID()).second) {
                        m_go_remove_queue.push_back(child_handle);
                    }
                }
            }
        }

        // Snapshot removals. Requests from OnDestroy belong to the next flush.
        decltype(m_go_remove_queue) removed_objects;
        removed_objects.swap(m_go_remove_queue);
        for (auto handle : removed_objects) {
            if (auto *owner = GetGameObject(handle)) {
                for (auto comp : owner->m_components) RemoveComponent(comp);
            }
        }
        decltype(m_comp_remove_queue) removed_components;
        removed_components.swap(m_comp_remove_queue);
        std::unordered_set<uint32_t> retiring;
        for (auto handle : removed_components) {
            if (auto *component = GetComponent(handle); component && retiring.insert(handle.GetID()).second) {
                component->OnDestroy();
            }
        }
        for (auto handle : removed_objects) {
            auto go_ptr = this->GetGameObject(handle);
            if (go_ptr == nullptr) {
                continue;
            }

            if (go_ptr->m_parentGameObject.IsValid()) {
                if (auto *parent_go = this->GetGameObject(go_ptr->m_parentGameObject)) {
                    auto &children = parent_go->m_childGameObject;
                    children.erase(std::remove(children.begin(), children.end(), handle), children.end());
                }
            }

            m_go_map.erase(handle);
            m_game_objects.erase(
                std::remove_if(
                    m_game_objects.begin(),
                    m_game_objects.end(),
                    [&handle](const std::unique_ptr<GameObject> &obj) { return obj->GetHandle() == handle; }
                ),
                m_game_objects.end()
            );
        }
        for (auto &comp_ptr : m_comp_add_queue) {
            if (retiring.contains(comp_ptr->GetHandle().GetID())) continue;
            comp_ptr->Awake();
            m_event_queue->AddEvent(comp_ptr->GetHandle(), &Component::Init);
            m_components.push_back(std::move(comp_ptr));
        }
        m_comp_add_queue.clear();
        for (auto handle : removed_components) {
            m_comp_map.erase(handle);
            m_components.erase(
                std::remove_if(
                    m_components.begin(),
                    m_components.end(),
                    [&handle](const std::unique_ptr<Component> &comp) { return comp->GetHandle() == handle; }
                ),
                m_components.end()
            );
        }
    }

    void Scene::ProcessEvents() {
        m_event_queue->ProcessEvents();
    }

    void Scene::ClearEventQueue() {
        m_event_queue->Clear();
    }

    GameObject *Scene::GetGameObject(ObjectHandle handle) const {
        auto it = m_go_map.find(handle);
        if (it == m_go_map.end()) {
            return nullptr;
        }
        return it->second;
    }

    Component *Scene::GetComponent(ComponentHandle handle) const {
        auto it = m_comp_map.find(handle);
        if (it == m_comp_map.end()) {
            return nullptr;
        }
        return it->second;
    }

    GameObject &Scene::GetGameObjectRef(ObjectHandle handle) const {
        auto it = m_go_map.find(handle);
        if (it == m_go_map.end()) {
            throw std::runtime_error("GameObject not found.");
        }
        return *it->second;
    }

    Component &Scene::GetComponentRef(ComponentHandle handle) const {
        auto it = m_comp_map.find(handle);
        if (it == m_comp_map.end()) {
            throw std::runtime_error("Component not found.");
        }
        return *it->second;
    }

    const std::vector<std::unique_ptr<GameObject>> &Scene::GetGameObjects() const {
        return m_game_objects;
    }

    const std::vector<std::unique_ptr<Component>> &Scene::GetComponents() const {
        return m_components;
    }

    void Scene::AddInitEvent() {
        for (auto &comp : m_components) {
            m_event_queue->AddEvent(comp->GetHandle(), &Component::Init);
        }
    }

    void Scene::AddTickEvent() {
        for (auto &comp : m_components) {
            m_event_queue->AddEvent(comp->GetHandle(), &Component::Tick);
        }
    }

    void Scene::Clear() {
        for (auto &component : m_components) component->OnDestroy();
        ClearEventQueue();
        if (auto *physics_scene = GetPhysicsScene()) {
            physics_scene->Clear();
        }
        // Keep parent objects alive through component teardown.
        m_components.clear();
        m_game_objects.clear();
        m_go_map.clear();
        m_comp_map.clear();
        m_go_add_queue.clear();
        m_go_remove_queue.clear();
        m_comp_add_queue.clear();
        m_comp_remove_queue.clear();
    }

    bool Scene::IsRenderingEnabled() const noexcept {
        return m_enable_rendering;
    }

    PhysicsScene *Scene::GetPhysicsScene() {
        if (!m_enable_physics) {
            return nullptr;
        }
        auto *physics = TryGetSystem<PhysicsSystem>();
        return physics ? physics->GetScenePtr(m_sceneID) : nullptr;
    }

    const PhysicsScene *Scene::GetPhysicsScene() const {
        if (!m_enable_physics) {
            return nullptr;
        }
        auto *physics = TryGetSystem<PhysicsSystem>();
        return physics ? physics->GetScenePtr(m_sceneID) : nullptr;
    }

    PhysicsAdaptor &Scene::GetPhysicsAdaptor() {
        if (!m_physics_adaptor) {
            auto *physics_scene = GetPhysicsScene();
            m_physics_adaptor = std::make_unique<PhysicsAdaptor>(*physics_scene, *this);
        }
        return *m_physics_adaptor;
    }

    void Scene::FlushPhysics(RenderSystem &render_system) {
        GetPhysicsAdaptor().Flush(render_system);
    }

    ComponentHandle Scene::NextAvailableComponentHandle() {
        while (m_comp_map.find(ComponentHandle(m_sceneID, m_comp_id_gen)) != m_comp_map.end() || m_comp_id_gen == 0) {
            m_comp_id_gen++;
        }
        return ComponentHandle(m_sceneID, m_comp_id_gen++);
    }

    ObjectHandle Scene::NextAvailableGameObjectHandle() {
        while (m_go_map.find(ObjectHandle(m_sceneID, m_go_id_gen)) != m_go_map.end() || m_go_id_gen == 0) {
            m_go_id_gen++;
        }
        return ObjectHandle(m_sceneID, m_go_id_gen++);
    }
} // namespace Engine
