#include "Framework/MainClass.h"

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Asset/AssetRuntime.h>
#include <Core/Functional/SDLWindow.h>
#include <Core/Functional/Time.h>
#include <Framework/Input/Input.h>
#include <Framework/Scene/LevelAsset.h>
#include <Framework/World/EventQueue.h>
#include <Framework/World/WorldSystem.h>
#include <Physics/PhysicsScene.h>
#include <Physics/PhysicsSystem.h>
#include <Physics/Solver/XPBDGpuSolver.h>
#include <Render/Asset/Material/MaterialAsset.h>
#include <Render/Asset/Shader/ShaderCompiler.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Render/Pipeline/Renderer/Camera.h>
#include <Render/RenderRuntime.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Render/UserInterface/GUISystem.h>

#include <cassert>
#include <exception>
#include <fstream>
#include <nlohmann/json.hpp>

extern "C"
{
    void RegisterCoreTypes();
    void RegisterRhiTypes();
    void RegisterAssetCoreTypes();
    void RegisterPhysicsTypes();
    void RegisterRenderTypes();
    void RegisterFrameworkTypes();
}

namespace Engine {
    std::weak_ptr<MainClass> MainClass::m_instance;
    std::once_flag MainClass::m_instance_ready{};

    std::shared_ptr<MainClass> MainClass::GetInstance() {
        // XXX: Check thread safety!
        if (!m_instance.expired()) {
            return m_instance.lock();
        }

        std::shared_ptr<MainClass> sptr{nullptr};
        std::call_once(MainClass::m_instance_ready, [&] {
            sptr = std::make_shared<MainClass>();
            MainClass::m_instance = sptr;
        });
        return sptr;
    }

    MainClass::MainClass() = default;

    MainClass::~MainClass() {
        Shutdown();
    }

    void MainClass::Shutdown() noexcept {
        if (!m_started) return;
        m_started = false;
        m_on_quit = true;
        if (auto *renderer = TryGetSystem<RenderSystem>()) {
            try {
                renderer->WaitForIdle();
            } catch (...) {
                SDL_LogError(SDL_LOG_CATEGORY_RENDER, "GPU drain failed during shutdown");
            }
        }
        render_graph.reset();
        m_systems.Shutdown();
        m_device_context.reset();
        SDL_Quit();
    }

    void MainClass::LoadBuiltinAssets(const std::filesystem::path &path) {
        // XXX: Modify here when multiple AssetDatabase types are supported
        std::dynamic_pointer_cast<FileSystemDatabase>(GetAssetDatabase())->LoadBuiltinAssets(path);
    }

    void MainClass::LoadProject(const std::filesystem::path &path, const XpbdConfig *solver_config) {
        std::dynamic_pointer_cast<FileSystemDatabase>(GetAssetDatabase())->LoadProjectAssets(path / "assets");

        nlohmann::json project_config;
        std::ifstream file(path / "project.config");
        if (file.is_open()) {
            project_config = nlohmann::json::parse(file);
            file.close();
        } else {
            throw std::runtime_error("Cannot open project.config");
        }
        assert(project_config.contains("default_level"));
        GUID default_level_guid(project_config["default_level"].get<std::string>());
        auto level_asset =
            dynamic_cast<LevelAsset *>(GetSystem<AssetManager>().LoadAssetImmediately(default_level_guid));
        level_asset->LoadToWorld();

        auto *phys_scene = GetSystem<WorldSystem>().GetMainSceneRef().GetPhysicsScene();
        auto solver = std::make_unique<XpbdGpuSolver>(*this->m_device_context);
        // Temporary seam: project-level configuration is not implemented yet, so
        // the caller may supply the whole solver config at creation time.
        // When it is, the config source moves into the project and the
        // parameter is removed.
        const XpbdConfig config = (solver_config != nullptr) ? *solver_config : MakeDefaultSolverConfig();
        solver->SetConfig(config);
        GetSystem<PhysicsSystem>().RegisterSolver(phys_scene->GetSceneID(), std::move(solver));
    }

    void MainClass::Initialize(
        const StartupOptions *opt, Uint32 sdl_init_flags, SDL_LogPriority sdl_logPrior, Uint32 sdl_window_flags
    ) {
        if (m_started || m_on_quit) throw std::logic_error("MainClass already started or stopped");
        if (!SDL_Init(sdl_init_flags)) throw std::runtime_error("Cannot initialize SDL systems.");
        m_started = true;
        try {
            SDL_SetLogPriorities(sdl_logPrior);
            std::shared_ptr<SDLWindow> window;

            if (sdl_window_flags == 0) {
                // The window flag names the presentation API the window is for. Asking
                // for a Vulkan window on a backend that does not use Vulkan is what makes
                // SDL_CreateWindow fail with "Vulkan support is not configured".
                sdl_window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#if defined(ENGINE_RHI_BACKEND_VULKAN)
                sdl_window_flags |= SDL_WINDOW_VULKAN;
#endif
            }
            if (opt->instantQuit) return;

            const bool is_headless = opt->headless;
            if (!is_headless) {
                window = m_systems.CreateShared<SDLWindow>(
                    [](void *p) noexcept { static_cast<SDLWindow *>(p)->Shutdown(); },
                    opt->title.c_str(),
                    opt->resol_x,
                    opt->resol_y,
                    sdl_window_flags
                );
            }
            m_systems.CreateShared<TimeSystem>(nullptr);
            Rhi::DeviceInterface::DeviceConfiguration cfg{
                .window = is_headless ? nullptr : window->GetWindow(),
                .application_name = opt->title.c_str(),
                .application_version = 0,
            };
            this->m_device_context = std::make_unique<Rhi::DeviceContext>(cfg);
            const Rhi::Extent2D render_extent =
                is_headless ? Rhi::Extent2D{(uint32_t)opt->resol_x, (uint32_t)opt->resol_y}
                            : Rhi::Extent2D{0, 0}; // windowed: render system derives from SDL pixels
            auto asset_database = m_systems.CreateShared<AssetDatabase, FileSystemDatabase>(nullptr);
            auto asset_manager = m_systems.CreateShared<AssetManager>([](void *) noexcept { SetAssetRuntime({}); });
            SetAssetRuntime({asset_manager.get(), asset_database.get()});
            auto shader_compiler = m_systems.CreateShared<ShaderCompiler>(
                nullptr, std::static_pointer_cast<FileSystemDatabase>(asset_database)->GetProjectAssetsPath()
            );
            auto renderer = m_systems.CreateShared<RenderSystem>(
                [](void *p) noexcept {
                    SetRenderRuntime({});
                    static_cast<RenderSystem *>(p)->Shutdown();
                },
                window,
                *m_device_context,
                render_extent
            );
            renderer->Create();
            SetRenderRuntime({renderer.get(), shader_compiler.get()});
            if (!is_headless) {
                auto gui = m_systems.CreateShared<GUISystem>([](void *p) noexcept {
                    static_cast<GUISystem *>(p)->Shutdown();
                });
                m_systems.CreateShared<Input>(nullptr);
            }
            m_systems.CreateShared<PhysicsSystem>([](void *p) noexcept {
                static_cast<PhysicsSystem *>(p)->Shutdown();
            });
            if (!is_headless) {
                GetSystem<GUISystem>().Create(window->GetWindow());
            }
            AnnoRefl::Initialize();
            RegisterCoreTypes();
            RegisterRhiTypes();
            RegisterAssetCoreTypes();
            RegisterPhysicsTypes();
            RegisterRenderTypes();
            RegisterFrameworkTypes();

            m_systems.CreateShared<WorldSystem>(
                [](void *p) noexcept { static_cast<WorldSystem *>(p)->Shutdown(); }, m_systems
            );
        } catch (...) {
            Shutdown();
            throw;
        }
    }

    void MainClass::MainLoop() {
        while (!m_on_quit) {
            GetSystem<TimeSystem>().NextFrame();
            this->RunOneFrame();
        }
        SDL_LogVerbose(SDL_LOG_CATEGORY_APPLICATION, "The main loop is ended.");
        GetSystem<RenderSystem>().WaitForIdle();
    }

    void MainClass::LoopFinite(uint64_t max_frame_count, float max_time_seconds) {
        while (!m_on_quit) {
            GetSystem<TimeSystem>().NextFrame();
            this->RunOneFrame();
            if (max_frame_count > 0 && GetSystem<TimeSystem>().GetFrameCount() >= max_frame_count) break;
            if (max_time_seconds > 0.0f && GetSystem<TimeSystem>().GetDeltaTimeInSeconds() >= max_time_seconds) break;
        }
        SDL_LogVerbose(SDL_LOG_CATEGORY_APPLICATION, "The main loop is ended.");
        GetSystem<RenderSystem>().WaitForIdle();
    }

    std::shared_ptr<SDLWindow> MainClass::GetWindow() const {
        return m_systems.Share<SDLWindow>();
    }

    std::shared_ptr<TimeSystem> MainClass::GetTimeSystem() const {
        return m_systems.Share<TimeSystem>();
    }

    std::shared_ptr<AssetDatabase> MainClass::GetAssetDatabase() const {
        return m_systems.Share<AssetDatabase>();
    }

    std::shared_ptr<AssetManager> MainClass::GetAssetManager() const {
        return m_systems.Share<AssetManager>();
    }

    std::shared_ptr<WorldSystem> MainClass::GetWorldSystem() const {
        return m_systems.Share<WorldSystem>();
    }

    std::shared_ptr<PhysicsSystem> MainClass::GetPhysicsSystem() const {
        return m_systems.Share<PhysicsSystem>();
    }

    std::shared_ptr<GUISystem> MainClass::GetGUISystem() const {
        return m_systems.Share<GUISystem>();
    }

    std::shared_ptr<RenderSystem> MainClass::GetRenderSystem() const {
        return m_systems.Share<RenderSystem>();
    }

    std::shared_ptr<Input> MainClass::GetInputSystem() const {
        return m_systems.Share<Input>();
    }

    std::shared_ptr<ShaderCompiler> MainClass::GetShaderCompiler() const {
        return m_systems.Share<ShaderCompiler>();
    }

    void MainClass::SetRenderGraph(std::unique_ptr<RenderGraph> graph, RGTextureHandle final_color_attachment_id) {
        this->render_graph = std::move(graph);
        this->m_final_color_attachment_id = final_color_attachment_id;
    }

    bool MainClass::HasRenderGraph() const noexcept {
        return this->render_graph != nullptr;
    }

    RenderGraph *MainClass::GetRenderGraph() const noexcept {
        return this->render_graph.get();
    }

    RGTextureHandle MainClass::GetFinalColorAttachmentId() const noexcept {
        return this->m_final_color_attachment_id;
    }

    void MainClass::SetPipelineBackgroundColor(float r, float g, float b) noexcept {
        this->m_pipeline_background[0] = r;
        this->m_pipeline_background[1] = g;
        this->m_pipeline_background[2] = b;
    }

    void MainClass::SetPipelineGuiOverlay(bool has_overlay) noexcept {
        this->m_pipeline_gui_overlay = has_overlay;
    }

    namespace {
        /// @brief The pipeline-script factory, registered by the script module.
        MainClass::PipelineScriptFactory &PipelineFactory() {
            static MainClass::PipelineScriptFactory factory{};
            return factory;
        }

        /// @brief The engine's default frame pipeline, as a shipped asset.
        constexpr const char *DEFAULT_PIPELINE_ASSET_PATH = "pipeline/default_pipeline.asset";
    } // namespace

    void MainClass::SetPipelineScriptFactory(PipelineScriptFactory factory) {
        PipelineFactory() = std::move(factory);
    }

    bool MainClass::InstallPipelineScript(AssetRef pipeline_script) {
        auto &factory = PipelineFactory();
        if (!factory) {
            SDL_LogCritical(SDL_LOG_CATEGORY_RENDER, "No pipeline-script factory is registered.");
            return false;
        }
        if (!pipeline_script.IsValid()) {
            SDL_LogCritical(SDL_LOG_CATEGORY_RENDER, "The pipeline script reference is not valid.");
            return false;
        }

        PipelineBuildOptions options{};
        options.background_r = this->m_pipeline_background[0];
        options.background_g = this->m_pipeline_background[1];
        options.background_b = this->m_pipeline_background[2];
        options.diagnostic_skip = diagnostic_skip;
        // A GUI system existing is not enough: the overlay pass records ImGui draw data
        // the host prepared and a backend it created, so the host states whether it has
        // both. Without that statement the graph is the headless one, which is also what
        // a windowed run without a GUI backend needs.
        options.gui_overlay = this->m_pipeline_gui_overlay;

        RGTextureHandle present_handle{};
        std::unique_ptr<RenderGraph> graph;
        try {
            graph = factory(GetSystem<RenderSystem>(), pipeline_script, present_handle, options);
        } catch (const std::exception &exception) {
            // Loading the script asset happens inside the factory, so a bad asset is a
            // build failure like any other: the installed graph keeps rendering.
            SDL_LogCritical(SDL_LOG_CATEGORY_RENDER, "The pipeline script failed to load: %s", exception.what());
            return false;
        }
        if (graph == nullptr) {
            // Atomic by construction: the old graph keeps rendering, and the failure
            // is not silent.
            SDL_LogCritical(
                SDL_LOG_CATEGORY_RENDER, "The level's pipeline script failed to build; keeping the current graph."
            );
            return false;
        }
        this->SetRenderGraph(std::move(graph), present_handle);
        return true;
    }

    bool MainClass::InstallDefaultPipeline() {
        auto *database = dynamic_cast<FileSystemDatabase *>(GetAssetDatabase().get());
        if (database == nullptr) {
            SDL_LogCritical(SDL_LOG_CATEGORY_RENDER, "The default pipeline needs the file-system asset database.");
            return false;
        }

        const AssetPath path{AssetPath::k_scheme_builtin, DEFAULT_PIPELINE_ASSET_PATH};
        if (!database->GetGUID(path).has_value()) {
            // The default pipeline is a builtin asset: without the builtin mount nothing
            // can be installed, and saying so beats rendering black frames silently.
            SDL_LogCritical(
                SDL_LOG_CATEGORY_RENDER,
                "The default pipeline asset is not registered: builtin://%s",
                DEFAULT_PIPELINE_ASSET_PATH
            );
            return false;
        }
        return this->InstallPipelineScript(database->GetNewAssetRef(path));
    }

    void MainClass::SetDiagnosticSkip(DiagnosticSkip skip) noexcept {
        diagnostic_skip = static_cast<uint32_t>(skip);
    }

    MainClass::DiagnosticSkip MainClass::GetDiagnosticSkip() noexcept {
        return static_cast<DiagnosticSkip>(diagnostic_skip);
    }

    void MainClass::RunOneFrame() {
        auto *renderer = &GetSystem<RenderSystem>();
        auto *physics = &GetSystem<PhysicsSystem>();
        auto *world = &GetSystem<WorldSystem>();
        auto *input = TryGetSystem<Input>();
        auto *time = &GetSystem<TimeSystem>();
        // TODO: asynchronous execution
        GetSystem<AssetManager>().LoadAssetsInQueue();

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                m_on_quit = true;
                break;
            }
            // this->gui->ProcessEvent(&event);
            // if (this->gui->WantCaptureMouse() && SDL_EVENT_MOUSE_MOTION <= event.type && event.type <
            // SDL_EVENT_JOYSTICK_AXIS_MOTION) // 0x600+
            //     continue;
            // if (this->gui->WantCaptureKeyboard() && (event.type == SDL_EVENT_KEY_DOWN || event.type ==
            // SDL_EVENT_KEY_UP))
            //     continue;
            if (input) input->ProcessEvent(&event);
        }

        if (input) input->Update(time->GetDeltaTimeInSeconds());
        world->GetMainSceneRef().FlushCmdQueue();
        // TODO: add input event
        world->GetMainSceneRef().AddTickEvent();
        // this->gui->PrepareGUI();

        world->GetMainSceneRef().ProcessEvents();
        world->GetMainSceneRef().FlushPhysics(*renderer);
        world->UpdateRendererData(*renderer);

        // Model matrices are render-owned. Size the buffer to the main scene's rigid body slot count here
        PhysicsScene *phys_scene = world->GetMainSceneRef().GetPhysicsScene();
        if (phys_scene != nullptr) {
            renderer->GetSceneDataManager().EnsureModelMatricesCapacity(
                phys_scene->GetGpuBuffers().rigid_body_slot_count
            );
        }

        // Keep the active camera's aspect ratio aligned with the present extent,
        // only when the extent changes. Interim shim (see design): the camera
        // system lacks a size-notification mechanism; the projection matrix is
        // lazily recomputed each frame, so no resize event is needed.
        const Rhi::Extent2D present_extent = renderer->GetPresentProvider().GetExtent();
        if ((present_extent.width > 0 && present_extent.height > 0)
            && (present_extent.width != m_last_present_width || present_extent.height != m_last_present_height)) {
            m_last_present_width = present_extent.width;
            m_last_present_height = present_extent.height;
            if (auto active_camera = world->GetActiveCamera()) {
                active_camera->set_aspect_ratio(
                    static_cast<float>(present_extent.width) / static_cast<float>(present_extent.height)
                );
            }
        }

        if (!this->render_graph) {
            // Nothing to record means nothing to present: the frame completion below
            // reads the graph it is presenting from. A host that wants frames installs
            // the default pipeline (`InstallDefaultPipeline`) or a level's script.
            static bool logged_missing_graph = false;
            if (!logged_missing_graph) {
                logged_missing_graph = true;
                SDL_LogCritical(
                    SDL_LOG_CATEGORY_RENDER,
                    "No render graph is installed; frames are skipped. Call InstallDefaultPipeline()."
                );
            }
            return;
        }

        if (renderer->StartFrame() == std::numeric_limits<uint32_t>::max()) {
            // Swapchain out of date after the recreation retry (e.g. window
            // minimized or resized again mid-frame): skip this frame. The
            // frame state was left untouched by StartFrame, so the next frame
            // resumes cleanly.
            return;
        }
        // Physics prepares itself inside GPUStep, then records its compute passes;
        // physics + rendering share one CB.
        auto cb = renderer->GetFrameManager().BeginMainCommandBuffer();
        // A diagnosis switch: the browser's first frame is where a heap bug shows, and the work
        // below is what it records. Set NEEDRENAME_SKIP_* (desktop) or state the same skip
        // through SetDiagnosticSkip (any runtime) to leave a part of it out.
        const auto skip = static_cast<uint32_t>(GetDiagnosticSkip());
        const bool skip_physics = (skip & static_cast<uint32_t>(DiagnosticSkip::Physics)) != 0
                                  || SDL_getenv("NEEDRENAME_SKIP_PHYSICS") != nullptr;
        const bool skip_matrices = (skip & static_cast<uint32_t>(DiagnosticSkip::ModelMatrices)) != 0
                                   || SDL_getenv("NEEDRENAME_SKIP_MODEL_MATRICES") != nullptr;
        const bool skip_passes = (skip & static_cast<uint32_t>(DiagnosticSkip::Passes)) != 0
                                 || SDL_getenv("NEEDRENAME_SKIP_PASSES") != nullptr;
        if (!skip_physics) {
            physics->GPUStep(cb.GetEncoder()); // physics solvers record their compute passes
        }
        // Calculate model matrices for main scene
        if (phys_scene != nullptr && !skip_matrices) {
            physics->GPUCalcModelMatrices(
                *phys_scene, cb.GetEncoder(), renderer->GetSceneDataManager().GetModelMatricesBuffer()
            );
        }
        if (!skip_passes && this->render_graph && this->render_graph->GetNumPasses() > 0) {
            this->render_graph->RecordAllPasses(cb.GetEncoder());
        }

        // Phase 3: Frame completion — ends the main CB, records the copy CB,
        // submits one batch (main CB + copy CB) and presents.
        //
        // The present texture's last access is a product of the graph it was installed
        // with, so it is read off the compiled graph: `SetRenderGraph`'s contract is
        // "the graph plus its present handle", and everything else is the graph's own
        // business.
        renderer->CompleteFrame(
            *this->render_graph->GetInternalTextureResource(this->m_final_color_attachment_id),
            this->render_graph->GetTextureLastAccess(this->m_final_color_attachment_id)
        );
    }
} // namespace Engine
