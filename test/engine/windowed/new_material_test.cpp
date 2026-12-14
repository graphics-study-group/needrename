#include "Asset/AssetDatabase/AssetDatabase.h"
#include "Render/RenderSystem.h"
#include <Core/FileSystem/DataRoot.h>
#include <SDL3/SDL.h>
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>

#include "Asset/AssetManager/AssetManager.h"
#include "Core/Functional/SDLWindow.h"
#include "Framework/Component/RenderComponent/StaticMeshComponent.h"
#include "Framework/Import/TextureImportUtils.h"
#include "Framework/MainClass.h"
#include "Render/Asset/Material/MaterialTemplateAsset.h"
#include "Render/Asset/Mesh/PlaneMeshAsset.h"
#include "Render/Asset/Shader/ShaderKernel.h"
#include "Render/Asset/Texture/Image2DTextureAsset.h"
#include "Render/FullRenderSystem.h"
#include "Render/Pipeline/Renderer/StaticHomogeneousMesh.h"
#include "Render/RenderSystem/IPresentProvider.h"
#include "Render/UserInterface/GUISystem.h"
#include "Rhi/Pipeline/ComputeKernel.h"
#include <Asset/AssetDatabase/FileSystemDatabase.h>

#include "cmake_config.h"

using namespace Engine;
namespace sch = std::chrono;

constexpr glm::mat4 EYE4 = glm::mat4(1.0f);

struct LowerPlaneMeshAsset : public PlaneMeshAsset {
    constexpr static std::array<float, 12> REPLACEMENT_POSITION = {
        1.0f, -1.0f, 0.5f, 1.0f, 1.0f, 0.5f, -1.0f, 1.0f, 0.5f, -1.0f, -1.0f, 0.5f
    };

    LowerPlaneMeshAsset() : PlaneMeshAsset() {
        assert(this->m_submeshes[0].positions.buffer_size == REPLACEMENT_POSITION.size() * sizeof(float));
        // Replace position buffer
        std::memcpy(
            reinterpret_cast<std::byte *>(m_submeshes[0].m_vertex_attributes.data())
                + this->m_submeshes[0].positions.buffer_offset,
            reinterpret_cast<const std::byte *>(REPLACEMENT_POSITION.data()),
            this->m_submeshes[0].positions.buffer_size
        );
        // Reverse vertex normal
        float *nb{
            reinterpret_cast<float *>(m_submeshes[0].m_vertex_attributes.data() + m_submeshes[0].normal.buffer_offset)
        };
        float *ne{reinterpret_cast<float *>(
            m_submeshes[0].m_vertex_attributes.data() + m_submeshes[0].normal.buffer_offset
            + m_submeshes[0].normal.buffer_size
        )};
        for (float *i = nb; i < ne; i += 3) {
            *(i + 2) = -1.0f;
        };
    }
};

std::pair<MaterialLibraryAsset *, MaterialTemplateAsset *> ConstructMaterial() {
    auto adb = dynamic_cast<FileSystemDatabase *>(&MainClass::GetInstance()->GetSystem<AssetDatabase>());
    auto am = &MainClass::GetInstance()->GetSystem<AssetManager>();
    auto test_asset = am->CreateAsset<MaterialTemplateAsset>();
    auto lib_asset = am->CreateAsset<MaterialLibraryAsset>();
    auto vs_ref = adb->GetNewAssetRef(AssetPath{"builtin://shaders/blinn_phong.vert.asset"});
    auto fs_ref = adb->GetNewAssetRef(AssetPath{"builtin://shaders/blinn_phong.frag.asset"});

    test_asset->name = "Blinn-Phong";

    MaterialTemplateSinglePassProperties mtspp{};
    mtspp.attachments.color = {Rhi::ImageFormat::R8G8B8A8UNorm};
    using CBP = PipelineProperties::ColorBlendingProperties;
    CBP cbp;
    cbp.color_op = cbp.alpha_op = CBP::BlendOperation::Add;
    cbp.src_color = CBP::BlendFactor::SrcAlpha;
    cbp.dst_color = CBP::BlendFactor::OneMinusSrcAlpha;
    cbp.src_alpha = CBP::BlendFactor::One;
    cbp.dst_alpha = CBP::BlendFactor::Zero;
    mtspp.attachments.color_blending = {cbp};
    mtspp.attachments.depth = Rhi::ImageFormat::D32SFLOAT;
    mtspp.shaders.shaders = std::vector<AssetRef>{vs_ref, fs_ref};
    mtspp.shaders.specialization_constants = {{0, 1}};

    test_asset->properties = mtspp;

    lib_asset->m_name = "Blinn-Phong";
    MaterialLibraryAsset::MaterialTemplateReference ref;
    ref.expected_mesh_type = 0;
    ref.material_template = AssetRef(test_asset);
    lib_asset->material_bundle[""] = ref;

    return std::make_pair(lib_asset, test_asset);
}

auto BuildRenderGraph(
    RenderSystem *rsys,
    RenderTargetTexture *color,
    RenderTargetTexture *depth,
    MaterialInstance *material,
    IVertexBasedRenderer *mesh,
    RenderTargetTexture *blurred = nullptr,
    Rhi::ComputeKernel *kernel = nullptr,
    Rhi::DeviceBuffer *readback = nullptr
) {
    using IAT = Engine::Rhi::MemoryAccessTypeImageBits;
    RenderGraphBuilder rgb{*rsys};
    auto c = rgb.ImportExternalResource(*color);
    auto d = rgb.ImportExternalResource(*depth);
    // Imported once: a second import of the same texture would be a different
    // node in the graph, and the barrier that lets the readback see the render
    // would not be recorded.
    std::optional<RGTextureHandle> blurred_handle{};
    if (blurred != nullptr) {
        blurred_handle = rgb.ImportExternalResource(*blurred);
    }

    rgb.AddPass(
        RenderGraphPassBuilder{*rsys}
            .SetName("Main")
            .AppendColorAttachment(
                {c, {}, AttachmentUtils::LoadOperation::Clear, AttachmentUtils::StoreOperation::Store}
            )
            .SetDepthStencilAttachment(
                {d,
                 {},
                 AttachmentUtils::LoadOperation::Clear,
                 AttachmentUtils::StoreOperation::DontCare,
                 AttachmentUtils::DepthClearValue{1.0f, 0U}}
            )
            .SetPassFunction([rsys, color, depth, material, mesh](CommandBuffer &cb, const RenderGraph &) {
                auto extent = rsys->GetPresentProvider().GetExtent();

                PipelineRuntimeInfo pri{};
                pri.va = mesh->GetVertexAttributeFormat();
                pri.color_attachment_format[0] = color->GetTextureDescription().format;
                pri.color_attachment_format[1] = Rhi::ImageFormat::UNDEFINED;
                pri.depth_stencil_attachment_format = depth->GetTextureDescription().format;

                cb.SetupViewport(
                    static_cast<float>(extent.width),
                    static_cast<float>(extent.height),
                    {{0, 0}, {extent.width, extent.height}}
                );
                cb.BindSceneResources(rsys->GetSceneDataManager());
                cb.BindCameraResources(rsys->GetCameraManager());
                auto tpl = material->GetLibrary().FindMaterialTemplate("", pri);
                assert(tpl);
                cb.BindMaterial(*material, *tpl);
                // Push model matrix...
                cb.GetEncoder().PushConstants(std::as_bytes(std::span{&EYE4, 1}));
                cb.DrawMesh(*mesh);
            })
            .WrapRenderPass()
            .Get()
    );

    if (blurred && kernel) {
        auto gb = rgb.ImportExternalResource(*blurred);

        rgb.AddPass(
            RenderGraphPassBuilder{*rsys}
                .SetName("FX")
                .UseImage(c, IAT::ShaderRandomRead)
                .UseImage(gb, IAT::ShaderRandomWrite)
                .SetAffinity(RenderGraphPassAffinity::Compute)
                .SetPassFunction([blurred, kernel, color](CommandBuffer &cb, const RenderGraph &) {
                    Rhi::CommandEncoder &encoder = cb.GetEncoder();
                    kernel->Dispatch(
                        encoder,
                        {{"inputImage", Rhi::ComputeKernelResource::Image(*color)},
                         {"outputImage", Rhi::ComputeKernelResource::Image(*blurred)}},
                        blurred->GetTextureDescription().width / 16 + 1,
                        blurred->GetTextureDescription().height / 16 + 1,
                        1
                    );
                })
                .Get()
        );
    }
    // Copy the composed frame into a buffer so the test can assert that something
    // was drawn. Without it the test passes on a frame that drew nothing - which
    // it did until the material's texture was bound to a name the shader knows.
    if (readback != nullptr) {
        const auto rb = rgb.ImportExternalResource(*readback);
        const auto target_handle = blurred_handle.has_value() ? *blurred_handle : c;
        rgb.AddPass(
            RenderGraphPassBuilder{*rsys}
                .SetName("Frame Readback")
                .UseImage(target_handle, IAT::TransferRead)
                .UseBuffer(rb, {Rhi::MemoryAccessTypeBufferBits::TransferWrite})
                .SetAffinity(RenderGraphPassAffinity::Transfer)
                .SetPassFunction([target_handle, readback](CommandBuffer &cb, const RenderGraph &graph) {
                    auto target = graph.GetInternalTextureResource(target_handle);
                    cb.GetEncoder().CopyImageToBuffer(
                        target->GetImage(),
                        readback->GetBuffer(),
                        Rhi::Extent3D{target->GetTextureDescription().width, target->GetTextureDescription().height, 1},
                        Rhi::ImageAspect::Color
                    );
                })
                .Get()
        );
    }

    return rgb.BuildRenderGraph();
}

int main(int argc, char **argv) {
    int64_t max_frame_count = std::numeric_limits<int64_t>::max();
    if (argc > 1) {
        max_frame_count = std::atoll(argv[1]);
        if (max_frame_count == 0) return -1;
    }

    SDL_Init(SDL_INIT_VIDEO);

    StartupOptions opt{.resol_x = 1920, .resol_y = 1080, .title = "Vulkan Test"};

    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_VERBOSE);
    cmc->LoadBuiltinAssets(BuiltinAssetsDir());

    auto rsys = &cmc->GetSystem<RenderSystem>();
    auto am = &cmc->GetSystem<AssetManager>();
    // Prepare texture
    auto test_texture_asset = std::make_shared<Image2DTextureAsset>();
    Engine::detail::texture_import::LoadImage2DTextureAssetFromFile(
        *test_texture_asset, (AssetsDir() / "skybox" / "sky_cloudy.png").string(), Rhi::ImageFormat::R8G8B8A8SRGB
    );
    std::shared_ptr allocated_image_texture = test_texture_asset->CreateImageTexture(rsys->GetDeviceContext());

    // Prepare material
    auto [test_library_asset, test_template_asset] = ConstructMaterial();

    // // Do not delete this code, it is a useful tool for generating asset files.
    // Engine::Serialization::Archive archive;
    // archive.prepare_save();
    // test_asset.first->save_asset_to_archive(archive);
    // archive.save_to_file(AssetsDir().string() + "/mla.asset");
    // SDL_Log("Saved MaterialLibraryAsset to %s", (AssetsDir().string() + "/mla.asset").c_str());
    // archive.clear();
    // archive.prepare_save();
    // test_asset.second->save_asset_to_archive(archive);
    // archive.save_to_file(AssetsDir().string() + "/mta.asset");
    // SDL_Log("Saved MaterialTemplateAsset to %s", (AssetsDir().string() + "/mta.asset").c_str());

    auto *ml_mng = rsys->GetRenderResourceManager<RenderSystemState::MaterialLibraryManager>();

    auto test_library_handle = ml_mng->CreateOrReuseFromAsset(test_library_asset->GetGUID());
    ml_mng->Resolve(test_library_handle);
    auto test_material_instance = std::make_unique<MaterialInstance>(*rsys, test_library_handle);
    test_material_instance->AssignVectorVariable("Material::ambient_color", glm::vec4(0.0, 0.0, 0.0, 0.0));
    test_material_instance->AssignVectorVariable("Material::specular_color", glm::vec4(1.0, 1.0, 1.0, 64.0));
    test_material_instance->AssignTexture("base_tex", allocated_image_texture);

    // Prepare mesh
    auto test_mesh_asset = am->CreateAsset<LowerPlaneMeshAsset>();
    auto test_mesh_asset_ref = AssetRef(test_mesh_asset);
    auto mesh_resource = std::make_shared<StaticMeshResource>(test_mesh_asset_ref.GetGUID());
    StaticHomogeneousMesh test_mesh{0, mesh_resource.get()};
    mesh_resource->Submit(rsys->GetAllocatorState(), rsys->GetFrameManager().GetSubmissionHelper());

    // Submit scene data
    rsys->GetCameraManager().WriteCameraMatrices(glm::mat4{1.0f}, glm::mat4{1.0f});
    rsys->GetSceneDataManager().SetLightPointNonShadowCasting(
        0, glm::vec3{-5.0f, -5.0f, -5.0f}, glm::vec3{1.0, 1.0, 1.0}
    );
    rsys->GetSceneDataManager().SetLightCountNonShadowCasting(1);

    // Prepare attachments

    RenderTargetTexture::RenderTargetTextureDesc desc{
        .dimensions = 2,
        .width = 1920,
        .height = 1080,
        .depth = 1,
        .mipmap_levels = 1,
        .array_layers = 1,
        .format = RenderTargetTexture::RenderTargetTextureDesc::RTTFormat::R8G8B8A8UNorm,
        .multisample = 1,
        .is_cube_map = false
    };
    std::shared_ptr color = RenderTargetTexture::CreateUnique(
        rsys->GetDeviceContext(), desc, Rhi::Texture::SamplerDesc{}, "Color Attachment"
    );
    std::shared_ptr postproc = RenderTargetTexture::CreateUnique(
        rsys->GetDeviceContext(), desc, Rhi::Texture::SamplerDesc{}, "Gaussian Blurred"
    );
    desc.format = RenderTargetTexture::RenderTargetTextureDesc::RTTFormat::D32SFLOAT;
    std::shared_ptr depth = RenderTargetTexture::CreateUnique(
        rsys->GetDeviceContext(), desc, Rhi::Texture::SamplerDesc{}, "Depth Attachment"
    );

    auto asys = &cmc->GetSystem<AssetManager>();
    auto adb = dynamic_cast<FileSystemDatabase *>(&cmc->GetSystem<AssetDatabase>());
    auto cs_ref = adb->GetNewAssetRef(AssetPath{"builtin://shaders/gaussian_blur.comp.asset"});
    Rhi::ComputeKernel &gaussian_blur_kernel =
        RequestComputeKernel(rsys->GetDeviceContext(), *cs_ref.as<ShaderAsset>());

    auto readback_buffer = Rhi::DeviceBuffer::CreateUnique(
        rsys->GetAllocatorState(),
        Rhi::BufferType{Rhi::BufferTypeBits::ReadbackFromDevice},
        static_cast<size_t>(desc.width) * static_cast<size_t>(desc.height) * 4u
    );

    auto nonblur{BuildRenderGraph(
        rsys,
        color.get(),
        depth.get(),
        test_material_instance.get(),
        &test_mesh,
        nullptr,
        nullptr,
        readback_buffer.get()
    )};
    auto blur{BuildRenderGraph(
        rsys,
        color.get(),
        depth.get(),
        test_material_instance.get(),
        &test_mesh,
        postproc.get(),
        &gaussian_blur_kernel,
        readback_buffer.get()
    )};

    bool quited = false;
    bool has_gaussian_blur = true;
    while (max_frame_count--) {
        SDL_Event event;
        while (SDL_PollEvent(&event) != 0) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                quited = true;
                break;
            case SDL_EVENT_KEY_UP:
                if (event.key.key == SDLK_G) {
                    has_gaussian_blur = !has_gaussian_blur;
                }
            }
        }

        rsys->GetFrameManager().GetSubmissionHelper().EnqueueTextureBufferSubmission(
            *allocated_image_texture,
            std::span{test_texture_asset->GetPixelData(), test_texture_asset->GetPixelDataSize()}
        );

        auto index = rsys->StartFrame();
        if (index == std::numeric_limits<uint32_t>::max()) {
            // Swapchain out of date after retry — skip this frame.
            continue;
        }
        rsys->GetFrameManager().BeginMainCommandBuffer();
        if (has_gaussian_blur) {
            blur->RecordIntoMainCommandBuffer(*rsys);
        } else {
            nonblur->RecordIntoMainCommandBuffer(*rsys);
        }

        // The readback pass records a copy into this buffer every frame, but the capture
        // is a one-time read, so it is declared only on the run's final frame-completion
        // submission. A buffer whose window is open or still pending must not appear in
        // another submission, and a skip-not-wait loop cannot release a per-frame window
        // between frames - one declared copy, read once, is the shape that respects the
        // map law. The quit path declares too, so its read is still the last frame's.
        if (quited || max_frame_count == 0) {
            rsys->GetFrameManager().DeclareFrameReadback(*readback_buffer);
        }
        rsys->CompleteFrame(
            has_gaussian_blur ? *postproc : *color,
            has_gaussian_blur ? Rhi::MemoryAccessTypeImageBits::ShaderRandomWrite
                              : Rhi::MemoryAccessTypeImageBits::ColorAttachmentWrite
        );

        SDL_Delay(10);

        if (quited) break;
    }

    rsys->WaitForIdle();

    // The frame was composed; if nothing was drawn the readback is uniformly black.
    // This is the assertion that found the material binding its texture to a name
    // the shader does not use - it reported success while drawing nothing. The
    // window opened with the last frame-completion submission, which the idle
    // drain observed.
    {
        const auto *pixels = reinterpret_cast<const uint8_t *>(readback_buffer->GetReadbackAddress());
        const size_t pixel_count = static_cast<size_t>(desc.width) * static_cast<size_t>(desc.height);
        size_t non_black = 0;
        for (size_t i = 0; i < pixel_count; i++) {
            if (pixels[i * 4 + 0] != 0 || pixels[i * 4 + 1] != 0 || pixels[i * 4 + 2] != 0) {
                non_black++;
            }
        }
        if (non_black < pixel_count / 100) {
            std::cerr << "New material test FAILED: only " << non_black << " of " << pixel_count
                      << " pixels are not black; the scene did not draw." << std::endl;
            return 1;
        }
        SDL_LogInfo(0, "New material test: %zu of %zu pixels are not black.", non_black, pixel_count);
        // Read, so the window closes: the read is the consumer-side act, and the release
        // is what lets the buffer leave mapped state before it is destroyed.
        readback_buffer->ReleaseReadback();
    }

    return 0;
}
