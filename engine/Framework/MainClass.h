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

    /** @brief Owns the systems and installed render graph for one engine run. */
    class FRAMEWORK_API MainClass {
    public:
        /**
         * @brief Acquire the engine host.
         *
         * @return Shared host to retain until main returns.
         */
        [[nodiscard]]
        static std::shared_ptr<MainClass> GetInstance();

        /** @brief Create a host ready for Initialize. */
        MainClass();
        /** @brief Shut down the host and its systems. */
        virtual ~MainClass();

        /** @brief Drain the GPU and release the graph, systems and device in dependency order. */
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

        /**
         * @brief Start engine systems and register types before creating the script VM.
         *
         * @param opt Host startup options.
         * @param sdl_init_flags SDL subsystems to initialize.
         * @param sdl_logPrior SDL log threshold.
         * @param sdl_window_flags Window flags, or zero for backend defaults.
         * @param register_types Optional application type registration after engine types.
         */
        void Initialize(
            const StartupOptions *opt,
            Uint32 sdl_init_flags,
            SDL_LogPriority = SDL_LOG_PRIORITY_INFO,
            Uint32 sdl_window_flags = 0,
            std::function<void()> register_types = {}
        );

        /**
         * @brief Mount the builtin assets for this host.
         *
         * @param path Builtin asset directory.
         */
        void LoadBuiltinAssets(const std::filesystem::path &path);

        /**
         * @brief Load project assets, the default level and its physics solver.
         *
         * @param path Project directory.
         * @param solver_config Optional XPBD configuration for the solver.
         */
        void LoadProject(const std::filesystem::path &path, const XpbdConfig *solver_config = nullptr);
        /** @brief Run frames until the host receives a quit request. */
        void MainLoop();

        /**
         * @brief Run frames until a limit or quit request ends the loop.
         *
         * @param max_frame_count Frame count limit, or zero for unlimited.
         * @param max_time_seconds Frame time threshold in seconds, or zero for unlimited.
         */
        void LoopFinite(uint64_t max_frame_count = 0u, float max_time_seconds = 0.0f);

        /**
         * @brief Take ownership of a compiled frame graph.
         *
         * @param render_graph Graph to install.
         * @param final_color_attachment_id Present texture in this graph.
         */
        void SetRenderGraph(std::unique_ptr<RenderGraph> render_graph, RGTextureHandle final_color_attachment_id);

        /** @brief Check whether a frame graph is installed. */
        [[nodiscard]]
        bool HasRenderGraph() const noexcept;

        /**
         * @brief Borrow the installed frame graph.
         *
         * @return The graph until replacement or shutdown, or nullptr if absent.
         */
        [[nodiscard]]
        RenderGraph *GetRenderGraph() const noexcept;

        /** @brief Get the installed graph's present texture handle. */
        [[nodiscard]]
        RGTextureHandle GetFinalColorAttachmentId() const noexcept;

        /**
         * @brief Set the linear clear colour for subsequent pipeline builds.
         *
         * @param r Red channel.
         * @param g Green channel.
         * @param b Blue channel.
         */
        void SetPipelineBackgroundColor(float r, float g, float b) noexcept;

        /**
         * @brief Configure GUI composition for subsequent pipeline builds.
         *
         * @param has_overlay True when the host prepares ImGui draw data and its backend.
         */
        void SetPipelineGuiOverlay(bool has_overlay) noexcept;

        /**
         * @brief Install a script pipeline after successful graph compilation.
         *
         * @param pipeline_script ScriptAsset defining BuildGraph.
         * @return True on success. Failure preserves the installed graph and present handle.
         */
        bool InstallPipelineScript(AssetRef pipeline_script);

        /**
         * @brief Install the builtin deferred pipeline after loading builtin assets.
         *
         * @return True if the graph was installed.
         */
        bool InstallDefaultPipeline();

        /** @brief Parts of the frame a diagnostic run may leave out. */
        enum class DiagnosticSkip : uint32_t {
            None = 0,
            /** @brief Skip the physics solvers' compute passes. */
            Physics = 1u << 0,
            /** @brief Skip the model-matrix compute dispatch. */
            ModelMatrices = 1u << 1,
            /** @brief Skip the render graph's passes. */
            Passes = 1u << 2,
            /** @brief Skip the shadow map passes only. */
            ShadowPasses = 1u << 3,
            /** @brief Skip the compute passes only. */
            ComputePasses = 1u << 4,
            /** @brief Skip the draws inside the shadow map passes, keeping their clears. */
            ShadowDraws = 1u << 5
        };

        /**
         * @brief Select frame stages to skip during diagnostics.
         *
         * @param skip Diagnostic flags, or None for a full frame.
         */
        static void SetDiagnosticSkip(DiagnosticSkip skip) noexcept;

        /** @brief Get the active diagnostic flags. */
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

        /** @brief Process host events and advance the simulation and rendering. */
        void RunOneFrame();

        static inline uint32_t diagnostic_skip{0};
        float m_pipeline_background[3]{0.0f, 0.0f, 0.0f};
        bool m_pipeline_gui_overlay{false};
    };
} // namespace Engine

#endif // FRAMEWORK_MAINCLASS_INCLUDED
