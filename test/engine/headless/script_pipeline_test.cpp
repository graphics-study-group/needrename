#include <Framework/World/WorldSystem.h>
// Headless exercise of the pipeline-script facade: a script builds a two-pass graph
// with one transient texture and one transient buffer, a C++ twin builds the same
// graph, and both are recorded into a frame whose output is read back and compared.
// The same test covers atomic installation, present-access derivation and pass-error
// containment.

#include <SDL3/SDL.h>

#include <Asset/AssetManager/AssetManager.h>
#include <Framework/MainClass.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/Script/Render/RenderGraphFacade.h>
#include <Framework/Script/ScriptRuntime.h>
#include <Framework/World/Scene.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/CommandBuffer.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphBuilder.h>
#include <Render/Pipeline/RenderGraph/RenderGraphPass.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Render/Resource/RenderTargetTexture.h>
#include <Rhi/Buffer/DeviceBuffer.h>
#include <Script/Asset/ScriptAsset.h>

#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace Engine;

namespace {
    constexpr uint32_t IMAGE_WIDTH = 64;
    constexpr uint32_t IMAGE_HEIGHT = 64;

    int g_failures = 0;

    void Check(bool condition, const std::string &what) {
        if (!condition) {
            std::cerr << "script_pipeline_test FAILED: " << what << std::endl;
            g_failures++;
        }
    }

    ScriptAsset *MakeScript(AssetManager &asset_manager, const char *name, const char *source) {
        auto *asset = asset_manager.CreateAsset<ScriptAsset>();
        asset->m_name = name;
        asset->m_class_name = name;
        asset->SetSource(source);
        return asset;
    }

    // Two passes: a graphics pass clearing the intermediate texture, then a transfer
    // pass blitting it into the present texture.
    const char *PIPELINE_SOURCE = R"LUAU(
local Pipeline = {}

function Pipeline:BuildGraph(rg)
    local intermediate = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Script Intermediate",
    }
    local scratch = rg:CreateBuffer("storage", 4096, "Script Scratch")
    local present = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Script Present",
    }

    rg:AddPass{
        name = "Script Clear",
        affinity = "graphics",
        buffers = { { scratch, "shader_write" } },
        color_attachments = {
            { handle = intermediate, load = "clear", store = "store", clear = { r = 0.2, g = 0.4, b = 0.6, a = 1.0 } },
        },
        render_pass = true,
        execute = function(cmd)
            cmd:SetViewport()
        end,
    }

    rg:AddPass{
        name = "Script Blit",
        affinity = "transfer",
        images = {
            { intermediate, "transfer_read" },
            { present, "transfer_write" },
        },
        execute = function(cmd)
            cmd:BlitColor(intermediate, present)
        end,
    }

    rg:Build(present)
end

return Pipeline
)LUAU";

    // The pass raises after the clear is recorded: the frame keeps its recorded
    // portion, the error is reported, and that pass is disabled from then on.
    const char *FAILING_PASS_SOURCE = R"LUAU(
local Pipeline = {}

function Pipeline:BuildGraph(rg)
    local intermediate = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Failing Intermediate",
    }
    local present = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Failing Present",
    }

    rg:AddPass{
        name = "Script Clear Then Fail",
        affinity = "graphics",
        color_attachments = {
            { handle = intermediate, load = "clear", store = "store", clear = { r = 0.2, g = 0.4, b = 0.6, a = 1.0 } },
        },
        render_pass = true,
        execute = function(cmd)
            error("pass raises during recording")
        end,
    }

    rg:AddPass{
        name = "Script Blit After Failure",
        affinity = "transfer",
        images = {
            { intermediate, "transfer_read" },
            { present, "transfer_write" },
        },
        execute = function(cmd)
            cmd:BlitColor(intermediate, present)
        end,
    }

    rg:Build(present)
end

return Pipeline
)LUAU";

    const char *BROKEN_SOURCE = R"LUAU(
local Pipeline = {}

function Pipeline:BuildGraph(rg)
    error("the pipeline cannot be built")
end

return Pipeline
)LUAU";

    struct Readback {
        std::unique_ptr<Rhi::DeviceBuffer> buffer{};
        std::vector<uint8_t> pixels{};
    };

    /// @brief Render one frame with `graph`, reading the present texture back.
    bool RenderAndReadback(
        RenderSystem &system, RenderGraph &graph, RGTextureHandle present_handle, Readback &readback, std::string &error
    ) {
        if (system.StartFrame() == std::numeric_limits<uint32_t>::max()) {
            error = "StartFrame failed";
            return false;
        }
        auto cb = system.GetFrameManager().BeginMainCommandBuffer();
        graph.RecordAllPasses(cb.GetEncoder());

        auto *present_texture = graph.GetInternalTextureResource(present_handle);
        if (present_texture == nullptr) {
            error = "the present handle is not in the graph";
            return false;
        }
        if (!readback.buffer) {
            readback.buffer = Rhi::DeviceBuffer::CreateUnique(
                system.GetAllocatorState(),
                Rhi::BufferType{Rhi::BufferTypeBits::ReadbackFromDevice},
                present_texture->CalculateStagingBufferSizeNoMipmap()
            );
        }
        const Rhi::MemoryAccessTypeImageBits last_access = graph.GetTextureLastAccess(present_handle);
        cb.RecordCopyImageToBuffer(*present_texture, *readback.buffer, last_access);
        system.CompleteFrame(*present_texture, last_access);
        system.WaitForIdle();

        const auto *bytes = reinterpret_cast<const uint8_t *>(readback.buffer->GetVMAddress());
        const size_t pixel_bytes = static_cast<size_t>(present_texture->GetTextureDescription().width)
                                   * present_texture->GetTextureDescription().height * 4;
        readback.pixels.assign(bytes, bytes + pixel_bytes);
        return true;
    }
} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Pipeline Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);

    auto system = &main_class->GetSystem<RenderSystem>();
    AssetManager &asset_manager = main_class->GetSystem<AssetManager>();

    // --- a script-built graph, compared against a C++ twin ---
    ScriptAsset *pipeline_asset = MakeScript(asset_manager, "pipeline", PIPELINE_SOURCE);
    RGTextureHandle script_present{};
    std::string error{};
    std::unique_ptr<RenderGraph> script_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptRuntime>(),
        main_class->GetSystem<WorldSystem>(),
        *system,
        *pipeline_asset,
        nullptr,
        script_present,
        error
    );
    Check(script_graph != nullptr, "the pipeline script builds a graph: " + error);
    if (script_graph == nullptr) {
        return 1;
    }
    Check(script_graph->GetNumPasses() >= 2, "the script graph holds both passes");

    Readback script_readback{};
    Check(
        RenderAndReadback(*system, *script_graph, script_present, script_readback, error),
        "the script graph records and presents: " + error
    );

    // The C++ twin: the same two passes, built the way the engine's default builder
    // builds them. Same clear colour, same blit, same present texture.
    Readback twin_readback{};
    {
        RenderGraphBuilder builder{*system};
        RenderTargetTexture::RenderTargetTextureDesc desc{
            .dimensions = 2,
            .width = IMAGE_WIDTH,
            .height = IMAGE_HEIGHT,
            .depth = 1,
            .mipmap_levels = 1,
            .array_layers = 1,
            .format = RenderTargetTexture::RenderTargetTextureDesc::RTTFormat::R8G8B8A8UNorm,
            .multisample = 1,
            .is_cube_map = false,
        };
        const RGTextureHandle intermediate =
            builder.RequestRenderTargetTexture(desc, Rhi::Texture::SamplerDesc{}, "Twin Intermediate");
        const RGBufferHandle scratch = builder.RequestBuffer(Rhi::BufferType{Rhi::BufferTypeBits::ShaderWrite}, 4096);
        const RGTextureHandle present =
            builder.RequestRenderTargetTexture(desc, Rhi::Texture::SamplerDesc{}, "Twin Present");

        builder.AddPass(
            RenderGraphPassBuilder{*system}
                .SetName("Script Clear")
                .UseBuffer(scratch, Rhi::MemoryAccessTypeBuffer(Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite))
                .AppendColorAttachment(
                    {intermediate,
                     {},
                     AttachmentUtils::LoadOperation::Clear,
                     AttachmentUtils::StoreOperation::Store,
                     AttachmentUtils::ColorClearValue{0.2f, 0.4f, 0.6f, 1.0f}}
                )
                .SetPassFunction([](CommandBuffer &cb, const RenderGraph &) {
                    cb.SetupViewport(
                        static_cast<float>(IMAGE_WIDTH),
                        static_cast<float>(IMAGE_HEIGHT),
                        Rhi::Rect2D{Rhi::Offset2D{0, 0}, Rhi::Extent2D{IMAGE_WIDTH, IMAGE_HEIGHT}}
                    );
                })
                .WrapRenderPass()
                .Get()
        );
        builder.AddPass(
            RenderGraphPassBuilder{*system}
                .SetName("Script Blit")
                .UseImage(intermediate, Rhi::MemoryAccessTypeImageBits::TransferRead)
                .UseImage(present, Rhi::MemoryAccessTypeImageBits::TransferWrite)
                .SetAffinity(RenderGraphPassAffinity::Transfer)
                .SetPassFunction([intermediate, present](CommandBuffer &cb, const RenderGraph &rg) {
                    cb.BlitColorImage(
                        *rg.GetInternalTextureResource(intermediate), *rg.GetInternalTextureResource(present)
                    );
                })
                .Get()
        );
        std::unique_ptr<RenderGraph> twin_graph = builder.BuildRenderGraph();
        Check(
            RenderAndReadback(*system, *twin_graph, present, twin_readback, error),
            "the C++ twin records and presents: " + error
        );
    }

    Check(script_readback.pixels.size() == twin_readback.pixels.size(), "the two graphs produce the same image size");
    Check(
        script_readback.pixels == twin_readback.pixels, "the script pass records the same commands as the C++ twin pass"
    );
    if (!script_readback.pixels.empty()) {
        // The clear colour, quantized: 0.2/0.4/0.6 on 8 bits.
        const uint8_t red = script_readback.pixels[0];
        const uint8_t green = script_readback.pixels[1];
        const uint8_t blue = script_readback.pixels[2];
        Check(
            red > 30 && red < 70 && green > 80 && green < 120 && blue > 130 && blue < 175, "the cleared colour survives"
        );
    }

    // --- atomic install: a failing build leaves the previous graph in place ---
    ScriptAsset *broken_asset = MakeScript(asset_manager, "broken_pipeline", BROKEN_SOURCE);
    RGTextureHandle broken_present{};
    std::string broken_error{};
    std::unique_ptr<RenderGraph> broken_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptRuntime>(),
        main_class->GetSystem<WorldSystem>(),
        *system,
        *broken_asset,
        nullptr,
        broken_present,
        broken_error
    );
    Check(broken_graph == nullptr, "a throwing build produces no graph");
    Check(!broken_error.empty(), "a throwing build reports why");

    LevelAsset level;
    level.SaveFromScene(main_class->GetSystem<WorldSystem>().GetMainSceneRef());
    level.LoadToWorld();
    Check(!main_class->HasRenderGraph(), "a level without a pipeline leaves a fresh host unconfigured");
    level.m_pipeline_script = AssetRef(pipeline_asset);
    level.LoadToWorld();
    auto *installed = main_class->GetRenderGraph();
    const auto installed_present = main_class->GetFinalColorAttachmentId();
    Check(installed != nullptr, "level override installs its script");
    Check(!main_class->InstallPipelineScript(AssetRef(broken_asset)), "throwing replacement is rejected");
    Check(
        main_class->GetRenderGraph() == installed && main_class->GetFinalColorAttachmentId() == installed_present,
        "failed replacement preserves both graph and present attachment"
    );
    if (!installed) return 1;

    // The previous graph is still installed and still records.
    Readback after_failure{};
    Check(
        RenderAndReadback(*system, *installed, installed_present, after_failure, error),
        "the previous graph still renders after a failed build: " + error
    );
    Check(after_failure.pixels == script_readback.pixels, "the previous graph's output is unchanged");

    // --- pass-error containment ---
    ScriptAsset *failing_asset = MakeScript(asset_manager, "failing_pipeline", FAILING_PASS_SOURCE);
    RGTextureHandle failing_present{};
    std::string failing_error{};
    std::unique_ptr<RenderGraph> failing_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptRuntime>(),
        main_class->GetSystem<WorldSystem>(),
        *system,
        *failing_asset,
        nullptr,
        failing_present,
        failing_error
    );
    Check(failing_graph != nullptr, "a pipeline with a failing pass still builds: " + failing_error);
    if (failing_graph != nullptr) {
        Readback first_frame{};
        Check(
            RenderAndReadback(*system, *failing_graph, failing_present, first_frame, failing_error),
            "a recording-time error keeps the partial frame: " + failing_error
        );
        // The clear was recorded before the error, and the blit pass still ran.
        Check(!first_frame.pixels.empty(), "the partial frame is submitted");
        if (first_frame.pixels.size() >= 3) {
            Check(
                first_frame.pixels[0] > 30 && first_frame.pixels[2] > 130,
                "the recorded clear reached the present texture"
            );
        }
        Readback second_frame{};
        Check(
            RenderAndReadback(*system, *failing_graph, failing_present, second_frame, failing_error),
            "the loop keeps recording after a pass is disabled: " + failing_error
        );
    }

    // The graphs hold the scripts' callbacks: drop them while the VM is alive.
    broken_graph.reset();
    failing_graph.reset();
    script_graph.reset();

    if (g_failures != 0) {
        std::cerr << "script_pipeline_test: " << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "script_pipeline_test PASSED" << std::endl;
    return 0;
}
