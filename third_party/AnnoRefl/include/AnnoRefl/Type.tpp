#include "Field.h"
#include "Method.h"
#include "Type.h"
#include "Var.h"
#include "utils.h"

#include <stdexcept>

namespace AnnoRefl {
    template <typename... Args>
    void Type::AddConstructor(const WrapperMemberFunc &func, std::vector<std::shared_ptr<const Type>> parameter_types) {
        std::string mangled_name = k_constructor_name + GetMangledName<Args...>();
        m_methods[mangled_name] = std::shared_ptr<const Method>(new Method(
            k_constructor_name, mangled_name, func, shared_from_this(), std::move(parameter_types), false, true
        ));
    }

    template <typename... Args>
    void Type::AddMethod(
        const std::string &name,
        const WrapperMemberFunc &func,
        std::shared_ptr<const Type> return_type,
        std::vector<std::shared_ptr<const Type>> parameter_types,
        bool is_const,
        bool return_value_needs_free
    ) {
        std::string mangled_name = name + GetMangledName<Args...>();
        m_methods[mangled_name] = std::shared_ptr<const Method>(new Method(
            name, mangled_name, func, return_type, std::move(parameter_types), is_const, return_value_needs_free
        ));
    }

    template <typename... Args>
    Var Type::CreateInstance(Args &&...args) const {
        auto constructor = GetMethod(k_constructor_name, std::forward<Args>(args)...);
        if (!constructor) throw std::runtime_error("Constructor not found");
        return constructor->Invoke(nullptr, std::forward<Args>(args)...);
    }

    template <typename... Args>
    std::shared_ptr<const Method> Type::GetMethod(const std::string &name, Args &&...args) const {
        bool is_constructor = (name == k_constructor_name);
        auto mangled_name = name + GetMangledName(std::forward<Args>(args)...);
        return GetMethodFromMangledName(mangled_name, is_constructor);
    }
} // namespace AnnoRefl
