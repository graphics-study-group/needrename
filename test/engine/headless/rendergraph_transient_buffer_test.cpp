// A buffer the render graph declares must be created by the graph, resolved by pass bodies, and
// synchronized for real.
//
// The graph has always been able to import a buffer, which leaves allocation and lifetime to the
// caller. This test covers the other half: a transient buffer is requested with a usage and a size,
// a compute pass writes it, a later pass copies it into a mapped readback buffer, and the contents
// are compared. The write-then-read chain is what exercises the per-buffer barrier emission: if the
// copy ran ahead of the dispatch, the comparison fails.
//
// It also resolves the three handle kinds a pass body can hold - transient, imported, and one the
// graph never saw - because resolution is how a pass body reaches its buffer at all.

#include "Render/RenderSystem.h"
#include "Framework/MainClass.h"
#include "Render/Asset/Shader/ShaderCompiler.h"
#include "Render/FullRenderSystem.h"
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
    /// One float per invocation, and a dispatch that covers exactly this many of them.
    constexpr size_t ELEMENT_COUNT = 32;
    constexpr size_t BUFFER_BYTES = ELEMENT_COUNT * sizeof(float);
    /// The value the shader writes at index `p`.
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

    // The destination of the copy is the graph's external input: a buffer the graph only borrows,
    // whose window opens with the submission's completion.
    const BufferType readback_type{BufferTypeBits::ReadbackFromDevice};
    auto readback = DeviceBuffer::CreateUnique(alloc, readback_type, BUFFER_BYTES, "Readback buffer");
    if (!readback) {
        std::cerr << "RenderGraph transient buffer test FAILED: readback buffer creation failed." << std::endl;
        return 1;
    }

    // Written by the dispatch, then read by the copy: the transient buffer has to be a storage
    // buffer and a transfer source.
    const BufferType transient_type{BufferTypeBits::ShaderWrite, BufferTypeBits::CopyFrom};

    RenderGraphBuilder rgb{*rsys};
    const auto transient = rgb.RequestBuffer(transient_type, BUFFER_BYTES, "Transient storage buffer");
    const auto imported_readback = rgb.ImportExternalResource(*readback);

    rgb.AddPass(
        RenderGraphPassBuilder{*rsys}
            .SetName("Write transient buffer")
            .UseBuffer(transient, {Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite})
            .SetAffinity(RenderGraphPassAffinity::Compute)
            .SetPassFunction([&kernel, transient](Engine::CommandBuffer &cb, const RenderGraph &rg) -> void {
                Rhi::CommandEncoder &encoder = cb.GetEncoder();
                const Rhi::DeviceBuffer *output = rg.GetInternalBufferResource(transient);
                if (output == nullptr) {
                    std::cerr << "RenderGraph transient buffer test FAILED: the dispatch could not resolve its "
                                 "transient buffer."
                              << std::endl;
                    return;
                }
                kernel.Dispatch(
                    encoder, {{"Output", Rhi::ComputeKernelResource::Buffer(*output)}}, ELEMENT_COUNT / 16, 1, 1
                );
            })
            .Get()
    );

    rgb.AddPass(
        RenderGraphPassBuilder{*rsys}
            .SetName("Copy transient buffer out")
            .UseBuffer(transient, {Rhi::MemoryAccessTypeBufferBits::TransferRead})
            .UseBuffer(imported_readback, {Rhi::MemoryAccessTypeBufferBits::TransferWrite})
            .SetAffinity(RenderGraphPassAffinity::Transfer)
            .SetPassFunction([transient, imported_readback](Engine::CommandBuffer &cb, const RenderGraph &rg) -> void {
                Rhi::CommandEncoder &encoder = cb.GetEncoder();
                const Rhi::DeviceBuffer *source = rg.GetInternalBufferResource(transient);
                const Rhi::DeviceBuffer *destination = rg.GetInternalBufferResource(imported_readback);
                if (source == nullptr || destination == nullptr) {
                    std::cerr << "RenderGraph transient buffer test FAILED: the copy could not resolve its buffers."
                              << std::endl;
                    return;
                }
                encoder.CopyBuffer(source->GetBuffer(), destination->GetBuffer(), BUFFER_BYTES);
            })
            .Get()
    );

    auto rg = rgb.BuildRenderGraph();

    // Every handle kind a pass body can hold resolves, and a handle the graph never saw does not.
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
    // The copy's destination is declared on the submission: the window opens with the
    // submission's completion, which the idle wait observes.
    submission.readbacks.push_back(readback->GetAllocation());
    dc.Submit(submission, fence.GetHandle());
    rsys->WaitForIdle();

    const auto *got = reinterpret_cast<const float *>(readback->GetReadbackAddress());
    if (got == nullptr) {
        std::cerr << "RenderGraph transient buffer test FAILED: the readback window is null." << std::endl;
        return 1;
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
