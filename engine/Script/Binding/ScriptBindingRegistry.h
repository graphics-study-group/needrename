#pragma once
#include <AnnoRefl/reflection.h>
#include <Script/ReflectionBridge.h>
#include <glm.hpp>
#include <unordered_map>

namespace Engine {
    /** @brief Host-owned accessors. No descriptor stores a VM or a scene object. */
    class ScriptBindingRegistry {
    public:
        struct Accessor {
            void (*read)(ScriptCallContext &, ScriptBridge::ScriptObjectRef &, void *);
            void (*write)(ScriptCallContext &, void *);
        };
        using Properties = std::unordered_map<std::string, Accessor>;
        using Methods = std::unordered_map<std::string, std::string>;

        template <class Owner, auto Get, auto Set>
        void Property(const std::string &owner, const std::string &name) {
            using Result = std::invoke_result_t<decltype(Get), Owner &>;
            using Value = std::remove_cvref_t<Result>;
            Accessor access{};
            access.read = [](ScriptCallContext &vm, ScriptBridge::ScriptObjectRef &origin, void *data) {
                auto &&value = std::invoke(Get, *static_cast<Owner *>(data));
                if constexpr (std::is_same_v<Value, glm::vec3>) vm.PushVector(value.x, value.y, value.z);
                else if constexpr (std::is_same_v<Value, std::string>) vm.PushBytes(value.data(), value.size());
                else if constexpr (std::is_same_v<Value, bool>) vm.PushBoolean(value);
                else if constexpr (std::is_arithmetic_v<Value>) vm.PushNumber(value);
                else {
                    static_assert(std::is_lvalue_reference_v<Result>);
                    // Resolve the parent anew for each access. Never pin a Transform across scene changes.
                    ScriptBridge::ScriptObjectRef child;
                    child.resolve = [resolve = origin.resolve]() -> ScriptBridge::ScriptObjectRef::Target {
                        if (!resolve) return {};
                        auto [type, ptr] = resolve();
                        if (!ptr) return {};
                        return {AnnoRefl::GetType<Value>(), &std::invoke(Get, *static_cast<Owner *>(ptr))};
                    };
                    ScriptBridge::PushObject(&vm, std::move(child), AnnoRefl::GetType<Value>()->GetName());
                }
            };
            if constexpr (!std::is_same_v<decltype(Set), std::nullptr_t>) {
                access.write = [](ScriptCallContext &vm, void *data) {
                    Value value{};
                    if constexpr (std::is_same_v<Value, glm::vec3>) {
                        if (!vm.IsVector(3)) vm.Fail("expected vector");
                        const auto *p = vm.Vector(3);
                        value = {p[0], p[1], p[2]};
                    } else if constexpr (std::is_same_v<Value, std::string>) {
                        if (vm.Type(3) != ScriptCallContext::Kind::String) vm.Fail("expected string");
                        size_t len{};
                        auto *text = vm.Bytes(3, &len);
                        value.assign(text, len);
                    } else if constexpr (std::is_same_v<Value, bool>) {
                        if (!vm.IsBoolean(3)) vm.Fail("expected boolean");
                        value = vm.Boolean(3);
                    } else value = static_cast<Value>(vm.RequireNumber(3));
                    auto &object = *static_cast<Owner *>(data);
                    if constexpr (std::is_member_object_pointer_v<decltype(Set)>) object.*Set = value;
                    else std::invoke(Set, object, value);
                };
            }
            m_properties[owner].emplace(name, access);
        }

        void Method(const std::string &owner, const std::string &native, const std::string &name) {
            m_methods[owner].emplace(native, name);
        }

        const Accessor *Find(const std::string &owner, const std::string &name) const {
            auto it = m_properties.find(owner);
            if (it == m_properties.end()) return nullptr;
            auto member = it->second.find(name);
            return member == it->second.end() ? nullptr : &member->second;
        }
        const char *MethodName(const std::string &owner, const std::string &native) const {
            auto it = m_methods.find(owner);
            if (it == m_methods.end()) return nullptr;
            auto member = it->second.find(native);
            return member == it->second.end() ? nullptr : member->second.c_str();
        }

    private:
        std::unordered_map<std::string, Properties> m_properties;
        std::unordered_map<std::string, Methods> m_methods;
    };
} // namespace Engine
