#pragma once

#include "Framework/framework_export.h"
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {
    /// @brief Host-thread registry. Borrowed systems remain valid until their reverse-order retirement.
    class FRAMEWORK_API SystemManager {
    public:
        /**
         * @brief Create an empty system registry.
         */
        SystemManager() = default;

        /**
         * @brief Shut down any remaining systems.
         */
        ~SystemManager();

        /**
         * @brief Disallow copying system ownership.
         */
        SystemManager(const SystemManager &) = delete;

        /**
         * @brief Disallow copy assignment to preserve ownership.
         */
        SystemManager &operator=(const SystemManager &) = delete;

        /**
         * @brief Look up an optional system.
         *
         * @tparam T Registered system type.
         * @return A borrowed pointer to the system, or nullptr if unavailable.
         */
        template <class T>
        T *TryGet() const noexcept {
            return static_cast<T *>(Find(typeid(T)));
        }

        /**
         * @brief Check whether a system is registered.
         *
         * @tparam T System type to check.
         * @return True if T is currently registered.
         */
        template <class T>
        bool Contains() const noexcept {
            return TryGet<T>() != nullptr;
        }

        /**
         * @brief Look up a required system.
         *
         * @tparam T Registered system type.
         * @return A borrowed reference valid until the system is retired.
         * @throws std::logic_error If T is unavailable.
         */
        template <class T>
        T &Get() const {
            if (auto *system = TryGet<T>()) return *system;
            throw std::logic_error(std::string("Missing system: ") + typeid(T).name());
        }

        /**
         * @brief Close registration and retire systems in reverse creation order.
         *
         * Repeated calls and calls during system construction have no effect.
         */
        void Shutdown() noexcept;

        /**
         * @brief Register a concrete implementation under its exposed type.
         *
         * The optional callback runs while the service can still be queried.
         * @tparam T Exposed system type.
         * @tparam Concrete Implementation to construct.
         * @tparam OnStop Non-throwing callback accepting T by reference, or nullptr.
         * @tparam Args Constructor argument types.
         * @param args Arguments forwarded to the constructor.
         * @return A reference valid until retirement.
         * @throws std::logic_error If registration is closed, nested, or duplicated.
         */
        template <class T, class Concrete = T, auto OnStop = nullptr, class... Args>
        T &Create(Args &&...args) {
            const std::type_index key(typeid(T));
            if (m_closed || m_creating || Contains<T>()) {
                throw std::logic_error(std::string("Cannot register system: ") + key.name());
            }
            m_creating = true;
            try {
                auto object = std::make_unique<Concrete>(std::forward<Args>(args)...);
                T *service = object.get();
                Stop stop = nullptr;
                if constexpr (!std::is_same_v<decltype(OnStop), std::nullptr_t>) {
                    static_assert(noexcept(OnStop(*service)));
                    stop = [](void *ptr) noexcept { OnStop(*static_cast<T *>(ptr)); };
                }
                Publish(
                    {key,
                     {object.release(), [](void *ptr) noexcept { delete static_cast<Concrete *>(ptr); }},
                     service,
                     stop}
                );
                m_creating = false;
                return *service;
            } catch (...) {
                m_creating = false;
                throw;
            }
        }

    private:
        using Stop = void (*)(void *) noexcept;
        struct Entry {
            std::type_index key;
            std::unique_ptr<void, void (*)(void *) noexcept> owner;
            void *service;
            Stop stop;
        };

        /**
         * @brief Append a registration and roll it back if indexing fails.
         *
         * @param entry Registration to publish.
         */
        void Publish(Entry entry);

        /**
         * @brief Find a registration.
         *
         * @param key Registered type identifier.
         * @return The matching entry, or nullptr if unavailable.
         */
        const Entry *Lookup(std::type_index key) const noexcept;

        /**
         * @brief Find a system by its registered type.
         *
         * @param key Registered type identifier.
         * @return A borrowed system pointer, or nullptr if unavailable.
         */
        void *Find(std::type_index key) const noexcept {
            auto *entry = Lookup(key);
            return entry ? entry->service : nullptr;
        }

        std::vector<Entry> m_entries;
        std::unordered_map<std::type_index, size_t> m_index;
        bool m_creating{};
        bool m_closed{};
    };
} // namespace Engine
