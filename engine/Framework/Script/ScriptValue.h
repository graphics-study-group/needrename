#ifndef SCRIPT_SCRIPTVALUE_INCLUDED
#define SCRIPT_SCRIPTVALUE_INCLUDED

#include "Framework/framework_export.h"

#include <Asset/AssetRef.h>
#include <Framework/World/Handle.h>
#include <glm.hpp>

#include <string>

namespace Engine {
    /** @brief Argument or result of a Framework script call. */
    class FRAMEWORK_API ScriptValue {
    public:
        /** @brief Identifies the active value field. */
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

        /** @brief Wrap a Luau boolean. */
        static ScriptValue MakeBool(bool value);
        /** @brief Wrap a Luau number. */
        static ScriptValue MakeNumber(double value);
        /** @brief Wrap a Luau string. */
        static ScriptValue MakeString(std::string value);
        /** @brief Wrap a Luau vector. */
        static ScriptValue MakeVector(glm::vec3 value);

        /** @brief Format the value for diagnostics. */
        std::string ToString() const;
    };

    /** @brief Serializable value of a declared script property. */
    class FRAMEWORK_API ScriptPropertyValue {
    public:
        /** @brief Identifies the active value field. */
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

        /** @brief Store a number. */
        static ScriptPropertyValue MakeNumber(double value);
        /** @brief Store a string. */
        static ScriptPropertyValue MakeString(std::string value);
        /** @brief Store a boolean. */
        static ScriptPropertyValue MakeBool(bool value);
        /** @brief Store a vector. */
        static ScriptPropertyValue MakeVector(glm::vec3 value);
        /** @brief Store an asset GUID. */
        static ScriptPropertyValue MakeAsset(GUID value);
        /** @brief Store a game object handle. */
        static ScriptPropertyValue MakeObjectHandle(ObjectHandle value);
        /** @brief Store a component handle. */
        static ScriptPropertyValue MakeComponentHandle(ComponentHandle value);
        /** @brief Store an enum by its declared name. */
        static ScriptPropertyValue MakeEnum(std::string value_name);

        /** @brief Check whether the property is unset. */
        bool IsNone() const noexcept;

        /** @brief Compare the kind and the active value. */
        bool operator==(const ScriptPropertyValue &other) const noexcept;

        /** @brief Test for a different kind or value. */
        bool operator!=(const ScriptPropertyValue &other) const noexcept;
        /** @brief Format the value for diagnostics. */
        std::string ToString() const;
    };

    /** @brief Name, kind and default supplied by a script class. */
    struct FRAMEWORK_API ScriptPropertyDeclaration {
        std::string name{};
        ScriptPropertyValue::Kind kind{ScriptPropertyValue::Kind::None};
        ScriptPropertyValue default_value{};
    };
} // namespace Engine

#endif // SCRIPT_SCRIPTVALUE_INCLUDED
