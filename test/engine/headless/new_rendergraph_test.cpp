#include "Framework/MainClass.h"
#include "Render/FullRenderSystem.h"
#include "Render/Pipeline/RenderGraph/RenderGraphStruct.hpp"
#include "Render/RenderSystem.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Command/CommandBuffer.h"
#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/DeviceContext.h"
#include <iostream>
using namespace Engine;

void dummy_compute_pass(CommandBuffer &, const RenderGraph &) {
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
    {
        auto &system = cmc->GetSystem<RenderSystem>();
        RenderGraphBuilder invalid{system};
        auto image = invalid.RequestRenderTargetTexture(rttd, {}, "Uninitialized");
        invalid.AddPass(
            RenderGraphPassBuilder{system}
                .SetName("Early reader")
                .UseImage(image, Rhi::MemoryAccessTypeImageBits::ShaderSampledRead)
                .Get()
        );
        invalid.AddPass(
            RenderGraphPassBuilder{system}
                .SetName("Late writer")
                .UseImage(image, Rhi::MemoryAccessTypeImageBits::ShaderRandomWrite)
                .Get()
        );
        try {
            auto unexpected = invalid.BuildRenderGraph();
            return 1;
        } catch (const std::runtime_error &error) {
            if (std::string_view(error.what()).find("Early reader") == std::string_view::npos) return 1;
        }
    }
    auto gbuffer = rgb.RequestRenderTargetTexture(rttd, {}, "G-Buffer");
    auto fbuffer = rgb.RequestRenderTargetTexture(rttd, {}, "Main buffer");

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

    using Image = Rhi::MemoryAccessTypeImageBits;
    using Buffer = Rhi::MemoryAccessTypeBufferBits;
    for (bool reverse : {false, true}) {
        RenderGraphBuilder invalid{cmc->GetSystem<RenderSystem>()};
        auto image = invalid.RequestRenderTargetTexture(rttd, {}, "Feedback");
        invalid.AddPass(
            RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
                .SetName("Feedback")
                .UseImage(image, reverse ? Image::ShaderSampledRead : Image::ShaderRandomWrite)
                .UseImage(image, reverse ? Image::ShaderRandomWrite : Image::ShaderSampledRead)
                .Get()
        );
        try {
            auto unexpected = invalid.BuildRenderGraph();
            return 1;
        } catch (const std::runtime_error &error) {
            if (std::string_view(error.what()).find("samples writable") == std::string_view::npos) return 1;
        }
    }

    std::string order;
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
            .SetName("GBuffer pass")
            .SetGlobalAccess({Rhi::MemoryAccessTypeBufferBits::IndexRead, Rhi::MemoryAccessTypeBufferBits::VertexRead})
            .AppendColorAttachment(
                {gbuffer, {}, AttachmentUtils::LoadOperation::Clear, AttachmentUtils::StoreOperation::Store}
            )
            .SetPassFunction([&](CommandBuffer &, const RenderGraph &) { order += 'G'; })
            .WrapRenderPass()
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("Main pass")
            .UseImage(gbuffer, Image::ShaderSampledRead)
            .UseImage(gbuffer, Image::ShaderSampledRead)
            .AppendColorAttachment(
                {fbuffer, {}, AttachmentUtils::LoadOperation::Clear, AttachmentUtils::StoreOperation::Store}
            )
            .SetPassFunction([&](CommandBuffer &, const RenderGraph &) { order += 'M'; })
            .WrapRenderPass()
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{cmc->GetSystem<RenderSystem>()}
            .SetName("Post processing compute")
            .UseImage(fbuffer, Rhi::MemoryAccessTypeImageBits::ShaderRandomRead)
            .UseBuffer(transient_a, {Buffer::ShaderRandomRead})
            .UseBuffer(transient_a, {Buffer::ShaderRandomWrite})
            .UseBuffer(transient_b, {Buffer::ShaderRandomWrite})
            .UseBuffer(transient_b, {Buffer::ShaderRandomRead})
            .UseBuffer(transient_b, {Buffer::ShaderRandomRead})
            .SetAffinity(RenderGraphPassAffinity::Compute)
            .SetPassFunction(dummy_compute_pass)
            .Get()
    );

    auto rg = rgb.BuildRenderGraph();
    for (const auto &pass : rg->GetPassSummaries()) {
        if (pass.name != "Post processing compute") continue;
        if (pass.buffer_accesses.size() != 2) return 1;
        for (const auto &[handle, flags] : pass.buffer_accesses) {
            if (!flags.Test(Buffer::ShaderRandomRead) || !flags.Test(Buffer::ShaderRandomWrite)) return 1;
        }
    }
    auto buffers = Rhi::CommandBuffer::Create(
        cmc->GetSystem<RenderSystem>().GetDeviceContext(), Rhi::CommandBufferPool::GraphicsOneTime, 1
    );
    buffers[0].Begin();
    Rhi::CommandEncoder encoder{buffers[0].GetHandle()};
    rg->RecordAllPasses(encoder);
    buffers[0].End();
    if (order != "GM") return 1;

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
