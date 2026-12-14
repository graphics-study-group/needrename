#ifndef FRAMEWORK_COMPONENT_COMPONENT_INCLUDED
#define FRAMEWORK_COMPONENT_COMPONENT_INCLUDED

#include "Framework/framework_export.h"
#include <AnnoRefl/macros.h>
#include <AnnoRefl/serialization_smart_pointer.h>
#include <Framework/Object/GameObject.h>
#include <Framework/SystemManager.h>
#include <Framework/World/Handle.h>

namespace Engine {
    class Scene;

    /**
     * @brief Components contains the actual functional logic and data of the game.
     * Component is attached to GameObjects, and is responsible for the behavior of the GameObject.
     * Component can only be created via Scene's factory function.
     * Component's reference or pointer can only be obtained from Scene via ComponentHandle.
     *
     * Each Component must have Init() and Tick() functions.
     * Init() is called when the parent GameObject is added to a running scene.
     * Tick() is called every frame.
     */
    class FRAMEWORK_API REFL_SER_CLASS(REFL_WHITELIST) Component {
        REFL_SER_BODY(Component)

    protected:
        friend class Scene;
        Component() = delete;
        Component(const GameObject &parent);

    public:
        virtual ~Component() = default;
        Component(const Component &other) = delete;
        Component(Component &&other) = delete;
        Component &operator=(const Component &other) = delete;
        Component &operator=(Component &&other) = delete;

        /**
         * @brief Called when the component becomes active in the scene.
         * This is called before Init() when the component is loaded or added.
         */
        REFL_ENABLE virtual void Awake();

        /**
         * @brief Initialize the component.
         * Called when the parent GameObject is added to a running scene.
         */
        REFL_ENABLE virtual void Init();

        /**
         * @brief Called every frame.
         */
        REFL_ENABLE virtual void Tick();

        /**
         * @brief Get the Component handle.
         * @return The Component handle.
         */
        REFL_ENABLE ComponentHandle GetHandle() const noexcept;

        /**
         * @brief Get the parent GameObject.
         * @return The parent GameObject.
         */
        GameObject *GetParentGameObject() const noexcept;

        /**
         * @brief Get the scene the Component is attached to.
         * @return The scene the Component is attached to.
         */
        Scene *GetScene() const noexcept;

        /**
         * @brief Access the system manager shared by the world.
         *
         * @pre The component is attached to a scene.
         * @return A borrowed reference to the manager.
         */
        SystemManager &GetSystems() const noexcept;

        /**
         * @brief Look up a required system.
         *
         * @pre The component is attached to a scene.
         * @tparam T Registered system type.
         * @return A borrowed reference valid until the system is retired.
         * @throws std::logic_error If T is unavailable.
         */
        template <class T>
        T &GetSystem() const {
            return GetSystems().Get<T>();
        }

        /**
         * @brief Look up an optional system.
         *
         * @pre The component is attached to a scene.
         * @tparam T Registered system type.
         * @return A borrowed pointer to the system, or nullptr if unavailable.
         */
        template <class T>
        T *TryGetSystem() const noexcept {
            return GetSystems().TryGet<T>();
        }

        /**
         * @brief Check if Component handles are equal.
         * @param other The other Component.
         * @return True if the Component handles are equal, False otherwise.
         */
        bool operator==(const Component &other) const noexcept;

        /**
         * @brief Custom serialization function.
         * Save the handle and other automatically serialized fields in DerivedClass.
         */
        virtual void save_to_archive(AnnoRefl::Archive &archive) const;

        /**
         * @brief Custom deserialization function.
         * Load the handle and other automatically serialized fields in DerivedClass.
         */
        virtual void load_from_archive(AnnoRefl::Archive &archive);

    public:
        REFL_SER_ENABLE ObjectHandle m_parentGameObject{};

    private:
        Scene *m_scene{};
        ComponentHandle m_handle{};
    };
} // namespace Engine

#endif // FRAMEWORK_COMPONENT_COMPONENT_INCLUDED
