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

    /// @brief A registered member function of a reflected type.
    ///
    /// Besides the type-erased call wrapper, a method carries the metadata a
    /// dynamic caller needs to build a call it has no compile-time signature
    /// for: its human-readable name, its parameter types in declaration order,
    /// its return type, and whether it is const. The mangled name (human name +
    /// argument count + argument type ids) stays the registry key, so overload
    /// lookup semantics are unchanged.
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
        // Human-readable name, shared by the overloads of one method name.
        std::string m_name{};
        // Registry key: name + argument count + argument type ids.
        std::string m_mangled_name{};

    public:
        std::shared_ptr<const Type> GetReturnType() const;

        /// @brief Get the declared parameter types, in declaration order.
        const std::vector<std::shared_ptr<const Type>> &GetParameterTypes() const;

        bool IsConst() const;
        bool ReturnValueNeedsFree() const;
        const std::string &GetName() const;
        const std::string &GetMangledName() const;

        /// @brief Invoke this method with argument storage prepared by the caller.
        ///
        /// The arguments must be laid out the way the registered wrapper reads
        /// them: one pointer per parameter, each pointing at a value of the
        /// parameter's registry type (see @ref GetParameterTypes). This is the
        /// entry point for callers that only know a signature at run time.
        /// @param obj The object the method is invoked on.
        /// @param arguments One pointer per parameter, in declaration order.
        /// @return The return value, or a void-typed Var for void methods.
        Var InvokeWithArguments(void *obj, const std::vector<void *> &arguments) const;

        template <typename... Args>
        Var Invoke(Var &obj, Args &&...) const;
        template <typename... Args>
        Var Invoke(void *obj, Args &&...) const;
    };
} // namespace AnnoRefl

#include "Method.tpp"

#endif // ANROREFL_METHOD_INCLUDED
