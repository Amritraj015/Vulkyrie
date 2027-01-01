module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.debug.profiler:internal.profile_trace;

import std;
import :internal.profiler_core;
import vulkyrie.core.types;

#if VE_PROFILING

namespace Vulkyrie::detail {

    /** @brief Records when each measured scope started and ended, and writes that as a timeline. */
    class ProfileTrace final {
    public:
        /** @brief How many scopes are kept per thread. They need 24 MB of address space, but only the part that is used
         * takes memory. */
        static constexpr u32 kMaxEventsPerThread = 1'000'000;

        ProfileTrace() = default;

        VE_DELETE_MOVE_AND_COPY(ProfileTrace);

        ~ProfileTrace() = default;

        /** @brief Returns whether scopes are being recorded. */
        [[nodiscard]] VE_INLINE bool Active() const noexcept {
            return 0 != mIsActive.load(std::memory_order_relaxed);
        }

        /** @brief Starts recording. Scopes that were recorded before and never saved are dropped.
         * @param now The current time, at which the timeline starts. */
        void Begin(u64 now);

        /** @brief Records one scope. It does nothing if the scope started before `Begin`, or if its thread has no room
         * left. Any thread may call it.
         * @param thread The index of the thread's table.
         * @param row The row of the measured name.
         * @param start When the scope started.
         * @param end When the scope ended. */
        void Add(u32 thread, u32 row, u64 start, u64 end);

        /** @brief Sets the name of a thread in the timeline. Any thread may call it.
         * @param thread The index of the thread's table.
         * @param name The name. Only its first 15 characters are used. */
        void NameThread(u32 thread, std::string_view name);

        /** @brief Stops recording and writes everything as JSON, in the format that ui.perfetto.dev and
         * chrome://tracing read.
         * @param out Where to write it.
         * @param microsecondsPerTick The length of a tick.
         * @param core Knows the names of the rows. */
        void End(std::ostream &out, f64 microsecondsPerTick, const ProfilerCore &core);

    private:
        /** @brief One scope. */
        struct Event final {
            u64 Start;
            u64 End;
            u32 Row;
        };

        /** @brief Everything that one thread recorded. */
        struct alignas(kThreadAlignment) Thread final {
            /** @brief Protects `Scopes`. A thread only ever has to wait for `Begin` and `End`. */
            std::mutex Mutex;

            /** @brief The scopes, in the order in which they ended. */
            std::vector<Event> Events;

            /** @brief The name of the thread, with a null terminator. */
            std::array<char, 16> Name{};
        };

        /** @brief Whether scopes are being recorded. It is a number, because GCC's library inlines loading an atomic
         * number even in Debug, but not loading an atomic `bool`. */
        std::atomic<u32> mIsActive{ 0 };

        /** @brief When `Begin` was called. It only changes while `Begin` holds every `Mutex`. */
        std::atomic<u64> mStart{ 0 };

        /** @brief One element for each table of `ProfilerCore`. */
        std::array<Thread, kMaxProfiledThreads + 1> mThreads{};
    };

} // namespace Vulkyrie::detail

#endif
