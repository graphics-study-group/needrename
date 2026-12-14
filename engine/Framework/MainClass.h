#ifndef FRAMEWORK_MAINCLASS_INCLUDED
#define FRAMEWORK_MAINCLASS_INCLUDED

#include "Asset/AssetRef.h"
#include "Core/Functional/OptionHandler.h"
#include "Framework/SystemManager.h"
#include "Framework/framework_export.h"
#include "Rhi/Device/DeviceContext.h"

#include <SDL3/SDL.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace Engine {
    class RenderSystem;
    class WorldSystem;
    class PhysicsSystem;
    class AssetDatabase;
    class AssetManager;
    class GUISystem;
    class Input;
    class SDLWindow;
    class TimeSystem;
    class ShaderCompiler;

    class RenderGraph;
    enum class RGTextureHandle : int32_t;
    struct XpbdConfig;

    class FRAMEWORK_API MainClass {
    public:
        /**
         * @brief Obtain a shared pointer to the main class singleton.
         *
         * @note Due to shared library unloading problems, the application
         * that calls this member must hold the returned shared pointer
         * until exit of main function.
         */
        [[nodiscard]]
        static std::shared_ptr<MainClass> GetInstance();

        MainClass();
        virtual ~MainClass();

        /**
         * @brief Stop the main loop and release systems before tearing down the device and SDL.
         */
        void Shutdown() noexcept;

        /**
         * @brief Look up a required system.
         *
         * @tparam T Registered system type.
         * @return A borrowed reference valid until the system is retired.
         * @throws std::logic_error If T is unavailable.
         */
        template <class T>
        T &GetSystem() const {
            return m_systems.Get<T>();
        }

        /**
         * @brief Look up an optional system.
         *
         * @tparam T Registered system type.
         * @return A borrowed pointer to the system, or nullptr if unavailable.
         */
        template <class T>
        T *TryGetSystem() const noexcept {
            return m_systems.TryGet<T>();
        }

        void Initialize(
            const StartupOptions *opt,
            Uint32 sdl_init_flags,
            SDL_LogPriority = SDL_LOG_PRIORITY_INFO,
            Uint32 sdl_window_flags = 0
        );

        void LoadBuiltinAssets(const std::filesystem::path &path);
        /**
         * @brief Load a project and register the default physics solver.
         *
         * @param path Project directory.
         * @param solver_config Optional XPBD solver configuration applied at
         *        solver creation. Null keeps the engine defaults. This is a
         *        temporary seam until project-level configuration exists: pass
         *        the config once here, do not add per-field overrides.
         */
        void LoadProject(const std::filesystem::path &path, const XpbdConfig *solver_config = nullptr);
        void MainLoop();
        void LoopFinite(uint64_t max_frame_count = 0u, float max_time_seconds = 0.0f);

        std::shared_ptr<SDLWindow> GetWindow() const;
        std::shared_ptr<TimeSystem> GetTimeSystem() const;
        std::shared_ptr<RenderSystem> GetRenderSystem() const;
        std::shared_ptr<WorldSystem> GetWorldSystem() const;
        std::shared_ptr<PhysicsSystem> GetPhysicsSystem() const;
        std::shared_ptr<AssetDatabase> GetAssetDatabase() const;
        std::shared_ptr<AssetManager> GetAssetManager() const;
        std::shared_ptr<GUISystem> GetGUISystem() const;
        std::shared_ptr<Input> GetInputSystem() const;
        std::shared_ptr<ShaderCompiler> GetShaderCompiler() const;

        void SetRenderGraph(std::unique_ptr<RenderGraph> render_graph, RGTextureHandle final_color_attachment_id);

        /// @brief Whether a render graph has been installed (by a host or by a level).
        [[nodiscard]]
        bool HasRenderGraph() const noexcept;

        /// @brief The installed frame graph, or nullptr when none is installed.
        [[nodiscard]]
        RenderGraph *GetRenderGraph() const noexcept;

        /// @brief The handle of the installed graph's present texture.
        [[nodiscard]]
        RGTextureHandle GetFinalColorAttachmentId() const noexcept;

        /**
         * @brief What the host tells a pipeline script about this frame's configuration.
         *
         * The framework names these fields itself so it never has to know the script
         * module's own option type: the factory translates them.
         */
        struct PipelineBuildOptions {
            /// @brief Linear clear colour the frame starts from.
            float background_r{0.0f}, background_g{0.0f}, background_b{0.0f};
            /// @brief `DiagnosticSkip` bits the script may honour.
            uint32_t diagnostic_skip{0};
            /// @brief Whether the host composes a GUI overlay pass this frame.
            bool gui_overlay{false};
        };

        /// @brief The background colour the default and level pipelines clear to.
        void SetPipelineBackgroundColor(float r, float g, float b) noexcept;

        /**
         * @brief State whether the host draws a GUI overlay into the frame.
         *
         * A `GUISystem` existing is not the same thing as "the host prepares an ImGui
         * frame and has a backend to draw it": a windowed run that never creates the
         * backend owns a GUI system it cannot draw with. The overlay pass is therefore
         * declared only when the host says it composes one.
         */
        void SetPipelineGuiOverlay(bool has_overlay) noexcept;

        /**
         * @brief A factory that builds a pipeline-script asset's frame graph.
         *
         * The script module registers one at bootstrap; the framework never links it.
         * Returning nullptr means the build failed and the installed graph must stay.
         */
        using PipelineScriptFactory = std::function<std::unique_ptr<RenderGraph>(
            RenderSystem &system,
            AssetRef pipeline_script,
            RGTextureHandle &present_handle,
            const PipelineBuildOptions &options
        )>;

        /// @brief Install the factory pipeline scripts are built with.
        static void SetPipelineScriptFactory(PipelineScriptFactory factory);

        /**
         * @brief Build and install a pipeline script's graph, atomically.
         *
         * A failed build leaves the installed graph untouched and is reported at
         * critical level.
         *
         * @return True when a new graph is installed.
         */
        bool InstallPipelineScript(AssetRef pipeline_script);

        /**
         * @brief Build and install the engine's default pipeline, a built-in asset.
         *
         * The default frame pipeline is a script asset (`builtin://pipeline/
         * default_pipeline.asset`), not engine C++. A host that wants a default
         * frame installs this one when the level named no pipeline of its own.
         * This requires the script runtime to be initialized and the builtin
         * assets to be loaded.
         *
         * @return True when the default graph is installed.
         */
        bool InstallDefaultPipeline();

        /// @brief Parts of the frame a diagnostic run may leave out.
        enum class DiagnosticSkip : uint32_t {
            None = 0,
            /// @brief Skip the physics solvers' compute passes.
            Physics = 1u << 0,
            /// @brief Skip the model-matrix compute dispatch.
            ModelMatrices = 1u << 1,
            /// @brief Skip the render graph's passes.
            Passes = 1u << 2,
            /// @brief Skip the shadow map passes only.
            ShadowPasses = 1u << 3,
            /// @brief Skip the compute passes only.
            ComputePasses = 1u << 4,
            /// @brief Skip the draws inside the shadow map passes, keeping their clears.
            ShadowDraws = 1u << 5
        };

        /**
         * @brief Leave part of the frame out, for bisecting a fault that only one runtime shows.
         *
         * The browser has no environment to set before the page starts, so the switches are
         * stated here rather than read from `getenv` alone: an example parses them from its
         * arguments, and a desktop run can also set the matching `NEEDRENAME_SKIP_*` variable.
         *
         * @param skip The parts to leave out, or `None` to record everything.
         */
        static void SetDiagnosticSkip(DiagnosticSkip skip) noexcept;

        /// @brief What the last @ref SetDiagnosticSkip left out.
        static DiagnosticSkip GetDiagnosticSkip() noexcept;

    protected:
        SystemManager m_systems;
        bool m_started{};
        std::unique_ptr<Rhi::DeviceContext> m_device_context{};

        std::unique_ptr<RenderGraph> render_graph{};
        RGTextureHandle m_final_color_attachment_id{0};

        static std::weak_ptr<MainClass> m_instance;
        static std::once_flag m_instance_ready;

        bool m_on_quit = false;

        uint32_t m_last_present_width{0};
        uint32_t m_last_present_height{0};

        void RunOneFrame();

        /// @brief The skips stated through @ref SetDiagnosticSkip, as a bit mask.
        static inline uint32_t diagnostic_skip{0};

        /// @brief The linear clear colour pipeline scripts are given, in rgb.
        float m_pipeline_background[3]{0.0f, 0.0f, 0.0f};

        /// @brief Whether the host composes a GUI overlay pass.
        bool m_pipeline_gui_overlay{false};
    };
} // namespace Engine

#endif // FRAMEWORK_MAINCLASS_INCLUDED
