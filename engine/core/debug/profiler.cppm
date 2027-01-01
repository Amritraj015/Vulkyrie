module;

#include "vulkyrie_macros.hpp"

// For `__rdtsc`.
#if VE_PROFILING && defined(_M_X64)
#include <intrin.h>
#elif VE_PROFILING && defined(__x86_64__)
#include <x86intrin.h>
#endif

export module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

// Private: nothing in these is exported.
export import :internal.profiler_core;
export import :internal.profile_trace;

#if VE_PROFILING

export namespace Vulkyrie {

    /** @brief Measures where the time of a frame goes, on the CPU and on the GPU, in any part of the engine or an app. It starts off.
     *
     * `VE_PROFILE_SCOPE("Physics - Broadphase");` measures the rest of its block. Everything measured under one name is one row, which holds
     * that name's times in the last 1,000 frames. A scope counts for the frame that it ends in. While the profiler is off, that line only
     * reads a flag.
     *
     * Any thread may measure. Everything about frames, results and the timeline is for the thread that runs the main loop.
     *
     * It doesn't exist if `VE_PROFILING` is 0. */
    class Profiler final {
    public:
        Profiler() = delete;

        /** @brief Turns measuring on or off.
         * @param enable True forgets all earlier times and measures from the next frame on. False keeps the times so far. */
        static void SetEnabled(bool enable);

        /** @brief Returns whether anything is measured. Any thread may call it. */
        [[nodiscard]] VE_INLINE static bool Enabled() noexcept {
            return 0 != sIsEnabled.load(std::memory_order_relaxed);
        }

        /** @brief Ends a frame, which adds everything measured since the last one to the rows. `Engine` calls it, outside of every scope. */
        static void EndFrame();

        /** @brief Ends a frame that wasn't drawn. Everything measured since the last one is dropped, so that no row shows it. */
        static void SkipFrame();

        /** @brief Returns a row for each name that was measured, in the order they first ran. Valid until the next `EndFrame` or
         * `SetEnabled`. Gathers all times that are kept, so call it when somebody looks at them, not in every frame. */
        [[nodiscard]] static std::span<const ProfileRow> Rows();

        /** @brief Returns what whole frames cost. */
        [[nodiscard]] static const FrameTimes &Frame() noexcept;

        /** @brief Also writes down when each scope starts and ends, until `EndTrace`. The profiler must be on. Each thread has room for a million
         * scopes, and what comes after those is left out. */
        static void BeginTrace();

        /** @brief Ends what `BeginTrace` started, and saves a timeline with one line per thread. Open the file in ui.perfetto.dev or in
         * chrome://tracing. Saving a million scopes takes 0.4 s, and 5 s in Debug.
         * @param file Where to save it, as JSON. An older file is replaced.
         * @returns Whether it could be saved. If not, the reason is logged. */
        static bool EndTrace(const std::filesystem::path &file);

        // For code that can't use a scope, such as the frame graph, which measures many things in a row.

        /** @brief Returns the time, in ticks. Any thread may call it. */
        [[nodiscard]] VE_INLINE static u64 Now() noexcept {
#if defined(_M_X64) || defined(__x86_64__)
            // The CPU's own clock, in half the time that `steady_clock` takes. It runs at one speed, and the same on every core.
            return __rdtsc();
#else
            return static_cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
        }

        /** @brief Returns the row that the times of a name go to. Fast, because it finds a name by the address of its text. Any thread may
         * call it.
         * @param name The name. Names with the same text share a row.
         * @param isWait Whether the CPU only waits in that time. The first call for a name decides.
         * @returns The row; never 0. */
        [[nodiscard]] static u32 RowOf(StaticString name, bool isWait = false);

        /** @brief Adds the time from `start` until now to a row. Any thread may call it.
         * @param row The row, from `RowOf`.
         * @param start When it started, from `Now`.
         * @returns The time until which it counted. The next thing can start there, so that it needs no `Now` of its own. */
        static u64 AddTime(u32 row, u64 start) noexcept;

        /** @brief Adds what the GPU took for a frame. It counts for the frame that `EndFrame` ends next, although it's older than that.
         * @param recordedAt When the CPU recorded that frame, from `Now`. If that was before `SetEnabled(true)`, nothing is added.
         * @param times How long each part took. Parts with the same row are added up.
         * @param milliseconds How long all of it took. */
        static void AddGpuFrame(u64 recordedAt, std::span<const GpuTime> times, f32 milliseconds);

    private:
        /** @brief What `Enabled` returns. A number, because GCC's library inlines the read of one even in Debug. */
        static inline constinit std::atomic<u32> sIsEnabled{ 0 };
    };

    /** @brief Measures the time from its creation to its end, if the profiler is on. `VE_PROFILE_SCOPE` and `VE_PROFILE_WAIT` create it. */
    class ProfileScope final {
    public:
        /** @brief Starts measuring.
         * @param name What is measured.
         * @param isWait Whether the CPU only waits in that time. */
        VE_INLINE explicit ProfileScope(StaticString name, bool isWait = false) {
            if (Profiler::Enabled()) [[unlikely]] {
                mRow = Profiler::RowOf(name, isWait);
                mStart = Profiler::Now();
            }
        }

        VE_DELETE_MOVE_AND_COPY(ProfileScope);

        VE_INLINE ~ProfileScope() {
            if (0 != mRow) [[unlikely]] {
                Profiler::AddTime(mRow, mStart);
            }
        }

    private:
        /** @brief Where the time goes. 0 if nothing is measured. */
        u32 mRow{ 0 };

        /** @brief When it was created. */
        u64 mStart{ 0 };
    };

} // namespace Vulkyrie

#endif
