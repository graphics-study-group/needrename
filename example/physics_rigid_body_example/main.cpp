// A rigid-body scene driven by the engine's physics app, on a desktop window or a browser canvas.
//
// The scene is the smallest one that makes motion obvious: a stack of boxes dropped onto a ground
// plane, plus two spheres rolling off the top of it. If the simulation is not running the stack
// hangs in the air where it was placed, which is exactly what a picture of the first frame shows;
// a later frame with the stack collapsed is the evidence that bodies moved.
//
// The loop is the same code in both builds and is driven differently: the browser calls it from its
// own animation loop, and the desktop build runs it in a `while`.

#include <PhysicsApp.h>

#include <Physics/PhysicsSpirvLoader.h>
#include <Rhi/Pipeline/ShaderInterfaceDescription.h>

#include <SDL3/SDL.h>
#include <glm.hpp>
#include <gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#include "../common/ExampleSupport.h"

using namespace AppPhysics;

namespace {
    constexpr uint32_t kScreenWidth = 1280;
    constexpr uint32_t kScreenHeight = 720;
    /// Frames after which a finite run reports and stops. A browser page has to end on its own.
    constexpr uint32_t kDefaultFrames = 600;
    /// The joint smoke needs enough steps for the chain to swing clear of its start
    /// pose, and no more: it is a correctness run, not a benchmark.
    constexpr uint32_t kDefaultJointFrames = 120;
    /// How often a body's position is logged, so a run says whether anything moved.
    constexpr uint32_t kLogEveryFrames = 60;
    /// A hinge holds its child at the radius it was created with and a fixed joint
    /// holds the relative transform it was created with; both are measured against
    /// that initial geometry.
    constexpr float kJointErrorTolerance = 5e-2f;
    /// The chain has to swing this far down for the measurement to mean anything.
    constexpr float kJointMotionThreshold = 0.05f;
    /// The browser's baseline storage-buffer budget, which no physics shader may exceed.
    constexpr uint32_t kBrowserStorageBufferBudget = 16u;

    std::unique_ptr<PhysicsApp> g_app{};
    uint32_t g_frames{0};
    uint32_t g_frame_limit{kDefaultFrames};
    /// True on the web, where the demo runs until the page is closed and `?frames=N` bounds it.
    bool g_unlimited_frames{false};
    BodyId g_probe_body{INVALID_BODY_ID};
    glm::vec3 g_probe_start{};
    /// The joint smoke's verdict, kept by the loop's finish callback for the desktop
    /// run's exit status.
    int g_joint_smoke_exit{0};

    // ── Joint smoke (`?joints=1`) ─────────────────────────────────────────
    //
    // A browser page has no CTest entry, so the joint solve's browser coverage is a
    // finite run of this page that reports a number instead of a picture: a mixed
    // fixed-and-hinge fixture whose constraint error is measured when the run
    // ends, plus an audit of the baked shader interfaces against the browser's
    // storage-buffer budget.
    bool g_joint_smoke{false};
    uint32_t g_joint_frames{kDefaultJointFrames};
    /// The pendulum's two links, the body fixed to the second one, and the static
    /// anchor. Distances between them are the joint errors the smoke reports.
    BodyId g_hinge_anchor{INVALID_BODY_ID};
    BodyId g_hinge_link{INVALID_BODY_ID};
    BodyId g_hinge_tip{INVALID_BODY_ID};
    BodyId g_fixed_bob{INVALID_BODY_ID};
    float g_hinge_radius_initial{0.0f};
    float g_hinge_tip_initial{0.0f};
    float g_fixed_offset_initial{0.0f};
    glm::vec3 g_link_start{};

    /// The joint smoke's fixture: a static anchor, a two-link hinge pendulum hanging
    /// off it, and one body fixed to the pendulum's tip.
    ///
    /// Both joint types are therefore present, so the run exercises both per-color
    /// kernels in the fixed-then-hinge order the solver records them in. Each
    /// link's distance to its parent is the number the run checks at the end.
    void BuildJointScene(PhysicsApp &app) {
        constexpr glm::vec3 kLinkHalf{0.2f, 0.2f, 0.2f};
        constexpr glm::vec3 kAnchorPosition{0.0f, 0.0f, 3.0f};
        constexpr glm::vec3 kBendAxis{0.0f, 1.0f, 0.0f};

        g_hinge_anchor = app.AddBox({
            .position = kAnchorPosition,
            .half_extents = {0.15f, 0.15f, 0.15f},
            .mass = 0.0f,
            .kinematic = true,
            .color = "white",
        });
        g_hinge_link = app.AddBox({
            .position = kAnchorPosition + glm::vec3(1.0f, 0.0f, 0.0f),
            .half_extents = kLinkHalf,
            .mass = 1.0f,
            .color = "blue",
        });
        g_hinge_tip = app.AddBox({
            .position = kAnchorPosition + glm::vec3(2.0f, 0.0f, 0.0f),
            .half_extents = kLinkHalf,
            .mass = 1.0f,
            .color = "red",
        });
        g_fixed_bob = app.AddBox({
            .position = kAnchorPosition + glm::vec3(2.6f, 0.0f, 0.0f),
            .half_extents = {0.15f, 0.15f, 0.15f},
            .mass = 0.5f,
            .color = "green",
        });

        app.AddHingeJoint(g_hinge_anchor, g_hinge_link, {.axis_obj1 = kBendAxis, .anchor_obj1 = {0.0f, 0.0f, 0.0f}});
        app.AddHingeJoint(g_hinge_link, g_hinge_tip, {.axis_obj1 = kBendAxis, .anchor_obj1 = {0.0f, 0.0f, 0.0f}});
        // A fixed joint between the pendulum's tip and a bob hanging off it: one more
        // constraint family, in its own color.
        app.AddFixedJoint(g_hinge_tip, g_fixed_bob, {});

        app.AddDirectionalLight({.direction = {0.0f, 0.0f, -1.0f}, .intensity = 1.0f, .cast_shadow = true});
        app.AddDirectionalLight({.direction = {1.0f, 1.0f, -1.0f}, .intensity = 0.6f, .cast_shadow = false});
        app.SetCameraPose(glm::vec3(5.5f, -7.0f, 4.0f), glm::vec3(0.0f, 0.0f, 2.0f));
    }

    /// Record the geometry the joint smoke measures against.
    ///
    /// Body state is only readable once the scene is committed, so this runs after
    /// `CommitScene` and before the first step: the distances it records are the ones
    /// the joints are supposed to hold.
    void CaptureJointReference() {
        const BodyState anchor_state = g_app->GetBodyState(g_hinge_anchor);
        const BodyState link_state = g_app->GetBodyState(g_hinge_link);
        const BodyState tip_state = g_app->GetBodyState(g_hinge_tip);
        const BodyState bob_state = g_app->GetBodyState(g_fixed_bob);
        g_hinge_radius_initial = glm::length(link_state.position - anchor_state.position);
        g_hinge_tip_initial = glm::length(tip_state.position - link_state.position);
        g_fixed_offset_initial = glm::length(bob_state.position - tip_state.position);
        g_link_start = link_state.position;
        SDL_Log(
            "joint smoke: reference hinge radii %.4f m and %.4f m, fixed offset %.4f m",
            g_hinge_radius_initial,
            g_hinge_tip_initial,
            g_fixed_offset_initial
        );
    }

    /// A pyramid of boxes with two spheres above it, on a large kinematic ground plane.
    void BuildScene(PhysicsApp &app) {
        // Z is up. The ground is a big thin box.
        app.AddBox({
            .position = {0.0f, 0.0f, -0.5f},
            .half_extents = {50.0f, 50.0f, 0.5f},
            .mass = 0.0f,
            .kinematic = true,
            .color = "white",
        });

        // A five-high stack, each layer a row of boxes. It collapses when the solver runs.
        constexpr int kLayers = 5;
        const glm::vec3 half_extents(0.25f, 0.25f, 0.25f);
        for (int layer = 0; layer < kLayers; ++layer) {
            const int count = kLayers - layer;
            for (int i = 0; i < count; ++i) {
                const glm::vec3 position(
                    -0.5f * static_cast<float>(count - 1) + static_cast<float>(i),
                    0.0f,
                    half_extents.z + 2.0f * half_extents.z * static_cast<float>(layer) + 0.05f
                );
                app.AddBox({
                    .position = position,
                    .half_extents = half_extents,
                    .mass = 0.5f,
                    .color = (layer % 2 == 0) ? "blue" : "red",
                });
            }
        }

        // Two spheres placed above the stack, so they fall and roll off it.
        g_probe_body = app.AddSphere({
            .position = {0.0f, 0.0f, 4.0f},
            .radius = 0.28f,
            .mass = 1.0f,
            .color = "green",
        });
        g_probe_start = glm::vec3(0.0f, 0.0f, 4.0f);
        app.AddSphere({
            .position = {0.9f, 0.4f, 5.0f},
            .radius = 0.28f,
            .mass = 1.0f,
            .color = "orange",
        });

        app.AddDirectionalLight({.direction = {0.0f, 0.0f, -1.0f}, .intensity = 1.0f, .cast_shadow = true});
        app.AddDirectionalLight({.direction = {1.0f, 1.0f, -1.0f}, .intensity = 0.6f, .cast_shadow = false});

        // Looking down at the stack from the front, close enough that the boxes fill the frame.
        app.SetCameraPose(glm::vec3(5.5f, -6.5f, 5.0f), glm::vec3(0.0f, 0.0f, 1.0f));
#if defined(__EMSCRIPTEN__)
        // ?cam=N shifts the camera by N units: a capture that reflects it is a fresh capture, which
        // is what separates a stale screenshot from a scene that did not move.
        {
            const char *search = emscripten_run_script_string("window.location.search");
            const char *marker = search != nullptr ? std::strstr(search, "cam=") : nullptr;
            if (marker != nullptr) {
                const float offset = static_cast<float>(std::atof(marker + 4));
                SDL_Log("physics example: camera offset %.2f", offset);
                app.SetCameraPose(glm::vec3(5.5f + offset, -6.5f, 5.0f + offset), glm::vec3(0.0f, 0.0f, 1.0f));
            }
        }
#endif
    }

    /// What the browser storage-buffer audit found across the baked physics shaders.
    struct StorageAudit {
        /// True when this backend's shader bake writes interface descriptions, which is
        /// what makes the budget auditable at all.
        bool applicable{false};
        bool ok{true};
        uint32_t shader_count{0};
        uint32_t max_storage_buffers{0};
        std::string widest_shader{};
        uint32_t fixed_color_storage_buffers{0};
        uint32_t hinge_color_storage_buffers{0};
    };

    /// Read every baked physics interface description and count its storage buffers.
    ///
    /// WebGPU rejects a pipeline whose shader declares more than 16 storage buffers per
    /// stage, and the engine asks for no higher limit. This audit states the contract
    /// directly instead of inferring it from a rendering that happens to look right.
    StorageAudit AuditStorageBudget() {
        StorageAudit audit{};
#if !defined(ENGINE_RHI_BACKEND_WEBGPU)
        // Only the WebGPU bake writes interface descriptions: a Vulkan build carries
        // SPIR-V and reflects it at runtime, so there is no baked interface to audit.
        // The browser is the backend the budget exists for, so this is where it applies.
        return audit;
#else
        audit.applicable = true;

        std::error_code error;
        const std::filesystem::path root = Engine::PhysicsSpirvDir();
        std::filesystem::recursive_directory_iterator it(root, error);
        const std::filesystem::recursive_directory_iterator end;
        for (; !error && it != end; it.increment(error)) {
            if (!it->is_regular_file()) continue;
            const std::string filename = it->path().filename().string();
            constexpr const char *kSuffix = ".iface.json";
            if (filename.size() <= std::strlen(kSuffix)
                || filename.compare(filename.size() - std::strlen(kSuffix), std::strlen(kSuffix), kSuffix) != 0) {
                continue;
            }

            const auto description = Engine::Rhi::ShaderInterfaceDescription::FromFile(it->path());
            if (!description.has_value()) {
                SDL_LogError(
                    SDL_LOG_CATEGORY_APPLICATION,
                    "joint smoke: could not read the interface description %s",
                    it->path().string().c_str()
                );
                audit.ok = false;
                continue;
            }

            uint32_t storage_buffers = 0;
            for (const auto &binding : description->bindings) {
                if (binding.kind == "storage-buffer") ++storage_buffers;
            }

            ++audit.shader_count;
            if (storage_buffers > audit.max_storage_buffers) {
                audit.max_storage_buffers = storage_buffers;
                audit.widest_shader = filename;
            }
            if (filename.find("accumulate_fixed_position") != std::string::npos) {
                audit.fixed_color_storage_buffers = storage_buffers;
            }
            if (filename.find("accumulate_hinge_position") != std::string::npos) {
                audit.hinge_color_storage_buffers = storage_buffers;
            }
        }

        if (error) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "joint smoke: the SPIR-V tree could not be walked");
            audit.ok = false;
        }
        if (audit.shader_count == 0u) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "joint smoke: no baked physics interface was found");
            audit.ok = false;
        }
        if (audit.max_storage_buffers > kBrowserStorageBufferBudget) {
            audit.ok = false;
        }
        if (audit.fixed_color_storage_buffers == 0u || audit.hinge_color_storage_buffers == 0u) {
            audit.ok = false;
        }
        return audit;
#endif
    }

    /// Measure the joint fixture's constraint error and report a verdict.
    ///
    /// The errors are the distances the joints exist to hold: a hinge keeps its child at
    /// the radius it was created with, and a fixed joint keeps the relative transform it
    /// was created with. A run whose chain never moved is not a pass, so the travel is
    /// part of the verdict.
    int ReportJointSmoke() {
        const BodyState anchor_state = g_app->GetBodyState(g_hinge_anchor);
        const BodyState link_state = g_app->GetBodyState(g_hinge_link);
        const BodyState tip_state = g_app->GetBodyState(g_hinge_tip);
        const BodyState bob_state = g_app->GetBodyState(g_fixed_bob);

        const float hinge_radius_error =
            std::fabs(glm::length(link_state.position - anchor_state.position) - g_hinge_radius_initial);
        const float hinge_tip_error =
            std::fabs(glm::length(tip_state.position - link_state.position) - g_hinge_tip_initial);
        const float fixed_offset_error =
            std::fabs(glm::length(bob_state.position - tip_state.position) - g_fixed_offset_initial);
        const float travelled = glm::length(link_state.position - g_link_start);
        const StorageAudit audit = AuditStorageBudget();

        SDL_Log(
            "joint smoke: frames %u, hinge radius error %.5f m, hinge tip error %.5f m, fixed offset error %.5f m, "
            "link travelled %.4f m",
            g_frames,
            hinge_radius_error,
            hinge_tip_error,
            fixed_offset_error,
            travelled
        );
        SDL_Log(
            "joint smoke: storage audit %s, %u shaders, widest %u of %u buffers (%s), per-color kernels %u/%u buffers",
            !audit.applicable ? "not applicable" : (audit.ok ? "PASS" : "FAIL"),
            audit.shader_count,
            audit.max_storage_buffers,
            kBrowserStorageBufferBudget,
            audit.widest_shader.c_str(),
            audit.fixed_color_storage_buffers,
            audit.hinge_color_storage_buffers
        );

        const bool joints_held = hinge_radius_error <= kJointErrorTolerance && hinge_tip_error <= kJointErrorTolerance
                                 && fixed_offset_error <= kJointErrorTolerance;
        const bool moved = travelled >= kJointMotionThreshold;
        const bool passed = joints_held && moved && audit.ok;

        SDL_Log(
            "joint smoke: %s (joints held %s, chain moved %s, storage budget %s)",
            passed ? "PASS" : "FAIL",
            joints_held ? "yes" : "no",
            moved ? "yes" : "no",
            audit.ok ? "yes" : "no"
        );
        return passed ? 0 : 1;
    }

    /// One frame: advance the simulation and draw it.
    void Frame() {
        if (!g_app->IsPaused()) {
            g_app->Step();
        }
        g_app->RenderNextFrame();

        ++g_frames;
        // The probe reads a body's state, which maps a readback buffer. On the web that map is a
        // yield-and-wait (the GPU-side copy is queue-ordered after the step), so it is affordable
        // on a log cadence - and it is the only thing that turns "the picture looks different"
        // into "the bodies moved this far".
        if (g_probe_body != INVALID_BODY_ID && g_frames % kLogEveryFrames == 0) {
            const BodyState state = g_app->GetBodyState(g_probe_body);
            SDL_Log(
                "physics example: frame %u, probe z %.3f (started %.3f), moved %.3f m",
                g_frames,
                state.position.z,
                g_probe_start.z,
                glm::length(state.position - g_probe_start)
            );
        }
    }

    bool ShouldStop() {
        return g_app->ShouldQuit() || (!g_unlimited_frames && g_frames >= g_frame_limit);
    }
} // namespace

int RunExample(int argc, char **argv);

int main(int argc, char **argv) {
    try {
        return RunExample(argc, argv);
    } catch (const std::exception &error) {
        // The other examples have caught at this level all along; this one did not. The shared
        // report keeps the desktop contract and adds the page overlay on the browser.
        return ExampleSupport::ReportFatal(error.what());
    }
}

int RunExample(int argc, char **argv) {
    // A leading number bounds the run; any other argument selects a mode below.
    if (argc > 1 && argv[1][0] >= '0' && argv[1][0] <= '9') {
        g_frame_limit = static_cast<uint32_t>(std::stoul(argv[1]));
    }
#if defined(__EMSCRIPTEN__)
    // A demo page keeps running; a headless capture bounds the run with `?frames=N` in the URL.
    // The argument still wins when the shell supplies one.
    g_unlimited_frames = argc <= 1;
    {
        const char *search = emscripten_run_script_string("window.location.search");
        // ?joints=1 runs the joint smoke instead of the stack: a mixed fixed-and-hinge
        // fixture with a numerical verdict, so the browser has a joint correctness path
        // that does not depend on reading a picture.
        if (search != nullptr && std::strstr(search, "joints=1") != nullptr) {
            g_joint_smoke = true;
            g_frame_limit = kDefaultJointFrames;
            g_unlimited_frames = false;
        }
        const char *marker = search != nullptr ? std::strstr(search, "frames=") : nullptr;
        if (marker != nullptr) {
            const uint32_t frames = static_cast<uint32_t>(std::atoi(marker + 7));
            g_frame_limit = frames;
            g_unlimited_frames = frames == 0u;
        }
    }
#else
    // A native run of the same page is what the smoke is checked against on a desktop:
    // the first argument is the frame count, and `joints` selects the fixture.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "joints") == 0) {
            g_joint_smoke = true;
            g_frame_limit = kDefaultJointFrames;
        }
    }
#endif

    CreateInfo info{};
    info.mode = AppMode::Windowed;
    info.resol_x = kScreenWidth;
    info.resol_y = kScreenHeight;
    info.window_title = "Physics rigid body example";

    // The engine resolves its data root by looking next to the executable; a browser page
    // has no such place, so the shared utility points the root at the preloaded tree.
    ExampleSupport::PointDataRootAtPreload();

    g_app = PhysicsApp::Create(info);
    if (g_app == nullptr) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "physics example: the app could not be created");
        return 1;
    }

    if (g_joint_smoke) {
        BuildJointScene(*g_app);
    } else {
        BuildScene(*g_app);
    }
    g_app->CommitScene();
    if (g_joint_smoke) {
        CaptureJointReference();
    }
#if defined(__EMSCRIPTEN__)
    // A headless capture takes the first presented frame, so a run that has to show a settled scene
    // steps the solver before rendering once: ?warmup=N in the page URL picks how many.
    {
        const char *search = emscripten_run_script_string("window.location.search");
        const char *marker = search != nullptr ? std::strstr(search, "warmup=") : nullptr;
        if (marker != nullptr) {
            const int steps = std::atoi(marker + 7);
            SDL_Log("physics example: warm-up %d steps before the first frame", steps);
            for (int i = 0; i < steps; ++i) {
                g_app->Step();
            }
        }
    }
#endif
    g_app->Resume();
    if (g_unlimited_frames) {
        SDL_Log("physics example: scene committed, running until the page closes");
    } else {
        SDL_Log("physics example: scene committed, %u frames planned", g_frame_limit);
    }

    // One loop for both targets via the shared helper: the desktop runs a plain `while`,
    // and the browser hands each frame to the page's own animation loop - a loop that
    // sleeps inside `main` was what held the turns the device callbacks need.
    ExampleSupport::RunExampleLoop(
        []() {
            if (ShouldStop()) {
                return false;
            }
            Frame();
            return true;
        },
        []() {
            SDL_Log("physics example: %u frames, done", g_frames);
            // The joint smoke's verdict is a logged number, so a capture harness can read
            // it from the console without interpreting the image. The desktop run keeps
            // it as the exit status; a browser page has no exit status to keep.
            if (g_joint_smoke) {
                g_joint_smoke_exit = ReportJointSmoke();
            }
        }
    );
#if defined(__EMSCRIPTEN__)
    // The browser loop owns the rest of the program; this line is never reached.
    return 0;
#else
    return g_joint_smoke ? g_joint_smoke_exit : 0;
#endif
}
