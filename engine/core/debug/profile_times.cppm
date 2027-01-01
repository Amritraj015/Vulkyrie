module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.core.debug.profile_times;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

export namespace Vulkyrie {

    /** @brief What a list of times has in common, in milliseconds. All 0 if the list is empty. */
    struct TimeSummary final {
        /** @brief The sum divided by the count. Hides single slow frames. */
        f32 Average{ 0.0f };

        /** @brief 99 of 100 times are at most this. */
        f32 Percentile99{ 0.0f };

        /** @brief The longest time. */
        f32 Worst{ 0.0f };
    };

    /** @brief The last 1,000 times of one thing, in milliseconds. */
    class TimeHistory final {
    public:
        /** @brief How many times are kept. */
        static constexpr u32 kCapacity = 1000;

        /** @brief Adds a time, in place of the oldest once `kCapacity` are kept.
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
         * @param index 0 is the oldest; must be below `Count()`. */
        [[nodiscard]] VE_INLINE f32 At(u32 index) const noexcept {
            VASSERT(index < mCount, "TimeHistory::At: there is no time {}, only {}.", index, mCount);

            return mTimes[(mNext + kCapacity - mCount + index) % kCapacity];
        }

        /** @brief Returns the newest time, or 0 if there is none. */
        [[nodiscard]] VE_INLINE f32 Latest() const noexcept {
            return 0 == mCount ? 0.0f : At(mCount - 1);
        }

        /** @brief Reads every time, so call it only when somebody looks at the result.
         * @returns The average, the time that 99 of 100 stay under, and the worst. */
        [[nodiscard]] TimeSummary Summarize() const;

    private:
        /** @brief The times. The oldest is at 0 until all are filled in, and at `mNext` from then on. */
        std::array<f32, kCapacity> mTimes{};

        /** @brief How many of them are filled in. */
        u32 mCount{ 0 };

        /** @brief Where the next time goes. */
        u32 mNext{ 0 };
    };

    /** @brief What everything that was measured under one name cost in the last frames. A frame that it didn't run in counts as 0. */
    struct ProfileRow final {
        /** @brief The name. */
        StaticString Name;

        /** @brief How long the CPU took, added up over all calls on all threads. Empty if only the GPU ran it. */
        TimeHistory Cpu;

        /** @brief How long the GPU took. Empty if only the CPU ran it, or if the GPU can't tell. */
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

        /** @brief The time from the start of the first pass to the end of the last, on the GPU. Empty if it can't tell. */
        TimeHistory Gpu;
    };

    /** @brief How long the GPU took for one thing in one frame. */
    struct GpuTime final {
        /** @brief What it was, from `Profiler::RowOf`. */
        u32 Row{ 0 };

        /** @brief How long it took. */
        f32 Milliseconds{ 0.0f };
    };

} // namespace Vulkyrie

#endif
