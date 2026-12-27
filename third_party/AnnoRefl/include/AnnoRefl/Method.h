#ifndef ANROREFL_METHOD_INCLUDED
#define ANROREFL_METHOD_INCLUDED

#include "Export.h"
#include "utils.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace AnnoRefl {
    class Type;
    class Var;

    /** @brief Reflected method signature and invocation target. */
    class ANROREFL_API Method {
    protected:
        friend class Type;
        Method() = delete;
        Method(
            const std::string &name,
            const std::string &mangled_name,
            const WrapperMemberFunc &func,
            std::shared_ptr<const Type> return_type,
            std::vector<std::shared_ptr<const Type>> parameter_types,
            bool is_const,
            bool return_value_needs_free
        );

    public:
        ~Method() = default;

    protected:
        WrapperMemberFunc m_func{};
        std::shared_ptr<const Type> m_return_type{};
        std::vector<std::shared_ptr<const Type>> m_parameter_types{};
        bool m_is_const = false;
        bool m_return_value_needs_free = false;
        std::string m_name{};
        std::string m_mangled_name{};

    public:
        /** @brief Get the reflected result type. */
        std::shared_ptr<const Type> GetReturnType() const;

        /** @brief Get parameter types in declaration order. */
        const std::vector<std::shared_ptr<const Type>> &GetParameterTypes() const;

        /** @brief Check whether the method accepts a const object. */
        bool IsConst() const;
        /** @brief Check whether the result owns its storage. */
        bool ReturnValueNeedsFree() const;

        /** @brief Get the declared name shared by all overloads. */
        const std::string &GetName() const;

        /** @brief Get the registry key for this method signature. */
        const std::string &GetMangledName() const;

        /**
         * @brief Invoke a reflected method using caller-owned argument storage.
         *
         * @param obj Object receiving the call.
         * @param arguments One pointer per parameter in GetParameterTypes() order.
         * @return The result or a void-typed Var for a void method.
         */
        Var InvokeWithArguments(void *obj, const std::vector<void *> &arguments) const;

        /** @brief Invoke this method on a reflected object. */
        template <typename... Args>
        Var Invoke(Var &obj, Args &&...) const;
        /** @brief Invoke this method on an object address. */
        template <typename... Args>
        Var Invoke(void *obj, Args &&...) const;
    };
} // namespace AnnoRefl

#include "Method.tpp"

#endif // ANROREFL_METHOD_INCLUDED
