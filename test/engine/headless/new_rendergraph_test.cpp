#include "Framework/MainClass.h"
#include "Render/FullRenderSystem.h"
#include "Render/RenderSystem.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include <iostream>
using namespace Engine;

void dummy_compute_pass(CommandBuffer &, const RenderGraph &) {
}

void dummy_graphics_pass(CommandBuffer &, const RenderGraph &) {
}

int main() {
    StartupOptions opt{.resol_x = 1280, .resol_y = 720, .headless = true, .title = "RenderGraph Test"};
    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_VERBOSE);

    auto rgb = RenderGraphBuilder{cmc->GetSystem<RenderSystem>()};

    auto rttd = RenderTargetTexture::RenderTargetTextureDesc{
        .dimensions = 2,
        .width = 1280,
        .height = 720,
        .depth = 1,
        .mipmap_levels = 1,
        .array_layers = 1,
        .format = RenderTargetTexture::RTTFormat::R8G8B8A8UNorm,
        .multisample = 1,
    };
    auto gbuffer = rgb.RequestRenderTargetTexture(rttd, {}, "G-Buffer");
    auto fbuffer = rgb.RequestRenderTargetTexture(rttd, {}, "Main buffer");

    // Two buffers the graph owns, and one it only borrows. The handle sign is the
    // ownership contract: what is requested is positive, what is imported is negative.
    constexpr size_t TRANSIENT_BYTES = 4096;
    const Rhi::BufferType storage_usage{Rhi::BufferTypeBits::ShaderWrite};
    auto transient_a = rgb.RequestBuffer(storage_usage, TRANSIENT_BYTES, "Transient A");
    auto transient_b = rgb.RequestBuffer(storage_usage, TRANSIENT_BYTES, "Transient B");
    auto external = Rhi::DeviceBuffer::CreateUnique(
        cmc->GetSystem<RenderSystem>().GetAllocatorState(), storage_usage, 1024, "Imported buffer"
    );
    auto imported = rgb.ImportExternalResource(*external);

    if (static_cast<int32_t>(transient_a) <= 0 || static_cast<int32_t>(transient_b) <= 0) {
        std::cerr << "Render graph test FAILED: a requested buffer handle is not positive." << std::endl;
        return 1;
    }
    if (transient_a == transient_b) {
        std::cerr << "Render graph test FAILED: two buffer requests yielded the same handle." << std::endl;
        return 1;
    }
    if (static_cast<int32_t>(imported) >= 0) {
        std::cerr << "Render graph test FAILED: an imported buffer handle is not negative." << std::endl;
        return 1;
    }

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("Compute pass")
            .SetGlobalAccess({Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite})
            .UseBuffer(transient_a, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite})
            .UseBuffer(transient_b, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite})
            .UseBuffer(imported, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead})
            .SetAffinity(RenderGraphPassAffinity::Compute)
            .SetPassFunction(dummy_compute_pass)
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("Main pass")
            .UseImage(gbuffer, Rhi::MemoryAccessTypeImageBits::ShaderSampledRead)
            .AppendColorAttachment(
                {fbuffer, {}, AttachmentUtils::LoadOperation::Clear, AttachmentUtils::StoreOperation::Store}
            )
            .SetPassFunction(dummy_graphics_pass)
            .WrapRenderPass()
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("GBuffer pass")
            .SetGlobalAccess({Rhi::MemoryAccessTypeBufferBits::IndexRead, Rhi::MemoryAccessTypeBufferBits::VertexRead})
            .AppendColorAttachment(
                {gbuffer, {}, AttachmentUtils::LoadOperation::Clear, AttachmentUtils::StoreOperation::Store}
            )
            .SetPassFunction(dummy_graphics_pass)
            .WrapRenderPass()
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("Post processing compute")
            .UseImage(fbuffer, Rhi::MemoryAccessTypeImageBits::ShaderRandomRead)
            .UseBuffer(transient_a, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead})
            .UseBuffer(transient_b, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead})
            .SetAffinity(RenderGraphPassAffinity::Compute)
            .SetPassFunction(dummy_compute_pass)
            .Get()
    );

    auto rg = rgb.BuildRenderGraph();

    // Compilation materialized both declarations, and the graph resolves every kind of
    // handle a pass body can hold - including none at all for a handle it never saw.
    for (const auto handle : {transient_a, transient_b}) {
        const auto *buffer = rg->GetInternalBufferResource(handle);
        if (buffer == nullptr) {
            std::cerr << "Render graph test FAILED: a requested buffer did not materialize." << std::endl;
            return 1;
        }
        if (buffer->GetSize() != TRANSIENT_BYTES) {
            std::cerr << "Render graph test FAILED: a materialized buffer reports " << buffer->GetSize()
                      << " bytes instead of " << TRANSIENT_BYTES << "." << std::endl;
            return 1;
        }
        if (buffer->GetType() != storage_usage) {
            std::cerr << "Render graph test FAILED: a materialized buffer does not report its declared usage."
                      << std::endl;
            return 1;
        }
    }
    if (rg->GetInternalBufferResource(imported) != external.get()) {
        std::cerr << "Render graph test FAILED: an imported handle did not resolve to the imported buffer."
                  << std::endl;
        return 1;
    }
    if (rg->GetInternalBufferResource(static_cast<RGBufferHandle>(1000)) != nullptr) {
        std::cerr << "Render graph test FAILED: an unknown handle resolved to a buffer." << std::endl;
        return 1;
    }

    std::cout << "Render graph test PASSED." << std::endl;
    return 0;
}
