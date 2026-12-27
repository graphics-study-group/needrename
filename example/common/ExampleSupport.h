#ifndef ENGINE_EXAMPLE_SUPPORT_INCLUDED
#define ENGINE_EXAMPLE_SUPPORT_INCLUDED

#include <SDL3/SDL.h>

#include <exception>
#include <functional>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace ExampleSupport {
    /** @brief Use the browser preload directory as the engine data root. */
    inline void PointDataRootAtPreload() {
#if defined(__EMSCRIPTEN__)
        setenv("NEEDRENAME_DATA_ROOT", "/", 0);
#endif
    }

    /**
     * @brief Log a fatal error and notify the browser overlay when available.
     *
     * @param message Error text.
     * @return Exit status 1.
     */
    inline int ReportFatal(const char *message) {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
#if defined(__EMSCRIPTEN__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
        // clang-format off
        EM_ASM({ if (typeof ReportHalt === 'function') { ReportHalt(UTF8ToString($0)); } }, message);
        // clang-format on
#pragma clang diagnostic pop
#endif
        return 1;
    }

    /**
     * @brief Drive frames on the desktop or browser event loop.
     *
     * Browser registration unwinds the caller. Capture shared frame state by value.
     * @param frame Return true to continue or false to finish.
     * @param finish Optional callback invoked once on normal completion.
     */
    inline void RunExampleLoop(std::function<bool()> frame, std::function<void()> finish = {}) {
#if defined(__EMSCRIPTEN__)
        auto *callbacks =
            new std::pair<std::function<bool()>, std::function<void()>>(std::move(frame), std::move(finish));
        emscripten_set_main_loop_arg(
            [](void *data) {
                auto *callbacks = static_cast<std::pair<std::function<bool()>, std::function<void()>> *>(data);
                bool keep_running = true;
                try {
                    keep_running = callbacks->first();
                } catch (const std::exception &error) {
                    ReportFatal(error.what());
                    emscripten_cancel_main_loop();
                    return;
                } catch (...) {
                    ReportFatal("unhandled exception escaping a frame");
                    emscripten_cancel_main_loop();
                    return;
                }
                if (keep_running) {
                    return;
                }
                emscripten_cancel_main_loop();
                if (callbacks->second) {
                    callbacks->second();
                }
            },
            callbacks,
            0,
            true
        );
#else
        while (frame()) {
        }
        if (finish) {
            finish();
        }
#endif
    }
} // namespace ExampleSupport

#endif // ENGINE_EXAMPLE_SUPPORT_INCLUDED
