#pragma once
#include "ScriptReference.h"
#include <glm.hpp>
#include <variant>
namespace Engine {
    /** @brief Runtime values. Registry-backed alternatives cannot cross VM boundaries. */
    using ScriptValue =
        std::variant<std::monostate, double, bool, std::string, glm::vec3, ScriptTable, ScriptFunction, ScriptUserdata>;
} // namespace Engine
