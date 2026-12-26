#include "ScriptValue.h"

#include <SDL3/SDL.h>

#include <cstdio>

namespace Engine {
    /** @brief Wrap a boolean for a script call. */
    ScriptValue ScriptValue::MakeBool(bool value) {
        ScriptValue ret{};
        ret.kind = Kind::Bool;
        ret.boolean = value;
        return ret;
    }

    /** @brief Wrap a number for a script call. */
    ScriptValue ScriptValue::MakeNumber(double value) {
        ScriptValue ret{};
        ret.kind = Kind::Number;
        ret.number = value;
        return ret;
    }

    /** @brief Wrap a string for a script call. */
    ScriptValue ScriptValue::MakeString(std::string value) {
        ScriptValue ret{};
        ret.kind = Kind::String;
        ret.text = std::move(value);
        return ret;
    }

    /** @brief Wrap a vector for a script call. */
    ScriptValue ScriptValue::MakeVector(glm::vec3 value) {
        ScriptValue ret{};
        ret.kind = Kind::Vector;
        ret.vector = value;
        return ret;
    }

    /** @brief Format a script value for display. */
    std::string ScriptValue::ToString() const {
        switch (kind) {
        case Kind::Bool:
            return boolean ? "true" : "false";
        case Kind::Number: {
            char buffer[32]{};
            std::snprintf(buffer, sizeof(buffer), "%g", number);
            return buffer;
        }
        case Kind::String:
            return "\"" + text + "\"";
        case Kind::Vector: {
            char buffer[96]{};
            std::snprintf(buffer, sizeof(buffer), "vector(%g, %g, %g)", vector.x, vector.y, vector.z);
            return buffer;
        }
        case Kind::None:
        default:
            return "nil";
        }
    }

    /** @brief Create a numeric property value. */
    ScriptPropertyValue ScriptPropertyValue::MakeNumber(double value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::Number;
        ret.number = value;
        return ret;
    }

    /** @brief Create a string property value. */
    ScriptPropertyValue ScriptPropertyValue::MakeString(std::string value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::String;
        ret.text = std::move(value);
        return ret;
    }

    /** @brief Create a boolean property value. */
    ScriptPropertyValue ScriptPropertyValue::MakeBool(bool value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::Bool;
        ret.boolean = value;
        return ret;
    }

    /** @brief Create a vector property value. */
    ScriptPropertyValue ScriptPropertyValue::MakeVector(glm::vec3 value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::Vector;
        ret.vector = value;
        return ret;
    }

    /** @brief Reference an asset by GUID. */
    ScriptPropertyValue ScriptPropertyValue::MakeAsset(GUID value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::Asset;
        ret.asset = value;
        return ret;
    }

    /** @brief Reference a game object by its scene handle. */
    ScriptPropertyValue ScriptPropertyValue::MakeObjectHandle(ObjectHandle value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::ObjectHandle;
        ret.object = value;
        return ret;
    }

    /** @brief Reference a component by its scene handle. */
    ScriptPropertyValue ScriptPropertyValue::MakeComponentHandle(ComponentHandle value) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::ComponentHandle;
        ret.component = value;
        return ret;
    }

    /** @brief Store an enum selection by name. */
    ScriptPropertyValue ScriptPropertyValue::MakeEnum(std::string value_name) {
        ScriptPropertyValue ret{};
        ret.kind = Kind::Enum;
        ret.text = std::move(value_name);
        return ret;
    }

    /** @brief Check whether the property is unset. */
    bool ScriptPropertyValue::IsNone() const noexcept {
        return kind == Kind::None;
    }

    /** @brief Compare property kinds and their active values. */
    bool ScriptPropertyValue::operator==(const ScriptPropertyValue &other) const noexcept {
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
        case Kind::None:
            return true;
        case Kind::Number:
            return number == other.number;
        case Kind::String:
        case Kind::Enum:
            return text == other.text;
        case Kind::Bool:
            return boolean == other.boolean;
        case Kind::Vector:
            return vector == other.vector;
        case Kind::Asset:
            return asset == other.asset;
        case Kind::ObjectHandle:
            return object == other.object;
        case Kind::ComponentHandle:
            return component == other.component;
        }
        return false;
    }

    /** @brief Check whether two property values differ. */
    bool ScriptPropertyValue::operator!=(const ScriptPropertyValue &other) const noexcept {
        return !(*this == other);
    }

    /** @brief Format a property value for display. */
    std::string ScriptPropertyValue::ToString() const {
        switch (kind) {
        case Kind::Number: {
            char buffer[32]{};
            std::snprintf(buffer, sizeof(buffer), "%g", number);
            return buffer;
        }
        case Kind::String:
            return "\"" + text + "\"";
        case Kind::Bool:
            return boolean ? "true" : "false";
        case Kind::Vector: {
            char buffer[96]{};
            std::snprintf(buffer, sizeof(buffer), "vector(%g, %g, %g)", vector.x, vector.y, vector.z);
            return buffer;
        }
        case Kind::Asset:
            return "asset:" + asset.string();
        case Kind::ObjectHandle:
            return "object:" + std::to_string(object.GetID());
        case Kind::ComponentHandle:
            return "component:" + std::to_string(component.GetID());
        case Kind::Enum:
            return "enum:" + text;
        case Kind::None:
        default:
            return "none";
        }
    }
} // namespace Engine
