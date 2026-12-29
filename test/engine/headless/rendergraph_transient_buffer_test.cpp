// Verify GPU writes to a transient buffer through a copy to an imported readback buffer.

#include "Framework/MainClass.h"
#include "Render/Asset/Shader/ShaderCompiler.h"
#include "Render/FullRenderSystem.h"
#include "Render/RenderSystem.h"
#include "Rhi/Buffer/DeviceBuffer.h"
#include "Rhi/Command/CommandBuffer.h"
#include "Rhi/Command/CommandEncoder.h"
#include "Rhi/Device/AllocatorState.h"
#include "Rhi/Device/DeviceContext.h"
#include "Rhi/Device/Fence.h"
#include "Rhi/Pipeline/ComputeKernel.h"

#include <SDL3/SDL.h>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

using namespace Engine;
using namespace Engine::Rhi;

namespace {
    constexpr size_t ELEMENT_COUNT = 32;
    constexpr size_t BUFFER_BYTES = ELEMENT_COUNT * sizeof(float);
    float ExpectedValue(size_t p) {
        return static_cast<float>(p) + 0.5f;
    }
} // namespace

constexpr const char GLSL_CODE[] = {
    R"(
#version 450 core

layout(local_size_x = 16, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0) writeonly buffer Output {
    float v[];
} output_buffer;

void main() {
    uint p = gl_GlobalInvocationID.x;
    output_buffer.v[p] = float(p) + 0.5f;
}
)"
};

std::vector<uint32_t> GetSpirvBinaryFromGLSL(const std::string &glsl_code, EShLanguage shaderType) {
    std::vector<uint32_t> binary{};
    Engine::ShaderCompiler compiler;
    compiler.CompileGLSLtoSPV(binary, glsl_code, shaderType);
    return binary;
}

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    StartupOptions opt{.resol_x = 1280, .resol_y = 720, .headless = true, .title = "RenderGraph Transient Buffer Test"};
    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_INFO);

    auto rsys = &cmc->GetSystem<RenderSystem>();
    if (rsys == nullptr) {
        std::cerr << "RenderGraph transient buffer test FAILED: no render system." << std::endl;
        return 1;
    }
    const auto &alloc = rsys->GetAllocatorState();
    auto &dc = rsys->GetDeviceContext();

    auto spirv = GetSpirvBinaryFromGLSL(GLSL_CODE, EShLangCompute);
    Rhi::ComputeKernel &kernel =
        dc.RequestComputeKernel("test/rendergraph-transient-buffer", spirv, "Transient Buffer Writer");

    const BufferType readback_type{BufferTypeBits::ReadbackFromDevice};
    auto readback = DeviceBuffer::CreateUnique(alloc, readback_type, BUFFER_BYTES, "Readback buffer");
    if (!readback) {
        std::cerr << "RenderGraph transient buffer test FAILED: readback buffer creation failed." << std::endl;
        return 1;
    }

    const BufferType transient_type{BufferTypeBits::ShaderWrite, BufferTypeBits::CopyFrom};

    RenderGraphBuilder rgb{*rsys};
    const auto transient = rgb.RequestBuffer(transient_type, BUFFER_BYTES, "Transient storage buffer");
    const auto imported_readback = rgb.ImportExternalResource(*readback);

    auto second_source = std::string(GLSL_CODE);
    second_source.replace(second_source.find("0.5f"), 4, "1.5f");
    auto second_code = GetSpirvBinaryFromGLSL(second_source, EShLangCompute);
    auto &second = dc.RequestComputeKernel("test/second-write", second_code, "Second writer");
    auto after = DeviceBuffer::CreateUnique(alloc, readback_type, BUFFER_BYTES, "After overwrite");
    auto after_id = rgb.ImportExternalResource(*after);
    auto write = [&](Rhi::ComputeKernel &kernel_to_use) {
        rgb.AddPass(
            RenderGraphPassBuilder{*rsys}
                .SetName("Write transient buffer")
                .UseBuffer(transient, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite})
                .SetAffinity(RenderGraphPassAffinity::Compute)
                .SetPassFunction([&kernel_to_use, transient](Engine::CommandBuffer &cb, const RenderGraph &rg) -> void {
                    Rhi::CommandEncoder &encoder = cb.GetEncoder();
                    const Rhi::DeviceBuffer *output = rg.GetInternalBufferResource(transient);
                    if (output == nullptr) {
                        std::cerr << "RenderGraph transient buffer test FAILED: the dispatch could not resolve its "
                                     "transient buffer."
                                  << std::endl;
                        return;
                    }
                    kernel_to_use.Dispatch(
                        encoder, {{"Output", Rhi::ComputeKernelResource::Buffer(*output)}}, ELEMENT_COUNT / 16, 1, 1
                    );
                })
                .Get()
        );
    };
    auto copy = [&](RGBufferHandle destination_id) {
        rgb.AddPass(
            RenderGraphPassBuilder{*rsys}
                .SetName("Copy transient buffer out")
                .UseBuffer(transient, {Rhi::MemoryAccessTypeBufferBits::TransferRead})
                .UseBuffer(destination_id, {Rhi::MemoryAccessTypeBufferBits::TransferWrite})
                .SetAffinity(RenderGraphPassAffinity::Transfer)
                .SetPassFunction([transient, destination_id](Engine::CommandBuffer &cb, const RenderGraph &rg) -> void {
                    Rhi::CommandEncoder &encoder = cb.GetEncoder();
                    const Rhi::DeviceBuffer *source = rg.GetInternalBufferResource(transient);
                    const Rhi::DeviceBuffer *destination = rg.GetInternalBufferResource(destination_id);
                    if (source == nullptr || destination == nullptr) {
                        std::cerr << "RenderGraph transient buffer test FAILED: the copy could not resolve its buffers."
                                  << std::endl;
                        return;
                    }
                    encoder.CopyBuffer(source->GetBuffer(), destination->GetBuffer(), BUFFER_BYTES);
                })
                .Get()
        );
    };
    write(kernel);
    copy(imported_readback);
    copy(after_id);
    write(second);
    copy(after_id);
    auto rg = rgb.BuildRenderGraph();

    if (rg->GetInternalBufferResource(transient) == nullptr) {
        std::cerr << "RenderGraph transient buffer test FAILED: the transient handle did not materialize." << std::endl;
        return 1;
    }
    if (rg->GetInternalBufferResource(imported_readback) != readback.get()) {
        std::cerr << "RenderGraph transient buffer test FAILED: the imported handle did not resolve to the imported "
                     "buffer."
                  << std::endl;
        return 1;
    }
    if (rg->GetInternalBufferResource(static_cast<RGBufferHandle>(1000)) != nullptr) {
        std::cerr << "RenderGraph transient buffer test FAILED: an unknown handle resolved to a buffer." << std::endl;
        return 1;
    }

    auto buffers = Rhi::CommandBuffer::Create(dc, Rhi::CommandBufferPool::GraphicsOneTime, 1);
    Rhi::CommandBuffer &command_buffer = buffers[0];
    command_buffer.Begin();
    Rhi::CommandEncoder encoder{command_buffer.GetHandle()};
    rg->RecordAllPasses(encoder);
    command_buffer.End();

    const Rhi::Fence fence = Rhi::Fence::Create(dc.GetDeviceInterface(), false);
    Rhi::Submission submission{};
    submission.command_buffers.push_back(command_buffer.GetHandle());
    submission.readbacks.push_back(readback->GetAllocation());
    submission.readbacks.push_back(after->GetAllocation());
    dc.Submit(submission, fence.GetHandle());
    rsys->WaitForIdle();

    const auto *got = reinterpret_cast<const float *>(readback->GetReadbackAddress());
    if (got == nullptr) {
        std::cerr << "RenderGraph transient buffer test FAILED: the readback window is null." << std::endl;
        return 1;
    }

    const auto *updated = reinterpret_cast<const float *>(after->GetReadbackAddress());
    if (!updated) return 1;
    for (size_t i = 0; i < ELEMENT_COUNT; ++i) {
        if (updated[i] != ExpectedValue(i) + 1.0f) return 1;
    }
    size_t mismatches = 0;
    size_t first_bad = ELEMENT_COUNT;
    for (size_t i = 0; i < ELEMENT_COUNT; i++) {
        const float expected = ExpectedValue(i);
        if (std::abs(got[i] - expected) > 1e-4f) {
            if (first_bad == ELEMENT_COUNT) {
                first_bad = i;
            }
            ++mismatches;
        }
    }
    if (mismatches != 0) {
        std::cerr << "RenderGraph transient buffer test FAILED: " << mismatches << " of " << ELEMENT_COUNT
                  << " elements differ; first at " << first_bad << " (" << got[first_bad] << " vs "
                  << ExpectedValue(first_bad) << "). The copy read the transient buffer before the dispatch wrote it."
                  << std::endl;
        return 1;
    }

    std::cout << "RenderGraph transient buffer test PASSED: " << ELEMENT_COUNT
              << " elements written by a dispatch reached the host through a graph-owned buffer." << std::endl;
    return 0;
}
