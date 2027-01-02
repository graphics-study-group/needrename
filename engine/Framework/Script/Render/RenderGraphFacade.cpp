#include "RenderGraphFacade.h"

#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/MainClass.h>
#include <Framework/Script/Asset/ScriptAsset.h>
#include <Framework/Script/ScriptBridge.h>
#include <Framework/Script/ScriptSystem.h>
#include <Framework/Tools/ShadowCascadeResources.h>
#include <Framework/World/WorldSystem.h>
#include <Render/Asset/Shader/ShaderAsset.h>
#include <Render/Asset/Shader/ShaderKernel.h>
#include <Render/Pipeline/CommandBuffer.h>
#include <Render/Pipeline/Material/MaterialLibrary.h>
#include <Render/Pipeline/Material/MaterialTemplate.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/RenderGraph/RenderGraphBuilder.h>
#include <Render/Pipeline/RenderGraph/RenderGraphPass.h>
#include <Render/Pipeline/Renderer/Camera.h>
#include <Render/RenderSystem.h>
#include <Render/RenderSystem/CameraManager.h>
#include <Render/RenderSystem/FrameManager.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Render/RenderSystem/RendererManager.h>
#include <Render/RenderSystem/SceneDataManager.h>
#include <Render/Resource/RenderTargetTexture.h>
#include <Render/UserInterface/GUISystem.h>
#include <Rhi/Buffer/ComputeBuffer.h>
#include <Rhi/Device/AllocatorState.h>
#include <Rhi/Device/DeviceContext.h>
#include <Rhi/Pipeline/ComputeKernel.h>
#include <Rhi/Pipeline/ShaderInterface.h>
#include <Rhi/Pipeline/ShaderParameterLayout.h>
#include <Rhi/Pipeline/ShaderResourceBinding.h>

#include <SDL3/SDL.h>

#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine {
    namespace {
        using RenderSystemState::CameraManager;
        using RenderSystemState::RendererManager;
        using RenderSystemState::SceneDataManager;

        constexpr const char *RG_USERDATA_NAME = "Engine.RenderGraphFacade";
        constexpr int RG_USERDATA_TAG = 0;

        /** @brief Add a traceback to a render script error. */
        int FacadeErrorHandler(ScriptCallContext *L) {
            const char *message = L->String(1);
            L->Traceback(message != nullptr ? message : "(non-string error)", 1);
            return 1;
        }

        /** @brief Track a pass's failure state across frames. */
        struct PassRuntime {
            RenderGraphPass declaration{};
            bool graphics_scope{};
            std::unique_ptr<MaterialLibrary> templates{};
            bool disabled{false};
            std::string name{};
        };

        /** @brief Borrow rendering services for one pass callback. */
        struct RecordContext {
            std::shared_ptr<void> lifetime = std::make_shared<int>(0);
            PassRuntime *runtime;
            WorldSystem *world;
            CommandBuffer *command_buffer{nullptr};
            const RenderGraph *graph{nullptr};
            RenderSystem *system{nullptr};
            GUISystem *gui{nullptr};
        };

        void PushCommandTable(ScriptCallContext *L, RecordContext *context);

        /** @brief Collect resources, passes and callback references for one graph build. */
        struct FacadeState {
            std::shared_ptr<void> lifetime = std::make_shared<int>(0);
            WorldSystem &world;
            RenderSystem &system;
            GUISystem *gui{nullptr};
            RenderGraphBuilder builder;
            ScriptCallContext *root{};
            std::weak_ptr<void> vm_lifetime;
            RGTextureHandle present{};
            bool built{false};
            RGBufferHandle model_matrices{};
            bool model_matrices_imported{false};
            std::vector<RGTextureHandle> shadow_handles{};
            bool shadows_imported{false};
            bool shadows_scheduled{};
            std::vector<RGTextureHandle> produced_shadows;
            std::string error{};

            /** @brief Connect the graph builder to the world, renderer and script VM. */
            FacadeState(ScriptCallContext *vm, WorldSystem &owner, RenderSystem &render_system) :
                world(owner), system(render_system), builder(render_system) {
                root = vm;
            }
        };

        /** @brief Read an integer option with a fallback. */
        int FieldInt(ScriptCallContext *L, int index, const char *name, int fallback) {
            L->ReadField(index, name);
            const int value = L->IsNumber(-1) ? static_cast<int>(L->Number(-1)) : fallback;
            L->Pop(1);
            return value;
        }

        /** @brief Read a numeric option with a fallback. */
        double FieldNumber(ScriptCallContext *L, int index, const char *name, double fallback) {
            L->ReadField(index, name);
            const double value = L->IsNumber(-1) ? L->Number(-1) : fallback;
            L->Pop(1);
            return value;
        }

        /** @brief Read a boolean option with a fallback. */
        bool FieldBool(ScriptCallContext *L, int index, const char *name, bool fallback) {
            L->ReadField(index, name);
            const bool value = L->IsBoolean(-1) ? L->Boolean(-1) != 0 : fallback;
            L->Pop(1);
            return value;
        }

        /** @brief Read a string option with a fallback. */
        std::string FieldString(ScriptCallContext *L, int index, const char *name, const char *fallback = "") {
            L->ReadField(index, name);
            std::string value = fallback;
            if (L->IsString(-1)) {
                value = L->String(-1);
            }
            L->Pop(1);
            return value;
        }

        using TargetFormat = RenderTargetTexture::RTTFormat;
        constexpr std::optional<TargetFormat> SelectDepthStencil(auto supports) {
            for (auto candidate : {TargetFormat::D24UNormS8UInt, TargetFormat::D32SFloatS8UInt}) {
                auto format = static_cast<Rhi::ImageFormat>(candidate);
                if (supports(format, Rhi::FormatFeature::SampledImage)
                    && supports(format, Rhi::FormatFeature::DepthStencilAttachment))
                    return candidate;
            }
            return std::nullopt;
        }

        static_assert(!SelectDepthStencil([](auto, auto feature) {
            return feature == Rhi::FormatFeature::SampledImage;
        }));
        static_assert(
            SelectDepthStencil([](auto format, auto) {
                return format == static_cast<Rhi::ImageFormat>(TargetFormat::D32SFloatS8UInt);
            })
            == TargetFormat::D32SFloatS8UInt
        );
        static_assert(SelectDepthStencil([](auto, auto) { return true; }) == TargetFormat::D24UNormS8UInt);

        /** @brief Map a script format name to a render target format. */
        RenderTargetTexture::RenderTargetTextureDesc::RTTFormat RttFormatByName(
            ScriptCallContext *L, RenderSystem &system, const std::string &name
        ) {
            using RTTFormat = RenderTargetTexture::RenderTargetTextureDesc::RTTFormat;
            static const std::unordered_map<std::string, RTTFormat> FORMATS{
                {"R8G8B8A8UNorm", RTTFormat::R8G8B8A8UNorm},
                {"R8G8B8A8SNorm", RTTFormat::R8G8B8A8SNorm},
                {"R11G11B10UFloat", RTTFormat::R11G11B10UFloat},
                {"R32G32B32A32SFloat", RTTFormat::R32G32B32A32SFloat},
                {"D32SFLOAT", RTTFormat::D32SFLOAT},
            };
            const auto it = FORMATS.find(name);
            if (it != FORMATS.end()) return it->second;
            if (name == "Depth24PlusStencil8") {
                const auto &allocator = system.GetAllocatorState();
                auto selected = SelectDepthStencil([&](auto format, auto feature) {
                    return allocator.QueryFormatFeatures(format, feature);
                });
                if (selected) return *selected;
            }
            L->Fail("Unsupported render target format '%s'", name.c_str());
            return {};
        }

        /** @brief Decode the image access requested by a pass. */
        std::optional<Rhi::MemoryAccessTypeImageBits> ImageAccessByName(const std::string &name) {
            using Bits = Rhi::MemoryAccessTypeImageBits;
            static const std::unordered_map<std::string, Bits> ACCESS{
                {"color_attachment_read", Bits::ColorAttachmentRead},
                {"color_attachment_write", Bits::ColorAttachmentWrite},
                {"color_attachment", Bits::ColorAttachmentDefault},
                {"depth_stencil_attachment_read", Bits::DepthStencilAttachmentRead},
                {"depth_stencil_attachment_write", Bits::DepthStencilAttachmentWrite},
                {"depth_stencil_attachment", Bits::DepthStencilAttachmentDefault},
                {"transfer_read", Bits::TransferRead},
                {"transfer_write", Bits::TransferWrite},
                {"shader_sampled", Bits::ShaderSampledRead},
                {"shader_read", Bits::ShaderRandomRead},
                {"shader_write", Bits::ShaderRandomWrite},
                {"shader_random", Bits::ShaderRandomDefault},
            };
            const auto it = ACCESS.find(name);
            if (it == ACCESS.end()) {
                return std::nullopt;
            }
            return it->second;
        }

        /** @brief Decode the buffer access requested by a pass. */
        std::optional<Rhi::MemoryAccessTypeBuffer> BufferAccessByName(const std::string &name) {
            using Bits = Rhi::MemoryAccessTypeBufferBits;
            static const std::unordered_map<std::string, Bits> ACCESS{
                {"shader_read", Bits::ShaderRandomRead},
                {"shader_sampled", Bits::ShaderSampled},
                {"shader_write", Bits::ShaderRandomWrite},
                {"vertex", Bits::VertexRead},
                {"index", Bits::IndexRead},
                {"indirect", Bits::IndirectDrawRead},
                {"transfer_read", Bits::TransferRead},
                {"transfer_write", Bits::TransferWrite},
            };
            const auto it = ACCESS.find(name);
            if (it == ACCESS.end()) {
                return std::nullopt;
            }
            return Rhi::MemoryAccessTypeBuffer{it->second};
        }

        /** @brief Translate a script usage name into buffer usage flags. */
        Rhi::BufferType BufferUsageByName(const std::string &name) {
            using Bits = Rhi::BufferTypeBits;
            if (name == "vertex") {
                return Rhi::BufferType{Bits::Vertex};
            }
            if (name == "index") {
                return Rhi::BufferType{Bits::Index};
            }
            if (name == "storage") {
                return Rhi::BufferType{Bits::ShaderWrite};
            }
            if (name == "indirect") {
                return Rhi::BufferType{Bits::IndirectDrawCommand};
            }
            return Rhi::BufferType{Bits::ShaderReadOnly};
        }

        /** @brief Map a pass affinity name to its render graph setting. */
        RenderGraphPassAffinity AffinityByName(const std::string &name) {
            if (name == "compute") {
                return RenderGraphPassAffinity::Compute;
            }
            if (name == "transfer") {
                return RenderGraphPassAffinity::Transfer;
            }
            if (name == "none") {
                return RenderGraphPassAffinity::None;
            }
            return RenderGraphPassAffinity::Graphics;
        }

        /** @brief Decode the attachment load operation. */
        AttachmentUtils::LoadOperation LoadOpByName(const std::string &name) {
            if (name == "clear") {
                return AttachmentUtils::LoadOperation::Clear;
            }
            if (name == "dontcare") {
                return AttachmentUtils::LoadOperation::DontCare;
            }
            return AttachmentUtils::LoadOperation::Load;
        }

        /** @brief Decode the attachment store operation. */
        AttachmentUtils::StoreOperation StoreOpByName(const std::string &name) {
            return name == "dontcare" ? AttachmentUtils::StoreOperation::DontCare
                                      : AttachmentUtils::StoreOperation::Store;
        }

        /** @brief Retrieve the graph build state bound to this script call. */
        // A retained closure must never dereference a previous frame's stack.
        struct Scope {
            std::weak_ptr<void> lifetime;
            void *address;
        };

        template <class T>
        void PushScope(ScriptCallContext *vm, T *context) {
            void *storage = vm->Allocate(sizeof(Scope), [](void *data) { static_cast<Scope *>(data)->~Scope(); });
            new (storage) Scope{context->lifetime, context};
        }

        template <class T>
        T *ResolveScope(ScriptCallContext *vm) {
            auto *scope = static_cast<Scope *>(vm->Data(ScriptCallContext::Capture(1)));
            if (scope->lifetime.expired()) vm->Fail("expired render context");
            return static_cast<T *>(scope->address);
        }

        FacadeState *GetFacade(ScriptCallContext *L) {
            return ResolveScope<FacadeState>(L);
        }

        /** @brief Expose a graph resource handle to Luau. */
        void PushHandle(ScriptCallContext *L, int32_t handle) {
            L->PushNumber(static_cast<double>(handle));
        }

        /** @brief Read a graph resource handle from a script argument. */
        int32_t HandleArgument(ScriptCallContext *L, int index) {
            return static_cast<int32_t>(L->RequireNumber(index));
        }

        /** @brief Declare a graph texture from its script descriptor. */
        int CreateTexture(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            const int desc_index = 2;

            RenderTargetTexture::RenderTargetTextureDesc desc{};
            desc.dimensions = static_cast<uint32_t>(FieldInt(L, desc_index, "dimensions", 2));
            desc.width = static_cast<uint32_t>(FieldInt(L, desc_index, "width", 1));
            desc.height = static_cast<uint32_t>(FieldInt(L, desc_index, "height", 1));
            desc.depth = static_cast<uint32_t>(FieldInt(L, desc_index, "depth", 1));
            desc.mipmap_levels = static_cast<uint32_t>(FieldInt(L, desc_index, "mipmaps", 1));
            desc.array_layers = static_cast<uint32_t>(FieldInt(L, desc_index, "layers", 1));
            desc.multisample = static_cast<uint32_t>(FieldInt(L, desc_index, "multisample", 1));
            desc.is_cube_map = FieldBool(L, desc_index, "cube", false);
            desc.format = RttFormatByName(L, state->system, FieldString(L, desc_index, "format", "R8G8B8A8UNorm"));
            const std::string name = FieldString(L, desc_index, "name", "Script Texture");

            const bool resizable = FieldBool(L, desc_index, "resizable", false);
            RGTextureHandle handle{};
            if (resizable) {
                handle = state->builder.RequestResizableRenderTargetTexture(
                    desc,
                    Rhi::Texture::SamplerDesc{},
                    static_cast<float>(FieldNumber(L, desc_index, "scale_x", 1.0)),
                    static_cast<float>(FieldNumber(L, desc_index, "scale_y", 1.0)),
                    name
                );
            } else {
                handle = state->builder.RequestRenderTargetTexture(desc, Rhi::Texture::SamplerDesc{}, name);
            }
            PushHandle(L, static_cast<int32_t>(handle));
            return 1;
        }

        /** @brief Declare a graph buffer from its script descriptor. */
        int CreateBuffer(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            const std::string usage = L->RequireString(2);
            const size_t size = static_cast<size_t>(L->RequireNumber(3));
            const char *name = L->IsString(4) ? L->String(4) : "";
            const RGBufferHandle handle = state->builder.RequestBuffer(BufferUsageByName(usage), size, name);
            PushHandle(L, static_cast<int32_t>(handle));
            return 1;
        }

        /** @brief Share the renderer's model matrices with graph passes. */
        int ImportModelMatrices(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            if (!state->model_matrices_imported) {
                state->model_matrices = state->builder.ImportExternalResource(
                    state->system.GetSceneDataManager().GetModelMatricesBuffer(),
                    Rhi::MemoryAccessTypeBuffer(Rhi::MemoryAccessTypeBufferBits::ShaderRandomWrite)
                );
                state->model_matrices_imported = true;
            }
            PushHandle(L, static_cast<int32_t>(state->model_matrices));
            return 1;
        }

        /** @brief Expose a shadow cascade as a graph texture. */
        int ImportShadowCascade(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            // Reserve each cascade slot so lights can change between frames.
            if (!state->shadows_imported) {
                auto &scene_data = state->system.GetSceneDataManager();
                for (uint32_t slot = 0; slot < SceneDataManager::MAX_SHADOW_CASTING_LIGHTS; slot++) {
                    state->shadow_handles.push_back(
                        state->builder.ImportExternalResource(scene_data.GetShadowMapTexture(slot))
                    );
                }
                state->shadows_imported = true;
            }
            const int slot = static_cast<int>(L->RequireNumber(2));
            if (slot < 0 || static_cast<size_t>(slot) >= state->shadow_handles.size()) {
                L->Fail("shadow cascade slot %d is out of range", slot);
            }
            PushHandle(L, static_cast<int32_t>(state->shadow_handles[static_cast<size_t>(slot)]));
            return 1;
        }

        /** @brief Add the renderer's shadow passes to the graph. */
        template <bool Points>
        int AddShadowPasses(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            const bool add_passes = L->IsBoolean(2) ? L->Boolean(2) != 0 : true;
            const bool add_draws = L->IsBoolean(3) ? L->Boolean(3) != 0 : true;
            if (state->shadows_scheduled) L->Fail("Shadow producers already scheduled in this graph");
            if (Points && !state->model_matrices_imported)
                L->Fail("ImportModelMatrices must precede AddSceneShadowPasses");
            std::vector<RGTextureHandle> handles;
            if (add_passes) {
                handles = AddSceneShadowPasses(
                    state->builder, state->system, state->model_matrices, true, add_draws, state->shadow_handles, Points
                );
                state->shadows_scheduled = true;
                state->produced_shadows = handles;
                state->shadow_handles.assign(
                    handles.begin(), handles.begin() + SceneDataManager::MAX_SHADOW_CASTING_LIGHTS
                );
                state->shadows_imported = true;
            } else if (!Points) {
                if (!state->shadows_imported) {
                    state->shadow_handles =
                        AddShadowCascadePasses(state->builder, state->system, state->model_matrices, false, false);
                    state->shadows_imported = true;
                }
                handles = state->shadow_handles;
            }
            L->CreateTable(static_cast<int>(handles.size()), 0);
            for (size_t i = 0; i < handles.size(); i++) {
                L->PushNumber(static_cast<double>(static_cast<int32_t>(handles[i])));
                L->WriteIndex(-2, static_cast<int>(i) + 1);
            }
            return 1;
        }

        /** @brief Register a pass with its resource dependencies and recording callback. */
        int AddPass(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            if (!L->IsTable(2)) {
                L->Fail("AddPass expects a pass table");
            }
            const int spec = 2;

            RenderGraphPassBuilder pass_builder{state->system};
            const std::string name = FieldString(L, spec, "name", "Script Pass");
            pass_builder.SetName(name);
            pass_builder.SetAffinity(AffinityByName(FieldString(L, spec, "affinity", "graphics")));

            L->ReadField(spec, "images");
            if (L->IsTable(-1)) {
                const int images = L->Top();
                const int count = static_cast<int>(L->Length(images));
                for (int i = 1; i <= count; i++) {
                    L->ReadIndex(images, i);
                    if (L->IsTable(-1)) {
                        L->ReadIndex(-1, 1);
                        const int32_t handle = static_cast<int32_t>(L->Number(-1));
                        L->Pop(1);
                        L->ReadIndex(-1, 2);
                        const std::string access = L->IsString(-1) ? L->String(-1) : "";
                        L->Pop(1);

                        const auto bits = ImageAccessByName(access);
                        if (!bits.has_value()) {
                            L->Fail("unknown image access '%s' on pass '%s'", access.c_str(), name.c_str());
                        }
                        pass_builder.UseImage(static_cast<RGTextureHandle>(handle), *bits);
                    }
                    L->Pop(1);
                }
            }
            L->Pop(1);

            L->ReadField(spec, "buffers");
            if (L->IsTable(-1)) {
                const int buffers = L->Top();
                const int count = static_cast<int>(L->Length(buffers));
                for (int i = 1; i <= count; i++) {
                    L->ReadIndex(buffers, i);
                    if (L->IsTable(-1)) {
                        L->ReadIndex(-1, 1);
                        const int32_t handle = static_cast<int32_t>(L->Number(-1));
                        L->Pop(1);
                        L->ReadIndex(-1, 2);
                        const std::string access = L->IsString(-1) ? L->String(-1) : "";
                        L->Pop(1);

                        const auto access_bits = BufferAccessByName(access);
                        if (!access_bits.has_value()) {
                            L->Fail("unknown buffer access '%s' on pass '%s'", access.c_str(), name.c_str());
                        }
                        pass_builder.UseBuffer(static_cast<RGBufferHandle>(handle), *access_bits);
                    }
                    L->Pop(1);
                }
            }
            L->Pop(1);

            L->ReadField(spec, "color_attachments");
            if (L->IsTable(-1)) {
                const int attachments = L->Top();
                const int count = static_cast<int>(L->Length(attachments));
                for (int i = 1; i <= count; i++) {
                    L->ReadIndex(attachments, i);
                    if (L->IsTable(-1)) {
                        const int attachment = L->Top();
                        RGAttachmentDesc2 desc{};
                        desc.rt_handle = static_cast<RGTextureHandle>(FieldInt(L, attachment, "handle", 0));
                        desc.load_op = LoadOpByName(FieldString(L, attachment, "load", "load"));
                        desc.store_op = StoreOpByName(FieldString(L, attachment, "store", "store"));

                        L->ReadField(attachment, "clear");
                        if (L->IsTable(-1)) {
                            AttachmentUtils::ColorClearValue clear{};
                            clear.r = static_cast<float>(FieldNumber(L, -1, "r", 0.0));
                            clear.g = static_cast<float>(FieldNumber(L, -1, "g", 0.0));
                            clear.b = static_cast<float>(FieldNumber(L, -1, "b", 0.0));
                            clear.a = static_cast<float>(FieldNumber(L, -1, "a", 1.0));
                            desc.clear_value = clear;
                        }
                        L->Pop(1);

                        pass_builder.AppendColorAttachment(desc);
                    }
                    L->Pop(1);
                }
            }
            L->Pop(1);

            L->ReadField(spec, "depth_attachment");
            if (L->IsTable(-1)) {
                const int depth = L->Top();
                RGAttachmentDesc2 desc{};
                desc.rt_handle = static_cast<RGTextureHandle>(FieldInt(L, depth, "handle", 0));
                desc.load_op = LoadOpByName(FieldString(L, depth, "load", "load"));
                desc.store_op = StoreOpByName(FieldString(L, depth, "store", "store"));

                auto &ops = desc.aspects;
                ops.depth_read_only = FieldBool(L, depth, "depth_read_only", false);
                ops.stencil_read_only = FieldBool(L, depth, "stencil_read_only", false);
                auto stencil_load = FieldString(L, depth, "stencil_load", "");
                ops.stencil = ops.stencil_read_only || !stencil_load.empty();
                if (!stencil_load.empty()) ops.stencil_load = LoadOpByName(stencil_load);
                ops.stencil_store = StoreOpByName(FieldString(L, depth, "stencil_store", "store"));
                L->ReadField(depth, "clear");
                if (L->IsTable(-1)) {
                    AttachmentUtils::DepthClearValue clear{};
                    clear.depth = static_cast<float>(FieldNumber(L, -1, "depth", 1.0));
                    clear.stencil = static_cast<uint32_t>(FieldInt(L, -1, "stencil", 0));
                    desc.clear_value = clear;
                }
                L->Pop(1);

                pass_builder.SetDepthStencilAttachment(desc);
            }
            L->Pop(1);

            // The graph retains the callback and its failure state across frames.
            L->ReadField(spec, "execute");
            if (L->IsFunction(-1)) {
                L->Copy(-1);
                ScriptFunction execute(*state->root, state->vm_lifetime, L->Reference(-1));
                L->Pop(1);

                auto *world = &state->world;
                ScriptCallContext *vm = state->root;
                RenderSystem *system = &state->system;
                GUISystem *gui = state->gui;
                auto runtime = std::make_shared<PassRuntime>();
                runtime->name = name;
                runtime->declaration = pass_builder.Get();
                uint32_t shadow_mask = 0;
                for (size_t i = 0; i < state->produced_shadows.size(); ++i) {
                    const auto &images = runtime->declaration.image_access;
                    auto it = images.find(state->produced_shadows[i]);
                    if (it != images.end()
                        && Rhi::MemoryAccessTypeImage{it->second}.Test(
                            Rhi::MemoryAccessTypeImageBits::ShaderSampledRead
                        ))
                        shadow_mask |= i < SceneDataManager::MAX_SHADOW_CASTING_LIGHTS ? 1u : 2u;
                }
                runtime->graphics_scope = FieldBool(L, spec, "render_pass", false)
                                          && runtime->declaration.affinity == RenderGraphPassAffinity::Graphics;
                const auto lifetime = state->vm_lifetime;

                pass_builder.SetPassFunction(
                    [vm, world, execute, system, gui, runtime, lifetime, shadow_mask](
                        CommandBuffer &cb, const RenderGraph &rg
                    ) {
                        if (lifetime.expired() || runtime->disabled) {
                            return;
                        }

                        const int base = vm->Top();
                        vm->PushCallback(FacadeErrorHandler, "Engine.PipelineErrorHandler");
                        execute.Push(*vm);
                        if (!vm->IsFunction(-1)) {
                            vm->Restore(base);
                            return;
                        }

                        RecordContext context{std::make_shared<int>(0), runtime.get(), world, &cb, &rg, system, gui};
                        PushCommandTable(vm, &context);

                        auto old_mask = cb.GetShadowMask();
                        cb.SetShadowMask(shadow_mask);
                        const int status = vm->ProtectedCall(1, 0, base + 1);
                        cb.SetShadowMask(old_mask);
                        if (status != 0) {
                            const char *message = vm->String(-1);
                            SDL_LogError(
                                SDL_LOG_CATEGORY_RENDER,
                                "[script pipeline] pass '%s' failed and is disabled: %s",
                                runtime->name.c_str(),
                                message != nullptr ? message : "(no message)"
                            );
                            runtime->disabled = true;
                        }
                        vm->Restore(base);
                    }
                );
            }
            L->Pop(1);

            if (FieldBool(L, spec, "render_pass", false)) {
                pass_builder.WrapRenderPass();
            }

            state->builder.AddPass(pass_builder.Get());
            return 0;
        }

        /** @brief Select the graph output for presentation. */
        int BuildGraph(ScriptCallContext *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                L->Fail("render graph facade expected");
            }
            const int32_t present = HandleArgument(L, 2);
            if (present == 0) {
                L->Fail("Build(present) needs the texture the frame is presented from");
            }
            state->present = static_cast<RGTextureHandle>(present);
            state->built = true;
            return 0;
        }

        /** @brief Retrieve the recording context for the active pass. */
        RecordContext *GetRecordContext(ScriptCallContext *L) {
            return ResolveScope<RecordContext>(L);
        }

        /** @brief Resolve the current render area, including resized offscreen targets. */
        Rhi::Extent2D RenderExtent(const RecordContext &context) {
            const auto &pass = context.runtime->declaration;
            Rhi::Extent2D result{UINT32_MAX, UINT32_MAX};
            auto include = [&](RGTextureHandle h) {
                if (auto *target = context.graph->GetInternalTextureResource(h)) {
                    const auto &desc = target->GetTextureDescription();
                    result.width = std::min(result.width, desc.width);
                    result.height = std::min(result.height, desc.height);
                }
            };
            for (auto &color : pass.color_attachments) include(color.rt_handle);
            include(pass.depth_attachment.rt_handle);
            return result.width == UINT32_MAX ? context.system->GetPresentProvider().GetExtent() : result;
        }

        /** @brief Set the viewport for subsequent draw commands. */
        int CommandSetViewport(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const Rhi::Extent2D extent = RenderExtent(*context);
            context->command_buffer->SetupViewport(
                static_cast<float>(extent.width),
                static_cast<float>(extent.height),
                Rhi::Rect2D{Rhi::Offset2D{0, 0}, extent}
            );
            return 0;
        }

        /** @brief Bind the active camera for rendering. */
        int CommandUseActiveCamera(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            auto &world = *context->world;
            if (auto camera = world.GetActiveCamera()) {
                context->system->GetCameraManager().SetActiveCameraIndex(camera->m_display_id);
                L->PushBoolean(1);
                return 1;
            }
            L->PushBoolean(0);
            return 1;
        }

        /** @brief Draw the sorted renderers using the requested pass tag. */
        int CommandDrawRenderers(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const char *tag = L->RequireString(2);
            const Rhi::Extent2D extent = RenderExtent(*context);
            const RendererManager::RendererList renderers =
                context->system->GetRendererManager().FilterAndSortRenderers({});
            context->command_buffer->DrawRenderers(
                tag, renderers, context->system->GetCameraManager().GetActiveCameraIndex(), extent
            );
            return 0;
        }

        /** @brief Draw the mesh at the requested renderer index. */
        int CommandDrawMesh(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const char *tag = L->RequireString(2);
            const int index = static_cast<int>(L->RequireNumber(3));
            const Rhi::Extent2D extent = RenderExtent(*context);
            RendererManager::RendererList renderers = context->system->GetRendererManager().FilterAndSortRenderers({});
            if (index < 0 || static_cast<size_t>(index) >= renderers.size()) {
                return 0;
            }
            const RendererManager::RendererList single{renderers[static_cast<size_t>(index)]};
            context->command_buffer->DrawRenderers(
                tag, single, context->system->GetCameraManager().GetActiveCameraIndex(), extent
            );
            return 0;
        }

        /** @brief Record the skybox draw. */
        int CommandSkybox(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const Rhi::Extent2D extent = RenderExtent(*context);
            context->system->GetSceneDataManager().DrawSkybox(
                *context->command_buffer,
                context->system->GetFrameManager().GetFrameInFlight(),
                context->system->GetCameraManager().GetPVMatForSkybox(),
                extent
            );
            return 0;
        }

        /** @brief Record the GUI draw. */
        int CommandGUIDraw(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            if (context->gui != nullptr) {
                context->gui->DrawGUI(context->command_buffer->GetEncoder());
            }
            return 0;
        }

        /** @brief Copy color between graph textures. */
        int CommandBlitColor(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const int32_t source = HandleArgument(L, 2);
            const int32_t destination = HandleArgument(L, 3);
            RenderTargetTexture *source_texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(source));
            RenderTargetTexture *destination_texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(destination));
            if (source_texture == nullptr || destination_texture == nullptr) {
                L->Fail("BlitColor: a handle does not name a texture of this graph");
            }
            context->command_buffer->BlitColorImage(*source_texture, *destination_texture);
            return 0;
        }

        /** @brief Report the dimensions of a graph texture. */
        int CommandTextureExtent(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const int32_t handle = HandleArgument(L, 2);
            RenderTargetTexture *texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(handle));
            if (texture == nullptr) {
                L->Fail("TextureExtent: handle %d is not a texture of this graph", handle);
            }
            const auto &description = texture->GetTextureDescription();
            L->PushNumber(static_cast<double>(description.width));
            L->PushNumber(static_cast<double>(description.height));
            return 2;
        }

        struct Input {
            RenderTargetTexture *texture{};
            const Rhi::DeviceBuffer *buffer{};
            int32_t handle{};
        };

        std::unordered_map<std::string, Input> ReadInputs(
            ScriptCallContext *L, const RecordContext &context, int table
        ) {
            std::unordered_map<std::string, Input> result;
            L->PushNil();
            while (L->Next(table) != 0) {
                if (L->Type(-2) != ScriptCallContext::Kind::String || !L->IsTable(-1))
                    L->Fail("Expected named resources");
                std::string name{L->String(-2)};
                auto &input = result[name];
                auto image = FieldInt(L, L->Top(), "image", 0);
                auto buffer = FieldInt(L, L->Top(), "buffer", 0);
                if ((image != 0) == (buffer != 0)) L->Fail("Expected one image or buffer for '%s'", name.c_str());
                input.handle = static_cast<int32_t>(image ? image : buffer);
                if (image)
                    input.texture = context.graph->GetInternalTextureResource(static_cast<RGTextureHandle>(image));
                else input.buffer = context.graph->GetInternalBufferResource(static_cast<RGBufferHandle>(buffer));
                if (!input.texture && !input.buffer) L->Fail("Invalid graph handle for '%s'", name.c_str());
                L->Pop(1);
            }
            return result;
        }

        void DrawFullscreen(
            RecordContext &context, const std::string &path, std::unordered_map<std::string, Input> inputs
        ) {
            auto &system = *context.system;
            auto &runtime = *context.runtime;
            auto &cmd = *context.command_buffer;
            auto &encoder = cmd.GetEncoder();
            auto *database = GetAssetRuntime().asset_database;
            if (!database || !database->GetGUID(AssetPath{path}).has_value())
                throw std::invalid_argument("Unknown template");
            if (!runtime.templates) runtime.templates = std::make_unique<MaterialLibrary>(system);
            auto &tpl = runtime.templates->ResolveFullscreen(
                path, database->GetNewAssetRef(AssetPath{path}), cmd.GetRenderingInfo()
            );
            auto &layout = tpl.GetReflectedShaderInfo();
            Rhi::ShaderResourceBinding resources(system.GetDeviceContext().GetDescriptorArena());
            const auto &pass = runtime.declaration;
            std::vector<uint32_t> offsets;
            for (auto &slot : layout.interfaces) {
                if (slot->layout_set != 2) continue;
                auto it = inputs.find(slot->name);
                if (it == inputs.end()) throw std::invalid_argument("Missing input " + slot->name);
                auto &input = it->second;
                if (auto *image = dynamic_cast<const Rhi::SPInterfaceOpaqueImage *>(slot.get())) {
                    auto use = pass.image_access.find(static_cast<RGTextureHandle>(input.handle));
                    if (!input.texture || use == pass.image_access.end()
                        || !Rhi::MemoryAccessTypeImage{use->second}.Test(
                            Rhi::MemoryAccessTypeImageBits::ShaderSampledRead
                        ))
                        throw std::invalid_argument("Expected declared sampled image " + slot->name);
                    Rhi::TextureSubresourceRange range{};
                    const auto &texture = input.texture->GetTextureDescription();
                    using Flag = Rhi::SPInterfaceOpaqueImage::ImageFlagBits;
                    if (image->flags.Test(Flag::Arrayed) != (texture.array_layers > 1 && !texture.is_cube_map)
                        || image->flags.Test(Flag::CubeMap) != texture.is_cube_map
                        || image->flags.Test(Flag::d3D) != (texture.dimensions == 3)
                        || image->flags.Test(Flag::d1D) != (texture.dimensions == 1))
                        throw std::invalid_argument("Texture shape mismatch for " + slot->name);
                    auto format = texture.format;
                    range.depth_only = Rhi::HasStencilAspect(format);
                    if (Rhi::HasDepthAspect(format)
                        && image->flags.Test(Rhi::SPInterfaceOpaqueImage::ImageFlagBits::HasSampler))
                        throw std::invalid_argument("Use samplerless raw depth for " + slot->name);
                    resources.BindTexture(slot->name, *input.texture, range);
                } else if (auto *buffer = dynamic_cast<const Rhi::SPInterfaceBuffer *>(slot.get())) {
                    auto use = pass.buffer_access.find(static_cast<RGBufferHandle>(input.handle));
                    const bool uniform = buffer->type == Rhi::SPInterfaceBuffer::Type::UniformBuffer;
                    if (!input.buffer || use == pass.buffer_access.end()
                        || !use->second.Test(Rhi::MemoryAccessTypeBufferBits::ShaderRandomRead)
                        || !input.buffer->GetType().Test(
                            uniform ? Rhi::BufferTypeBits::ShaderReadOnly : Rhi::BufferTypeBits::ShaderWrite
                        )
                        || (!uniform && !buffer->read_only))
                        throw std::invalid_argument("Expected declared read-only buffer " + slot->name);
                    if (uniform) offsets.push_back(0);
                    resources.BindBuffer(slot->name, *input.buffer, 0, input.buffer->GetSize());
                } else throw std::invalid_argument("Unsupported fullscreen input " + slot->name);
                inputs.erase(it);
            }
            if (!inputs.empty()) throw std::invalid_argument("Unknown input " + inputs.begin()->first);
            auto pipeline_layout = tpl.GetPipelineLayout();
            auto frame = system.GetFrameManager().GetFrameInFlight();
            encoder.BindGraphicsPipeline(tpl.GetPipeline(), pipeline_layout, tpl.GetDepthStencilState());
            encoder.BindGraphicsDescriptorSet(
                0, system.GetSceneDataManager().GetLightDescriptorSet(frame, cmd.GetShadowMask()), pipeline_layout
            );
            encoder.BindGraphicsDescriptorSet(1, system.GetCameraManager().GetDescriptorSet(frame), pipeline_layout);
            if (tpl.HasMaterialData()) {
                auto set = resources.GetDescriptorSet(2, tpl.GetDescriptorSetLayoutRef(), layout, true, false);
                encoder.BindGraphicsDescriptorSet(2, set, pipeline_layout, offsets);
            }
            auto extent = RenderExtent(context);
            cmd.SetupViewport(
                static_cast<float>(extent.width), static_cast<float>(extent.height), Rhi::Rect2D{{0, 0}, extent}
            );
            struct {
                glm::mat4 model;
                int32_t camera;
                int32_t index;
            } constants{
                glm::mat4{1.0f},
                context.world->GetActiveCamera()
                    ? static_cast<int32_t>(system.GetCameraManager().GetActiveCameraIndex())
                    : 0,
                -1
            };
            encoder.PushConstants(std::as_bytes(std::span{&constants, 1}));
            encoder.Draw(3, 1, 0, 0);
        }

        int CommandDrawFullscreen(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const char *path = L->RequireString(2);
            if (!context->runtime->graphics_scope || !L->IsTable(3))
                L->Fail("DrawFullscreen needs a graphics scope and resource table");
            try {
                DrawFullscreen(*context, path, ReadInputs(L, *context, 3));
            } catch (const std::exception &e) {
                L->Fail("DrawFullscreen '%s' in '%s': %s", path, context->runtime->name.c_str(), e.what());
            }
            return 0;
        }

        /** @brief Dispatch a compute shader with script-defined resource bindings. */
        int CommandDispatch(ScriptCallContext *L) {
            auto *context = GetRecordContext(L);
            const char *shader_path = L->RequireString(2);
            if (!L->IsTable(3)) {
                L->Fail("Dispatch expects a resource table");
            }
            const int resources_index = 3;
            const int gx = static_cast<int>(L->RequireNumber(4));
            const int gy = static_cast<int>(L->OptionalNumber(5, 1.0));
            const int gz = static_cast<int>(L->OptionalNumber(6, 1.0));

            auto &asset_runtime = GetAssetRuntime();
            Asset *asset = nullptr;
            const auto &asset_database = asset_runtime.asset_database;
            if (asset_runtime.asset_manager == nullptr || asset_database == nullptr) {
                L->Fail("Dispatch: no asset runtime");
            }
            const AssetPath path{shader_path};
            const std::optional<GUID> guid = asset_database->GetGUID(path);
            if (!guid.has_value()) {
                L->Fail("Dispatch: shader asset '%s' is not registered", shader_path);
            }
            asset = asset_runtime.asset_manager->LoadAssetImmediately(*guid);
            auto *shader = dynamic_cast<ShaderAsset *>(asset);
            if (shader == nullptr) {
                L->Fail("Dispatch: '%s' is not a shader asset", shader_path);
            }
            Rhi::ComputeKernel &kernel = RequestComputeKernel(context->system->GetDeviceContext(), *shader);

            std::vector<std::pair<std::string, Rhi::ComputeKernelResource>> bindings{};
            for (const auto &[name, input] : ReadInputs(L, *context, resources_index)) {
                if (input.texture) bindings.emplace_back(name, Rhi::ComputeKernelResource::Image(*input.texture));
                else bindings.emplace_back(name, Rhi::ComputeKernelResource{*input.buffer});
            }

            // Binding names must outlive the string views passed to Dispatch.
            std::vector<std::pair<std::string_view, Rhi::ComputeKernelResource>> views{};
            views.reserve(bindings.size());
            for (const auto &[name, resource] : bindings) {
                views.emplace_back(name, resource);
            }
            kernel.Dispatch(context->command_buffer->GetEncoder(), views, gx, gy, gz);
            return 0;
        }

        /** @brief Expose the commands available during pass recording. */
        void PushCommandTable(ScriptCallContext *L, RecordContext *context) {
            L->CreateTable(0, 8);
            const int table = L->Top();

            auto add = [L, table, context](const char *name, ScriptCallContext::Callback function) {
                PushScope(L, context);
                L->PushCallback(function, name, 1);
                L->WriteField(table, name);
            };
            add("SetViewport", CommandSetViewport);
            add("UseActiveCamera", CommandUseActiveCamera);
            add("DrawRenderers", CommandDrawRenderers);
            add("DrawMesh", CommandDrawMesh);
            add("Skybox", CommandSkybox);
            add("GUIDraw", CommandGUIDraw);
            add("BlitColor", CommandBlitColor);
            add("DrawFullscreen", CommandDrawFullscreen);
            add("Dispatch", CommandDispatch);
            add("TextureExtent", CommandTextureExtent);
        }

        /** @brief Expose resource and pass declarations to the pipeline script. */
        void PushFacadeTable(ScriptCallContext *L, FacadeState *state) {
            L->NewTable();
            const int table = L->Top();
            auto add = [L, table, state](const char *name, ScriptCallContext::Callback function) {
                PushScope(L, state);
                L->PushCallback(function, name, 1);
                L->WriteField(table, name);
            };
            add("CreateTexture", CreateTexture);
            add("CreateBuffer", CreateBuffer);
            add("ImportModelMatrices", ImportModelMatrices);
            add("ImportShadowCascade", ImportShadowCascade);
            add("AddShadowCascadePasses", AddShadowPasses<false>);
            add("AddSceneShadowPasses", AddShadowPasses<true>);
            add("AddPass", AddPass);
            add("Build", BuildGraph);
        }
    } // namespace

    /** @brief Run the pipeline asset and compile its graph for rendering. */
    std::unique_ptr<RenderGraph> RenderPipelineScript::BuildFromAsset(
        ScriptEnvironment &bindings,
        WorldSystem &world,
        RenderSystem &system,
        ScriptAsset &asset,
        GUISystem *gui_overlay,
        RGTextureHandle &present_handle,
        std::string &error,
        const PipelineScriptOptions &options
    ) {
        error.clear();
        present_handle = RGTextureHandle{};

        ScriptCallContext *L = bindings.Context();
        const int base = L->Top();

        if (!bindings.PushAssetClass(asset)) {
            error = "the pipeline script does not compile";
            L->Restore(base);
            return nullptr;
        }
        const int class_index = L->Top();

        L->PushCallback(FacadeErrorHandler, "Engine.PipelineErrorHandler");

        L->ReadField(class_index, "BuildGraph");
        if (!L->IsFunction(-1)) {
            error = "the pipeline script defines no BuildGraph(self, rg)";
            L->Restore(base);
            return nullptr;
        }

        L->NewTable();
        const int instance_index = L->Top();
        L->CreateTable(0, 1);
        L->Copy(class_index);
        L->WriteField(-2, "__index");
        L->SetMetatable(instance_index);
        for (const auto &declaration : bindings.Properties(asset)) {
            ScriptBridge::PushPropertyValue(L, declaration.default_value);
            L->WriteField(instance_index, declaration.name.c_str());
        }

        L->PushNumber(static_cast<double>(options.diagnostic_skip));
        L->WriteField(instance_index, "skip");
        L->NewTable();
        L->PushNumber(options.background_r);
        L->WriteField(-2, "r");
        L->PushNumber(options.background_g);
        L->WriteField(-2, "g");
        L->PushNumber(options.background_b);
        L->WriteField(-2, "b");
        L->PushNumber(1.0);
        L->WriteField(-2, "a");
        L->WriteField(instance_index, "background");
        L->PushBoolean(options.gui_overlay ? 1 : 0);
        L->WriteField(instance_index, "gui_overlay");

        FacadeState state{L, world, system};
        state.vm_lifetime = bindings.Lifetime();
        state.gui = gui_overlay;
        PushFacadeTable(L, &state);

        const int status = L->ProtectedCall(2, 0, base + 2);
        if (status != 0) {
            const char *message = L->String(-1);
            error = message != nullptr ? message : "the pipeline script failed";
            L->Restore(base);
            return nullptr;
        }
        L->Restore(base);

        if (!state.built) {
            error = "the pipeline script did not call rg:Build(present)";
            return nullptr;
        }

        std::unique_ptr<RenderGraph> graph;
        try {
            graph = state.builder.BuildRenderGraph();
        } catch (const std::exception &exception) {
            error = std::string{"the script-built graph did not compile: "} + exception.what();
            return nullptr;
        }
        present_handle = state.present;
        return graph;
    }
} // namespace Engine
