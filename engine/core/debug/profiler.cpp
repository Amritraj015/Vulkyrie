module;

#include "vulkyrie_macros.hpp"

#if defined(VE_PLATFORM_LINUX)
#include <pthread.h>
#endif

module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

namespace Vulkyrie {

    namespace {

        constinit detail::ProfilerCore gCore;
        constinit detail::ProfileTrace gTrace;

        /** @brief The same moment on both clocks. */
        struct ClockStart final {
            u64 Ticks{ Profiler::Now() };
            std::chrono::steady_clock::time_point Time{ std::chrono::steady_clock::now() };
        };

        /** @brief When the program started. */
        const ClockStart gClockStart;

        /** @brief Returns the length of a tick. It gets more exact the longer the program runs. After a millisecond,
         * the error is less than 1 in 10,000. */
        [[nodiscard]] f64 millisecondsPerTick() {
            const std::chrono::duration<f64, std::milli> time = std::chrono::steady_clock::now() - gClockStart.Time;

            return time.count() / static_cast<f64>(Profiler::Now() - gClockStart.Ticks);
        }

        /** @brief The table of the calling thread. It is null until the thread measures something. */
        thread_local constinit detail::ThreadTimes *tThread = nullptr;

        /** @brief Gives the table of the calling thread back when the thread ends. */
        struct ThreadEnd final {
            ~ThreadEnd() {
                // Other destructors may still measure something after this one. They must not claim another table,
                // because nobody would give it back.
                gCore.ReleaseThread(*std::exchange(tThread, &gCore.UnseenThread()));
            }
        };

        /** @brief Gives the calling thread a table. */
        void claimThread() {
            tThread = &gCore.ClaimThread();
            static thread_local const ThreadEnd end;

            std::array<char, 16> name{};
#if defined(VE_PLATFORM_LINUX)
            pthread_getname_np(pthread_self(), name.data(), name.size());
#endif
            gTrace.NameThread(gCore.IndexOf(*tThread), name.data());
        }

        /** @brief Returns the calling thread's table. */
        [[nodiscard]] VE_INLINE detail::ThreadTimes &currentThread() {
            if (nullptr == tThread) [[unlikely]] {
                claimThread();
            }

            return *tThread;
        }

    } // namespace

    void Profiler::SetEnabled(bool enable) {
        if (enable) {
            gCore.Restart(Now(), millisecondsPerTick());
        }

        sIsEnabled.store(enable ? 1 : 0, std::memory_order_relaxed);
    }

    void Profiler::EndFrame() {
        if (!Enabled()) {
            return;
        }

        const u64 now = Now();
        const detail::ThreadTimes &thread = currentThread();

        if (gTrace.Active() && 0 != gCore.FrameStart()) [[unlikely]] {
            gTrace.Add(gCore.IndexOf(thread), gCore.RowOf("Frame", false), gCore.FrameStart(), now);
        }

        gCore.EndFrame(now, thread);
    }

    void Profiler::SkipFrame() {
        if (Enabled()) {
            gCore.SkipFrame(Now());
        }
    }

    std::span<const ProfileRow> Profiler::Rows() {
        return gCore.Rows();
    }

    const FrameTimes &Profiler::Frame() noexcept {
        return gCore.Frame();
    }

    void Profiler::BeginTrace() {
        gTrace.NameThread(gCore.IndexOf(currentThread()), "Main");
        gTrace.Begin(Now());
    }

    bool Profiler::EndTrace(const std::filesystem::path &file) {
        std::ofstream out(file);

        // This also runs if the file couldn't be opened, because the recording must end in any case.
        gTrace.End(out, 1'000.0 * millisecondsPerTick(), gCore);
        out.close();

        if (out.fail()) {
            VERROR("The profiler couldn't save the timeline in '{}'.", file.string());
        }

        return !out.fail();
    }

    u32 Profiler::RowOf(StaticString name, bool isWait) {
        return gCore.RowOf(name, isWait);
    }

    u64 Profiler::AddTime(u32 row, u64 start) noexcept {
        const u64 end = Now();
        detail::ThreadTimes &thread = currentThread();

        thread.Add(row, end - start);

        if (gTrace.Active()) [[unlikely]] {
            gTrace.Add(gCore.IndexOf(thread), row, start, end);
        }

        return end;
    }

    void Profiler::AddGpuFrame(u64 recordedAt, std::span<const GpuTime> times, f32 milliseconds) {
        gCore.AddGpuFrame(recordedAt, times, milliseconds);
    }

} // namespace Vulkyrie

#endif
