module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.debug.profiler:internal.profile_trace;

import std;
import :internal.profiler_core;
import vulkyrie.core.types;

#if VE_PROFILING

namespace Vulkyrie::detail {

    /** @brief Writes down when each measured scope started and ended, and turns that into a file that shows it as a timeline. */
    class ProfileTrace final {
    public:
        /** @brief How many scopes are kept per thread. They take 24 MB, but only what is used of it. */
        static constexpr u32 kMaxEventsPerThread = 1'000'000;

        ProfileTrace() = default;

        VE_DELETE_MOVE_AND_COPY(ProfileTrace);

        ~ProfileTrace() = default;

        /** @brief Returns whether scopes are written down. */
        [[nodiscard]] VE_INLINE bool Active() const noexcept {
            return 0 != mIsActive.load(std::memory_order_relaxed);
        }

        /** @brief Starts writing down. What was written down before and never saved is dropped.
         * @param now The time, from which the timeline counts. */
        void Begin(u64 now);

        /** @brief Writes down one scope. Does nothing if it started before `Begin`, or if its thread has no room left. Any thread may call it.
         * @param thread The number of the thread's table.
         * @param row What was measured.
         * @param start When it started.
         * @param end When it ended. */
        void Add(u32 thread, u32 row, u64 start, u64 end);

        /** @brief Sets what the timeline calls a thread. Any thread may call it.
         * @param thread The number of the thread's table.
         * @param name The name, of which the first 15 characters count. */
        void NameThread(u32 thread, std::string_view name);

        /** @brief Stops writing down, and writes everything as JSON, in the format that ui.perfetto.dev and chrome://tracing read.
         * @param out Where to write it.
         * @param microsecondsPerTick How long a tick is.
         * @param core What knows the names of the rows. */
        void End(std::ostream &out, f64 microsecondsPerTick, const ProfilerCore &core);

    private:
        /** @brief One scope. */
        struct Event final {
            u64 Start;
            u64 End;
            u32 Row;
        };

        /** @brief What one thread wrote down. */
        struct alignas(kThreadAlignment) Thread final {
            /** @brief Only `Begin` and `End` ever make the thread wait. */
            std::mutex Mutex;

            /** @brief The scopes, in the order they ended. */
            std::vector<Event> Events;

            /** @brief The thread's name, which ends with a 0. */
            std::array<char, 16> Name{};
        };

        /** @brief Whether scopes are written down. A number, because GCC's library inlines the read of one even in Debug. */
        std::atomic<u32> mIsActive{ 0 };

        /** @brief When `Begin` was called. Changes only while every `Mutex` is free of scopes to write down. */
        std::atomic<u64> mStart{ 0 };

        /** @brief One per table of `ProfilerCore`. */
        std::array<Thread, kMaxProfiledThreads + 1> mThreads{};
    };

} // namespace Vulkyrie::detail

#endif
