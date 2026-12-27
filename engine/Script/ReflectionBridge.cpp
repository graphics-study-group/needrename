#include "ReflectionBridge.h"
#include "Binding/ScriptBindingRegistry.h"
#include "Private/ReflectionNative.h"
#include "lua.h"
#include "lualib.h"
#include <AnnoRefl/reflection.h>
#include <glm.hpp>

#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::ScriptBridge {
    namespace {
        using namespace AnnoRefl;

        constexpr const char *FIELDS_KEY = "__fields";
        constexpr const char *METHODS_KEY = "__methods";
        constexpr const char *CLASS_KEY = "__class";
        constexpr const char *METATABLES_REGISTRY_KEY = "Engine.ScriptProxy.Metatables";

        /** @brief Describe a field exposed through a script proxy. */
        struct FieldBinding {
            std::shared_ptr<const Field> field{};
            std::string name{};
            bool is_const{false};
        };

        /** @brief Group reflected overloads under one script method name. */
        struct MethodBinding {
            std::shared_ptr<const Type> owner{};
            std::string name{};
            std::vector<std::shared_ptr<const Method>> overloads{};
        };

        /** @brief Classify the value conversions shared by the host and Luau. */
        enum class Marshal {
            Unsupported,
            Bool,
            Signed,
            Unsigned,
            Float,
            Double,
            String,
            Vec2,
            Vec3,
            Vec4,
            Enum,
            HostValue,
            ReflectedClass
        };

        const ProxyHooks *Hooks(lua_State *L);

        /** @brief Select the conversion for a reflected type. */
        Marshal MarshalOf(lua_State *L, const Type &type) {
            if (type.GetTypeKind() == Type::TypeKind::Enum) {
                return Marshal::Enum;
            }
            if (auto *hooks = Hooks(L); hooks && hooks->handles(type)) return Marshal::HostValue;

            static const std::unordered_map<std::string, Marshal> NAMED{
                {"bool", Marshal::Bool},
                {"char", Marshal::Signed},
                {"signed char", Marshal::Signed},
                {"char8_t", Marshal::Unsigned},
                {"char16_t", Marshal::Unsigned},
                {"char32_t", Marshal::Unsigned},
                {"wchar_t", Marshal::Signed},
                {"short", Marshal::Signed},
                {"unsigned short", Marshal::Unsigned},
                {"int", Marshal::Signed},
                {"unsigned int", Marshal::Unsigned},
                {"long", Marshal::Signed},
                {"unsigned long", Marshal::Unsigned},
                {"long long", Marshal::Signed},
                {"unsigned long long", Marshal::Unsigned},
                {"float", Marshal::Float},
                {"double", Marshal::Double},
                {"long double", Marshal::Double},
                {"std::string", Marshal::String},
                {"glm::vec2", Marshal::Vec2},
                {"glm::vec3", Marshal::Vec3},
                {"glm::vec4", Marshal::Vec4},
                {"int8_t", Marshal::Signed},
                {"int16_t", Marshal::Signed},
                {"int32_t", Marshal::Signed},
                {"int64_t", Marshal::Signed},
                {"uint8_t", Marshal::Unsigned},
                {"uint16_t", Marshal::Unsigned},
                {"uint32_t", Marshal::Unsigned},
                {"uint64_t", Marshal::Unsigned},
                {"size_t", Marshal::Unsigned},
                {"std::size_t", Marshal::Unsigned},
                {"intptr_t", Marshal::Signed},
                {"uintptr_t", Marshal::Unsigned},
                {"intmax_t", Marshal::Signed},
                {"uintmax_t", Marshal::Unsigned},
            };

            const auto it = NAMED.find(type.GetName());
            if (it != NAMED.end()) {
                return it->second;
            }
            if (type.IsReflectable()) {
                return Marshal::ReflectedClass;
            }
            return Marshal::Unsupported;
        }

        /** @brief Resolve the underlying value type through qualifiers and indirection. */
        std::shared_ptr<const Type> PeelType(std::shared_ptr<const Type> type) {
            while (type) {
                if (type->GetTypeKind() == Type::TypeKind::Const) {
                    type = std::static_pointer_cast<const ConstType>(type)->m_base_type;
                } else if (type->GetTypeKind() == Type::TypeKind::Pointer) {
                    type = std::static_pointer_cast<const PointerType>(type)->GetPointedType();
                } else {
                    break;
                }
            }
            return type;
        }

        /** @brief Check whether reflection marks the type as const. */
        bool IsConstType(const std::shared_ptr<const Type> &type) {
            return type && type->GetTypeKind() == Type::TypeKind::Const;
        }

        /** @brief Release the object reference owned by proxy userdata. */
        void DestroyProxy(lua_State *, void *data) {
            static_cast<ScriptObjectRef *>(data)->~ScriptObjectRef();
        }

        /** @brief Inspect the object reference carried by a Luau value. */
        ScriptObjectRef *InspectRef(lua_State *L, int index) {
            if (lua_type(L, index) != LUA_TUSERDATA || !luaL_getmetafield(L, index, CLASS_KEY)) {
                return nullptr;
            }
            lua_pop(L, 1);
            return static_cast<ScriptObjectRef *>(lua_touserdata(L, index));
        }

        void PushClassMetatable(lua_State *L, const std::string &class_name);
        void EnsureRegistryTable(lua_State *L);
        int MethodCall(lua_State *L);

        /** @brief Give Luau ownership of a proxy reference. */
        void PushProxyUserdata(lua_State *L, ScriptObjectRef ref, const std::string &class_name) {
            void *storage = lua_newuserdatadtor(L, sizeof(ScriptObjectRef), DestroyProxy);
            new (storage) ScriptObjectRef(std::move(ref));
            PushClassMetatable(L, class_name);
            lua_setmetatable(L, -2);
        }

        void PushSnapshot(lua_State *L, const std::shared_ptr<const Type> &type, void *data);

        /** @brief Resolve a nested field path from the current root object. */
        std::pair<std::shared_ptr<const Type>, void *> ResolvePath(
            std::shared_ptr<const Type> root_type, void *root_data, const std::string &path
        ) {
            if (path.empty()) {
                return {root_type, root_data};
            }
            Var current{root_type, root_data};
            size_t start = 0;
            while (true) {
                const size_t dot = path.find('.', start);
                const std::string name =
                    dot == std::string::npos ? path.substr(start) : path.substr(start, dot - start);
                current = current.GetMember(name);
                if (current.GetDataPtr() == nullptr) {
                    return {nullptr, nullptr};
                }
                if (dot == std::string::npos) {
                    break;
                }
                start = dot + 1;
            }
            // Keep the resolved type alive through the access.
            return {current.GetType(), current.GetDataPtr()};
        }

        /** @brief Retrieve the host conversion hooks for one VM. */
        const ProxyHooks *Hooks(lua_State *L) {
            lua_getfield(L, LUA_REGISTRYINDEX, "Engine.ProxyHooks");
            auto *hooks = static_cast<const ProxyHooks *>(lua_tolightuserdata(L, -1));
            lua_pop(L, 1);
            return hooks;
        }
    } // namespace

    /** @brief Retrieve the object reference behind a proxy. */
    ScriptObjectRef *GetRef(lua_State *L, int index) {
        return InspectRef(L, index);
    }

    /** @brief Expose a host object as a Luau proxy. */
    void PushObject(lua_State *L, ScriptObjectRef ref, const std::string &name) {
        PushProxyUserdata(L, std::move(ref), name);
    }

    /** @brief Resolve the current target of this reference. */
    ScriptObjectRef::Target ScriptObjectRef::Resolve() {
        if (resolve) {
            auto [type, data] = resolve();
            if (!data || !type) return {};
            if (!pinned_value) return ResolvePath(type, data, path);
        }
        return {pinned_type, pinned_value};
    }

    /** @brief Check whether the target has expired. */
    bool ScriptObjectRef::IsDead() {
        return !Resolve().first;
    }

    /** @brief Extend the reference path to a nested field. */
    ScriptObjectRef ScriptObjectRef::Child(const std::string &name) const {
        ScriptObjectRef child{};
        child.resolve = resolve;
        child.identity = identity;
        child.path = path.empty() ? name : path + "." + name;
        return child;
    }

    namespace {
        /** @brief Push a reflected scalar as a Luau value. */
        void PushScalar(lua_State *L, Var &var, Marshal marshal) {
            switch (marshal) {
            case Marshal::Bool:
                lua_pushboolean(L, var.Get<bool>() ? 1 : 0);
                return;
            case Marshal::Signed: {
                switch (var.GetType()->GetTypeSize()) {
                case 1:
                    lua_pushnumber(L, static_cast<double>(var.Get<int8_t>()));
                    return;
                case 2:
                    lua_pushnumber(L, static_cast<double>(var.Get<int16_t>()));
                    return;
                case 8:
                    lua_pushnumber(L, static_cast<double>(var.Get<int64_t>()));
                    return;
                default:
                    lua_pushnumber(L, static_cast<double>(var.Get<int32_t>()));
                    return;
                }
            }
            case Marshal::Unsigned: {
                switch (var.GetType()->GetTypeSize()) {
                case 1:
                    lua_pushnumber(L, static_cast<double>(var.Get<uint8_t>()));
                    return;
                case 2:
                    lua_pushnumber(L, static_cast<double>(var.Get<uint16_t>()));
                    return;
                case 8:
                    lua_pushnumber(L, static_cast<double>(var.Get<uint64_t>()));
                    return;
                default:
                    lua_pushnumber(L, static_cast<double>(var.Get<uint32_t>()));
                    return;
                }
            }
            case Marshal::Float:
                lua_pushnumber(L, static_cast<double>(var.Get<float>()));
                return;
            case Marshal::Double:
            default:
                lua_pushnumber(L, var.Get<double>());
                return;
            }
        }

        /** @brief Expose reflected vectors through Luau's three-component vector type. */
        void PushVector(lua_State *L, Var &var, Marshal marshal) {
            if (marshal == Marshal::Vec2) {
                const glm::vec2 &value = var.Get<glm::vec2>();
                lua_pushvector(L, value.x, value.y, 0.0f);
            } else if (marshal == Marshal::Vec4) {
                const glm::vec4 &value = var.Get<glm::vec4>();
                lua_pushvector(L, value.x, value.y, value.z);
            } else {
                const glm::vec3 &value = var.Get<glm::vec3>();
                lua_pushvector(L, value.x, value.y, value.z);
            }
        }

        /** @brief Assign a Luau value to a reflected scalar. */
        bool WriteScalar(lua_State *L, int index, Var &target, Marshal marshal) {
            const double number = lua_tonumber(L, index);
            if (!lua_isnumber(L, index)) {
                lua_pushfstring(
                    L,
                    "expected number for %s, got %s",
                    target.GetType()->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            switch (marshal) {
            case Marshal::Signed:
                switch (target.GetType()->GetTypeSize()) {
                case 1:
                    target.Set<int8_t>(static_cast<int8_t>(number));
                    return true;
                case 2:
                    target.Set<int16_t>(static_cast<int16_t>(number));
                    return true;
                case 8:
                    target.Set<int64_t>(static_cast<int64_t>(number));
                    return true;
                default:
                    target.Set<int32_t>(static_cast<int32_t>(number));
                    return true;
                }
            case Marshal::Unsigned:
                switch (target.GetType()->GetTypeSize()) {
                case 1:
                    target.Set<uint8_t>(static_cast<uint8_t>(number));
                    return true;
                case 2:
                    target.Set<uint16_t>(static_cast<uint16_t>(number));
                    return true;
                case 8:
                    target.Set<uint64_t>(static_cast<uint64_t>(number));
                    return true;
                default:
                    target.Set<uint32_t>(static_cast<uint32_t>(number));
                    return true;
                }
            case Marshal::Float:
                target.Set<float>(static_cast<float>(number));
                return true;
            default:
                target.Set<double>(number);
                return true;
            }
        }

        /** @brief Convert a Luau vector to the target dimension, using w = 1 for vec4. */
        bool WriteVector(lua_State *L, int index, Var &target, Marshal marshal) {
            if (!lua_isvector(L, index)) {
                lua_pushfstring(
                    L,
                    "expected vector for %s, got %s",
                    target.GetType()->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            const LUA_VECTOR_TYPE *vector = lua_tovector(L, index);
            const glm::vec3 value{vector[0], vector[1], vector[2]};
            if (marshal == Marshal::Vec2) {
                target.Set<glm::vec2>(glm::vec2{value.x, value.y});
            } else if (marshal == Marshal::Vec4) {
                target.Set<glm::vec4>(glm::vec4{value.x, value.y, value.z, 1.0f});
            } else {
                target.Set<glm::vec3>(value);
            }
            return true;
        }

    } // namespace

    /** @brief Convert a reflected value using the VM's type bindings. */
    void PushVar(lua_State *L, Var &var) {
        const auto type = var.GetType();
        if (!type || var.GetDataPtr() == nullptr) {
            lua_pushnil(L);
            return;
        }

        if (type->GetTypeKind() == Type::TypeKind::Pointer) {
            Var pointed = var.GetPointedVar();
            if (pointed.GetDataPtr() == nullptr) {
                lua_pushnil(L);
                return;
            }
            PushVar(L, pointed);
            return;
        }

        const auto peeled = PeelType(type);
        Var peeled_var{peeled, var.GetDataPtr()};
        switch (MarshalOf(L, *peeled)) {
        case Marshal::Bool:
        case Marshal::Signed:
        case Marshal::Unsigned:
        case Marshal::Float:
        case Marshal::Double:
            PushScalar(L, peeled_var, MarshalOf(L, *peeled));
            return;
        case Marshal::String:
            lua_pushlstring(L, peeled_var.Get<std::string>().data(), peeled_var.Get<std::string>().size());
            return;
        case Marshal::Vec2:
        case Marshal::Vec3:
        case Marshal::Vec4:
            PushVector(L, peeled_var, MarshalOf(L, *peeled));
            return;
        case Marshal::Enum:
            lua_pushstring(L, std::string(peeled_var.GetEnumString()).c_str());
            return;
        case Marshal::HostValue: {
            auto frame = ContextAccess::Frame(L);
            if (auto *hooks = Hooks(L); !hooks || !hooks->push(&frame, peeled_var)) lua_pushnil(L);
            return;
        }
        case Marshal::ReflectedClass:
            PushSnapshot(L, peeled, peeled_var.GetDataPtr());
            return;
        case Marshal::Unsupported:
        default:
            lua_pushnil(L);
            return;
        }
    }

    namespace {
        /** @brief Copy a reflected result into a standalone Luau table. */
        void PushSnapshot(lua_State *L, const std::shared_ptr<const Type> &type, void *data) {
            lua_newtable(L);
            const int table_index = lua_gettop(L);
            const auto *hooks = Hooks(L);
            const auto *bindings = hooks ? hooks->bindings : nullptr;
            if (!bindings)
                for (const auto &[name, field] : type->GetAllFields()) {
                    Var member = field->GetVar(data);
                    PushVar(L, member);
                    lua_setfield(L, table_index, name.c_str());
                }
        }

        /** @brief Expose a member as a value or a live nested proxy. */
        void PushMember(lua_State *L, ScriptObjectRef &root, const FieldBinding &binding) {
            const auto &name = binding.name;
            auto [type, data] = root.Resolve();
            if (!type || data == nullptr) {
                lua_pushnil(L);
                return;
            }
            const auto &field = binding.field;
            if (!field) {
                lua_pushnil(L);
                return;
            }
            Var member = field->GetVar(data);
            if (member.GetDataPtr() == nullptr) {
                lua_pushnil(L);
                return;
            }
            const auto peeled = PeelType(member.GetType());
            if (peeled && MarshalOf(L, *peeled) == Marshal::ReflectedClass && root.resolve && !root.pinned_value) {
                PushProxyUserdata(L, root.Child(name), peeled->GetName());
                return;
            }
            PushVar(L, member);
        }
    } // namespace

    /** @brief Convert a Luau argument to the expected reflected type. */
    bool ReadVar(lua_State *L, int index, Var &target) {
        const auto peeled = PeelType(target.GetType());
        if (!peeled) {
            lua_pushliteral(L, "cannot write to a value with no registry type");
            return false;
        }
        Var peeled_target{peeled, target.GetDataPtr()};
        switch (MarshalOf(L, *peeled)) {
        case Marshal::Bool:
            if (!lua_isboolean(L, index)) {
                lua_pushfstring(
                    L, "expected boolean for %s, got %s", peeled->GetName().c_str(), DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            peeled_target.Set<bool>(lua_toboolean(L, index) != 0);
            return true;
        case Marshal::Signed:
        case Marshal::Unsigned:
        case Marshal::Float:
        case Marshal::Double:
            return WriteScalar(L, index, peeled_target, MarshalOf(L, *peeled));
        case Marshal::String: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(
                    L, "expected string for %s, got %s", peeled->GetName().c_str(), DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            peeled_target.Set<std::string>(std::string{text, length});
            return true;
        }
        case Marshal::Vec2:
        case Marshal::Vec3:
        case Marshal::Vec4:
            return WriteVector(L, index, peeled_target, MarshalOf(L, *peeled));
        case Marshal::Enum: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(
                    L,
                    "expected the enum value name for %s, got %s",
                    peeled->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            const auto enum_type = std::static_pointer_cast<const EnumType>(peeled);
            if (!enum_type->from_string(std::string_view{text, length}).has_value()) {
                lua_pushfstring(
                    L, "'%s' is not a value of %s", std::string{text, length}.c_str(), peeled->GetName().c_str()
                );
                return false;
            }
            peeled_target.SetEnumFromString(std::string_view{text, length});
            return true;
        }
        case Marshal::HostValue:
            if (auto *hooks = Hooks(L)) {
                auto frame = ContextAccess::Frame(L);
                return hooks->read(&frame, index, peeled_target);
            }
            lua_pushliteral(L, "No host conversion registered");
            return false;
        case Marshal::ReflectedClass:
            lua_pushfstring(
                L, "cannot assign a %s from script; assign its members individually", peeled->GetName().c_str()
            );
            return false;
        case Marshal::Unsupported:
        default:
            lua_pushfstring(L, "%s cannot cross the script boundary", peeled->GetName().c_str());
            return false;
        }
    }

    /** @brief Describe a Luau value for conversion diagnostics. */
    std::string DescribeLuaValue(lua_State *L, int index) {
        const char *type_name = luaL_typename(L, index);
        return type_name != nullptr ? type_name : "unknown";
    }

    /** @brief Tie a borrowed result to its originating object. */
    void PushPinnedValue(lua_State *L, const ScriptObjectRef &origin, Var var) {
        ScriptObjectRef ref{};
        ref.resolve = origin.resolve;
        ref.pinned_type = var.GetType();
        ref.pinned_value = var.GetDataPtr();
        PushProxyUserdata(L, std::move(ref), var.GetType()->GetName());
    }

    /** @brief Initialize proxy support for the VM. */
    void InitializeProxy(lua_State *L, const ProxyHooks *hooks) {
        if (hooks) {
            lua_pushlightuserdata(L, const_cast<ProxyHooks *>(hooks));
            lua_setfield(L, LUA_REGISTRYINDEX, "Engine.ProxyHooks");
        }
        EnsureRegistryTable(L);
        lua_pop(L, 1);
    }

    namespace {
        /** @brief Collect the fields and methods exposed by a class. */
        void BuildMembers(lua_State *L, const std::shared_ptr<const Type> &type, int metatable_index) {
            lua_newtable(L);
            const int fields_index = lua_gettop(L);

            const auto *hooks = Hooks(L);
            const auto *bindings = hooks ? hooks->bindings : nullptr;
            if (!bindings)
                for (const auto &[name, field] : type->GetAllFields()) {
                    auto *binding = new (lua_newuserdatadtor(L, sizeof(FieldBinding), [](lua_State *, void *p) {
                        static_cast<FieldBinding *>(p)->~FieldBinding();
                    })) FieldBinding{};
                    binding->field = field;
                    binding->name = name;
                    binding->is_const = IsConstType(field->GetFieldType());
                    lua_setfield(L, fields_index, name.c_str());
                }

            lua_newtable(L);
            const int methods_index = lua_gettop(L);
            for (const auto &[name, overloads] : type->GetMethods()) {
                auto *visible = bindings ? bindings->MethodName(type->GetName(), name) : name.c_str();
                if (!visible) continue;
                auto *binding = new (lua_newuserdatadtor(L, sizeof(MethodBinding), [](lua_State *, void *p) {
                    static_cast<MethodBinding *>(p)->~MethodBinding();
                })) MethodBinding{};
                binding->owner = type;
                binding->name = name;
                binding->overloads = overloads;
                lua_pushcclosure(L, MethodCall, name.c_str(), 1);
                lua_setfield(L, methods_index, visible);
            }

            lua_setfield(L, metatable_index, METHODS_KEY);
            lua_setfield(L, metatable_index, FIELDS_KEY);
        }
    } // namespace

    namespace {
        /** @brief Push the VM registry table for proxy metatables. */
        void EnsureRegistryTable(lua_State *L) {
            lua_getfield(L, LUA_REGISTRYINDEX, METATABLES_REGISTRY_KEY);
            if (lua_istable(L, -1)) {
                return;
            }
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_setfield(L, LUA_REGISTRYINDEX, METATABLES_REGISTRY_KEY);
        }

        /** @brief Resolve a proxy read to a field value or method closure. */
        int IndexProxy(lua_State *L) {
            auto *self = GetRef(L, 1);
            if (self == nullptr || lua_type(L, 2) != LUA_TSTRING) {
                lua_pushnil(L);
                return 1;
            }
            const char *name = lua_tostring(L, 2);

            auto [type, data] = self->Resolve();
            if (auto *hooks = Hooks(L)) {
                auto frame = ContextAccess::Frame(L);
                hooks->crossing(&frame);
            }
            if (type && data != nullptr) {
                if (auto *hooks = Hooks(L); hooks && hooks->bindings) {
                    if (auto *property = hooks->bindings->Find(type->GetName(), name)) {
                        auto frame = ContextAccess::Frame(L);
                        property->read(frame, *self, data);
                        return 1;
                    }
                }
                luaL_getmetafield(L, 1, FIELDS_KEY);
                if (lua_istable(L, -1)) {
                    lua_getfield(L, -1, name);
                    if (!lua_isnil(L, -1)) {
                        auto *field = static_cast<FieldBinding *>(lua_touserdata(L, -1));
                        PushMember(L, *self, *field);
                        return 1;
                    }
                    lua_pop(L, 2);
                } else {
                    lua_pop(L, 1);
                }
            }

            // The method closure reports expired targets at call time.
            luaL_getmetafield(L, 1, METHODS_KEY);
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, name);
                if (!lua_isnil(L, -1)) {
                    lua_remove(L, -2);
                    return 1;
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            lua_pushnil(L);
            return 1;
        }

        /** @brief Apply a script assignment to a writable reflected field. */
        int NewIndexProxy(lua_State *L) {
            auto *self = GetRef(L, 1);
            if (self == nullptr || lua_type(L, 2) != LUA_TSTRING) {
                luaL_errorL(L, "engine objects only accept string-keyed writes");
            }
            const char *name = lua_tostring(L, 2);

            auto [type, data] = self->Resolve();
            if (!type || data == nullptr) {
                luaL_errorL(L, "cannot write '%s': the engine object no longer exists", name);
            }

            if (auto *hooks = Hooks(L); hooks && hooks->bindings) {
                auto *property = hooks->bindings->Find(type->GetName(), name);
                if (!property || !property->write) luaL_errorL(L, "unknown or read-only property %s", name);
                auto frame = ContextAccess::Frame(L);
                property->write(frame, data);
                hooks->crossing(&frame);
                return 0;
            }
            luaL_getmetafield(L, 1, FIELDS_KEY);
            lua_getfield(L, -1, name);
            auto *binding = static_cast<FieldBinding *>(lua_touserdata(L, -1));
            auto field = binding ? binding->field : nullptr;
            if (!field) {
                luaL_errorL(L, "'%s' is not a reflected member of %s", name, type->GetName().c_str());
            }
            if (IsConstType(field->GetFieldType())) {
                luaL_errorL(L, "'%s' is a read-only member of %s", name, type->GetName().c_str());
            }

            Var member = field->GetVar(data);
            if (!ReadVar(L, 3, member)) {
                lua_error(L);
            }
            if (auto *hooks = Hooks(L)) {
                auto frame = ContextAccess::Frame(L);
                hooks->crossing(&frame);
            }
            return 0;
        }

        /** @brief Describe a proxy for script diagnostics. */
        int ProxyToString(lua_State *L) {
            auto *self = GetRef(L, 1);
            if (self == nullptr) {
                lua_pushliteral(L, "Engine.<unknown>");
                return 1;
            }
            auto [type, data] = self->Resolve();
            if (!type || data == nullptr) {
                lua_pushliteral(L, "Engine.<dead>");
                return 1;
            }
            lua_pushfstring(L, "Engine.%s", type->GetName().c_str());
            return 1;
        }

        /** @brief Invoke the first reflected overload matching the argument count. */
        int MethodCall(lua_State *L) {
            auto *binding = static_cast<MethodBinding *>(lua_touserdata(L, lua_upvalueindex(1)));
            auto *self = GetRef(L, 1);
            if (binding == nullptr || self == nullptr) {
                luaL_errorL(L, "engine method called without an engine object");
            }

            auto [type, data] = self->Resolve();
            if (!type || data == nullptr) {
                luaL_errorL(L, "engine object for method '%s' no longer exists", binding->name.c_str());
            }

            const int argument_count = lua_gettop(L) - 1;
            std::shared_ptr<const Method> chosen{};
            for (const auto &overload : binding->overloads) {
                if (static_cast<int>(overload->GetParameterTypes().size()) == argument_count) {
                    chosen = overload;
                    break;
                }
            }
            if (!chosen) {
                luaL_errorL(
                    L,
                    "no overload of '%s' takes %d argument(s) on %s",
                    binding->name.c_str(),
                    argument_count,
                    type->GetName().c_str()
                );
            }

            if (auto *hooks = Hooks(L)) {
                auto frame = ContextAccess::Frame(L);
                hooks->crossing(&frame);
            }

            const auto &parameter_types = chosen->GetParameterTypes();
            std::vector<std::vector<uint8_t>> storage{};
            storage.reserve(parameter_types.size());
            for (const auto &parameter_type : parameter_types) {
                storage.emplace_back(parameter_type->GetTypeSize());
            }
            for (size_t i = 0; i < parameter_types.size(); i++) {
                Var slot{parameter_types[i], storage[i].data()};
                if (!ReadVar(L, static_cast<int>(i) + 2, slot)) {
                    lua_error(L);
                }
            }
            std::vector<void *> pointers{};
            pointers.reserve(storage.size());
            for (auto &slot : storage) {
                pointers.push_back(slot.data());
            }

            Var result = chosen->InvokeWithArguments(data, pointers);
            if (result.GetType() == nullptr || result.GetDataPtr() == nullptr) {
                lua_pushnil(L);
                return 1;
            }
            const auto peeled = PeelType(result.GetType());
            if (peeled && MarshalOf(L, *peeled) == Marshal::ReflectedClass) {
                if (chosen->ReturnValueNeedsFree()) {
                    PushSnapshot(L, peeled, result.GetDataPtr());
                } else {
                    PushPinnedValue(L, *self, std::move(result));
                }
                return 1;
            }
            PushVar(L, result);
            return 1;
        }

        /** @brief Push the shared proxy metatable for a reflected class. */
        void PushClassMetatable(lua_State *L, const std::string &class_name) {
            EnsureRegistryTable(L);
            const int metatables_index = lua_gettop(L);
            lua_getfield(L, metatables_index, class_name.c_str());
            if (lua_istable(L, -1)) {
                lua_remove(L, metatables_index);
                return;
            }
            lua_pop(L, 1);

            lua_newtable(L);
            const int metatable_index = lua_gettop(L);

            lua_pushstring(L, class_name.c_str());
            lua_setfield(L, metatable_index, CLASS_KEY);

            lua_pushcfunction(L, IndexProxy, "Engine.__index");
            lua_setfield(L, metatable_index, "__index");
            lua_pushcfunction(L, NewIndexProxy, "Engine.__newindex");
            lua_setfield(L, metatable_index, "__newindex");
            lua_pushcfunction(L, ProxyToString, "Engine.__tostring");
            lua_setfield(L, metatable_index, "__tostring");

            BuildMembers(L, GetType(class_name), metatable_index);
            lua_pushboolean(L, 0);
            lua_setfield(L, metatable_index, "__metatable");
            lua_setreadonly(L, metatable_index, true);

            lua_pushvalue(L, metatable_index);
            lua_setfield(L, metatables_index, class_name.c_str());
            lua_remove(L, metatables_index);
        }
    } // namespace
} // namespace Engine::ScriptBridge

namespace Engine::ScriptBridge {
    void InitializeProxy(ScriptCallContext *context, const ProxyHooks *hooks) {
        InitializeProxy(ContextAccess::State(context), hooks);
    }
    void PushObject(ScriptCallContext *context, ScriptObjectRef ref, const std::string &name) {
        PushObject(ContextAccess::State(context), std::move(ref), name);
    }
    ScriptObjectRef *GetRef(ScriptCallContext *context, int index) {
        return GetRef(ContextAccess::State(context), index);
    }
    std::string DescribeLuaValue(ScriptCallContext *context, int index) {
        return DescribeLuaValue(ContextAccess::State(context), index);
    }
} // namespace Engine::ScriptBridge
