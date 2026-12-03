#include <Core/FileSystem/DataRoot.h>
#include <SDL3/SDL.h>
#include <cassert>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <vulkan/vulkan.hpp>

#include "Render/Asset/Shader/ShaderCompiler.h"
#include "Rhi/Pipeline/ShaderInterface.h"
#include "Rhi/Pipeline/ShaderParameterLayout.h"

inline std::vector<uint32_t> GetSpirvBinaryFromGLSL(std::filesystem::path p, EShLanguage shaderType) {
    std::ifstream file(p, std::ios::binary | std::ios::ate);
    assert(file.is_open());
    size_t file_size = file.tellg();
    file.seekg(0, std::ios::beg);

    std::string glsl_code;
    glsl_code.resize(file_size);
    file.read(glsl_code.data(), file_size);
    file.close();

    std::vector<uint32_t> binary{};
    // The include tree travels with the sources; a product that ships baked
    // archives carries neither, so the source directory names both.
#ifdef NEEDRENAME_SOURCE_BUILTIN_ASSETS
    Engine::ShaderCompiler compiler{std::filesystem::path{NEEDRENAME_SOURCE_BUILTIN_ASSETS} / "shaders" / "include"};
#else
    Engine::ShaderCompiler compiler;
#endif
    compiler.CompileGLSLtoSPV(binary, glsl_code, shaderType);
    return binary;
}

inline void PrintLayout(const Engine::Rhi::SPLayout &layout) {
    std::cout << "Interfaces: " << std::endl;
    for (const auto &i : layout.interfaces) {
        if (auto image = dynamic_cast<const Engine::Rhi::SPInterfaceOpaqueImage *>(i.get())) {
            std::cout << "\t"
                      << std::format(
                             "{}: Set: {}, Binding: {}, Type: Image (size {}, flags {})",
                             i->name,
                             i->layout_set,
                             i->layout_binding,
                             image->array_size,
                             static_cast<uint32_t>(image->flags)
                         )
                      << std::endl;
        } else if (auto storage_image = dynamic_cast<const Engine::Rhi::SPInterfaceOpaqueStorageImage *>(i.get())) {
            std::cout << "\t"
                      << std::format(
                             "{}: Set: {}, Binding: {}, Type: Storage Image (size {})",
                             i->name,
                             i->layout_set,
                             i->layout_binding,
                             storage_image->array_size
                         )
                      << std::endl;
        } else if (auto buffer = dynamic_cast<const Engine::Rhi::SPInterfaceBuffer *>(i.get())) {
            std::cout << "\t"
                      << std::format(
                             "{}: Set: {}, Binding: {}, Type: {}",
                             i->name,
                             i->layout_set,
                             i->layout_binding,
                             buffer->type == Engine::Rhi::SPInterfaceBuffer::Type::StorageBuffer ? "SSBO" : "UBO"
                         )
                      << std::endl;
        } else {
            std::cout << "\t"
                      << std::format(
                             "{}: Set: {}, Binding: {}, Type: {}", i->name, i->layout_set, i->layout_binding, "Unknown"
                         )
                      << std::endl;
        }
    }
}

inline void PrintDescriptorSetLayoutBindings(
        const std::unordered_map<uint32_t, Engine::Rhi::DescriptorSetLayout> &sets
) {
    for (const auto &kv : sets) {
        std::cout << "Set: " << kv.first << std::endl;
        for (const auto &bd : kv.second) {
            std::cout << std::format(
                    "\tBinding {}: {} {}(s)", bd.binding, bd.count, static_cast<uint32_t>(bd.type)
            ) << std::endl;
        }
    }
}

int main(int argc, char *argv[]) {
    glslang::InitializeProcess();

    // This test reflects GLSL sources, which a staged tree that ships baked
    // archives does not have by design, so the sources are read from the
    // checkout rather than through the resolved data root.
#ifdef NEEDRENAME_SOURCE_BUILTIN_ASSETS
    const std::filesystem::path shaders_dir = std::filesystem::path{NEEDRENAME_SOURCE_BUILTIN_ASSETS} / "shaders";
#else
    const std::filesystem::path shaders_dir = Engine::BuiltinAssetsDir() / "shaders";
#endif

    auto p = argc == 1 ? shaders_dir / "pbr_base.vert.0.glsl" : shaders_dir / argv[1];

    // Get SDL logging working.
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);

    auto binary = GetSpirvBinaryFromGLSL(p, EShLangVertex);
    auto layout1 = Engine::Rhi::SPLayout::Reflect(binary, true);
    std::cout << " - Vertex Shader: " << std::endl;
    PrintLayout(layout1);

    binary = GetSpirvBinaryFromGLSL(
        shaders_dir / "lambertian_cook_torrance.frag.0.glsl", EShLangFragment
    );
    auto layout = Engine::Rhi::SPLayout::Reflect(binary, true);
    std::cout << " - Fragment Shader: " << std::endl;
    PrintLayout(layout);

    layout.Merge(std::move(layout1));
    std::cout << " - Merged Shader: " << std::endl;
    PrintLayout(layout);
    PrintDescriptorSetLayoutBindings(layout.GenerateAllLayoutBindings());

    binary = GetSpirvBinaryFromGLSL(shaders_dir / "fluid.comp.0.glsl", EShLangCompute);
    layout = Engine::Rhi::SPLayout::Reflect(binary, false);
    std::cout << " - Compute Shader: " << std::endl;
    PrintLayout(layout);
    PrintDescriptorSetLayoutBindings(layout.GenerateAllLayoutBindings());

    // --- Push-constant reflection ---

    // vec4-only push block -> 16 bytes.
    {
        const std::string glsl = R"(
#version 450 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(push_constant) uniform Params { vec4 value; } params;
layout(set = 0, binding = 0) buffer OutBuffer { vec4 v[]; } out_buf;
void main() { out_buf.v[0] = params.value; }
)";
        std::vector<uint32_t> spirv{};
        Engine::ShaderCompiler compiler;
        compiler.CompileGLSLtoSPV(spirv, glsl, EShLangCompute);
        auto pc_layout = Engine::Rhi::SPLayout::Reflect(spirv, false);
        std::cout << " - Push-constant vec4 shader: push_constant_size = " << pc_layout.push_constant_size << std::endl;
        assert(pc_layout.push_constant_size == 16u && "vec4 push block must reflect 16 bytes");
    }

    // Scalar-only push block -> 4 bytes.
    {
        const std::string glsl = R"(
#version 450 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(push_constant) uniform Params { uint count; } params;
layout(set = 0, binding = 0) buffer OutBuffer { uint v[]; } out_buf;
void main() { out_buf.v[0] = params.count; }
)";
        std::vector<uint32_t> spirv{};
        Engine::ShaderCompiler compiler;
        compiler.CompileGLSLtoSPV(spirv, glsl, EShLangCompute);
        auto pc_layout = Engine::Rhi::SPLayout::Reflect(spirv, false);
        std::cout << " - Push-constant scalar shader: push_constant_size = " << pc_layout.push_constant_size
                  << std::endl;
        assert(pc_layout.push_constant_size == 4u && "scalar push block must reflect 4 bytes");
    }

    // Mixed vec4 + scalar push block -> declared size only (20), no struct-level 16 padding.
    {
        const std::string glsl = R"(
#version 450 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(push_constant) uniform Params { vec4 value; uint count; } params;
layout(set = 0, binding = 0) buffer OutBuffer { uint v[]; } out_buf;
void main() { out_buf.v[0] = params.count; }
)";
        std::vector<uint32_t> spirv{};
        Engine::ShaderCompiler compiler;
        compiler.CompileGLSLtoSPV(spirv, glsl, EShLangCompute);
        auto pc_layout = Engine::Rhi::SPLayout::Reflect(spirv, false);
        std::cout << " - Push-constant mixed shader: push_constant_size = " << pc_layout.push_constant_size
                  << std::endl;
        assert(pc_layout.push_constant_size == 20u && "mixed push block must reflect declared size 20");
    }

    // Mixed vec4 + ivec4 + scalar -> 36, no struct-level 16 padding.
    {
        const std::string glsl = R"(
#version 450 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(push_constant) uniform Params { vec4 a; ivec4 b; uint c; } params;
layout(set = 0, binding = 0) buffer OutBuffer { uint v[]; } out_buf;
void main() { out_buf.v[0] = params.c; }
)";
        std::vector<uint32_t> spirv{};
        Engine::ShaderCompiler compiler;
        compiler.CompileGLSLtoSPV(spirv, glsl, EShLangCompute);
        auto pc_layout = Engine::Rhi::SPLayout::Reflect(spirv, false);
        std::cout << " - Push-constant grid-like shader: push_constant_size = " << pc_layout.push_constant_size
                  << std::endl;
        assert(pc_layout.push_constant_size == 36u && "grid-like push block must reflect declared size 36");
    }

    // No push constants -> 0.
    {
        const std::string glsl = R"(
#version 450 core
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0) buffer OutBuffer { uint v[]; } out_buf;
void main() { out_buf.v[0] = 1u; }
)";
        std::vector<uint32_t> spirv{};
        Engine::ShaderCompiler compiler;
        compiler.CompileGLSLtoSPV(spirv, glsl, EShLangCompute);
        auto pc_layout = Engine::Rhi::SPLayout::Reflect(spirv, false);
        std::cout << " - No-push-constant shader: push_constant_size = " << pc_layout.push_constant_size << std::endl;
        assert(pc_layout.push_constant_size == 0u && "shader without push constants must reflect 0");
    }

    glslang::FinalizeProcess();
    return 0;
}

