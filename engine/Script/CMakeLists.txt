file(GLOB_RECURSE SOURCE "./*.cpp")
file(GLOB_RECURSE HEADER "./*.h")

if (EMSCRIPTEN)
    add_library(EngineScript STATIC ${SOURCE})
else()
    add_library(EngineScript SHARED ${SOURCE})
endif()
# All bindings share the VM allocator and runtime state.
if(WIN32 AND NOT EMSCRIPTEN)
    target_compile_definitions(Luau.VM PRIVATE "LUA_API=extern __declspec(dllexport)")
endif()
target_compile_definitions(EngineScript PRIVATE SCRIPT_DLL_EXPORTS)
target_link_libraries(EngineScript
    PUBLIC
    EngineLibHeaderInterface
    EngineDepGlm
    EngineCore
    AnnoRefl
    PRIVATE
    EngineDepJson
    EngineDepSdl
    Luau.VM
    Luau.Compiler
    Luau.Common
)
