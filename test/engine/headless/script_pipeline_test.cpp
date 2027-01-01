#include <Framework/World/WorldSystem.h>

#include <Core/FileSystem/DataRoot.h>
#include <SDL3/SDL.h>

#include <AnnoRefl/Archive.h>
#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Framework/Component/RenderComponent/CameraComponent.h>
#include <Framework/Component/RenderComponent/LightComponent.h>
#include <Framework/Component/RenderComponent/StaticMeshComponent.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/Script/Asset/ScriptAsset.h>
#include <Framework/Script/Render/RenderGraphFacade.h>
#include <Framework/Script/ScriptSystem.h>
#include <Framework/World/Scene.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/CommandBuffer.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphBuilder.h>
#include <Render/Pipeline/RenderGraph/RenderGraphPass.h>
#include <Render/Pipeline/RenderGraph/RenderGraphStruct.hpp>
#include <Render/Pipeline/Renderer/Camera.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/CameraManager.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Render/Resource/RenderTargetTexture.h>
#include <Rhi/Buffer/DeviceBuffer.h>

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Render/RenderSystem/ResizableRTTManager.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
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
        asset->SetSource(source);
        return asset;
    }

    const char *PIPELINE_SOURCE = R"LUAU(
local Pipeline = {}
local lastCommand

function Pipeline:BuildGraph(rg)
    local intermediate = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Script Intermediate",
    }
    local depth = rg:CreateTexture{width = 64, height = 64, format = "Depth24PlusStencil8"}
    rg:AddPass{
        name = "Clear both aspects", affinity = "graphics", render_pass = true,
        depth_attachment = {
            handle = depth, load = "clear", store = "store", stencil_load = "clear", stencil_store = "store",
            clear = { depth = 0.5, stencil = 165 },
        },
        execute = function(cmd) end,
    }
    local scratch = rg:CreateBuffer("storage", 4096, "Script Scratch")
    rg:AddPass{
        name = "Compute scope", affinity = "compute", buffers = { { scratch, "shader_write" } },
        execute = function(cmd)
            assert(not pcall(function()
                cmd:DrawFullscreen("builtin://material_templates/FullscreenCopyTemplate.asset", {})
            end))
        end,
    }
    local present = rg:CreateTexture{
        width = 64, height = 64, format = "R8G8B8A8UNorm", name = "Script Present",
    }

    rg:AddPass{
        name = "Script Clear",
        images = { { depth, "shader_sampled" } },
        depth_attachment = { handle = depth, depth_read_only = true, stencil_read_only = true },
        affinity = "graphics",
        buffers = { { scratch, "shader_write" } },
        color_attachments = {
            { handle = intermediate, load = "clear", store = "store", clear = { r = 0.2, g = 0.4, b = 0.6, a = 1.0 } },
        },
        render_pass = true,
        execute = function(cmd)
            assert(not pcall(function() rg:CreateBuffer("storage", 64, "expired") end))
            lastCommand = cmd
            cmd:SetViewport()
        end,
    }

    rg:AddPass{
        name = "Fullscreen copy",
        affinity = "graphics",
        render_pass = true,
        images = { { intermediate, "shader_sampled" } },
        color_attachments = { { handle = present, load = "clear", store = "store" } },
        execute = function(cmd)
            assert(lastCommand and not pcall(function() lastCommand:SetViewport() end))
            local copy = "builtin://material_templates/FullscreenCopyTemplate.asset"
            assert(not pcall(function() cmd:DrawFullscreen(copy, {}) end))
            assert(not pcall(function() cmd:DrawFullscreen(copy, { inputImage = { image = present } }) end))
            assert(not pcall(function() cmd:DrawFullscreen(copy, { inputImage = { buffer = scratch } }) end))
            local inputs = { inputImage = { image = intermediate } }
            assert(not pcall(function() lastCommand:DrawFullscreen(copy, inputs) end))
            assert(not pcall(function() cmd:DrawFullscreen(copy, { inputImage = { image = 98765 } }) end))
            assert(not pcall(function() cmd:DrawFullscreen(copy, { inputImage = { image = depth } }) end))
            assert(not pcall(function()
                cmd:DrawFullscreen(copy, { inputImage = { image = intermediate }, extra = { image = intermediate } })
            end))
            assert(not pcall(function()
                cmd:DrawFullscreen("builtin://material_templates/PBRLightingTemplate.asset", inputs)
            end))
            cmd:DrawFullscreen(copy, inputs)
            cmd:DrawFullscreen(copy, inputs)
        end,
    }

    rg:Build(present)
end

return Pipeline
)LUAU";

    // Fail after the clear to exercise partial-frame submission.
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

    // Clone the packaged PBR codec into a project-owned stencil class. Require the high nibble
    // during lighting so a writer that accidentally replaces all eight bits produces a black pixel.
    struct ProjectFixture {
        std::filesystem::path root = std::filesystem::temp_directory_path() / GUID::Random().string();

        ProjectFixture() {
            std::filesystem::create_directory(root);
            // Minimal baked installations omit the sample projects.
            auto sky = DataRoot() / "projects/test_project/assets/environment";
            if (std::filesystem::exists(sky / "skybox.asset"))
                std::filesystem::copy(sky, root / "environment", std::filesystem::copy_options::recursive);
            auto clone = [&](const char *source, const char *target, auto patch) {
                auto doc = nlohmann::json::parse(std::ifstream(BuiltinAssetsDir() / source));
                auto &data = doc.at("%main_data");
                std::string id = GUID::Random().string();
                data.at("Asset::m_guid") = id;
                patch(data);
                std::ofstream(root / target) << doc.dump(4);
                return id;
            };
            auto stencil = [](nlohmann::json &data, bool reader) {
                auto &state = data.at("MaterialTemplateAsset::properties")
                                  .at("MaterialTemplateSinglePassProperties::depth_stencil");
                for (auto key : {"DSProperties::stencil_front", "DSProperties::stencil_back"}) {
                    state.at(key).at("StencilState::reference") = reader ? 0xA3 : 3;
                    if (reader) state.at(key).at("StencilState::compare_mask") = 255;
                }
            };
            clone("material_templates/FullscreenCopyTemplate.asset", "probe.asset", [&](auto &data) {
                stencil(data, true);
                auto shader =
                    nlohmann::json::parse(std::ifstream(BuiltinAssetsDir() / "shaders/depth_probe.frag.asset"));
                data.at("MaterialTemplateAsset::properties")
                    .at("MaterialTemplateSinglePassProperties::shaders")
                    .at("Shaders::shaders")
                    .at(1) = shader.at("%main_data").at("Asset::m_guid");
                auto &state = data.at("MaterialTemplateAsset::properties")
                                  .at("MaterialTemplateSinglePassProperties::depth_stencil");
                state.at("DSProperties::stencil_test_enable") = true;
                for (auto key : {"DSProperties::stencil_front", "DSProperties::stencil_back"}) {
                    state.at(key).at("StencilState::comparator") = "Equal";
                    state.at(key).at("StencilState::write_mask") = 0;
                }
            });
            auto writer = clone("material_templates/PBRGBufferTemplate.asset", "writer.asset", [&](auto &data) {
                stencil(data, false);
            });
            clone("material_templates/PBRLightingTemplate.asset", "reader.asset", [&](auto &data) {
                stencil(data, true);
            });
            auto library = clone("material_libraries/PBRLibrary.asset", "library.asset", [&](auto &data) {
                data.at("MaterialLibraryAsset::material_bundle")
                    .at("GBuffer")
                    .at("MaterialTemplateReference::material_template") = writer;
            });
            clone("materials/solid_color_red.asset", "third.asset", [&](auto &data) {
                data.at("MaterialAsset::m_library") = library;
            });
            clone("pipeline/deferred_pipeline.asset", "project.asset", [](auto &data) {
                data.at("ScriptAsset::m_name") = "project";
            });
            std::ifstream file(BuiltinAssetsDir() / "pipeline/deferred_pipeline.luau");
            std::string source((std::istreambuf_iterator<char>(file)), {});
            source.replace(source.find("stencil = 0"), 11, "stencil = 160");
            const std::string draw = R"(cmd:DrawRenderers("GBuffer"))";
            source.replace(source.find(draw), draw.size(), R"(
                cmd:DrawMesh("GBuffer", 2)
                cmd:DrawMesh("GBuffer", 1)
                cmd:DrawMesh("GBuffer", 0)
            )");
            auto first = source.find("cmd:DrawFullscreen");
            auto second = source.find("cmd:DrawFullscreen", first + 1);
            auto end = source.find('\n', second);
            source.replace(
                first,
                end - first,
                "cmd:DrawFullscreen(\"res://reader.asset\", inputs)\n" + source.substr(second, end - second) + "\n"
                    + source.substr(first, second - first)
            );
            std::ofstream(root / "project.luau") << source;
        }
        ~ProjectFixture() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    };

    constexpr const char *DEPTH_PROBE = R"LUAU(
local Pipeline = {}
function Pipeline:BuildGraph(rg)
    local matrices = rg:ImportModelMatrices()
    local depth = rg:CreateTexture{width = 128, height = 63, format = "Depth24PlusStencil8"}
    local output = rg:CreateTexture{width = 128, height = 63, format = "R8G8B8A8UNorm"}
    rg:AddPass{
        name = "Initialize both", affinity = "graphics", render_pass = true,
        depth_attachment = {handle = depth, load = "clear", stencil_load = "clear",
            clear = {depth = 1, stencil = 163}},
        execute = function(cmd) end,
    }
    rg:AddPass{
        name = "Replace only depth", affinity = "graphics", render_pass = true,
        depth_attachment = {handle = depth, load = "clear", stencil_load = "load", clear = {depth = 0.25}},
        execute = function(cmd) end,
    }
    rg:AddPass{
        name = "Probe", affinity = "graphics", render_pass = true,
        images = {{depth, "shader_sampled"}},
        buffers = {{matrices, "shader_read"}},
        depth_attachment = {handle = depth, depth_read_only = true, stencil_read_only = true},
        color_attachments = {{handle = output, load = "clear", store = "store"}},
        execute = function(cmd)
            assert(cmd:UseActiveCamera())
            cmd:DrawFullscreen("res://probe.asset", {inputImage = {image = depth}, ProbeTransforms = {buffer = matrices}})
        end,
    }
    rg:Build(output)
end
return Pipeline
)LUAU";

    struct Readback {
        std::unique_ptr<Rhi::DeviceBuffer> buffer{};
        std::vector<uint8_t> pixels{};
    };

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
        system.GetFrameManager().DeclareFrameReadback(*readback.buffer);
        system.CompleteFrame(*present_texture, last_access);
        system.GetFrameManager().WaitForFrameCompletion();
        system.WaitForIdle();

        const auto *bytes = reinterpret_cast<const uint8_t *>(readback.buffer->GetReadbackAddress());
        if (!bytes) return false;
        const size_t pixel_bytes = static_cast<size_t>(present_texture->GetTextureDescription().width)
                                   * present_texture->GetTextureDescription().height * 4;
        readback.pixels.assign(bytes, bytes + pixel_bytes);
        return true;
    }
} // namespace

int main(int argc, char **argv) {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions options{
        .resol_x = 1280,
        .resol_y = 720,
        .headless = true,
        .title = "Script Pipeline Test",
    };
    auto main_class = MainClass::GetInstance();
    main_class->Initialize(&options, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);

    main_class->LoadBuiltinAssets(BuiltinAssetsDir());
    auto system = &main_class->GetSystem<RenderSystem>();
    AssetManager &asset_manager = main_class->GetSystem<AssetManager>();

    ScriptAsset *pipeline_asset = MakeScript(asset_manager, "pipeline", PIPELINE_SOURCE);
    RGTextureHandle script_present{};
    std::string error{};
    std::unique_ptr<RenderGraph> script_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptSystem>().Pipeline(),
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
    Check(script_graph->GetPassSummaries().size() >= 3, "the script graph retains all declared passes");

    auto reject = [&](const char *before, const char *after, const char *reason) {
        std::string source = PIPELINE_SOURCE;
        source.replace(source.find(before), std::strlen(before), after);
        auto *bad = MakeScript(asset_manager, reason, source.c_str());
        RGTextureHandle output{};
        std::string message;
        auto invalid = RenderPipelineScript::BuildFromAsset(
            main_class->GetSystem<ScriptSystem>().Pipeline(),
            main_class->GetSystem<WorldSystem>(),
            *system,
            *bad,
            nullptr,
            output,
            message
        );
        Check(!invalid && message.find(reason) != std::string::npos, std::string(reason) + " diagnostic: " + message);
    };
    reject("Depth24PlusStencil8", "Typo", "Unsupported render target format");
    reject("stencil_store = \"store\"", "stencil_store = \"dontcare\"", "undefined stencil");
    reject("depth_read_only = true", "load = \"clear\", depth_read_only = true", "invalid depth/stencil");
    reject("depth_read_only = true, stencil_read_only = true", "stencil_load = \"load\"", "samples writable");
    // Exercise the installed callbacks after replacing the entire gameplay VM.
    auto &sessions = main_class->GetSystem<ScriptSystem>();
    const auto old_game = sessions.Game().Lifetime();
    sessions.EndPlay();
    sessions.BeginPlay();
    Check(old_game.expired() && !sessions.Game().Lifetime().expired(), "game session was replaced");
    Readback script_readback{};
    Check(
        RenderAndReadback(*system, *script_graph, script_present, script_readback, error),
        "the script graph records and presents: " + error
    );

    // Build the reference graph with the native API.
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
        // RGBA8 quantizes the clear colour to 51, 102, 153.
        const uint8_t red = script_readback.pixels[0];
        const uint8_t green = script_readback.pixels[1];
        const uint8_t blue = script_readback.pixels[2];
        Check(
            red > 30 && red < 70 && green > 80 && green < 120 && blue > 130 && blue < 175, "the cleared colour survives"
        );
    }

    // Failed installation preserves the active graph.
    ScriptAsset *broken_asset = MakeScript(asset_manager, "broken_pipeline", BROKEN_SOURCE);
    RGTextureHandle broken_present{};
    std::string broken_error{};
    std::unique_ptr<RenderGraph> broken_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptSystem>().Pipeline(),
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
    Check(main_class->InstallPipelineScript(AssetRef(pipeline_asset)), "host installs its pipeline");
    auto *selected = main_class->GetRenderGraph();
    level.LoadToWorld();
    auto *installed = main_class->GetRenderGraph();
    const auto installed_present = main_class->GetFinalColorAttachmentId();
    Check(installed != nullptr && installed == selected, "level preserves the host graph");
    Check(!main_class->InstallPipelineScript(AssetRef(broken_asset)), "throwing replacement is rejected");
    Check(
        main_class->GetRenderGraph() == installed && main_class->GetFinalColorAttachmentId() == installed_present,
        "failed replacement preserves both graph and present attachment"
    );
    if (!installed) return 1;

    Readback after_failure{};
    Check(
        RenderAndReadback(*system, *installed, installed_present, after_failure, error),
        "the previous graph still renders after a failed build: " + error
    );
    Check(after_failure.pixels == script_readback.pixels, "the previous graph's output is unchanged");

    // A callback error disables just that pass.
    ScriptAsset *failing_asset = MakeScript(asset_manager, "failing_pipeline", FAILING_PASS_SOURCE);
    RGTextureHandle failing_present{};
    std::string failing_error{};
    std::unique_ptr<RenderGraph> failing_graph = RenderPipelineScript::BuildFromAsset(
        main_class->GetSystem<ScriptSystem>().Pipeline(),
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

    // Use exactly the same renderers and camera for the two pipelines.
    auto &world = main_class->GetSystem<WorldSystem>();
    auto &scene = world.GetMainSceneRef();
    auto &database = main_class->GetSystem<AssetDatabase>();
    auto asset = [&](const char *path) { return database.GetNewAssetRef(AssetPath{path}); };
    auto forward_pipeline = asset("builtin://pipeline/forward_pipeline.asset");
    std::optional<AssetRef> deferred_override;
    auto render = [&](bool use_deferred) {
        Readback result;
        world.UpdateRendererData(*system);
        const bool ok = use_deferred && !deferred_override
                            ? main_class->InstallDefaultPipeline()
                            : main_class->InstallPipelineScript(use_deferred ? *deferred_override : forward_pipeline);
        Check(ok, "scene pipeline installs");
        if (ok) {
            Check(
                RenderAndReadback(
                    *system, *main_class->GetRenderGraph(), main_class->GetFinalColorAttachmentId(), result, error
                ),
                "mixed scene readback"
            );
        }
        return result.pixels;
    };
    main_class->SetPipelineBackgroundColor(0.0f, 0.0f, 0.0f);
    auto background = render(true);
    Check(!background.empty() && background[0] == 0, "camera-free deferred background");
    auto &camera_go = scene.CreateGameObject();
    camera_go.GetTransformRef().SetPosition({0, -5, 0});
    auto &camera = scene.CreateComponent<CameraComponent>(camera_go);
    camera.m_camera->m_display_id = 2;
    camera.m_camera->set_aspect_ratio(1280.0f / 720.0f);
    auto &light = scene.CreateComponent<LightComponent>(scene.CreateGameObject());
    light.m_type = LightType::Directional;
    light.m_intensity = 0.6f;
    light.m_cast_shadow = false;
    auto object = [&](const char *path, glm::vec3 position) -> GameObject & {
        auto &go = scene.CreateGameObject();
        go.GetTransformRef().SetPosition(position);
        auto &mesh = scene.CreateComponent<StaticMeshComponent>(go);
        mesh.m_mesh_asset = asset("builtin://mesh/cube.asset");
        mesh.m_material_assets.push_back(asset(path));
        return go;
    };
    auto &red = object("builtin://materials/solid_color_red.asset", {-0.45f, 0, 0});
    auto &grey = object("builtin://materials/solid_color_dark_grey_blinn_phong.asset", {0.45f, 0.45f, 0});
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    world.SetActiveCamera(camera.GetHandle(), &system->GetCameraManager());
    system->GetCameraManager().SetActiveCameraIndex(2);
    std::vector<uint8_t> nearer_red;
    for (int i = 0; i < 3; ++i) {
        if (i == 2) light.m_cast_shadow = true;
        if (i == 1) {
            red.GetTransformRef().SetPosition({-0.45f, 0.45f, 0});
            grey.GetTransformRef().SetPosition({0.45f, 0, 0});
        }
        const bool deferred_first = argc > 1 && std::string_view(argv[1]) == "--deferred-first";
        auto first = render(deferred_first);
        auto second = render(!deferred_first);
        const auto &forward = deferred_first ? second : first;
        const auto &lit = deferred_first ? first : second;
        if (argc == 3 && std::string_view(argv[1]) == "--capture") {
            auto path = std::filesystem::path(argv[2]) / ("forward-" + std::to_string(i) + ".rgba");
            std::ofstream output(path, std::ios::binary);
            output.write(reinterpret_cast<const char *>(forward.data()), forward.size());
            Check(bool(output), "write forward baseline");
        }
        if (i == 0) nearer_red = lit;
        Check(forward.size() == lit.size() && !lit.empty(), "both pipelines render a full image");
        size_t pbr = 0, blinn = 0, outliers = 0;
        int max_red = 0, max_grey = 0;
        if (forward.size() != lit.size()) continue;
        for (size_t j = 0; j + 3 < forward.size(); j += 4) {
            if (forward[j] > forward[j + 1] + 10) ++pbr;
            else if (forward[j + 1] > 5) ++blinn;
            for (size_t c = 0; c < 3; ++c) {
                const int delta = std::abs(int(forward[j + c]) - int(lit[j + c]));
                if (forward[j] > forward[j + 1] + 10) max_red = std::max(max_red, delta);
                else if (forward[j + 1] > 5) max_grey = std::max(max_grey, delta);
                if (delta > 6) {
                    ++outliers;
                    break;
                }
            }
        }
        std::cout << "Mixed frame PBR=" << pbr << " Blinn=" << blinn << " max(red/grey)=" << max_red << "/" << max_grey
                  << " outliers=" << outliers << std::endl;
        Check(pbr > 100 && blinn > 100, "both material models are visible");
        Check(outliers * 100 <= pbr + blinn, "at least 99% of surface pixels agree within 6/255");
    }
    light.m_cast_shadow = false;
    auto baseline = render(true);
    if (auto *active = main_class->GetRenderGraph()) {
        const auto &passes = active->GetPassSummaries();
        auto n = passes.size();
        Check(
            n >= 4 && passes[n - 4].name == "GBuffer" && passes[n - 3].name == "Deferred Lighting"
                && passes[n - 2].name == "Skybox" && passes.back().name == "Bloom FX pass",
            "compiled deferred pass sequence"
        );
    }
    for (auto skip : {MainClass::DiagnosticSkip::ShadowPasses, MainClass::DiagnosticSkip::ShadowDraws}) {
        main_class->SetDiagnosticSkip(skip);
        Check(render(true) == baseline, "shadow diagnostics preserve a noncasting scene");
    }
    main_class->SetDiagnosticSkip(MainClass::DiagnosticSkip::ComputePasses);
    Check(render(true) == baseline, "graphics resolve matches the compute output");
    main_class->SetDiagnosticSkip(MainClass::DiagnosticSkip::None);
    ProjectFixture project;
    dynamic_cast<FileSystemDatabase &>(database).LoadProjectAssets(project.root);
    auto *probe = MakeScript(asset_manager, "probe_depth", DEPTH_PROBE);
    deferred_override = AssetRef(probe);
    camera.m_camera->set_clipping(1.0f, 100.0f);
    auto pixels = render(true);
    bool depth_valid = pixels.size() == 128 * 63 * 4;
    for (size_t j = 0; j < pixels.size(); j += 4) depth_valid &= pixels[j] == 64;
    Check(depth_valid, "read depth 0.25 at every pixel while testing preserved stencil 0xA3");
    if (depth_valid) {
        auto proj = camera.m_camera->GetProjectionMatrix();
        auto inverse = glm::inverse(proj * camera.m_camera->GetViewMatrix());
        for (auto pixel : {glm::ivec2{15, 42}, glm::ivec2{86, 8}, glm::ivec2{119, 57}}) {
            auto uv = (glm::vec2(pixel) + 0.5f) / glm::vec2(128, 63);
            glm::vec2 ndc = 2.0f * uv - 1.0f;
            if (proj[1][1] > 0.0f) ndc.y *= -1.0f;
            glm::vec4 ref = inverse * glm::vec4(ndc, 0.25f, 1);
            size_t offset = (pixel.y * 128 + pixel.x) * 4;
            Check(pixels[offset + 1] == 255, "fullscreen buffer reads an identity transform");
            for (int c : {0, 1}) {
                float expected = glm::clamp(0.5f + 0.25f * ref[c * 2] / ref.w, 0.0f, 1.0f);
                Check(
                    std::abs(expected * 255.0f - pixels[offset + 2 + c]) < 1.0f,
                    "depth reconstruction agrees with inverse VP"
                );
            }
        }
    }
    camera.m_camera->set_clipping(1e-3f, 1e3f);
    deferred_override = asset("res://project.asset");
    Check(render(true) == baseline, "reversed geometry and lighting draws preserve nearer Blinn-Phong pixels");
    red.GetTransformRef().SetPosition({-0.45f, 0, 0});
    grey.GetTransformRef().SetPosition({0.45f, 0.45f, 0});
    Check(render(true) == nearer_red, "reversed geometry and lighting draws preserve nearer PBR pixels");
    red.GetTransformRef().SetPosition({-0.45f, 0.45f, 0});
    grey.GetTransformRef().SetPosition({0.45f, 0, 0});
    object("res://third.asset", {0, -1, 0});
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    auto third = render(true);
    constexpr size_t center = (360 * 1280 + 640) * 4;
    Check(third.size() > center + 1 && third[center] > 150 && third != baseline, "project lighting sees stencil 0xA3");
    auto *graph = main_class->GetRenderGraph();
    if (graph) {
        auto &sizes = system->GetResizableRTTManager();
        for (auto height : {361u, 720u}) {
            sizes.SetReferenceSize(1280, height);
            sizes.SetReferenceSize(0, 0);
            Readback frame;
            Check(
                RenderAndReadback(*system, *graph, main_class->GetFinalColorAttachmentId(), frame, error),
                "resized readback"
            );
            Check(
                frame.pixels.size() == 1280 * height * 4 && frame.pixels[(height / 2 * 1280 + 640) * 4] > 150,
                "project class remains visible after attachment recreation"
            );
        }
    }
    level.LoadToWorld();
    Check(main_class->GetRenderGraph() == graph, "mounted project graph survives a level transition");
    auto &legacy_camera_go = scene.CreateGameObject();
    auto &legacy_camera = scene.CreateComponent<CameraComponent>(legacy_camera_go);
    scene.FlushCmdQueue();
    scene.ProcessEvents();
    LevelAsset original;
    original.SaveFromScene(scene);
    original.m_default_camera = legacy_camera.GetHandle();
    const bool with_sky = std::filesystem::exists(project.root / "environment/skybox.asset");
    if (with_sky) original.m_skybox_material = asset("res://environment/skybox.asset");
    AnnoRefl::Archive old;
    old.prepare_save();
    original.save_asset_to_archive(old);
    (*old.m_cursor)["LevelAsset::m_pipeline_script"] = GUID::Random().string();
    old.prepare_load();
    LevelAsset migrated;
    migrated.load_asset_from_archive(old);
    migrated.LoadToWorld();
    Check(world.GetActiveCamera() && main_class->GetRenderGraph() == graph, "legacy GUID ignored, camera restored");
    if (with_sky) Check(world.m_skybox_material.GetGUID() == original.m_skybox_material.GetGUID(), "skybox restored");
    AnnoRefl::Archive saved;
    saved.prepare_save();
    migrated.save_asset_to_archive(saved);
    Check(!saved.m_cursor->contains("LevelAsset::m_pipeline_script"), "resave removes the legacy GUID");
    saved.prepare_load();
    LevelAsset reloaded;
    reloaded.load_asset_from_archive(saved);
    reloaded.LoadToWorld();
    Check(world.GetActiveCamera() && main_class->GetRenderGraph() == graph, "migrated level reloads");
    if (with_sky) {
        deferred_override.reset();
        auto sky = render(true);
        Check(sky.size() > 3 && (sky[0] || sky[1] || sky[2]), "skybox fills uncovered pixels");
        Check(render(false) == sky, "forward and deferred sky match");
    }
    Check(main_class->InstallDefaultPipeline(), "restore deferred default after project pipeline");
    main_class->SetRenderGraph(nullptr, RGTextureHandle{});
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
