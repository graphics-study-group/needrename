#ifndef SCRIPT_SCRIPTVALUE_INCLUDED
#define SCRIPT_SCRIPTVALUE_INCLUDED

#include "Framework/framework_export.h"

#include <Asset/AssetRef.h>
#include <Framework/World/Handle.h>
#include <glm.hpp>

#include <string>

namespace Engine {
    /**
     * @brief A value crossing the C++/script boundary at a call site.
     *
     * Arguments passed to a script method and results handed back to C++ use this
     * small set: the scalar kinds plus strings, which is everything a method
     * signature can name without a proxy. A `glm::vec3` marshals to Luau's native
     * vector and back; anything that needs object identity travels as a proxy.
     */
    class FRAMEWORK_API ScriptValue {
    public:
        enum class Kind {
            None,
            Bool,
            Number,
            String,
            Vector
        };

        Kind kind{Kind::None};
        bool boolean{false};
        double number{0.0};
        std::string text{};
        glm::vec3 vector{0.0f};

        static ScriptValue MakeBool(bool value);
        static ScriptValue MakeNumber(double value);
        static ScriptValue MakeString(std::string value);
        static ScriptValue MakeVector(glm::vec3 value);

        /// @brief A one-line rendering for logs and test failures.
        std::string ToString() const;
    };

    /**
     * @brief One declared script property value.
     *
     * This is the v1 property type set: numbers, strings, booleans, vectors, asset
     * references, object and component handles, and enums stored as their value
     * name. Arrays and nested tables are deliberately absent.
     */
    class FRAMEWORK_API ScriptPropertyValue {
    public:
        enum class Kind {
            None,
            Number,
            String,
            Bool,
            Vector,
            Asset,
            ObjectHandle,
            ComponentHandle,
            Enum
        };

        Kind kind{Kind::None};
        double number{0.0};
        std::string text{};
        bool boolean{false};
        glm::vec3 vector{0.0f};
        GUID asset{};
        ObjectHandle object{};
        ComponentHandle component{};

        static ScriptPropertyValue MakeNumber(double value);
        static ScriptPropertyValue MakeString(std::string value);
        static ScriptPropertyValue MakeBool(bool value);
        static ScriptPropertyValue MakeVector(glm::vec3 value);
        static ScriptPropertyValue MakeAsset(GUID value);
        static ScriptPropertyValue MakeObjectHandle(ObjectHandle value);
        static ScriptPropertyValue MakeComponentHandle(ComponentHandle value);
        /// @brief An enum value, stored by the name scripts and declarations use.
        static ScriptPropertyValue MakeEnum(std::string value_name);

        bool IsNone() const noexcept;
        bool operator==(const ScriptPropertyValue &other) const noexcept;
        bool operator!=(const ScriptPropertyValue &other) const noexcept;
        /// @brief A one-line rendering for logs and test failures.
        std::string ToString() const;
    };

    /// @brief A property a script class declares: its name, kind, and default.
    struct FRAMEWORK_API ScriptPropertyDeclaration {
        std::string name{};
        ScriptPropertyValue::Kind kind{ScriptPropertyValue::Kind::None};
        ScriptPropertyValue default_value{};
    };
} // namespace Engine

#endif // SCRIPT_SCRIPTVALUE_INCLUDED
