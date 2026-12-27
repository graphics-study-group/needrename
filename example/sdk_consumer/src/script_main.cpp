#include <Script/ScriptVM.h>
int main() {
    Engine::ScriptVM scripts;
    const auto module = scripts.Load("calculator", "return {sum=function(a,b) return a+b end}");
    Engine::ScriptVM::Value result;
    return scripts.Call(module, "sum", {1.0, 2.0}, result) && std::get<double>(result) == 3.0 ? 0 : 1;
}
