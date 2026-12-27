#include "Method.h"
#include "Var.h"

namespace AnnoRefl {
    Method::Method(
        const std::string &name,
        const std::string &mangled_name,
        const WrapperMemberFunc &func,
        std::shared_ptr<const Type> return_type,
        std::vector<std::shared_ptr<const Type>> parameter_types,
        bool is_const,
        bool return_value_needs_free
    ) :
        m_func(func), m_return_type(return_type), m_parameter_types(std::move(parameter_types)), m_is_const(is_const),
        m_return_value_needs_free(return_value_needs_free), m_name(name), m_mangled_name(mangled_name) {
    }

    std::shared_ptr<const Type> Method::GetReturnType() const {
        return m_return_type;
    }

    const std::vector<std::shared_ptr<const Type>> &Method::GetParameterTypes() const {
        return m_parameter_types;
    }

    bool Method::IsConst() const {
        return m_is_const;
    }

    bool Method::ReturnValueNeedsFree() const {
        return m_return_value_needs_free;
    }

    const std::string &Method::GetName() const {
        return m_name;
    }

    const std::string &Method::GetMangledName() const {
        return m_mangled_name;
    }

    Var Method::InvokeWithArguments(void *obj, const std::vector<void *> &arguments) const {
        void *ret = nullptr;
        m_func(obj, ret, arguments);
        auto var = Var(m_return_type, ret);
        if (m_return_value_needs_free) {
            var.SetNeedFree();
        }
        return var;
    }
} // namespace AnnoRefl
