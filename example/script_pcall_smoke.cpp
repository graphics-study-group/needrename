#include <Script/ScriptSystem.h>
#include <emscripten.h>
#include <cstdio>

int main() {
    Engine::ScriptSystem scripts;
    const auto module = scripts.Load("browser-pcall", R"(
        return {
            caught = function()
                local ok = pcall(function() error("expected") end)
                return not ok
            end,
            escape = function() error("escaped") end,
            resume = function() return 42 end
        }
    )");
    Engine::ScriptSystem::Value result;
    if (!scripts.Call(module, "caught", {}, result) || !std::get<bool>(result)
        || scripts.Call(module, "escape", {}, result) || !scripts.Call(module, "resume", {}, result)
        || std::get<double>(result) != 42) {
        std::fprintf(stderr, "%s\n", scripts.LastError().c_str());
        return 1;
    }
    EM_ASM({
        requestAnimationFrame(function() {
            document.title = "Luau pcall passed";
            const label = document.createElement("p");
            label.textContent = "Luau recovered and returned 42";
            label.style.cssText = "position:fixed;top:20px;left:20px;color:white;background:black";
            document.body.appendChild(label);
        });
    });
    return 0;
}
