#ifndef SCRIPT_RENDER_RENDERGRAPHFACADE_INCLUDED
#define SCRIPT_RENDER_RENDERGRAPHFACADE_INCLUDED

#include "Framework/framework_export.h"

#include <cstdint>
#include <memory>
#include <string>

namespace Engine {
    class GUISystem;
    class RenderGraph;
    class RenderSystem;
    class ScriptEnvironment;
    class WorldSystem;
    class ScriptAsset;

    enum class RGTextureHandle : int32_t;

    /** @brief Host settings exposed to BuildGraph on the pipeline instance. */
    struct FRAMEWORK_API PipelineScriptOptions {
        /** @brief Linear RGB clear colour. */
        float background_r{0.0f}, background_g{0.0f}, background_b{0.0f};
        /** @brief MainClass::DiagnosticSkip flags. */
        uint32_t diagnostic_skip{0};
        /** @brief Whether the host prepares a GUI overlay. */
        bool gui_overlay{false};
    };

    /** @brief Builds a render graph from a Luau pipeline in the Framework VM. */
    class FRAMEWORK_API RenderPipelineScript {
    public:
        /**
         * @brief Run BuildGraph and compile its declared passes.
         *
         * Release the graph before its bindings and rendering services.
         * @param bindings Framework bindings for the graph callbacks.
         * @param world Source of the active camera.
         * @param system Renderer that executes the graph.
         * @param asset Script defining BuildGraph(self, rg).
         * @param gui_overlay Host GUI for overlay commands, or nullptr.
         * @param present_handle Receives the present texture on success.
         * @param error Receives a diagnostic on failure.
         * @param options Host settings for this build.
         * @return The compiled graph, or nullptr on failure.
         */
        static std::unique_ptr<RenderGraph> BuildFromAsset(
            ScriptEnvironment &bindings,
            WorldSystem &world,
            RenderSystem &system,
            ScriptAsset &asset,
            GUISystem *gui_overlay,
            RGTextureHandle &present_handle,
            std::string &error,
            const PipelineScriptOptions &options = PipelineScriptOptions{}
        );
    };
} // namespace Engine

#endif // SCRIPT_RENDER_RENDERGRAPHFACADE_INCLUDED
