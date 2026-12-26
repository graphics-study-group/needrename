#include <AnnoRefl/reflection.h>
#include <Script/ScriptVM.h>
#include <iostream>
#include <source_location>
#include <stdexcept>
using Engine::ScriptVM;
namespace {
    void Check(bool valid, std::source_location loc = std::source_location::current()) {
        if (!valid) throw std::runtime_error("Standalone script contract failed on line " + std::to_string(loc.line()));
    }
    struct Counter {
        int value = 5;
    };
} // namespace
int main() {
    using namespace AnnoRefl;
    Initialize();
    auto type =
        std::make_shared<Type>("Counter", sizeof(Counter), true, [](void *p) { delete static_cast<Counter *>(p); });
    Type::s_index_type_map[typeid(Counter)] = type;
    Type::s_name_index_map.emplace("Counter", typeid(Counter));
    auto field = [](void *p, void *&out) { out = &static_cast<Counter *>(p)->value; };
    type->AddField(GetType<int>(), "value", field);
    type->AddField(GetType<const int>(), "locked", field);
    type->AddMethod<>(
        "copy",
        [](void *p, void *&out, const std::vector<void *> &) { out = new Counter(*static_cast<Counter *>(p)); },
        type,
        {},
        true,
        true
    );
    type->AddMethod<int>(
        "copy",
        [](void *, void *&out, const std::vector<void *> &args) { out = new Counter{*static_cast<int *>(args[0])}; },
        type,
        {GetType<int>()},
        true,
        true
    );
    Counter counter;
    bool alive = true;
    ScriptVM vm;
    vm.BindObject("counter", type, [&]() { return alive ? &counter : nullptr; });
    vm.Bind("twice", [](const auto &args) { return 2 * std::get<double>(args.at(0)); });
    vm.Preload("shared", "return {value=3}");
    vm.SetResolver([](const std::string &name) {
        if (name != "extra") throw std::runtime_error("missing module");
        return "return {n=4}";
    });
    ScriptVM::Value result;
    {
        ScriptVM other;
        other.Preload("shared", "return {value=9}");
        auto mod = other.Load("other", "return {get=function() return require('shared').value end}");
        Check(other.Call(mod, "get", {}, result) && std::get<double>(result) == 9);
    }
    Engine::ScriptError diagnostic;
    Check(!vm.LoadModule({"empty"}, "@empty", "return nil", diagnostic));
    Check(diagnostic.code == Engine::ScriptError::Code::InvalidExport);
    auto scalar = vm.LoadModule({"empty"}, "@renamed", "return 42", diagnostic);
    Check(scalar && !vm.Instantiate(scalar));
    ScriptVM foreign;
    Check(!foreign.Instantiate(scalar));
    Check(!vm.Load("invalid", "return +") && vm.LastError().find("invalid") != std::string::npos);
    Check(!vm.Load("missing", "return require('absent')"));
    auto module = vm.Load("tool", R"(
        local m=require("shared")
        assert(m==require("shared") and m.value==3 and require("extra").n==4)
        assert(not pcall(function() twice=nil end))
        return {
            sum=function(a,b) return a+b end,
            step=function(self) self.n=(self.n or 0)+1 return self.n end,
            fail=function() error("broken") end,
            proxy=function()
                local snapshot=counter:copy()
                counter.value=twice(counter.value)
                assert(not pcall(function() counter.locked=9 end))
                return snapshot.value+counter:copy(4).value
            end,
            dead=function() return counter.value==nil end
        }
    )");
    if (!module) std::cerr << vm.LastError() << std::endl;
    Check(module && module == vm.Load("tool", "invalid"));
    Check(!vm.Call(module, "fail", {}, result) && vm.LastError().find("broken") != std::string::npos);
    Check(vm.Call(module, "sum", {1.0, 2.0}, result) && std::get<double>(result) == 3);
    auto a = vm.Instantiate(module), b = vm.Instantiate(module);
    Check(vm.Call(a, "step", {}, result) && std::get<double>(result) == 1);
    Check(vm.Call(a, "step", {}, result) && std::get<double>(result) == 2);
    a = {};
    Check(!vm.Call(a, "step", {}, result));
    Check(vm.Call(b, "step", {}, result) && std::get<double>(result) == 1);
    if (!vm.Call(module, "proxy", {}, result)) throw std::runtime_error(vm.LastError());
    Check(std::get<double>(result) == 9 && counter.value == 10);
    alive = false;
    Check(vm.Call(module, "dead", {}, result) && std::get<bool>(result));
    b = {};
}
