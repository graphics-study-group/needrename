#ifndef ENGINE_EXAMPLE_SUPPORT_INCLUDED
#define ENGINE_EXAMPLE_SUPPORT_INCLUDED

// The pieces every browser-capable example used to hand-roll: the data root a page
// is given, and the loop that drives its frames. Keeping them here is what makes
// the examples read the same on both targets.

#include <SDL3/SDL.h>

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
    /// @param frame Called each frame; returns true to keep running.
    /// @param finish Called once, after the last frame, on both targets.
    inline void RunExampleLoop(std::function<bool()> frame, std::function<void()> finish = {}) {
#if defined(__EMSCRIPTEN__)
        // The registration carries the callbacks in one heap struct: a main-loop argument is
        // a single pointer, and the loop outlives the call that installs it.
        auto *callbacks = new std::pair<std::function<bool()>, std::function<void()>>(
            std::move(frame), std::move(finish)
        );
        emscripten_set_main_loop_arg(
            [](void *data) {
                auto *callbacks = static_cast<std::pair<std::function<bool()>, std::function<void()>> *>(data);
                if (callbacks->first()) {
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
