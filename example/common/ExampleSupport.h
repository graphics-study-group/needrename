#ifndef ENGINE_EXAMPLE_SUPPORT_INCLUDED
#define ENGINE_EXAMPLE_SUPPORT_INCLUDED

// The pieces every browser-capable example used to hand-roll: the data root a page
// is given, the loop that drives its frames, and the report a fatal failure produces.
// Keeping them here is what makes the examples read the same on both targets.

#include <SDL3/SDL.h>

#include <exception>
#include <functional>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace ExampleSupport {
    /// @brief Point the engine's data root at the tree the browser preloads.
    ///
    /// The engine resolves its data root by looking next to the executable. A page has no
    /// such place, so the build preloads the tree at `/` and the root is pointed there.
    /// On the desktop this is a no-op: the locator's own resolution is correct there.
    inline void PointDataRootAtPreload() {
#if defined(__EMSCRIPTEN__)
        setenv("NEEDRENAME_DATA_ROOT", "/", 0);
#endif
    }

    /// @brief Report a failure the run cannot continue past.
    ///
    /// The critical line goes to the console on both targets; on the browser the same message goes
    /// onto the page overlay, so a person sees what happened instead of a canvas that stopped.
    /// How the run stops stays with the caller: a desktop executable returns non-zero, a page
    /// cancels its frame loop.
    ///
    /// @param message What went wrong, in the words of the code that failed.
    /// @return The status a caller's `main` returns for this failure; always non-zero.
    inline int ReportFatal(const char *message) {
        SDL_LogCritical(SDL_LOG_CATEGORY_APPLICATION, "%s", message);
#if defined(__EMSCRIPTEN__)
        // The shell's hook is called by name and guarded, so a page whose shell has none keeps the
        // console line and reports nothing on the page. `$0` is EM_ASM's argument placeholder,
        // which clang reads as a dollar-sign identifier before Emscripten turns the text into JS.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
        EM_ASM({ if (typeof ReportHalt === 'function') { ReportHalt(UTF8ToString($0)); } }, message);
#pragma clang diagnostic pop
#endif
        return 1;
    }

    /// @brief Run `frame` once per animation frame until it reports the run is over.
    ///
    /// The browser form registers the frame with the page's main loop - the page owns
    /// the turns, and a loop that sleeps inside `main` is what holds them - and the
    /// caller's `main` does not continue past this call. Whatever a run does when it
    /// ends therefore belongs in `finish`, which both targets call exactly once after
    /// the last frame.
    ///
    /// The desktop form is a plain `while`, which is what keeps a native run's exit
    /// status and post-loop work exactly where they were.
    ///
    /// @note On the browser this call leaves the caller's frame behind: the registration ends with
    ///       the browser's `unwind` sentinel, and wasm exceptions run the destructors of the frames
    ///       it crosses. Whatever the callbacks use must be owned outside those frames - capture an
    ///       object by value (the editor example's `RunState`), not `main`'s locals.
    ///
    /// @param frame Called each frame; returns true to keep running.
    /// @param finish Called once, after the last frame, on both targets.
    inline void RunExampleLoop(std::function<bool()> frame, std::function<void()> finish = {}) {
#if defined(__EMSCRIPTEN__)
        // The registration carries the callbacks in one heap struct: a main-loop argument is
        // a single pointer, and the loop outlives the call that installs it.
        auto *callbacks =
            new std::pair<std::function<bool()>, std::function<void()>>(std::move(frame), std::move(finish));
        emscripten_set_main_loop_arg(
            [](void *data) {
                auto *callbacks = static_cast<std::pair<std::function<bool()>, std::function<void()>> *>(data);
                // A frame runs on a stack of its own, outside `main`'s extent: an exception
                // escaping it has nowhere to be caught, so it becomes a report and a stop.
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
                // The finish callback belongs to a run that ended on its own terms; a halt is
                // terminal and does not run it.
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
