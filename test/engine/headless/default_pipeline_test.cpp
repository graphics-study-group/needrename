#include <Framework/World/WorldSystem.h>
// The engine's default frame pipeline is a shipped script asset, and this is the test
// that keeps it honest: the builtin asset registers, loads, compiles, builds the
// graph the frame is presented from, and answers the host options (clear colour,
// diagnostic skips, GUI overlay) it is given.
//
// The expected pass structure is recorded here as data. It was captured from the C++
// builder this asset replaced (`ComplexRenderGraphBuilder`, deleted in the same
// change) while both existed, so the script's graph is still held to the structure
// the engine actually shipped, not to whatever the script happens to produce now.
//
// The comparison is structural on purpose: pass names and access roles are the honest
// equivalence, while pixel identity would only add float-ordering fragility.

#include "Asset/AssetDatabase/AssetDatabase.h"
#include <SDL3/SDL.h>

#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRef.h>
#include <Core/FileSystem/DataRoot.h>
#include <Framework/MainClass.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/Script/Render/RenderGraphFacade.h>
#include <Framework/Script/ScriptRuntime.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphStruct.hpp>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Script/Asset/ScriptAsset.h>

#include <algorithm>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "cmake_config.h"

using namespace Engine;

namespace {
    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "default_pipeline_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    std::string AccessName(Rhi::MemoryAccessTypeImageBits bits) {
        // The name the script declares; the comparison is by role, not by bits.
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

    /**
     * @brief The default pipeline's structure, captured from the C++ builder it replaced.
     *
     * Three rendering passes plus the graph's synthetic source pass, in the order the
     * compiler produces them: the frame's external inputs, the shadow cascades, the lit
     * pass, and bloom last.
     */
    const std::vector<std::string> &ExpectedPasses() {
        static const std::vector<std::string> expected{
            "Virtual Source [buffer:1 ]",
            "Shadowmap Pass 0 [depth_attachment buffer:1 ]",
            "Main Lit pass [color_attachment depth_attachment shader_sampled buffer:1 ]",
            "Bloom FX pass [shader_sampled shader_write ]",
        };
        return expected;
    }

    void CheckPassStructure(
        const RenderGraph &graph, const std::vector<std::string> &expected, const std::string &label
    ) {
        const auto &passes = graph.GetPassSummaries();
        Check(
            passes.size() == expected.size(),
            label + ": expected " + std::to_string(expected.size()) + " passes, got " + std::to_string(passes.size())
        );
        const size_t compared = std::min(passes.size(), expected.size());
        for (size_t index = 0; index < compared; index++) {
            const std::string actual = DescribePass(passes[index]);
            Check(
                actual == expected[index],
                label + ": pass " + std::to_string(index) + " is '" + actual + "', expected '" + expected[index] + "'"
            );
        }
    }

    /// @brief The builtin default pipeline as the asset database knows it.
    constexpr const char *DEFAULT_PIPELINE_SUBPATH = "pipeline/default_pipeline.asset";
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 640,
        .resol_y = 360,
        .headless = true,
        .title = "Default Pipeline Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);
    main_class->LoadBuiltinAssets(BuiltinAssetsDir());

    auto system = &main_class->GetSystem<RenderSystem>();
    auto *database = dynamic_cast<FileSystemDatabase *>(&main_class->GetSystem<AssetDatabase>());
    Check(database != nullptr, "the asset database is a file-system database");

    // --- the default pipeline is a registered builtin asset ---
    const AssetPath pipeline_path{AssetPath::k_scheme_builtin, DEFAULT_PIPELINE_SUBPATH};
    Check(
        database->GetGUID(pipeline_path).has_value(),
        "the builtin mount registered builtin://" + std::string{DEFAULT_PIPELINE_SUBPATH}
    );

    AssetRef pipeline_ref = database->GetNewAssetRef(pipeline_path);
    auto *pipeline_asset = pipeline_ref.as<ScriptAsset>();
    Check(pipeline_asset != nullptr, "the default pipeline asset loads as a script asset");
    Check(
        pipeline_asset != nullptr && pipeline_asset->m_class_name == "DefaultPipeline",
        "the default pipeline asset names its class"
    );
    std::string syntax_error;
    Check(
        pipeline_asset != nullptr
            && CompileScriptSource(pipeline_asset->GetSource(), pipeline_asset->m_name, syntax_error),
        "the default pipeline script compiles"
    );

    const AttachmentUtils::ColorClearValue background{0.05f, 0.06f, 0.08f, 1.0f};

    /**
     * Level selection: a level that names no pipeline leaves the frame to the host; a
     * level that names one installs it on load.
     */
    {
        main_class->SetRenderGraph(nullptr, RGTextureHandle{});
        Check(!main_class->HasRenderGraph(), "no graph is installed before the level loads");
        LevelAsset level_without_script{};
        level_without_script.LoadToWorld();
        Check(!main_class->HasRenderGraph(), "a level without a pipeline script installs nothing");

        LevelAsset level_with_script{};
        level_with_script.m_pipeline_script = pipeline_ref;
        level_with_script.LoadToWorld();
        Check(main_class->HasRenderGraph(), "a level naming a pipeline script installs its graph");
        main_class->SetRenderGraph(nullptr, RGTextureHandle{});
    }

    /**
     * The host path: install the default pipeline the way an app does, and compare the
     * installed graph against the structure the engine shipped.
     */
    {
        main_class->SetPipelineBackgroundColor(background.r, background.g, background.b);
        Check(main_class->InstallDefaultPipeline(), "the default pipeline installs through MainClass");
        RenderGraph *graph = main_class->GetRenderGraph();
        const auto previous_present = main_class->GetFinalColorAttachmentId();
        Check(!main_class->InstallPipelineScript(AssetRef{}), "invalid pipeline rejected");
        Check(
            graph == main_class->GetRenderGraph() && previous_present == main_class->GetFinalColorAttachmentId(),
            "failed replacement preserves the installed graph and presentation handle"
        );
        Check(graph != nullptr, "the installed default graph is reachable");
        if (graph != nullptr) {
            CheckPassStructure(*graph, ExpectedPasses(), "installed default pipeline");

            // --- run it headlessly: the graph is what the frame presents ---
            for (int frame = 0; frame < 3; frame++) {
                if (system->StartFrame() == std::numeric_limits<uint32_t>::max()) {
                    continue;
                }
                system->GetFrameManager().BeginMainCommandBuffer();
                graph->RecordAllPasses(system->GetFrameManager().GetMainEncoder());
                auto *present = graph->GetInternalTextureResource(main_class->GetFinalColorAttachmentId());
                Check(present != nullptr, "the default pipeline's present texture resolves");
                if (present == nullptr) {
                    break;
                }
                system->CompleteFrame(*present, graph->GetTextureLastAccess(main_class->GetFinalColorAttachmentId()));
            }
            system->WaitForIdle();
        }
        main_class->SetRenderGraph(nullptr, RGTextureHandle{});
    }

    /**
     * The host options a pipeline script reads: a diagnostic skip that leaves the
     * compute passes out, and a GUI overlay the script only composes when told to.
     */
    if (pipeline_asset != nullptr) {
        PipelineScriptOptions no_compute{};
        no_compute.background_r = background.r;
        no_compute.background_g = background.g;
        no_compute.background_b = background.b;
        no_compute.diagnostic_skip = static_cast<uint32_t>(MainClass::DiagnosticSkip::ComputePasses);

        RGTextureHandle skip_present{};
        std::string skip_error{};
        std::unique_ptr<RenderGraph> skip_graph = RenderPipelineScript::BuildFromAsset(
            main_class->GetSystem<ScriptRuntime>(),
            main_class->GetSystem<WorldSystem>(),
            *system,
            *pipeline_asset,
            nullptr,
            skip_present,
            skip_error,
            no_compute
        );
        Check(skip_graph != nullptr, "the default pipeline builds with the compute passes skipped: " + skip_error);
        if (skip_graph != nullptr) {
            const std::vector<std::string> expected_skipped{
                "Virtual Source [buffer:1 ]",
                "Shadowmap Pass 0 [depth_attachment buffer:1 ]",
                "Main Lit pass [color_attachment depth_attachment shader_sampled buffer:1 ]",
            };
            CheckPassStructure(*skip_graph, expected_skipped, "compute passes skipped");
        }

        PipelineScriptOptions with_overlay{};
        with_overlay.gui_overlay = true;
        RGTextureHandle overlay_present{};
        std::string overlay_error{};
        std::unique_ptr<RenderGraph> overlay_graph = RenderPipelineScript::BuildFromAsset(
            main_class->GetSystem<ScriptRuntime>(),
            main_class->GetSystem<WorldSystem>(),
            *system,
            *pipeline_asset,
            nullptr,
            overlay_present,
            overlay_error,
            with_overlay
        );
        Check(overlay_graph != nullptr, "the default pipeline builds with a GUI overlay: " + overlay_error);
        if (overlay_graph != nullptr) {
            auto expected_overlay = ExpectedPasses();
            expected_overlay.emplace_back("GUI Overlay pass [color_attachment ]");
            CheckPassStructure(*overlay_graph, expected_overlay, "gui overlay");
        }
    }

    if (g_failures != 0) {
        std::cerr << "default_pipeline_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "default_pipeline_test PASSED" << std::endl;
    return 0;
}
