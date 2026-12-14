#include "Render/RenderSystem.h"
#include <Core/FileSystem/DataRoot.h>
#include <SDL3/SDL.h>
#include <cassert>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Core/Delegate/FuncDelegate.h>
#include <Core/Functional/SDLWindow.h>
#include <Core/Functional/Time.h>
#include <Framework/Bridge/PhysicsAdaptor.h>
#include <Framework/Component/RenderComponent/CameraComponent.h>
#include <Framework/Import/Importer.h>
#include <Framework/Input/Input.h>
#include <Framework/MainClass.h>
#include <Framework/Object/GameObject.h>
#include <Framework/World/EventQueue.h>
#include <Framework/World/WorldSystem.h>
#include <Physics/PhysicsScene.h>
#include <Physics/PhysicsSystem.h>
#include <Render/FullRenderSystem.h>
#include <Render/RenderSystem/IPresentProvider.h>
#include <Render/UserInterface/GUISystem.h>
#include <SDL3/SDL.h>

#include <Editor/EditorMainClass.h>
#include <Editor/Render/EditorRenderGraphBuilder.h>
#include <Editor/Widget/GameWidget.h>
#include <Editor/Widget/ProjectWidget.h>
#include <Editor/Widget/SceneWidget.h>
#include <Editor/Window/MainWindow.h>
#include <Script/ScriptRuntime.h>

#include "CustomComponent.h"
#include "meta_editor_run_game_example/reflection_init.inc"

#include "../common/ExampleSupport.h"

using namespace Engine;

#if defined(__EMSCRIPTEN__)
namespace {
    /// A frame bound from the page URL, used by a headless capture: `?frames=N`.
    int64_t BrowserFrameLimit() {
        const char *search = emscripten_run_script_string("window.location.search");
        const char *marker = search != nullptr ? std::strstr(search, "frames=") : nullptr;
        return marker != nullptr ? std::atoll(marker + 7) : 0;
    }
} // namespace
#endif

namespace {
    struct ExampleOptions {
        int64_t max_frame_count = std::numeric_limits<int64_t>::max();
        bool keep_project = false;
    };

    ExampleOptions ParseArguments(int argc, char **argv) {
        ExampleOptions options{};
        bool frame_count_set = false;

        for (int arg_index = 1; arg_index < argc; ++arg_index) {
            std::string_view arg(argv[arg_index]);
            if (arg == "--keep-project") {
                options.keep_project = true;
                continue;
            }
            if (!frame_count_set) {
                int64_t parsed_value = 0;
                const auto [ptr, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), parsed_value);
                if (ec == std::errc{} && ptr == arg.data() + arg.size() && parsed_value > 0) {
                    options.max_frame_count = parsed_value;
                    frame_count_set = true;
                    continue;
                }
            }
            throw std::runtime_error("Unknown argument: " + std::string(arg));
        }

        return options;
    }

    void ResetExampleProject(
        const std::filesystem::path &project_template_path, const std::filesystem::path &project_path
    ) {
        std::error_code ec;
        std::filesystem::remove_all(project_path, ec);
        ec.clear();
        std::filesystem::copy(project_template_path, project_path, std::filesystem::copy_options::recursive);
    }

    void CleanupProject(const std::filesystem::path &project_path, bool keep_project) {
        if (keep_project) {
            SDL_LogInfo(
                SDL_LOG_CATEGORY_APPLICATION,
                "Keeping imported project directory for inspection: %s",
                project_path.string().c_str()
            );
            return;
        }

        std::error_code ec;
        std::filesystem::remove_all(project_path, ec);
        if (ec) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Failed to clean temp project: %s", ec.message().c_str());
        }
    }

    /// @brief Everything the editor's frame loop uses, owned by the page rather than by `main`.
    ///
    /// The browser leaves the caller's frame when it registers the loop, and wasm exceptions run the
    /// destructors of the frames they cross. A loop that captured `RunExample`'s locals by reference
    /// would keep calling into destroyed objects - a destroyed `MainClass` takes the render system
    /// with it. Held on the heap, the state outlives the frame that started the run.
    struct RunState {
        std::shared_ptr<MainClass> m_main_class{};
        std::shared_ptr<Editor::EditorMainClass> m_editor_main_class{};
        RenderSystem *m_render_system{};
        AssetManager *m_asset_manager{};
        WorldSystem *m_world_system{};
        GUISystem *m_gui_system{};
        // Created where the run always created it: the window's constructor builds the inspector,
        // which needs the reflection registry and the asset database startup fills in.
        std::unique_ptr<Editor::MainWindow> m_main_window{};
        std::shared_ptr<Editor::SceneWidget> m_scene_widget{};
        std::shared_ptr<Editor::GameWidget> m_game_widget{};
        std::shared_ptr<Editor::ProjectWidget> m_project_widget{};
        std::unique_ptr<RenderGraph> m_render_graph{};
        RGTextureHandle m_final_color_id{0};
        std::filesystem::path m_project_path{};
        bool m_keep_project{false};
        bool m_on_quit{false};
        int64_t m_frame_count{0};
        int64_t m_max_frames{0};
    };

} // namespace

void Start() {
    auto cmc = MainClass::GetInstance();
    auto &scene = cmc->GetSystem<WorldSystem>().GetMainSceneRef();
    scene.ClearEventQueue();
    scene.AddInitEvent();
    scene.GetPhysicsAdaptor().SetPhysicsActive(true);
    if (auto *ps = scene.GetPhysicsScene()) {
        ps->SetSimulationEnabled(true);
    }
}

void Stop() {
    auto cmc = MainClass::GetInstance();
    auto &scene = cmc->GetSystem<WorldSystem>().GetMainSceneRef();
    scene.GetPhysicsAdaptor().SetPhysicsActive(false);
    if (auto *ps = scene.GetPhysicsScene()) {
        ps->SetSimulationEnabled(false);
    }
}

int RunExample(int argc, char **argv);

int main(int argc, char **argv) {
    try {
        return RunExample(argc, argv);
    } catch (const std::exception &error) {
        // Installed executables must fail with a diagnostic, not a crash. The shared report also
        // puts the message on the page, where an exception before the loop starts would otherwise
        // leave nothing but a canvas that never draws.
        return ExampleSupport::ReportFatal(error.what());
    }
}

int RunExample(int argc, char **argv) {
    // The engine resolves its data root by looking next to the executable; a browser page
    // has no such place, so the shared utility points the root at the preloaded tree.
    ExampleSupport::PointDataRootAtPreload();

    const ExampleOptions options = ParseArguments(argc, argv);

    std::filesystem::path project_template_path(ProjectsDir());
    project_template_path = project_template_path / "test_project";

    // Runtime scratch: the working copy of the project is materialised in the
    // platform's temporary directory. It must not land in the working directory,
    // because that may be the product directory, which has to stay exactly what
    // the build assembled. `--keep-project` logs the path for inspection.
    const std::filesystem::path project_path = std::filesystem::temp_directory_path() / "needrename_editor_project";

    SDL_Init(SDL_INIT_VIDEO);

    int screenWidth = 1280;
    int screenHeight = 720;
#if defined(__EMSCRIPTEN__)
    // A page has exactly one display, and its reported size is the browser window's; the engine
    // sizes the canvas from these numbers, so they are the page's viewport rather than a mode.
#else
    // Prefer the second monitor when there is one (the editor was written for a dual-head setup),
    // and fall back to the primary when there is not.
    auto displayMode = SDL_GetDesktopDisplayMode(1);
    if (displayMode == nullptr) {
        displayMode = SDL_GetDesktopDisplayMode(0);
    }
    if (displayMode != nullptr) {
        screenWidth = displayMode->w;
        screenHeight = displayMode->h;
    }
    SDL_Log("Screen Resolution: %dx%d", screenWidth, screenHeight);
#endif
    StartupOptions opt{.resol_x = (int)(screenWidth * 0.9), .resol_y = (int)(screenHeight * 0.9), .title = "Editor"};

    ResetExampleProject(project_template_path, project_path);

    // The run's state is owned by the page, not by this frame: a page registers its loop and then
    // leaves this frame behind (see RunState).
    auto state = std::make_shared<RunState>();
    state->m_project_path = project_path;
    state->m_keep_project = options.keep_project;

    state->m_editor_main_class = Editor::EditorMainClass::GetInstance();
    state->m_main_class = MainClass::GetInstance();

    state->m_main_class->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_VERBOSE);
    RegisterAllTypes();
    // The VM comes up after type registration and before any scene loads.
    ScriptRuntime::Initialize();
    state->m_main_class->LoadBuiltinAssets(BuiltinAssetsDir());
    state->m_render_system = &state->m_main_class->GetSystem<RenderSystem>();
    state->m_asset_manager = &state->m_main_class->GetSystem<AssetManager>();
    state->m_world_system = &state->m_main_class->GetSystem<WorldSystem>();
    state->m_gui_system = state->m_main_class->TryGetSystem<GUISystem>();
    state->m_gui_system->CreateBackend(*state->m_render_system, Engine::Rhi::ImageFormat::R8G8B8A8UNorm);

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loading project");
    state->m_main_class->LoadProject(project_path);
    state->m_editor_main_class->Initialize();

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Add extra objects");
    auto input = MainClass::GetInstance()->TryGetSystem<Input>();
    input->AddAxis(Input::ButtonAxis("move forward", Input::AxisType::TypeKey, "w", "s"));
    input->AddAxis(Input::ButtonAxis("move right", Input::AxisType::TypeKey, "d", "a"));
    input->AddAxis(Input::ButtonAxis("move up", Input::AxisType::TypeKey, "space", "left shift"));
    input->AddAxis(Input::ButtonAxis("roll right", Input::AxisType::TypeKey, "e", "q"));
    input->AddAxis(
        Input::MotionAxis("look x", Input::AxisType::TypeMouseMotion, "x", 0.3f, 3.0f, 0.001f, 3.0f, false, true)
    );
    input->AddAxis(
        Input::MotionAxis("look y", Input::AxisType::TypeMouseMotion, "y", 0.3f, 3.0f, 0.001f, 3.0f, false, true)
    );

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Create Editor Window");
    state->m_main_window = std::make_unique<Editor::MainWindow>();
    state->m_scene_widget = std::make_shared<Editor::SceneWidget>(Editor::MainWindow::k_scene_widget_name);
    state->m_main_window->AddWidget(state->m_scene_widget);
    state->m_game_widget = std::make_shared<Editor::GameWidget>(Editor::MainWindow::k_game_widget_name);
    state->m_main_window->AddWidget(state->m_game_widget);
    state->m_project_widget =
        state->m_main_window->FindWidgetAs<Editor::ProjectWidget>(Editor::MainWindow::k_project_widget_name);

    auto rgb = std::make_unique<Editor::EditorRenderGraphBuilder>(*state->m_render_system);
    RGTextureHandle scene_color_id, game_color_id;
    // Build the graph at the size the window actually presents at, not at the display's size: the
    // final target is copied into the surface, and a mismatch would present a sub-rectangle.
    const Rhi::Extent2D present_extent = state->m_render_system->GetPresentProvider().GetExtent();
    state->m_render_graph = rgb->BuildEditorRenderGraph(
        present_extent.width,
        present_extent.height,
        state->m_scene_widget.get(),
        state->m_game_widget.get(),
        scene_color_id,
        game_color_id,
        state->m_final_color_id
    );

    auto scene_texture = state->m_render_graph->GetInternalTextureResource(scene_color_id);
    auto game_texture = state->m_render_graph->GetInternalTextureResource(game_color_id);
    SDL_LogInfo(
        SDL_LOG_CATEGORY_APPLICATION,
        "[main] Init: scene_handle=%d game_handle=%d scene_tex=%p game_tex=%p",
        static_cast<int32_t>(scene_color_id),
        static_cast<int32_t>(game_color_id),
        static_cast<const void *>(scene_texture),
        static_cast<const void *>(game_texture)
    );
    state->m_scene_widget->SetDisplayTexture(*scene_texture);
    state->m_game_widget->SetDisplayTexture(*game_texture);

    state->m_main_window->m_OnStart.AddDelegate(std::make_unique<FuncDelegate<>>(Start));
    state->m_main_window->m_OnStop.AddDelegate(std::make_unique<FuncDelegate<>>(Stop));

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Entering main loop");

    state->m_max_frames = options.max_frame_count;
#if defined(__EMSCRIPTEN__)
    // A page has no command line the shell can set from a URL, and a headless capture needs a
    // finite run; `?frames=N` is that bound. Without it the editor runs until the page is closed.
    if (state->m_max_frames == std::numeric_limits<int64_t>::max()) {
        const int64_t browser_limit = BrowserFrameLimit();
        if (browser_limit > 0) {
            state->m_max_frames = browser_limit;
        }
    }
#endif
    // One loop for both targets via the shared helper: the desktop runs a plain `while`,
    // and the browser hands each frame to the page's own animation loop - a loop that
    // sleeps inside `main` was what held the turns the device callbacks need. The
    // post-loop work rides in the finish callback so a browser page runs it too.
    //
    // Both callbacks hold `state` by value, which is what keeps the run's objects alive once the
    // browser has taken the loop and left this frame behind.
    ExampleSupport::RunExampleLoop(
        [state]() {
            if (state->m_on_quit || state->m_frame_count >= state->m_max_frames) {
                return false;
            }
            ++state->m_frame_count;
            state->m_main_class->GetSystem<TimeSystem>().NextFrame();

            state->m_asset_manager->LoadAssetsInQueue();

            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_EVENT_QUIT) {
                    state->m_on_quit = true;
                    break;
                }

                if (event.type == SDL_EVENT_DROP_FILE) {
                    const char *dropped = event.drop.data;
                    if (dropped && state->m_project_widget) {
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "File dropped: %s", event.drop.data);
                        try {
                            const std::filesystem::path source_path(dropped);
                            const std::filesystem::path target_dir =
                                state->m_project_widget->GetCurrentPath().GetSubPath();
                            Importer::ImportExternalResource(source_path, target_dir);
                            state->m_project_widget->RefreshCurrentDirectory();
                            SDL_LogInfo(
                                SDL_LOG_CATEGORY_APPLICATION,
                                "Imported dropped file %s into %s",
                                source_path.string().c_str(),
                                target_dir.string().c_str()
                            );
                        } catch (const std::exception &e) {
                            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Failed to import dropped file: %s", e.what());
                        }
                    }
                }

                state->m_gui_system->ProcessEvent(&event);
                if (state->m_game_widget->m_accept_input) {
                    state->m_main_class->GetSystem<Input>().ProcessEvent(&event);
                }
            }

            if (state->m_game_widget->m_accept_input) {
                state->m_main_class->GetSystem<Input>().Update(
                    state->m_main_class->GetSystem<TimeSystem>().GetDeltaTimeInSeconds()
                );
            } else {
                state->m_main_class->GetSystem<Input>().ResetAxes();
            }
            state->m_world_system->GetMainSceneRef().FlushCmdQueue();

            if (state->m_main_window->m_is_playing) {
                state->m_world_system->GetMainSceneRef().AddTickEvent();
                state->m_world_system->GetMainSceneRef().ProcessEvents();
            }
            state->m_world_system->GetMainSceneRef().FlushPhysics(*state->m_render_system);

            state->m_world_system->UpdateRendererData(*state->m_render_system);
            // Size the render-owned model matrices buffer for this frame's rigid
            // body slot count before StartFrame writes the frame's descriptor set,
            // so the handle bound for the frame is final.
            if (auto *phys_scene = state->m_world_system->GetMainSceneRef().GetPhysicsScene()) {
                state->m_render_system->GetSceneDataManager().EnsureModelMatricesCapacity(
                    phys_scene->GetGpuBuffers().rigid_body_slot_count
                );
            }

            state->m_gui_system->PrepareGUI();
            state->m_main_window->Render();

            if (state->m_render_system->StartFrame() == std::numeric_limits<uint32_t>::max()) {
                // Swapchain out of date after the recreation retry: skip this
                // frame (frame state untouched, next frame resumes cleanly).
                return true;
            }

            auto cb = state->m_render_system->GetFrameManager().BeginMainCommandBuffer();

            if (state->m_main_window->m_is_playing) {
                state->m_main_class->GetSystem<PhysicsSystem>().GPUStep(cb.GetEncoder());
            }
            // Model matrix production is NOT gated on the play state: the physics
            // driven renderers read their transforms from this buffer in both
            // states, so every rendered frame produces them, after the step and
            // before the render graph's passes.
            if (auto *phys_scene = state->m_world_system->GetMainSceneRef().GetPhysicsScene()) {
                state->m_main_class->GetSystem<PhysicsSystem>().GPUCalcModelMatrices(
                    *phys_scene, cb.GetEncoder(), state->m_render_system->GetSceneDataManager().GetModelMatricesBuffer()
                );
            }
            state->m_render_graph->RecordAllPasses(cb.GetEncoder());

            state->m_render_system->CompleteFrame(
                *state->m_render_graph->GetInternalTextureResource(state->m_final_color_id),
                state->m_render_graph->GetTextureLastAccess(state->m_final_color_id)
            );
            return true;
        },
        [state]() {
            state->m_render_system->WaitForIdle();

            // Scene teardown first (stop callbacks run against a live VM), then the VM.
            state->m_world_system->GetMainSceneRef().Clear();
            state->m_main_class->GetSystem<WorldSystem>().GetMainSceneRef().FlushCmdQueue();
            ScriptRuntime::Shutdown();

            SDL_LogVerbose(SDL_LOG_CATEGORY_APPLICATION, "Unloading Main-class");
            CleanupProject(state->m_project_path, state->m_keep_project);
        }
    );
    return 0;
}
