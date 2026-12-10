#include "reflection_method_metadata.h"

#include "meta_annorefl_reflection_method_metadata/reflection_init.inc"
#include <AnnoRefl/reflection.h>
#include <cassert>
#include <cstring>
#include <iostream>
#include <vector>

namespace {
    void InitializeReflectionRuntime() {
        AnnoRefl::Initialize();
        RegisterAllTypes();
    }

    /// Materialize one argument per reported parameter type, the way a dynamic caller
    /// with no compile-time signature knowledge has to: the storage is sized from the
    /// registry type, not from a C++ type the caller knows.
    std::vector<std::vector<uint8_t>> MaterializeArguments(
        const std::vector<std::shared_ptr<const AnnoRefl::Type>> &parameter_types
    ) {
        std::vector<std::vector<uint8_t>> storage;
        storage.reserve(parameter_types.size());
        for (const auto &parameter_type : parameter_types) {
            assert(parameter_type != nullptr);
            storage.emplace_back(parameter_type->GetTypeSize());
        }
        return storage;
    }

    template <typename T>
    void WriteArgument(std::vector<uint8_t> &slot, const T &value) {
        assert(slot.size() == sizeof(T) && "the registry reported a size the value does not have");
        std::memcpy(slot.data(), &value, sizeof(T));
    }

    std::vector<void *> ArgumentPointers(std::vector<std::vector<uint8_t>> &storage) {
        std::vector<void *> pointers;
        pointers.reserve(storage.size());
        for (auto &slot : storage) {
            pointers.push_back(slot.data());
        }
        return pointers;
    }
} // namespace

void RunReflectionMethodMetadataTest() {
    auto derived_type = AnnoRefl::GetType("MetadataDerived");
    assert(derived_type != nullptr);

    std::cout << "----------------------------------- Parameter type metadata -----------------------------------"
              << std::endl;
    // One reported parameter type per declared parameter, in declaration order.
    auto add_two = derived_type->GetMethod("Add", 1, 2);
    assert(add_two != nullptr);
    {
        const auto &parameter_types = add_two->GetParameterTypes();
        assert(parameter_types.size() == 2);
        for (const auto &parameter_type : parameter_types) {
            assert(parameter_type->GetName() == "int");
            assert(parameter_type->GetTypeSize() == sizeof(int));
        }
        assert(add_two->GetReturnType()->GetName() == "int");
        assert(add_two->IsConst() == false);
        assert(add_two->GetName() == "Add");
    }

    // A parameterless method reports an empty list and still reports its signature.
    auto describe = derived_type->GetMethod("Describe");
    assert(describe != nullptr);
    assert(describe->GetParameterTypes().empty());
    assert(describe->IsConst() == true);
    assert(describe->GetReturnType()->GetName() == "std::string");

    // A reference parameter resolves through the registry like any other type.
    auto mark = derived_type->GetMethod("Mark", std::string{});
    assert(mark != nullptr);
    assert(mark->GetParameterTypes().size() == 1);
    assert(mark->GetParameterTypes()[0]->GetName() == "std::string");

    std::cout << "----------------------------------- Method enumeration -----------------------------------"
              << std::endl;
    const auto methods = derived_type->GetMethods();
    // Own methods and overloads grouped under one name.
    assert(methods.contains("Add"));
    const auto &add_overloads = methods.at("Add");
    assert(add_overloads.size() == 2);
    assert(add_overloads[0]->GetParameterTypes().size() == 2);
    assert(add_overloads[1]->GetParameterTypes().size() == 3);
    // Enumeration includes inherited methods.
    assert(methods.contains("GetBaseValue"));
    assert(methods.at("GetBaseValue").at(0)->IsConst());
    assert(methods.contains("SetBaseValue"));
    assert(methods.contains("Reset"));
    // Constructors, including the serialization-marker backdoor, stay out of it.
    for (const auto &[name, overloads] : methods) {
        assert(name.rfind(AnnoRefl::Type::k_constructor_name, 0) != 0);
        assert(!overloads.empty());
    }

    std::cout << "----------------------------------- Dynamic dispatch -----------------------------------"
              << std::endl;
    AnnoRefl::Var instance = derived_type->CreateInstance(5);
    assert(instance.GetDataPtr() != nullptr);

    // Resolve the three-argument overload by name and argument count, materialize its
    // arguments from the reported types, and invoke. The observable result must equal
    // the compile-time-typed invocation of the same method.
    std::shared_ptr<const AnnoRefl::Method> add_three;
    for (const auto &overload : methods.at("Add")) {
        if (overload->GetParameterTypes().size() == 3) {
            add_three = overload;
        }
    }
    assert(add_three != nullptr);
    int dynamic_sum = 0;
    {
        auto storage = MaterializeArguments(add_three->GetParameterTypes());
        WriteArgument(storage[0], 1);
        WriteArgument(storage[1], 2);
        WriteArgument(storage[2], 3);
        auto pointers = ArgumentPointers(storage);
        dynamic_sum = add_three->InvokeWithArguments(instance.GetDataPtr(), pointers).Get<int>();
    }
    const int typed_sum = instance.InvokeMethod("Add", 1, 2, 3).Get<int>();
    assert(dynamic_sum == typed_sum);
    assert(typed_sum == 5 + 1 + 2 + 3);

    // The same for a string parameter and a by-value string return.
    assert(mark->GetParameterTypes()[0]->GetTypeSize() == sizeof(std::string));
    {
        auto storage = MaterializeArguments(mark->GetParameterTypes());
        WriteArgument(storage[0], std::string{"tag"});
        auto pointers = ArgumentPointers(storage);
        mark->InvokeWithArguments(instance.GetDataPtr(), pointers);
        // The storage held a copy for the call; the engine side keeps its own.
    }
    assert(instance.InvokeMethod("Describe").Get<std::string>() == "tag:5");

    // An inherited method resolves through the same enumeration and dispatches.
    auto set_base_value = methods.at("SetBaseValue").at(0);
    {
        auto storage = MaterializeArguments(set_base_value->GetParameterTypes());
        WriteArgument(storage[0], 42);
        auto pointers = ArgumentPointers(storage);
        set_base_value->InvokeWithArguments(instance.GetDataPtr(), pointers);
    }
    assert(instance.InvokeMethod("GetBaseValue").Get<int>() == 42);

    std::cout << "Reflection method metadata test PASSED." << std::endl;
}

int main() {
    InitializeReflectionRuntime();
    RunReflectionMethodMetadataTest();
    return 0;
}

#include "__generated__/reflection_method_metadata.h.inc"
