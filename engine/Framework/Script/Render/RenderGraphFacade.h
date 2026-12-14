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
    class ScriptRuntime;
    class WorldSystem;
    class ScriptAsset;

    enum class RGTextureHandle : int32_t;

    /**
     * @brief The pipeline-script kind: one script owns the whole frame graph.
     *
     * The script builds a `RenderGraph` through a facade that mirrors
     * `RenderGraphBuilder` one operation at a time, then the compiled graph is
     * installed through the existing seam. A build either succeeds completely or
     * leaves the previous graph in place: the builder is local to the call, so a
     * script that throws mid-way has produced nothing anyone can see.
     *
     * Red lines, by omission rather than by policing: the facade never binds barrier
     * placement, descriptor-set manipulation, frame lifecycle (acquire/submit/present)
     * or present-access authoring. The compiler still owns topology, barrier
     * synthesis and transient lifetimes, and the present texture's last access is
     * derived by the graph.
     */
    /// @brief What the host tells a pipeline script about this frame's configuration.
    struct FRAMEWORK_API PipelineScriptOptions {
        /// @brief Linear clear colour the frame starts from.
        float background_r{0.0f}, background_g{0.0f}, background_b{0.0f};
        /// @brief `MainClass::DiagnosticSkip` bits the script may honour.
        uint32_t diagnostic_skip{0};
        /// @brief Whether the host has a GUI overlay pass to compose.
        bool gui_overlay{false};
    };

    class FRAMEWORK_API RenderPipelineScript {
    public:
        /**
         * @brief Execute a pipeline script and compile its frame graph.
         *
         * The script's class must define `BuildGraph(self, rg)`. It creates the
         * resources it needs, declares its passes, and calls `rg:Build(present)` with
         * the handle of the texture the frame is presented from.
         *
         * @param system The render system the graph belongs to.
         * @param asset The pipeline script asset.
         * @param gui_overlay The GUI system a pass may compose through, or nullptr.
         * @param present_handle Receives the present texture handle on success.
         * @param error Receives why the build failed; empty on success.
         *
         * @return The compiled graph, or nullptr when the build failed.
         */
        static std::unique_ptr<RenderGraph> BuildFromAsset(
            ScriptRuntime &bindings,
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
