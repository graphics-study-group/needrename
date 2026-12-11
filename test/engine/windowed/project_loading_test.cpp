#include <Core/FileSystem/DataRoot.h>
#include <SDL3/SDL.h>
#include <cassert>
#include <fstream>
#include <iostream>

#include <Asset/AssetDatabase/FileSystemDatabase.h>
#include <Asset/AssetManager/AssetManager.h>
#include <Core/Functional/SDLWindow.h>
#include <Framework/Component/RenderComponent/CameraComponent.h>
#include <Framework/MainClass.h>
#include <Framework/World/WorldSystem.h>
#include <Render/FullRenderSystem.h>
#include <Render/Pipeline/RenderGraph/RenderGraph.h>
#include <Script/ScriptRuntime.h>

using namespace Engine;

int main(int argc, char **argv) {
    int64_t max_frame_count = std::numeric_limits<int64_t>::max();
    if (argc > 1) {
        max_frame_count = std::atoll(argv[1]);
        if (max_frame_count == 0) return -1;
    }

    std::filesystem::path project_path(ProjectsDir());
    project_path = project_path / "test_project";

    SDL_Init(SDL_INIT_VIDEO);

    StartupOptions opt{.resol_x = 1280, .resol_y = 720, .title = "Project Loading Test"};

    auto cmc = MainClass::GetInstance();
    cmc->Initialize(&opt, SDL_INIT_VIDEO, SDL_LOG_PRIORITY_VERBOSE);
    // The frame pipeline is a script asset: the VM comes up with the engine, before
    // anything (a level or this test) can install a graph.
    ScriptRuntime::Initialize();
    cmc->LoadBuiltinAssets(BuiltinAssetsDir());

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Loading project");
    cmc->LoadProject(project_path);
    // A level that names no pipeline script leaves the frame to the built-in default.
    if (!cmc->HasRenderGraph() && !cmc->InstallDefaultPipeline()) {
        std::cerr << "project_loading_test: the default pipeline did not install" << std::endl;
        return 1;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Entering main loop");
    cmc->LoopFinite(max_frame_count);

    // The graph holds the pipeline script's callbacks: drop it before the VM.
    cmc->SetRenderGraph(nullptr, RGTextureHandle{});
    ScriptRuntime::Shutdown();
    return 0;
}
