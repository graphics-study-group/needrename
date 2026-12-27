#pragma once

#include <Script/Binding/ScriptCallContext.h>
#include <memory>

namespace Engine {
    /**
     * @brief Shared registry ownership without extending the VM lifetime.
     *
     * All copies share a single slot. The owner is the stable root context,
     * never a transient callback frame. Access is serial on the VM thread.
     */
    template <class Tag>
    class ScriptReference {
    public:
        ScriptReference() = default;
        ScriptReference(ScriptCallContext &owner, std::weak_ptr<void> lifetime, int slot) :
            m_entry(std::make_shared<Entry>(owner, std::move(lifetime), slot)) {
        }

        explicit operator bool() const noexcept {
            return m_entry && !m_entry->lifetime.expired();
        }
        bool BelongsTo(const ScriptCallContext &context) const noexcept {
            return m_entry && !m_entry->lifetime.expired() && m_entry->owner.SameVM(context);
        }
        bool Push(ScriptCallContext &context) const {
            if (!BelongsTo(context)) return false;
            context.PushReference(m_entry->slot);
            return true;
        }
        bool operator==(const ScriptReference &) const = default;

    private:
        struct Entry {
            ScriptCallContext &owner;
            std::weak_ptr<void> lifetime;
            int slot;
            Entry(ScriptCallContext &vm, std::weak_ptr<void> token, int index) :
                owner(vm), lifetime(std::move(token)), slot(index) {
            }
            ~Entry() {
                if (!lifetime.expired()) owner.Release(slot);
            }
        };
        std::shared_ptr<Entry> m_entry;
    };

    using ScriptUserdata = ScriptReference<struct ScriptUserdataTag>;
    using ScriptTable = ScriptReference<struct ScriptTableTag>;
    using ScriptFunction = ScriptReference<struct ScriptFunctionTag>;
    using ScriptInstance = ScriptReference<struct ScriptInstanceTag>;
    using ScriptModule = ScriptReference<struct ScriptModuleTag>;
} // namespace Engine
