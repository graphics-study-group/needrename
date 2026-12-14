#include "RenderGraphFacade.h"

#include <Asset/AssetDatabase/AssetDatabase.h>
#include <Asset/AssetDatabase/AssetPath.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Framework/MainClass.h>
#include <Framework/Tools/ShadowCascadeResources.h>
#include <Framework/World/WorldSystem.h>
#include <Render/Asset/Shader/ShaderAsset.h>
#include <Render/Asset/Shader/ShaderKernel.h>
#include <Render/Pipeline/CommandBuffer.h>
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
#include <Rhi/Pipeline/ComputeKernel.h>
#include <Script/Asset/ScriptAsset.h>
#include <Script/ScriptBridge.h>
#include <Script/ScriptRuntime.h>

#include <SDL3/SDL.h>

#include "lua.h"
#include "lualib.h"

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

        /// @brief Message handler that appends a traceback to a script error.
        int FacadeErrorHandler(lua_State *L) {
            const char *message = lua_tostring(L, 1);
            luaL_traceback(L, L, message != nullptr ? message : "(non-string error)", 1);
            return 1;
        }

        /**
         * @brief Script-owned registry references, released when the graph dies.
         *
         * A compiled pass holds its Lua callback for as long as the graph is
         * installed. The last pass to be destroyed releases the references, so a
         * graph swap reclaims the callbacks without the engine needing a teardown
         * hook on `RenderGraph`.
         */
        struct LuaRefs {
            lua_State *state{nullptr};
            std::vector<int> refs{};

            ~LuaRefs() {
                // A graph can outlive the VM (teardown order is the host's): the
                // references died with the state, so there is nothing to release.
                auto *runtime = ScriptRuntime::TryGetInstance();
                if (runtime == nullptr || state == nullptr || runtime->GetState() != state) {
                    return;
                }
                for (const int ref : refs) {
                    lua_unref(state, ref);
                }
            }
        };

        /// @brief Per-pass state that outlives one frame.
        struct PassRuntime {
            bool disabled{false};
            std::string name{};
        };

        /// @brief One frame's command-recording context, valid during one pass call.
        struct RecordContext {
            CommandBuffer *command_buffer{nullptr};
            const RenderGraph *graph{nullptr};
            RenderSystem *system{nullptr};
            GUISystem *gui{nullptr};
        };

        /// @brief Create the command-recording table for one pass call.
        void PushCommandTable(lua_State *L, RecordContext *context);

        /// @brief State of one pipeline build.
        struct FacadeState {
            RenderSystem &system;
            GUISystem *gui{nullptr};
            RenderGraphBuilder builder;
            std::shared_ptr<LuaRefs> refs{std::make_shared<LuaRefs>()};
            RGTextureHandle present{};
            bool built{false};
            RGBufferHandle model_matrices{};
            bool model_matrices_imported{false};
            std::vector<RGTextureHandle> shadow_handles{};
            bool shadows_imported{false};
            std::string error{};

            explicit FacadeState(RenderSystem &render_system) : system(render_system), builder(render_system) {
                refs->state =
                    ScriptRuntime::TryGetInstance() != nullptr ? ScriptRuntime::GetInstance().GetState() : nullptr;
            }
        };

        // --- Lua value helpers --------------------------------------------

        int FieldInt(lua_State *L, int index, const char *name, int fallback) {
            lua_getfield(L, index, name);
            const int value = lua_isnumber(L, -1) ? static_cast<int>(lua_tonumber(L, -1)) : fallback;
            lua_pop(L, 1);
            return value;
        }

        double FieldNumber(lua_State *L, int index, const char *name, double fallback) {
            lua_getfield(L, index, name);
            const double value = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : fallback;
            lua_pop(L, 1);
            return value;
        }

        bool FieldBool(lua_State *L, int index, const char *name, bool fallback) {
            lua_getfield(L, index, name);
            const bool value = lua_isboolean(L, -1) ? lua_toboolean(L, -1) != 0 : fallback;
            lua_pop(L, 1);
            return value;
        }

        std::string FieldString(lua_State *L, int index, const char *name, const char *fallback = "") {
            lua_getfield(L, index, name);
            std::string value = fallback;
            if (lua_isstring(L, -1)) {
                value = lua_tostring(L, -1);
            }
            lua_pop(L, 1);
            return value;
        }

        // --- name mappings -------------------------------------------------

        RenderTargetTexture::RenderTargetTextureDesc::RTTFormat RttFormatByName(const std::string &name) {
            using RTTFormat = RenderTargetTexture::RenderTargetTextureDesc::RTTFormat;
            static const std::unordered_map<std::string, RTTFormat> FORMATS{
                {"R8G8B8A8UNorm", RTTFormat::R8G8B8A8UNorm},
                {"R8G8B8A8SNorm", RTTFormat::R8G8B8A8SNorm},
                {"R11G11B10UFloat", RTTFormat::R11G11B10UFloat},
                {"R32G32B32A32SFloat", RTTFormat::R32G32B32A32SFloat},
                {"D32SFLOAT", RTTFormat::D32SFLOAT},
            };
            const auto it = FORMATS.find(name);
            return it != FORMATS.end() ? it->second : RTTFormat::R8G8B8A8UNorm;
        }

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

        AttachmentUtils::LoadOperation LoadOpByName(const std::string &name) {
            if (name == "clear") {
                return AttachmentUtils::LoadOperation::Clear;
            }
            if (name == "dontcare") {
                return AttachmentUtils::LoadOperation::DontCare;
            }
            return AttachmentUtils::LoadOperation::Load;
        }

        AttachmentUtils::StoreOperation StoreOpByName(const std::string &name) {
            return name == "dontcare" ? AttachmentUtils::StoreOperation::DontCare
                                      : AttachmentUtils::StoreOperation::Store;
        }

        // --- facade state access ------------------------------------------

        /// @brief The build state a facade method carries as its upvalue.
        FacadeState *GetFacade(lua_State *L) {
            return static_cast<FacadeState *>(lua_touserdata(L, lua_upvalueindex(1)));
        }
        void PushHandle(lua_State *L, int32_t handle) {
            lua_pushnumber(L, static_cast<double>(handle));
        }

        int32_t HandleArgument(lua_State *L, int index) {
            return static_cast<int32_t>(luaL_checknumber(L, index));
        }

        // --- builder methods ----------------------------------------------

        int CreateTexture(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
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
            desc.format = RttFormatByName(FieldString(L, desc_index, "format", "R8G8B8A8UNorm"));
            const std::string name = FieldString(L, desc_index, "name", "Script Texture");

            // A window-relative form is a resizable texture: the manager keeps it at
            // the current window size, which is what makes a resize need no rebuild.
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

        int CreateBuffer(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
            }
            const std::string usage = luaL_checkstring(L, 2);
            const size_t size = static_cast<size_t>(luaL_checknumber(L, 3));
            const char *name = lua_isstring(L, 4) ? lua_tostring(L, 4) : "";
            const RGBufferHandle handle = state->builder.RequestBuffer(BufferUsageByName(usage), size, name);
            PushHandle(L, static_cast<int32_t>(handle));
            return 1;
        }

        int ImportModelMatrices(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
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

        int ImportShadowCascade(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
            }
            // Every budgeted slot is imported unconditionally, so a light appearing
            // later needs no graph rebuild.
            if (!state->shadows_imported) {
                auto &scene_data = state->system.GetSceneDataManager();
                for (uint32_t slot = 0; slot < SceneDataManager::MAX_SHADOW_CASTING_LIGHTS; slot++) {
                    state->shadow_handles.push_back(
                        state->builder.ImportExternalResource(scene_data.GetShadowMapTexture(slot))
                    );
                }
                state->shadows_imported = true;
            }
            const int slot = static_cast<int>(luaL_checknumber(L, 2));
            if (slot < 0 || static_cast<size_t>(slot) >= state->shadow_handles.size()) {
                luaL_errorL(L, "shadow cascade slot %d is out of range", slot);
            }
            PushHandle(L, static_cast<int32_t>(state->shadow_handles[static_cast<size_t>(slot)]));
            return 1;
        }

        int AddShadowPasses(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
            }
            // The cascade passes draw with the shadow shader and the light's cascade
            // slot; the facade binds the engine's own helper rather than restating
            // that per-cascade dispatch in script.
            const bool add_passes = lua_isboolean(L, 2) ? lua_toboolean(L, 2) != 0 : true;
            const bool add_draws = lua_isboolean(L, 3) ? lua_toboolean(L, 3) != 0 : true;
            const std::vector<RGTextureHandle> handles =
                AddShadowCascadePasses(state->builder, state->system, state->model_matrices, add_passes, add_draws);

            lua_createtable(L, static_cast<int>(handles.size()), 0);
            for (size_t i = 0; i < handles.size(); i++) {
                lua_pushnumber(L, static_cast<double>(static_cast<int32_t>(handles[i])));
                lua_rawseti(L, -2, static_cast<int>(i) + 1);
            }
            return 1;
        }

        int AddPass(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
            }
            if (!lua_istable(L, 2)) {
                luaL_errorL(L, "AddPass expects a pass table");
            }
            const int spec = 2;

            RenderGraphPassBuilder pass_builder{state->system};
            const std::string name = FieldString(L, spec, "name", "Script Pass");
            pass_builder.SetName(name);
            pass_builder.SetAffinity(AffinityByName(FieldString(L, spec, "affinity", "graphics")));

            // Image accesses: an array of { handle, access } pairs.
            lua_getfield(L, spec, "images");
            if (lua_istable(L, -1)) {
                const int images = lua_gettop(L);
                const int count = static_cast<int>(lua_objlen(L, images));
                for (int i = 1; i <= count; i++) {
                    lua_rawgeti(L, images, i);
                    if (lua_istable(L, -1)) {
                        lua_rawgeti(L, -1, 1);
                        const int32_t handle = static_cast<int32_t>(lua_tonumber(L, -1));
                        lua_pop(L, 1);
                        lua_rawgeti(L, -1, 2);
                        const std::string access = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
                        lua_pop(L, 1);

                        const auto bits = ImageAccessByName(access);
                        if (!bits.has_value()) {
                            luaL_errorL(L, "unknown image access '%s' on pass '%s'", access.c_str(), name.c_str());
                        }
                        pass_builder.UseImage(static_cast<RGTextureHandle>(handle), *bits);
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);

            // Buffer accesses: same shape, buffer access names.
            lua_getfield(L, spec, "buffers");
            if (lua_istable(L, -1)) {
                const int buffers = lua_gettop(L);
                const int count = static_cast<int>(lua_objlen(L, buffers));
                for (int i = 1; i <= count; i++) {
                    lua_rawgeti(L, buffers, i);
                    if (lua_istable(L, -1)) {
                        lua_rawgeti(L, -1, 1);
                        const int32_t handle = static_cast<int32_t>(lua_tonumber(L, -1));
                        lua_pop(L, 1);
                        lua_rawgeti(L, -1, 2);
                        const std::string access = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
                        lua_pop(L, 1);

                        const auto access_bits = BufferAccessByName(access);
                        if (!access_bits.has_value()) {
                            luaL_errorL(L, "unknown buffer access '%s' on pass '%s'", access.c_str(), name.c_str());
                        }
                        pass_builder.UseBuffer(static_cast<RGBufferHandle>(handle), *access_bits);
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);

            // Color attachments: array of { handle, load, store, clear = {r,g,b,a} }.
            lua_getfield(L, spec, "color_attachments");
            if (lua_istable(L, -1)) {
                const int attachments = lua_gettop(L);
                const int count = static_cast<int>(lua_objlen(L, attachments));
                for (int i = 1; i <= count; i++) {
                    lua_rawgeti(L, attachments, i);
                    if (lua_istable(L, -1)) {
                        const int attachment = lua_gettop(L);
                        RGAttachmentDesc2 desc{};
                        desc.rt_handle = static_cast<RGTextureHandle>(FieldInt(L, attachment, "handle", 0));
                        desc.load_op = LoadOpByName(FieldString(L, attachment, "load", "load"));
                        desc.store_op = StoreOpByName(FieldString(L, attachment, "store", "store"));

                        lua_getfield(L, attachment, "clear");
                        if (lua_istable(L, -1)) {
                            AttachmentUtils::ColorClearValue clear{};
                            clear.r = static_cast<float>(FieldNumber(L, -1, "r", 0.0));
                            clear.g = static_cast<float>(FieldNumber(L, -1, "g", 0.0));
                            clear.b = static_cast<float>(FieldNumber(L, -1, "b", 0.0));
                            clear.a = static_cast<float>(FieldNumber(L, -1, "a", 1.0));
                            desc.clear_value = clear;
                        }
                        lua_pop(L, 1);

                        pass_builder.AppendColorAttachment(desc);
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);

            // Depth attachment: { handle, load, store, clear = { depth, stencil } }.
            lua_getfield(L, spec, "depth_attachment");
            if (lua_istable(L, -1)) {
                const int depth = lua_gettop(L);
                RGAttachmentDesc2 desc{};
                desc.rt_handle = static_cast<RGTextureHandle>(FieldInt(L, depth, "handle", 0));
                desc.load_op = LoadOpByName(FieldString(L, depth, "load", "load"));
                desc.store_op = StoreOpByName(FieldString(L, depth, "store", "store"));

                lua_getfield(L, depth, "clear");
                if (lua_istable(L, -1)) {
                    AttachmentUtils::DepthClearValue clear{};
                    clear.depth = static_cast<float>(FieldNumber(L, -1, "depth", 1.0));
                    clear.stencil = static_cast<uint32_t>(FieldInt(L, -1, "stencil", 0));
                    desc.clear_value = clear;
                }
                lua_pop(L, 1);

                pass_builder.SetDepthStencilAttachment(desc);
            }
            lua_pop(L, 1);

            // The execute callback: a Lua closure behind the graph's std::function
            // seam. One boundary call per pass per frame, with the recording commands
            // staying in C++.
            lua_getfield(L, spec, "execute");
            if (lua_isfunction(L, -1)) {
                lua_pushvalue(L, -1);
                const int function_ref = lua_ref(L, -1);
                lua_pop(L, 1);
                state->refs->refs.push_back(function_ref);

                lua_State *vm = L;
                RenderSystem *system = &state->system;
                GUISystem *gui = state->gui;
                auto runtime = std::make_shared<PassRuntime>();
                runtime->name = name;
                std::shared_ptr<LuaRefs> refs = state->refs;

                pass_builder.SetPassFunction(
                    [vm, function_ref, system, gui, runtime, refs](CommandBuffer &cb, const RenderGraph &rg) {
                        if (runtime->disabled) {
                            // Disarmed by an earlier error: the frame keeps whatever
                            // the other passes recorded.
                            return;
                        }

                        const int base = lua_gettop(vm);
                        lua_pushcfunction(vm, FacadeErrorHandler, "Engine.PipelineErrorHandler");
                        lua_getref(vm, function_ref);
                        if (!lua_isfunction(vm, -1)) {
                            lua_settop(vm, base);
                            return;
                        }

                        RecordContext context{&cb, &rg, system, gui};
                        PushCommandTable(vm, &context);

                        const int status = lua_pcall(vm, 1, 0, base + 1);
                        if (status != 0) {
                            const char *message = lua_tostring(vm, -1);
                            SDL_LogError(
                                SDL_LOG_CATEGORY_RENDER,
                                "[script pipeline] pass '%s' failed and is disabled: %s",
                                runtime->name.c_str(),
                                message != nullptr ? message : "(no message)"
                            );
                            runtime->disabled = true;
                        }
                        lua_settop(vm, base);
                    }
                );
            }
            lua_pop(L, 1);

            if (FieldBool(L, spec, "render_pass", false)) {
                pass_builder.WrapRenderPass();
            }

            state->builder.AddPass(pass_builder.Get());
            return 0;
        }

        int BuildGraph(lua_State *L) {
            auto *state = GetFacade(L);
            if (state == nullptr) {
                luaL_errorL(L, "render graph facade expected");
            }
            const int32_t present = HandleArgument(L, 2);
            if (present == 0) {
                luaL_errorL(L, "Build(present) needs the texture the frame is presented from");
            }
            state->present = static_cast<RGTextureHandle>(present);
            state->built = true;
            return 0;
        }

        // --- command-recording methods ------------------------------------

        RecordContext *GetRecordContext(lua_State *L) {
            return static_cast<RecordContext *>(lua_touserdata(L, lua_upvalueindex(1)));
        }

        Rhi::Extent2D PresentExtent(const RecordContext &context) {
            return context.system->GetPresentProvider().GetExtent();
        }

        int CommandSetViewport(lua_State *L) {
            auto *context = GetRecordContext(L);
            const Rhi::Extent2D extent = PresentExtent(*context);
            context->command_buffer->SetupViewport(
                static_cast<float>(extent.width),
                static_cast<float>(extent.height),
                Rhi::Rect2D{Rhi::Offset2D{0, 0}, extent}
            );
            return 0;
        }

        /// @brief Select the world's active camera for the following draws.
        /// @return Whether a camera exists; a pass with none should record nothing.
        int CommandUseActiveCamera(lua_State *L) {
            auto *context = GetRecordContext(L);
            auto world = MainClass::GetInstance()->TryGetSystem<WorldSystem>();
            if (auto camera = world->GetActiveCamera()) {
                context->system->GetCameraManager().SetActiveCameraIndex(camera->m_display_id);
                lua_pushboolean(L, 1);
                return 1;
            }
            lua_pushboolean(L, 0);
            return 1;
        }

        int CommandDrawRenderers(lua_State *L) {
            auto *context = GetRecordContext(L);
            // Command functions are called as methods on the recording table.
            const char *tag = luaL_checkstring(L, 2);
            const Rhi::Extent2D extent = PresentExtent(*context);
            const RendererManager::RendererList renderers =
                context->system->GetRendererManager().FilterAndSortRenderers({});
            context->command_buffer->DrawRenderers(
                tag, renderers, context->system->GetCameraManager().GetActiveCameraIndex(), extent
            );
            return 0;
        }

        int CommandDrawMesh(lua_State *L) {
            // One renderer out of the tag's list: the same draw path as the list
            // form, restricted to a single entry.
            auto *context = GetRecordContext(L);
            const char *tag = luaL_checkstring(L, 2);
            const int index = static_cast<int>(luaL_checknumber(L, 3));
            const Rhi::Extent2D extent = PresentExtent(*context);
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

        int CommandSkybox(lua_State *L) {
            auto *context = GetRecordContext(L);
            const Rhi::Extent2D extent = PresentExtent(*context);
            context->system->GetSceneDataManager().DrawSkybox(
                *context->command_buffer,
                context->system->GetFrameManager().GetFrameInFlight(),
                context->system->GetCameraManager().GetPVMatForSkybox(),
                extent
            );
            return 0;
        }

        int CommandGUIDraw(lua_State *L) {
            auto *context = GetRecordContext(L);
            if (context->gui != nullptr) {
                context->gui->DrawGUI(context->command_buffer->GetEncoder());
            }
            return 0;
        }

        int CommandBlitColor(lua_State *L) {
            auto *context = GetRecordContext(L);
            const int32_t source = HandleArgument(L, 2);
            const int32_t destination = HandleArgument(L, 3);
            RenderTargetTexture *source_texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(source));
            RenderTargetTexture *destination_texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(destination));
            if (source_texture == nullptr || destination_texture == nullptr) {
                luaL_errorL(L, "BlitColor: a handle does not name a texture of this graph");
            }
            context->command_buffer->BlitColorImage(*source_texture, *destination_texture);
            return 0;
        }

        int CommandTextureExtent(lua_State *L) {
            auto *context = GetRecordContext(L);
            const int32_t handle = HandleArgument(L, 2);
            RenderTargetTexture *texture =
                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(handle));
            if (texture == nullptr) {
                luaL_errorL(L, "TextureExtent: handle %d is not a texture of this graph", handle);
            }
            const auto &description = texture->GetTextureDescription();
            lua_pushnumber(L, static_cast<double>(description.width));
            lua_pushnumber(L, static_cast<double>(description.height));
            return 2;
        }

        int CommandDispatch(lua_State *L) {
            auto *context = GetRecordContext(L);
            const char *shader_path = luaL_checkstring(L, 2);
            if (!lua_istable(L, 3)) {
                luaL_errorL(L, "Dispatch expects a resource table");
            }
            const int resources_index = 3;
            const int gx = static_cast<int>(luaL_checknumber(L, 4));
            const int gy = static_cast<int>(luaL_optnumber(L, 5, 1.0));
            const int gz = static_cast<int>(luaL_optnumber(L, 6, 1.0));

            // The kernel is keyed by its shader asset: one kernel per shader on the
            // device, however many passes dispatch it.
            auto &asset_runtime = GetAssetRuntime();
            Asset *asset = nullptr;
            const auto &asset_database = asset_runtime.asset_database;
            if (asset_runtime.asset_manager == nullptr || asset_database == nullptr) {
                luaL_errorL(L, "Dispatch: no asset runtime");
            }
            const AssetPath path{shader_path};
            const std::optional<GUID> guid = asset_database->GetGUID(path);
            if (!guid.has_value()) {
                luaL_errorL(L, "Dispatch: shader asset '%s' is not registered", shader_path);
            }
            asset = asset_runtime.asset_manager->LoadAssetImmediately(*guid);
            auto *shader = dynamic_cast<ShaderAsset *>(asset);
            if (shader == nullptr) {
                luaL_errorL(L, "Dispatch: '%s' is not a shader asset", shader_path);
            }
            Rhi::ComputeKernel &kernel = RequestComputeKernel(context->system->GetDeviceContext(), *shader);

            std::vector<std::pair<std::string, Rhi::ComputeKernelResource>> bindings{};
            lua_pushnil(L);
            while (lua_next(L, resources_index) != 0) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    std::string name{lua_tostring(L, -2)};
                    if (lua_istable(L, -1)) {
                        lua_getfield(L, -1, "image");
                        if (lua_isnumber(L, -1)) {
                            const int32_t handle = static_cast<int32_t>(lua_tonumber(L, -1));
                            lua_pop(L, 1);
                            RenderTargetTexture *texture =
                                context->graph->GetInternalTextureResource(static_cast<RGTextureHandle>(handle));
                            if (texture == nullptr) {
                                luaL_errorL(L, "Dispatch: image handle %d is not in this graph", handle);
                            }
                            bindings.emplace_back(std::move(name), Rhi::ComputeKernelResource::Image(*texture));
                        } else {
                            lua_pop(L, 1);
                            lua_getfield(L, -1, "buffer");
                            const int32_t handle = static_cast<int32_t>(lua_tonumber(L, -1));
                            lua_pop(L, 1);
                            const Rhi::DeviceBuffer *buffer =
                                context->graph->GetInternalBufferResource(static_cast<RGBufferHandle>(handle));
                            if (buffer == nullptr) {
                                luaL_errorL(L, "Dispatch: buffer handle %d is not in this graph", handle);
                            }
                            bindings.emplace_back(std::move(name), Rhi::ComputeKernelResource{*buffer});
                        }
                    }
                }
                lua_pop(L, 1);
            }

            // The kernel takes an initializer_list dictionary; the bindings come
            // from the script, so the list is built over the vector's storage.
            // The bindings come from the script, so the dictionary is built over the
            // caller-owned vector rather than named in source.
            std::vector<std::pair<std::string_view, Rhi::ComputeKernelResource>> views{};
            views.reserve(bindings.size());
            for (const auto &[name, resource] : bindings) {
                views.emplace_back(name, resource);
            }
            kernel.Dispatch(context->command_buffer->GetEncoder(), views, gx, gy, gz);
            return 0;
        }

        /// @brief Create the command-recording table for one pass call.
        void PushCommandTable(lua_State *L, RecordContext *context) {
            lua_createtable(L, 0, 8);
            const int table = lua_gettop(L);

            auto add = [L, table, context](const char *name, lua_CFunction function) {
                lua_pushlightuserdata(L, context);
                lua_pushcclosure(L, function, name, 1);
                lua_setfield(L, table, name);
            };
            add("SetViewport", CommandSetViewport);
            add("UseActiveCamera", CommandUseActiveCamera);
            add("DrawRenderers", CommandDrawRenderers);
            add("DrawMesh", CommandDrawMesh);
            add("Skybox", CommandSkybox);
            add("GUIDraw", CommandGUIDraw);
            add("BlitColor", CommandBlitColor);
            add("Dispatch", CommandDispatch);
            add("TextureExtent", CommandTextureExtent);
        }

        // --- facade table -------------------------------------------------

        /// @brief Create the builder table for one build.
        ///
        /// The methods carry the build state as an upvalue: the table itself is never
        /// stored anywhere, so the state only has to outlive the script's call.
        void PushFacadeTable(lua_State *L, FacadeState *state) {
            lua_newtable(L);
            const int table = lua_gettop(L);
            auto add = [L, table, state](const char *name, lua_CFunction function) {
                lua_pushlightuserdata(L, state);
                lua_pushcclosure(L, function, name, 1);
                lua_setfield(L, table, name);
            };
            add("CreateTexture", CreateTexture);
            add("CreateBuffer", CreateBuffer);
            add("ImportModelMatrices", ImportModelMatrices);
            add("ImportShadowCascade", ImportShadowCascade);
            add("AddShadowCascadePasses", AddShadowPasses);
            add("AddPass", AddPass);
            add("Build", BuildGraph);
        }
    } // namespace

    std::unique_ptr<RenderGraph> RenderPipelineScript::BuildFromAsset(
        RenderSystem &system,
        ScriptAsset &asset,
        GUISystem *gui_overlay,
        RGTextureHandle &present_handle,
        std::string &error,
        const PipelineScriptOptions &options
    ) {
        error.clear();
        present_handle = RGTextureHandle{};

        auto *runtime = ScriptRuntime::TryGetInstance();
        if (runtime == nullptr) {
            error = "the script runtime is not initialized";
            return nullptr;
        }
        lua_State *L = runtime->GetState();
        const int base = lua_gettop(L);

        // The class table is the same one component instantiation uses: a pipeline
        // script is a script asset, not a second script mechanism.
        if (!runtime->PushAssetClass(asset)) {
            error = "the pipeline script does not compile";
            lua_settop(L, base);
            return nullptr;
        }
        const int class_index = lua_gettop(L);

        // A traceback handler sits below the call's values.
        lua_pushcfunction(L, FacadeErrorHandler, "Engine.PipelineErrorHandler");

        lua_getfield(L, class_index, "BuildGraph");
        if (!lua_isfunction(L, -1)) {
            error = "the pipeline script defines no BuildGraph(self, rg)";
            lua_settop(L, base);
            return nullptr;
        }

        // The instance is a plain table inheriting the class: `self` behaves the way
        // it does in a component, with declared property defaults in place.
        lua_newtable(L);
        const int instance_index = lua_gettop(L);
        lua_createtable(L, 0, 1);
        lua_pushvalue(L, class_index);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, instance_index);
        for (const auto &declaration : asset.GetDeclaredProperties()) {
            ScriptBridge::PushPropertyValue(L, declaration.default_value);
            lua_setfield(L, instance_index, declaration.name.c_str());
        }

        // Host configuration the script reads as ordinary fields: the diagnostic
        // skip bits, the clear colour, and whether a GUI overlay exists to compose.
        lua_pushnumber(L, static_cast<double>(options.diagnostic_skip));
        lua_setfield(L, instance_index, "skip");
        lua_newtable(L);
        lua_pushnumber(L, options.background_r);
        lua_setfield(L, -2, "r");
        lua_pushnumber(L, options.background_g);
        lua_setfield(L, -2, "g");
        lua_pushnumber(L, options.background_b);
        lua_setfield(L, -2, "b");
        lua_pushnumber(L, 1.0);
        lua_setfield(L, -2, "a");
        lua_setfield(L, instance_index, "background");
        lua_pushboolean(L, options.gui_overlay ? 1 : 0);
        lua_setfield(L, instance_index, "gui_overlay");

        FacadeState state{system};
        state.gui = gui_overlay;
        state.refs->state = L;
        PushFacadeTable(L, &state);

        const int status = lua_pcall(L, 2, 0, base + 2);
        if (status != 0) {
            const char *message = lua_tostring(L, -1);
            error = message != nullptr ? message : "the pipeline script failed";
            lua_settop(L, base);
            return nullptr;
        }
        lua_settop(L, base);

        if (!state.built) {
            error = "the pipeline script did not call rg:Build(present)";
            return nullptr;
        }

        std::unique_ptr<RenderGraph> graph;
        try {
            // Building and compiling happen entirely before anything is installed:
            // a failure here leaves the previous graph rendering.
            graph = state.builder.BuildRenderGraph();
        } catch (const std::exception &exception) {
            error = std::string{"the script-built graph did not compile: "} + exception.what();
            return nullptr;
        }
        present_handle = state.present;
        return graph;
    }
} // namespace Engine
