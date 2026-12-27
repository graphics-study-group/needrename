#include "ScriptPropertyBag.h"

#include <AnnoRefl/serialization.h>

namespace Engine {
    namespace {
        constexpr const char *KIND_KEY = "kind";
        constexpr const char *VALUE_KEY = "value";

        /** @brief Return the archive name for a property kind. */
        const char *KindName(ScriptPropertyValue::Kind kind) {
            using Kind = ScriptPropertyValue::Kind;
            switch (kind) {
            case Kind::Number:
                return "number";
            case Kind::String:
                return "string";
            case Kind::Bool:
                return "bool";
            case Kind::Vector:
                return "vector";
            case Kind::Asset:
                return "asset";
            case Kind::ObjectHandle:
                return "object";
            case Kind::ComponentHandle:
                return "component";
            case Kind::Enum:
                return "enum";
            case Kind::None:
            default:
                return "none";
            }
        }

        /** @brief Resolve a property kind from its archive name. */
        ScriptPropertyValue::Kind KindFromName(const std::string &name) {
            using Kind = ScriptPropertyValue::Kind;
            if (name == "number") return Kind::Number;
            if (name == "string") return Kind::String;
            if (name == "bool") return Kind::Bool;
            if (name == "vector") return Kind::Vector;
            if (name == "asset") return Kind::Asset;
            if (name == "object") return Kind::ObjectHandle;
            if (name == "component") return Kind::ComponentHandle;
            if (name == "enum") return Kind::Enum;
            return Kind::None;
        }
    } // namespace

    /** @brief Store a named property override. */
    void ScriptPropertyBag::Set(const std::string &name, ScriptPropertyValue value) {
        m_values[name] = std::move(value);
    }

    /** @brief Clear a single override. */
    void ScriptPropertyBag::Remove(const std::string &name) {
        m_values.erase(name);
    }

    /** @brief Check whether a property has an override. */
    bool ScriptPropertyBag::Has(const std::string &name) const noexcept {
        return m_values.contains(name);
    }

    /** @brief Look up a property override by name. */
    const ScriptPropertyValue *ScriptPropertyBag::Find(const std::string &name) const noexcept {
        const auto it = m_values.find(name);
        return it == m_values.end() ? nullptr : &it->second;
    }

    /** @brief Return the collection of named overrides. */
    const std::map<std::string, ScriptPropertyValue> &ScriptPropertyBag::GetValues() const noexcept {
        return m_values;
    }

    /** @brief Clear all property overrides. */
    void ScriptPropertyBag::Clear() noexcept {
        m_values.clear();
    }

    /** @brief Serialize each override with its property kind. */
    void ScriptPropertyBag::save_to_archive(AnnoRefl::Archive &archive) const {
        AnnoRefl::Json &json = *archive.m_cursor;
        json = AnnoRefl::Json::object();

        for (const auto &[name, value] : m_values) {
            AnnoRefl::Json entry = AnnoRefl::Json::object();
            entry[KIND_KEY] = KindName(value.kind);
            switch (value.kind) {
            case ScriptPropertyValue::Kind::Number:
                entry[VALUE_KEY] = value.number;
                break;
            case ScriptPropertyValue::Kind::String:
            case ScriptPropertyValue::Kind::Enum:
                entry[VALUE_KEY] = value.text;
                break;
            case ScriptPropertyValue::Kind::Bool:
                entry[VALUE_KEY] = value.boolean;
                break;
            case ScriptPropertyValue::Kind::Vector:
                entry[VALUE_KEY] = AnnoRefl::Json::array({value.vector.x, value.vector.y, value.vector.z});
                break;
            case ScriptPropertyValue::Kind::Asset:
                entry[VALUE_KEY] = value.asset.string();
                break;
            case ScriptPropertyValue::Kind::ObjectHandle:
                entry[VALUE_KEY] = value.object.GetID();
                break;
            case ScriptPropertyValue::Kind::ComponentHandle:
                entry[VALUE_KEY] = value.component.GetID();
                break;
            case ScriptPropertyValue::Kind::None:
            default:
                entry[VALUE_KEY] = nullptr;
                break;
            }
            json[name] = std::move(entry);
        }
    }

    /** @brief Restore overrides and resolve handles in the destination scene. */
    void ScriptPropertyBag::load_from_archive(AnnoRefl::Archive &archive) {
        m_values.clear();
        AnnoRefl::Json &json = *archive.m_cursor;
        if (!json.is_object()) {
            return;
        }

        for (const auto &[name, entry] : json.items()) {
            if (!entry.is_object() || !entry.contains(KIND_KEY) || !entry.contains(VALUE_KEY)) {
                continue;
            }
            const auto kind = KindFromName(entry[KIND_KEY].get<std::string>());
            const auto &value = entry[VALUE_KEY];
            switch (kind) {
            case ScriptPropertyValue::Kind::Number:
                m_values[name] = ScriptPropertyValue::MakeNumber(value.get<double>());
                break;
            case ScriptPropertyValue::Kind::String:
                m_values[name] = ScriptPropertyValue::MakeString(value.get<std::string>());
                break;
            case ScriptPropertyValue::Kind::Enum:
                m_values[name] = ScriptPropertyValue::MakeEnum(value.get<std::string>());
                break;
            case ScriptPropertyValue::Kind::Bool:
                m_values[name] = ScriptPropertyValue::MakeBool(value.get<bool>());
                break;
            case ScriptPropertyValue::Kind::Vector: {
                glm::vec3 vector{0.0f};
                if (value.is_array() && value.size() == 3) {
                    vector = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
                }
                m_values[name] = ScriptPropertyValue::MakeVector(vector);
                break;
            }
            case ScriptPropertyValue::Kind::Asset:
                m_values[name] = ScriptPropertyValue::MakeAsset(GUID{value.get<std::string>()});
                break;
            case ScriptPropertyValue::Kind::ObjectHandle:
                // Resolve scene-local handles against the destination scene.
                m_values[name] = ScriptPropertyValue::MakeObjectHandle(ObjectHandle{value.get<uint32_t>()});
                break;
            case ScriptPropertyValue::Kind::ComponentHandle:
                m_values[name] = ScriptPropertyValue::MakeComponentHandle(ComponentHandle{value.get<uint32_t>()});
                break;
            case ScriptPropertyValue::Kind::None:
            default:
                break;
            }
        }
    }
} // namespace Engine

#include "__generated__/ScriptPropertyBag.h.inc"
