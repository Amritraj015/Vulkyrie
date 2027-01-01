module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.debug.profile_times;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

export namespace Vulkyrie {

    /** @brief The average, the 99th percentile and the maximum of a list of times, in milliseconds. All values are 0 if
     * the list is empty. */
    struct TimeSummary final {
        /** @brief The average, which hides single slow frames. */
        f32 Average{ 0.0f };

        /** @brief The 99th percentile: 99 of 100 times are at most this long. */
        f32 Percentile99{ 0.0f };

        /** @brief The longest time. */
        f32 Worst{ 0.0f };
    };

    /** @brief The last 1,000 times of one thing, in milliseconds. */
    class TimeHistory final {
    public:
        /** @brief How many times are kept. */
        static constexpr u32 kCapacity = 1000;

        /** @brief Adds a time. Once `kCapacity` times are stored, it replaces the oldest one.
         * @param milliseconds The time. */
        VE_INLINE void Add(f32 milliseconds) noexcept {
            mTimes[mNext] = milliseconds;
            mNext = mNext + 1 < kCapacity ? mNext + 1 : 0;
            mCount = std::min(mCount + 1, kCapacity);
        }

        /** @brief Returns how many times are kept. */
        [[nodiscard]] VE_INLINE u32 Count() const noexcept {
            return mCount;
        }

        /** @brief Returns one time.
         * @param index The position, where 0 is the oldest time. It must be below `Count()`. */
        [[nodiscard]] VE_INLINE f32 At(u32 index) const noexcept {
            VASSERT(index < mCount, "TimeHistory::At: there is no time {}, only {}.", index, mCount);

            return mTimes[(mNext + kCapacity - mCount + index) % kCapacity];
        }

        /** @brief Returns the newest time, or 0 if there is none. */
        [[nodiscard]] VE_INLINE f32 Latest() const noexcept {
            return 0 == mCount ? 0.0f : At(mCount - 1);
        }

        /** @brief Calculates the summary. It reads every time, so call it only when somebody looks at the result.
         * @returns The average, the 99th percentile and the maximum. */
        [[nodiscard]] TimeSummary Summarize() const;

    private:
        /** @brief The times, as a ring buffer. The oldest one is at 0 until the buffer is full, and at `mNext` after
         * that. */
        std::array<f32, kCapacity> mTimes{};

        /** @brief How many times are stored. */
        u32 mCount{ 0 };

        /** @brief Where the next time is written. */
        u32 mNext{ 0 };
    };

    /** @brief What everything that was measured under one name cost in the last frames. A frame in which it didn't run
     * counts as 0. */
    struct ProfileRow final {
        /** @brief The name. */
        StaticString Name;

        /** @brief The CPU time, added up over all calls on all threads. It is empty if only the GPU ran it. */
        TimeHistory Cpu;

        /** @brief The GPU time. It is empty if only the CPU ran it, or if the GPU has no timestamps. */
        TimeHistory Gpu;

        /** @brief How many times the CPU ran it in the last frame. */
        u32 Calls{ 0 };
    };

    /** @brief What the last frames cost as a whole. */
    struct FrameTimes final {
        /** @brief The time from the end of one frame to the end of the next. */
        TimeHistory Total;

        /** @brief The part of `Total` that the main thread didn't spend in a `VE_PROFILE_WAIT`. */
        TimeHistory Cpu;

        /** @brief The GPU time from the start of the first pass to the end of the last one. It is empty if the GPU has
         * no timestamps. */
        TimeHistory Gpu;
    };

    /** @brief How long the GPU took for one thing in one frame. */
    struct GpuTime final {
        /** @brief The row that the time belongs to, from `Profiler::RowOf`. */
        u32 Row{ 0 };

        /** @brief The duration. */
        f32 Milliseconds{ 0.0f };
    };

} // namespace Vulkyrie

#endif
