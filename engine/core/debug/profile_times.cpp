module vulkyrie.core.debug.profile_times;

import std;
import vulkyrie.core.types;

#if VE_PROFILING

namespace Vulkyrie {

    TimeSummary TimeHistory::Summarize() const {
        if (0 == mCount) {
            return {};
        }

        // The order doesn't matter here. Until the history is full, its times are the first ones in the array.
        const std::span times = std::span{ mTimes }.first(mCount);

        // 99 of 100 times are at most as long as the fastest of these slow ones. Sorting only the slow ones reads the
        // history just once.
        std::array<f32, kCapacity / 100 + 1> slowest{};
        const std::span wanted = std::span{ slowest }.first(mCount - (99 * mCount + 99) / 100 + 1);

        std::ranges::partial_sort_copy(times, wanted, std::greater{});

        return {
            .Average = std::ranges::fold_left(times, 0.0f, std::plus{}) / static_cast<f32>(mCount),
            .Percentile99 = wanted.back(),
            .Worst = wanted.front(),
        };
    }

} // namespace Vulkyrie

#endif
