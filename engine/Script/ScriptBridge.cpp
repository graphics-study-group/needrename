#include "ScriptBridge.h"

#include "ScriptRuntime.h"

#include <AnnoRefl/reflection.h>
#include <Framework/Component/Component.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/Scene.h>

#include <SDL3/SDL.h>

#include "lua.h"
#include "lualib.h"

#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::ScriptBridge {
    namespace {
        using namespace AnnoRefl;

        // The proxy's member tables live inside its class's metatable, which Lua only
        // reaches through __index/__newindex.
        constexpr const char *FIELDS_KEY = "__fields";
        constexpr const char *METHODS_KEY = "__methods";
        constexpr const char *CLASS_KEY = "__class";
        constexpr const char *METATABLES_REGISTRY_KEY = "Engine.ScriptProxy.Metatables";

        struct FieldBinding {
            std::shared_ptr<const Type> owner{};
            std::string name{};
            bool is_const{false};
        };

        struct MethodBinding {
            std::shared_ptr<const Type> owner{};
            std::string name{};
            // Sorted by parameter count, so a call matches in one pass.
            std::vector<std::shared_ptr<const Method>> overloads{};
        };

        // Bindings describe registry entries, which live for the process; proxy
        // closures hold them as upvalues.
        std::vector<std::unique_ptr<FieldBinding>> g_field_bindings{};
        std::vector<std::unique_ptr<MethodBinding>> g_method_bindings{};

        /// @brief How a registry type crosses the boundary.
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
            ObjectHandle,
            ComponentHandle,
            AssetRef,
            ReflectedClass
        };

        Marshal MarshalOf(const Type &type) {
            if (type.GetTypeKind() == Type::TypeKind::Enum) {
                return Marshal::Enum;
            }
            if (type.GetName() == "Engine::ObjectHandle") {
                return Marshal::ObjectHandle;
            }
            if (type.GetName() == "Engine::ComponentHandle") {
                return Marshal::ComponentHandle;
            }
            if (type.GetName() == "Engine::AssetRef") {
                return Marshal::AssetRef;
            }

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

        /// @brief Strip const and pointer layers, so marshalling sees the value type.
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

        bool IsConstType(const std::shared_ptr<const Type> &type) {
            return type && type->GetTypeKind() == Type::TypeKind::Const;
        }

        // --- proxy plumbing -------------------------------------------------

        void DestroyProxy(lua_State *, void *data) {
            static_cast<ScriptObjectRef *>(data)->~ScriptObjectRef();
        }

        ScriptObjectRef *GetRef(lua_State *L, int index) {
            if (lua_type(L, index) != LUA_TUSERDATA) {
                return nullptr;
            }
            return static_cast<ScriptObjectRef *>(lua_touserdata(L, index));
        }

        void PushClassMetatable(lua_State *L, const std::string &class_name);
        void EnsureRegistryTable(lua_State *L);
        int MethodCall(lua_State *L);

        void PushProxyUserdata(lua_State *L, ScriptObjectRef ref, const std::string &class_name) {
            void *storage = lua_newuserdatadtor(L, sizeof(ScriptObjectRef), DestroyProxy);
            new (storage) ScriptObjectRef(std::move(ref));
            PushClassMetatable(L, class_name);
            lua_setmetatable(L, -2);
        }

        void PushSnapshot(lua_State *L, const std::shared_ptr<const Type> &type, void *data);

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
            // The type is returned by value so a per-access const wrapper stays alive
            // as long as the caller holds it.
            return {current.GetType(), current.GetDataPtr()};
        }

        std::pair<std::shared_ptr<const Type>, void *> ResolveRoot(ScriptObjectRef &ref) {
            switch (ref.root_kind) {
            case ScriptObjectRef::RootKind::GameObject: {
                GameObject *object = ref.object.GetGameObject();
                if (object == nullptr) {
                    return {nullptr, nullptr};
                }
                return ResolvePath(GetTypeFromObject(*object), object, ref.path);
            }
            case ScriptObjectRef::RootKind::Component: {
                Component *component = ref.component.GetComponent();
                if (component == nullptr) {
                    return {nullptr, nullptr};
                }
                return ResolvePath(GetTypeFromObject(*component), component, ref.path);
            }
            case ScriptObjectRef::RootKind::Value:
                break;
            }
            return {nullptr, nullptr};
        }
    } // namespace

    std::pair<std::shared_ptr<const Type>, void *> ScriptObjectRef::Resolve() {
        if (root_kind != RootKind::Value) {
            return ResolveRoot(*this);
        }
        if (owned_var.GetDataPtr() != nullptr) {
            return {owned_var.GetType(), owned_var.GetDataPtr()};
        }
        // A borrowed value lives inside its root, so the root's liveness decides.
        if (object.IsValid() && object.GetGameObject() == nullptr) {
            return {nullptr, nullptr};
        }
        if (component.IsValid() && component.GetComponent() == nullptr) {
            return {nullptr, nullptr};
        }
        return {pinned_type, pinned_value};
    }

    bool ScriptObjectRef::IsDead() {
        return Resolve().first == nullptr;
    }

    ScriptObjectRef ScriptObjectRef::Child(const std::string &name) const {
        ScriptObjectRef child{};
        child.root_kind = root_kind;
        child.object = object;
        child.component = component;
        if (root_kind == RootKind::Value) {
            // A value cannot be walked by path once it is a copy: read it out and
            // keep the member as part of this proxy's own root.
            child.path = name;
            return child;
        }
        child.path = path.empty() ? name : path + "." + name;
        return child;
    }

    // --- marshalling ----------------------------------------------------

    namespace {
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

        /// @brief Read a proxy argument that must name the given handle kind.
        template <typename THandle, typename TGetter>
        bool WriteHandle(lua_State *L, int index, Var &target, TGetter getter) {
            if (lua_isnil(L, index)) {
                target.Set<THandle>(THandle{});
                return true;
            }
            auto *ref = GetRef(L, index);
            if (ref == nullptr) {
                lua_pushfstring(
                    L,
                    "expected an engine object for %s, got %s",
                    target.GetType()->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            const THandle handle = getter(*ref);
            if (!handle.IsValid()) {
                lua_pushfstring(
                    L, "the engine object passed for %s refers to a different kind", target.GetType()->GetName().c_str()
                );
                return false;
            }
            target.Set<THandle>(handle);
            return true;
        }
    } // namespace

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
        switch (MarshalOf(*peeled)) {
        case Marshal::Bool:
        case Marshal::Signed:
        case Marshal::Unsigned:
        case Marshal::Float:
        case Marshal::Double:
            PushScalar(L, peeled_var, MarshalOf(*peeled));
            return;
        case Marshal::String:
            lua_pushlstring(L, peeled_var.Get<std::string>().data(), peeled_var.Get<std::string>().size());
            return;
        case Marshal::Vec2:
        case Marshal::Vec3:
        case Marshal::Vec4:
            PushVector(L, peeled_var, MarshalOf(*peeled));
            return;
        case Marshal::Enum:
            lua_pushstring(L, std::string(peeled_var.GetEnumString()).c_str());
            return;
        case Marshal::ObjectHandle: {
            const ObjectHandle handle = peeled_var.Get<ObjectHandle>();
            PushGameObject(L, handle);
            return;
        }
        case Marshal::ComponentHandle: {
            const ComponentHandle handle = peeled_var.Get<ComponentHandle>();
            PushComponent(L, handle);
            return;
        }
        case Marshal::AssetRef: {
            const AssetRef &asset = peeled_var.Get<AssetRef>();
            lua_pushstring(L, asset.GetGUID().string().c_str());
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
        void PushSnapshot(lua_State *L, const std::shared_ptr<const Type> &type, void *data) {
            lua_newtable(L);
            const int table_index = lua_gettop(L);
            for (const auto &[name, field] : type->GetAllFields()) {
                Var member = field->GetVar(data);
                PushVar(L, member);
                lua_setfield(L, table_index, name.c_str());
            }
        }

        /// @brief Read a member of a proxy: a live proxy for a reflected member,
        /// its value otherwise.
        void PushMember(lua_State *L, ScriptObjectRef &root, const std::string &name) {
            auto [type, data] = root.Resolve();
            if (!type || data == nullptr) {
                lua_pushnil(L);
                return;
            }
            const auto field = type->GetField(name);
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
            if (peeled && MarshalOf(*peeled) == Marshal::ReflectedClass
                && root.root_kind != ScriptObjectRef::RootKind::Value) {
                PushProxyUserdata(L, root.Child(name), peeled->GetName());
                return;
            }
            PushVar(L, member);
        }
    } // namespace

    bool ReadVar(lua_State *L, int index, Var &target) {
        const auto peeled = PeelType(target.GetType());
        if (!peeled) {
            lua_pushliteral(L, "cannot write to a value with no registry type");
            return false;
        }
        Var peeled_target{peeled, target.GetDataPtr()};
        switch (MarshalOf(*peeled)) {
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
            return WriteScalar(L, index, peeled_target, MarshalOf(*peeled));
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
            return WriteVector(L, index, peeled_target, MarshalOf(*peeled));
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
        case Marshal::ObjectHandle:
            return WriteHandle<ObjectHandle>(L, index, peeled_target, [](const ScriptObjectRef &ref) {
                return ref.root_kind == ScriptObjectRef::RootKind::GameObject ? ref.object : ObjectHandle{};
            });
        case Marshal::ComponentHandle:
            return WriteHandle<ComponentHandle>(L, index, peeled_target, [](const ScriptObjectRef &ref) {
                return ref.root_kind == ScriptObjectRef::RootKind::Component ? ref.component : ComponentHandle{};
            });
        case Marshal::AssetRef: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(
                    L,
                    "expected an asset GUID for %s, got %s",
                    peeled->GetName().c_str(),
                    DescribeLuaValue(L, index).c_str()
                );
                return false;
            }
            peeled_target.Set<AssetRef>(AssetRef{GUID{std::string{text, length}}});
            return true;
        }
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

    void PushPropertyValue(lua_State *L, const ScriptPropertyValue &value) {
        switch (value.kind) {
        case ScriptPropertyValue::Kind::Number:
            lua_pushnumber(L, value.number);
            return;
        case ScriptPropertyValue::Kind::String:
        case ScriptPropertyValue::Kind::Enum:
            lua_pushlstring(L, value.text.data(), value.text.size());
            return;
        case ScriptPropertyValue::Kind::Bool:
            lua_pushboolean(L, value.boolean ? 1 : 0);
            return;
        case ScriptPropertyValue::Kind::Vector:
            lua_pushvector(L, value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptPropertyValue::Kind::Asset:
            lua_pushstring(L, value.asset.string().c_str());
            return;
        case ScriptPropertyValue::Kind::ObjectHandle:
            PushGameObject(L, value.object);
            return;
        case ScriptPropertyValue::Kind::ComponentHandle:
            PushComponent(L, value.component);
            return;
        case ScriptPropertyValue::Kind::None:
        default:
            lua_pushnil(L);
            return;
        }
    }

    bool ReadPropertyValue(lua_State *L, int index, ScriptPropertyValue::Kind kind, ScriptPropertyValue &out) {
        // A nil default is the "unset" value for the kinds that name an engine
        // object: the property exists and is empty until something assigns it.
        if (lua_isnil(L, index)) {
            switch (kind) {
            case ScriptPropertyValue::Kind::ObjectHandle:
                out = ScriptPropertyValue::MakeObjectHandle(ObjectHandle{});
                return true;
            case ScriptPropertyValue::Kind::ComponentHandle:
                out = ScriptPropertyValue::MakeComponentHandle(ComponentHandle{});
                return true;
            case ScriptPropertyValue::Kind::Asset:
                out = ScriptPropertyValue::MakeAsset(GUID::Nil());
                return true;
            default:
                break;
            }
        }
        switch (kind) {
        case ScriptPropertyValue::Kind::Number:
            if (!lua_isnumber(L, index)) {
                lua_pushfstring(L, "expected number, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeNumber(lua_tonumber(L, index));
            return true;
        case ScriptPropertyValue::Kind::String: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected string, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeString(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Enum: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected an enum value name, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeEnum(std::string{text, length});
            return true;
        }
        case ScriptPropertyValue::Kind::Bool:
            if (!lua_isboolean(L, index)) {
                lua_pushfstring(L, "expected boolean, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeBool(lua_toboolean(L, index) != 0);
            return true;
        case ScriptPropertyValue::Kind::Vector:
            if (!lua_isvector(L, index)) {
                lua_pushfstring(L, "expected vector, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeVector(
                glm::vec3{lua_tovector(L, index)[0], lua_tovector(L, index)[1], lua_tovector(L, index)[2]}
            );
            return true;
        case ScriptPropertyValue::Kind::Asset: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            if (text == nullptr) {
                lua_pushfstring(L, "expected an asset GUID, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeAsset(GUID{std::string{text, length}});
            return true;
        }
        case ScriptPropertyValue::Kind::ObjectHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || ref->root_kind != ScriptObjectRef::RootKind::GameObject) {
                lua_pushfstring(L, "expected a game object, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeObjectHandle(ref->object);
            return true;
        }
        case ScriptPropertyValue::Kind::ComponentHandle: {
            auto *ref = GetRef(L, index);
            if (ref == nullptr || ref->root_kind != ScriptObjectRef::RootKind::Component) {
                lua_pushfstring(L, "expected a component, got %s", DescribeLuaValue(L, index).c_str());
                return false;
            }
            out = ScriptPropertyValue::MakeComponentHandle(ref->component);
            return true;
        }
        case ScriptPropertyValue::Kind::None:
        default:
            lua_pushliteral(L, "unsupported property kind");
            return false;
        }
    }

    void PushScriptValue(lua_State *L, const ScriptValue &value) {
        switch (value.kind) {
        case ScriptValue::Kind::Bool:
            lua_pushboolean(L, value.boolean ? 1 : 0);
            return;
        case ScriptValue::Kind::Number:
            lua_pushnumber(L, value.number);
            return;
        case ScriptValue::Kind::String:
            lua_pushlstring(L, value.text.data(), value.text.size());
            return;
        case ScriptValue::Kind::Vector:
            lua_pushvector(L, value.vector.x, value.vector.y, value.vector.z);
            return;
        case ScriptValue::Kind::None:
        default:
            lua_pushnil(L);
            return;
        }
    }

    bool ReadScriptValue(lua_State *L, int index, ScriptValue &out) {
        switch (lua_type(L, index)) {
        case LUA_TBOOLEAN:
            out = ScriptValue::MakeBool(lua_toboolean(L, index) != 0);
            return true;
        case LUA_TNUMBER:
            out = ScriptValue::MakeNumber(lua_tonumber(L, index));
            return true;
        case LUA_TSTRING: {
            size_t length = 0;
            const char *text = lua_tolstring(L, index, &length);
            out = ScriptValue::MakeString(std::string{text, length});
            return true;
        }
        case LUA_TVECTOR:
            out = ScriptValue::MakeVector(
                glm::vec3{lua_tovector(L, index)[0], lua_tovector(L, index)[1], lua_tovector(L, index)[2]}
            );
            return true;
        case LUA_TNIL:
            out = ScriptValue{};
            return true;
        default:
            lua_pushfstring(L, "unsupported argument type %s", DescribeLuaValue(L, index).c_str());
            return false;
        }
    }

    std::string DescribeLuaValue(lua_State *L, int index) {
        const char *type_name = luaL_typename(L, index);
        return type_name != nullptr ? type_name : "unknown";
    }

    // --- proxy entry points ---------------------------------------------

    void PushGameObject(lua_State *L, ObjectHandle handle) {
        if (!handle.IsValid() || handle.GetGameObject() == nullptr) {
            lua_pushnil(L);
            return;
        }
        ScriptObjectRef ref{};
        ref.root_kind = ScriptObjectRef::RootKind::GameObject;
        ref.object = handle;
        PushProxyUserdata(L, std::move(ref), "Engine::GameObject");
    }

    void PushComponent(lua_State *L, ComponentHandle handle) {
        if (!handle.IsValid() || handle.GetComponent() == nullptr) {
            lua_pushnil(L);
            return;
        }
        ScriptObjectRef ref{};
        ref.root_kind = ScriptObjectRef::RootKind::Component;
        ref.component = handle;
        PushProxyUserdata(L, std::move(ref), GetTypeFromObject(*handle.GetComponent())->GetName());
    }

    void PushPinnedValue(lua_State *L, const ScriptObjectRef &origin, Var var) {
        ScriptObjectRef ref{};
        ref.root_kind = ScriptObjectRef::RootKind::Value;
        ref.object = origin.object;
        ref.component = origin.component;
        ref.pinned_type = var.GetType();
        ref.pinned_value = var.GetDataPtr();
        PushProxyUserdata(L, std::move(ref), var.GetType()->GetName());
    }

    void InitializeProxy(lua_State *L) {
        EnsureRegistryTable(L);
        lua_pop(L, 1);
    }

    void ShutdownProxy() {
        g_field_bindings.clear();
        g_method_bindings.clear();
    }

    namespace {
        /// @brief Build the member tables for one class into `metatable_index`.
        void BuildMembers(lua_State *L, const std::shared_ptr<const Type> &type, int metatable_index) {
            lua_newtable(L); // fields
            const int fields_index = lua_gettop(L);

            for (const auto &[name, field] : type->GetAllFields()) {
                auto binding = std::make_unique<FieldBinding>();
                binding->owner = field->GetFieldType();
                binding->name = name;
                binding->is_const = IsConstType(field->GetFieldType());
                lua_pushlightuserdata(L, binding.get());
                lua_setfield(L, fields_index, name.c_str());
                g_field_bindings.emplace_back(std::move(binding));
            }

            lua_newtable(L); // methods
            const int methods_index = lua_gettop(L);
            for (const auto &[name, overloads] : type->GetMethods()) {
                auto binding = std::make_unique<MethodBinding>();
                binding->owner = type;
                binding->name = name;
                binding->overloads = overloads;
                lua_pushlightuserdata(L, binding.get());
                lua_pushcclosure(L, MethodCall, name.c_str(), 1);
                lua_setfield(L, methods_index, name.c_str());
                g_method_bindings.emplace_back(std::move(binding));
            }

            // lua_setfield pops the value it stores, and the methods table is on top:
            // store it first, then the fields table.
            lua_setfield(L, metatable_index, METHODS_KEY);
            lua_setfield(L, metatable_index, FIELDS_KEY);
        }
    } // namespace

    namespace {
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

        int IndexProxy(lua_State *L) {
            auto *self = GetRef(L, 1);
            if (self == nullptr || lua_type(L, 2) != LUA_TSTRING) {
                lua_pushnil(L);
                return 1;
            }
            const char *name = lua_tostring(L, 2);

            auto [type, data] = self->Resolve();
            if (auto *runtime = ScriptRuntime::TryGetInstance()) {
                runtime->IncrementProxyCrossingCount();
            }
            if (type && data != nullptr) {
                luaL_getmetafield(L, 1, FIELDS_KEY);
                if (lua_istable(L, -1)) {
                    lua_getfield(L, -1, name);
                    if (!lua_isnil(L, -1)) {
                        lua_pop(L, 2);
                        PushMember(L, *self, name);
                        return 1;
                    }
                    lua_pop(L, 2);
                } else {
                    lua_pop(L, 1);
                }
            }

            // Methods resolve whether or not the object is alive: the closure reports
            // the object's state itself, which is a much better error than "cannot
            // call a nil value" once the object is gone.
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

            const auto field = type->GetField(name);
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
            if (auto *runtime = ScriptRuntime::TryGetInstance()) {
                runtime->IncrementProxyCrossingCount();
            }
            return 0;
        }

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

        /// @brief Call a reflected method on the proxy in slot 1.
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

            if (auto *runtime = ScriptRuntime::TryGetInstance()) {
                runtime->IncrementProxyCrossingCount();
            }

            // One storage slot per parameter, sized from the registry type, then
            // the script's arguments coerced into them.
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
            if (peeled && MarshalOf(*peeled) == Marshal::ReflectedClass) {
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

        void PushClassMetatable(lua_State *L, const std::string &class_name) {
            EnsureRegistryTable(L);
            const int metatables_index = lua_gettop(L);
            lua_getfield(L, metatables_index, class_name.c_str());
            if (lua_istable(L, -1)) {
                lua_remove(L, metatables_index);
                return;
            }
            lua_pop(L, 1);

            lua_newtable(L); // metatable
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

            // Cache under the class name, then leave the metatable alone on the stack.
            lua_pushvalue(L, metatable_index);
            lua_setfield(L, metatables_index, class_name.c_str());
            lua_remove(L, metatables_index);
        }
    } // namespace
} // namespace Engine::ScriptBridge
