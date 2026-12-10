// The pilot: the engine's default frame pipeline authored as a script, compared
// against the C++ builder's graph by pass structure and declared accesses, then run
// for a few headless frames.
//
// The comparison is structural on purpose: both graphs come from the same builder
// calls, so pass names and access roles are the honest equivalence, while pixel
// identity would only add float-ordering fragility.

#include <SDL3/SDL.h>

#include <Asset/AssetManager/AssetManager.h>
#include <Core/FileSystem/DataRoot.h>
#include <Framework/MainClass.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/Tools/ComplexRenderGraphBuilder.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphStruct.hpp>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Script/Asset/ScriptAsset.h>
#include <Script/Render/RenderGraphFacade.h>
#include <Script/ScriptRuntime.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "cmake_config.h"

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "script_pipeline_pilot_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    std::string ReadFile(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream buffer;
        buffer << file.rdbuf();
        return buffer.str();
    }

    std::string AccessName(Rhi::MemoryAccessTypeImageBits bits) {
        // The name the pilot script declares; the comparison is by role, not by bits.
        switch (bits) {
        case Rhi::MemoryAccessTypeImageBits::ShaderSampledRead:
            return "shader_sampled";
        case Rhi::MemoryAccessTypeImageBits::ShaderRandomRead:
            return "shader_read";
        case Rhi::MemoryAccessTypeImageBits::ShaderRandomWrite:
            return "shader_write";
        case Rhi::MemoryAccessTypeImageBits::ColorAttachmentDefault:
        case Rhi::MemoryAccessTypeImageBits::ColorAttachmentRead:
        case Rhi::MemoryAccessTypeImageBits::ColorAttachmentWrite:
            return "color_attachment";
        case Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentDefault:
        case Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentRead:
        case Rhi::MemoryAccessTypeImageBits::DepthStencilAttachmentWrite:
            return "depth_attachment";
        case Rhi::MemoryAccessTypeImageBits::TransferRead:
            return "transfer_read";
        case Rhi::MemoryAccessTypeImageBits::TransferWrite:
            return "transfer_write";
        default:
            return "other";
        }
    }

    /// @brief The structure a pass is compared by: its name and its access roles.
    std::string DescribePass(const RenderGraphPassSummary &pass) {
        std::vector<std::string> images{};
        for (const auto &[handle, access] : pass.image_accesses) {
            images.push_back(AccessName(access));
        }
        std::sort(images.begin(), images.end());

        std::vector<std::string> buffers{};
        for (const auto &[handle, access] : pass.buffer_accesses) {
            buffers.push_back("buffer:" + std::to_string(static_cast<uint32_t>(access)));
        }
        std::sort(buffers.begin(), buffers.end());

        std::string description = pass.name + " [";
        for (const auto &image : images) {
            description += image + " ";
        }
        for (const auto &buffer : buffers) {
            description += buffer + " ";
        }
        description += "]";
        return description;
    }
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 640,
        .resol_y = 360,
        .headless = true,
        .title = "Script Pipeline Pilot Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);
    main_class->LoadBuiltinAssets(BuiltinAssetsDir());
    ScriptRuntime::Initialize();

    auto system = main_class->GetRenderSystem();
    AssetManager &asset_manager = *main_class->GetAssetManager();

    const std::filesystem::path pilot_path =
        std::filesystem::path(BuiltinAssetsDir()) / "pipeline" / "default_pipeline.luau";
    const std::string source = ReadFile(pilot_path);
    Check(!source.empty(), "the shipped pipeline script exists: " + pilot_path.string());

    auto *pilot_asset = asset_manager.CreateAsset<ScriptAsset>();
    pilot_asset->m_name = "default_pipeline";
    pilot_asset->m_class_name = "DefaultPipeline";
    pilot_asset->SetSource(source);
    Check(pilot_asset->RefreshDeclarations(), "the shipped pipeline script compiles");

    const AttachmentUtils::ColorClearValue background{0.05f, 0.06f, 0.08f, 1.0f};

    // --- the script graph ---
    PipelineScriptOptions script_options{};
    script_options.background_r = background.r;
    script_options.background_g = background.g;
    script_options.background_b = background.b;
    RGTextureHandle script_present{};
    std::string script_error{};
    std::unique_ptr<RenderGraph> script_graph = RenderPipelineScript::BuildFromAsset(
        *system, *pilot_asset, nullptr, script_present, script_error, script_options
    );
    Check(script_graph != nullptr, "the pilot script builds the default pipeline: " + script_error);

    // --- the C++ default graph ---
    ComplexRenderGraphBuilder builder{*system};
    RGTextureHandle cpp_present{};
    std::unique_ptr<RenderGraph> cpp_graph = builder.BuildDefaultRenderGraph(cpp_present, background, nullptr);
    Check(cpp_graph != nullptr, "the C++ builder builds the default pipeline");

    if (script_graph != nullptr && cpp_graph != nullptr) {
        const auto &script_passes = script_graph->GetPassSummaries();
        const auto &cpp_passes = cpp_graph->GetPassSummaries();
        Check(
            script_passes.size() == cpp_passes.size(),
            "the two graphs declare the same number of passes (" + std::to_string(script_passes.size()) + " vs "
                + std::to_string(cpp_passes.size()) + ")"
        );

        const size_t compared = std::min(script_passes.size(), cpp_passes.size());
        for (size_t i = 0; i < compared; i++) {
            const std::string script_description = DescribePass(script_passes[i]);
            const std::string cpp_description = DescribePass(cpp_passes[i]);
            Check(
                script_description == cpp_description,
                "pass " + std::to_string(i) + " matches: script '" + script_description + "' vs C++ '" + cpp_description
                    + "'"
            );
        }

        // Every pass family the pilot promises is present.
        std::map<std::string, int> families{};
        for (const auto &pass : script_passes) {
            families[pass.name]++;
        }
        Check(families.contains("Main Lit pass"), "the main lit pass is present");
        Check(families.contains("Bloom FX pass"), "the bloom pass is present");
        Check(families.contains("Shadowmap Pass 0"), "the shadow cascade passes are present");
    }

    // --- run the script graph headlessly ---
    if (script_graph != nullptr) {
        for (int frame = 0; frame < 3; frame++) {
            if (system->StartFrame() == std::numeric_limits<uint32_t>::max()) {
                continue;
            }
            system->GetFrameManager().BeginMainCommandBuffer();
            script_graph->RecordAllPasses(system->GetFrameManager().GetMainEncoder());
            auto *present = script_graph->GetInternalTextureResource(script_present);
            Check(present != nullptr, "the pilot's present texture resolves");
            if (present == nullptr) {
                break;
            }
            system->CompleteFrame(*present, script_graph->GetTextureLastAccess(script_present));
        }
        system->WaitForIdle();
    }

    // --- level selection: the reference installs, its absence keeps the fallback ---
    {
        // A level without the reference leaves whatever the host installed alone.
        main_class->SetRenderGraph(nullptr, RGTextureHandle{});
        Check(!main_class->HasRenderGraph(), "no graph is installed before the level loads");
        LevelAsset level_without_script{};
        level_without_script.LoadToWorld();
        Check(!main_class->HasRenderGraph(), "a level without a pipeline script installs nothing");

        // A level that names the pilot installs its graph on load.
        LevelAsset level_with_script{};
        level_with_script.m_pipeline_script = AssetRef(pilot_asset);
        level_with_script.LoadToWorld();
        Check(main_class->HasRenderGraph(), "a level naming a pipeline script installs its graph");
    }

    // The graphs hold the script's callbacks: drop them while the VM is alive.
    main_class->SetRenderGraph(nullptr, RGTextureHandle{});
    script_graph.reset();
    cpp_graph.reset();
    ScriptRuntime::Shutdown();

    if (g_failures != 0) {
        std::cerr << "script_pipeline_pilot_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "script_pipeline_pilot_test PASSED" << std::endl;
    return 0;
}
