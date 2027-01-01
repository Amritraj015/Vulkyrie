module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.debug.profiler:internal.profiler_core;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

namespace Vulkyrie::detail {

    /** @brief How many rows there are. Row 0 is no name's, and the last one is for every name that finds no other. */
    inline constexpr u32 kMaxProfileRows = 1024;

    /** @brief How many threads can measure at the same time. */
    inline constexpr u32 kMaxProfiledThreads = 256;

    /** @brief How many bits of a sum in `ThreadTimes` count the calls. The others count ticks. Enough for a million calls and almost an hour per
     * frame. */
    inline constexpr u32 kProfileCallBits = 20;

    /** @brief Alignment for what only one thread writes, so that no two threads write to the same cache line. Two lines, because processors load
     * them in pairs. */
    inline constexpr usize kThreadAlignment = 128;

    /** @brief What one thread has measured since the program started. Only that thread adds to it, so measuring never waits for another one. */
    struct alignas(kThreadAlignment) ThreadTimes final {
        /** @brief How many times anything was added, so that a table without news is skipped. */
        std::atomic<u32> Changes{ 0 };

        /** @brief Whether a thread owns the table. */
        bool IsTaken{ false };

        /** @brief The sum of each row: its ticks, and in the lowest `kProfileCallBits` bits its calls. One number, so that adding to it is one
         * addition, and the end of a frame has only half as much to fetch from the other cores.
         *
         * Not atomic, because the program's tables are static, and Clang gives up if it has to run a constructor for each of their rows.
         * `std::atomic_ref` reads and writes them instead. */
        std::array<u64, kMaxProfileRows> Sums{};

        /** @brief Adds one call. Only for the thread that owns the table.
         * @param row What was measured, from `ProfilerCore::RowOf`.
         * @param ticks How long it took. */
        VE_INLINE void Add(u32 row, u64 ticks) noexcept {
            const std::atomic_ref sum{ Sums[row] };

            // A read and a write instead of one `fetch_add`, which would cost more than the rest of a scope. Nobody else writes in between.
            sum.store(sum.load(std::memory_order_relaxed) + (ticks << kProfileCallBits) + 1, std::memory_order_relaxed);
            Changes.store(Changes.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }
    };

    /** @brief Everything that `Profiler` does except reading the clock: it keeps the names, the threads and what each frame cost.
     *
     * Times come in as ticks, of any length. Any thread may call `RowOf`, `NameOf`, `ClaimThread` and `ReleaseThread`. All others are for the
     * main thread. An object takes 4 MB, but a static one starts as zeros, so the program only gets the pages that are used. */
    class ProfilerCore final {
    public:
        ProfilerCore() = default;

        VE_DELETE_MOVE_AND_COPY(ProfilerCore);

        ~ProfilerCore() = default;

        /** @brief Returns the row of a name. Names with the same text share one.
         * @param name The name.
         * @param isWait Whether a thread only waits in that time. The first call for a name decides.
         * @returns The row; never 0. */
        [[nodiscard]] u32 RowOf(StaticString name, bool isWait);

        /** @brief Returns the name of a row.
         * @param row The row, from `RowOf`. */
        [[nodiscard]] StaticString NameOf(u32 row) const noexcept {
            return mNames[row].Text;
        }

        /** @brief Gives the calling thread a table of its own.
         * @returns The table. If there is none left, one that all such threads share, and whose times are never seen. */
        [[nodiscard]] ThreadTimes &ClaimThread();

        /** @brief Takes a table back when its thread ends. The next thread goes on with its sums.
         * @param thread The table, from `ClaimThread`. */
        void ReleaseThread(ThreadTimes &thread);

        /** @brief Returns the table whose times are never seen, for a thread that has given its own back. */
        [[nodiscard]] ThreadTimes &UnseenThread() noexcept {
            return mThreads.back();
        }

        /** @brief Returns the number of a thread's table.
         * @param thread The table, from `ClaimThread`. */
        [[nodiscard]] u32 IndexOf(const ThreadTimes &thread) const noexcept {
            return static_cast<u32>(&thread - mThreads.data());
        }

        /** @brief Forgets all times. The next frame starts with the next call of `EndFrame` or `SkipFrame`.
         * @param now The time.
         * @param millisecondsPerTick How long a tick is, from now on. */
        void Restart(u64 now, f64 millisecondsPerTick);

        /** @brief Stores everything that was measured since the last call as one frame. The first call after `Restart` only starts a frame.
         * @param now The time.
         * @param mainThread The table of the thread whose waiting isn't part of `FrameTimes::Cpu`. */
        void EndFrame(u64 now, const ThreadTimes &mainThread);

        /** @brief Drops everything that was measured since the last call, and starts a new frame.
         * @param now The time. */
        void SkipFrame(u64 now);

        /** @brief Stores what the GPU took for a frame. It's added by the next `EndFrame`.
         * @param recordedAt When the CPU recorded that frame. If that was before `Restart`, nothing is stored.
         * @param times How long each part took. Parts with the same row are added up.
         * @param milliseconds How long all of it took. */
        void AddGpuFrame(u64 recordedAt, std::span<const GpuTime> times, f32 milliseconds);

        /** @brief Returns everything that was measured since `Restart`, in the order it first ran. The first call after each frame reads every
         * time that is kept. */
        [[nodiscard]] std::span<const ProfileRow> Rows();

        /** @brief Returns what the frames since `Restart` cost. */
        [[nodiscard]] const FrameTimes &Frame() const noexcept {
            return mFrame;
        }

        /** @brief Returns when the current frame started. 0 if none has since `Restart`. */
        [[nodiscard]] u64 FrameStart() const noexcept {
            return mFrameStart;
        }

    private:
        /** @brief A name, and what its row means. */
        struct Name final {
            StaticString Text;
            bool IsWait{ false };
        };

        /** @brief Where a text that was looked up before is found by its address, without comparing or waiting. */
        struct KnownText final {
            /** @brief Null if free. Written last, so whoever sees it sees the row too. */
            const char *Text;
            u32 Row;
        };

        // The next three have no initializers, for the reason that `ThreadTimes::Sums` isn't atomic.

        /** @brief What one row cost in the current frame. */
        struct RowSum final {
            u64 Ticks;
            u32 Calls;
            u32 GpuCalls;
            f32 GpuMilliseconds;
        };

        /** @brief What is known about one row since `Restart`. */
        struct RowState final {
            /** @brief The number of the first frame it ran in, from 1. 0 if none. */
            u64 FirstFrame;

            /** @brief How many times the CPU ran it in the last frame. */
            u32 Calls;

            bool RanOnCpu;
            bool RanOnGpu;
        };

        /** @brief What one row cost in one frame, in milliseconds. Negative if it wasn't measured there. */
        struct RowTimes final {
            f32 Cpu;
            f32 Gpu;
        };

        /** @brief What a thread's table held when it was last read. */
        struct Collected final {
            std::array<u64, kMaxProfileRows> Sums{};
            u32 Changes{ 0 };
        };

        /** @brief Guards adding a name, and claiming and releasing a table. */
        std::mutex mMutex;

        /** @brief The names by row. Null until the first. Never moves, so a row that is known can be read without the lock. */
        Scope<Name[]> mNames;

        /** @brief How many of them are used, counting row 0. */
        std::atomic<u32> mNameCount{ 0 };

        /** @brief A hash table of every text that was looked up. A power of two, and never more than half full. */
        std::array<KnownText, usize{ 4 } * kMaxProfileRows> mKnownTexts{};

        /** @brief How many of its places are used. */
        u32 mKnownTextCount{ 0 };

        /** @brief One table per thread, and at the end the one that is never collected or taken. */
        std::array<ThreadTimes, kMaxProfiledThreads + 1> mThreads{};

        /** @brief How many of them were ever used. */
        std::atomic<u32> mThreadCount{ 0 };

        /** @brief Whether running out of tables was reported. */
        bool mHasReportedThreads{ false };

        /** @brief What was read from each thread's table so far. */
        std::array<Collected, kMaxProfiledThreads> mCollected{};

        /** @brief What each row cost since the last frame ended. */
        std::array<RowSum, kMaxProfileRows> mSums{};

        /** @brief What is known about each row. */
        std::array<RowState, kMaxProfileRows> mStates{};

        /** @brief The times of the last `TimeHistory::kCapacity` frames. One block of `mTimesPerFrame` per frame, so that storing one only
         * writes to one place in memory. */
        std::vector<RowTimes> mTimes;

        /** @brief How many rows a block has room for. */
        usize mTimesPerFrame{ 0 };

        /** @brief How many frames were stored since `Restart`. */
        u64 mFrameCount{ 0 };

        /** @brief What `Rows` returns. */
        std::vector<ProfileRow> mRows;

        /** @brief What `mFrameCount` was when `mRows` was filled in. */
        u64 mRowsFrameCount{ 0 };

        /** @brief What `Frame` returns. */
        FrameTimes mFrame;

        /** @brief What `FrameStart` returns. */
        u64 mFrameStart{ 0 };

        /** @brief When `Restart` was last called. */
        u64 mRestartedAt{ 0 };

        /** @brief How long a tick is. */
        f32 mMillisecondsPerTick{ 0.0f };

        /** @brief How long the GPU took for the frame that arrived in this one. Empty if none did. */
        std::optional<f32> mGpuFrame;

        /** @brief Returns where the search for a text starts in `mKnownTexts`. */
        [[nodiscard]] static usize firstPlace(const char *text) noexcept;

        /** @brief Finds the row of a text that has never been looked up at this address, or adds it. */
        [[nodiscard]] u32 addName(StaticString name, bool isWait);

        /** @brief Adds what every thread measured since the last call to `mSums`.
         * @param mainThread The thread whose waits are added up.
         * @returns How many ticks it waited. */
        u64 collect(const ThreadTimes &mainThread);

        /** @brief Stores the current frame's sums in `mTimes`. */
        void storeRows();

        /** @brief Returns the block of a frame in `mTimes`.
         * @param frame The number of the frame, from 1. */
        [[nodiscard]] VE_INLINE std::span<RowTimes> timesOf(u64 frame) noexcept {
            return std::span{ mTimes }.subspan((frame - 1) % TimeHistory::kCapacity * mTimesPerFrame, mTimesPerFrame);
        }

        /** @brief Returns a number of ticks in milliseconds. */
        [[nodiscard]] VE_INLINE f32 toMilliseconds(u64 ticks) const noexcept {
            // From a signed number, which the CPU converts in one step.
            return static_cast<f32>(static_cast<i64>(ticks)) * mMillisecondsPerTick;
        }

        /** @brief Empties `mSums` and starts a new frame. */
        void beginFrame(u64 now);
    };

} // namespace Vulkyrie::detail

#endif
