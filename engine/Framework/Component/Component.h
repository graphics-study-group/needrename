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
     * @brief Scene-owned behaviour attached to a game object.
     *
     * Create components through Scene and resolve them by ComponentHandle.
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

        /** @brief Activate the component before deferred initialization. */
        REFL_ENABLE virtual void Awake();

        /** @brief Initialize the component when its game object enters the scene. */
        REFL_ENABLE virtual void Init();

        /** @brief Update the component on a scene tick. */
        REFL_ENABLE virtual void Tick();

        /** @brief Release business state while the owner and component handles still resolve. */
        virtual void OnDestroy() {
        }

        /** @brief Get this component's scene handle. */
        REFL_ENABLE ComponentHandle GetHandle() const noexcept;

        /** @brief Resolve the parent game object. */
        GameObject *GetParentGameObject() const noexcept;

        /** @brief Access the owning scene. */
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
         * @brief Compare component identities.
         *
         * @param other Component to compare.
         * @return True if both handles match.
         */
        bool operator==(const Component &other) const noexcept;

        /**
         * @brief Save the handle and reflected component fields.
         *
         * @param archive Destination archive.
         */
        virtual void save_to_archive(AnnoRefl::Archive &archive) const;

        /**
         * @brief Load the handle and reflected component fields.
         *
         * @param archive Source archive.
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
