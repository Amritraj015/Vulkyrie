module;

#include "vulkyrie_macros.hpp"

module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

#if VE_PROFILING

namespace Vulkyrie::detail {

    // ===========================================================================================
    // Names
    // ===========================================================================================

    usize ProfilerCore::firstPlace(const char *text) noexcept {
        // Multiplying spreads out the addresses, which are close together. The upper bits of the product depend on all
        // bits of the address.
        constexpr int kUnusedBits = 64 - std::countr_zero(std::tuple_size_v<decltype(mKnownTexts)>);

        return static_cast<usize>((std::bit_cast<u64>(text) * 0x9E37'79B9'7F4A'7C15ULL) >> kUnusedBits);
    }

    u32 ProfilerCore::RowOf(StaticString name, bool isWait) {
        // This loop always ends, because the table is never full.
        for (usize i = firstPlace(name.Data());; i = (i + 1) % mKnownTexts.size()) {
            KnownText &known = mKnownTexts[i];
            const char *text = std::atomic_ref{ known.Text }.load(std::memory_order_acquire);

            if (text == name.Data()) {
                return known.Row;
            }

            if (nullptr == text) {
                return addName(name, isWait);
            }
        }
    }

    u32 ProfilerCore::addName(StaticString name, bool isWait) {
        const std::scoped_lock lock(mMutex);

        if (nullptr == mNames) {
            mNames = std::make_unique<Name[]>(kMaxProfileRows);
            mNameCount.store(1, std::memory_order_release);
        }

        const u32 count = mNameCount.load(std::memory_order_relaxed);
        u32 row = 1;

        // The same text can have several addresses, for example one in each file that uses it.
        while (row < count && mNames[row].Text != name.View()) {
            ++row;
        }

        if (row == count) {
            if (count + 1 < kMaxProfileRows) {
                mNames[row] = { .Text = name, .IsWait = isWait };
                mNameCount.store(count + 1, std::memory_order_release);
            } else {
                row = kMaxProfileRows - 1;

                if (count == row) {
                    mNames[row] = { .Text = "Other names", .IsWait = false };
                    mNameCount.store(kMaxProfileRows, std::memory_order_release);

                    VERROR(
                        "The profiler can tell only {} names apart. \"{}\" and every new one after it share the row \"{}\".", row - 1, name, mNames[row].Text);
                }
            }
        }

        // There is no room for this text in the hash table, so every lookup of it ends up here. That is slow, but it
        // works.
        if (2 * mKnownTextCount < mKnownTexts.size()) {
            usize i = firstPlace(name.Data());

            while (nullptr != mKnownTexts[i].Text && name.Data() != mKnownTexts[i].Text) {
                i = (i + 1) % mKnownTexts.size();
            }

            // Another thread may have added it since `RowOf` looked for it.
            if (nullptr == mKnownTexts[i].Text) {
                mKnownTexts[i].Row = row;
                std::atomic_ref{ mKnownTexts[i].Text }.store(name.Data(), std::memory_order_release);
                ++mKnownTextCount;
            }
        }

        return row;
    }

    // ===========================================================================================
    // Threads
    // ===========================================================================================

    ThreadTimes &ProfilerCore::ClaimThread() {
        const std::scoped_lock lock(mMutex);

        // The last table is never marked as taken, so this always finds one.
        ThreadTimes &thread = *std::ranges::find(mThreads, false, &ThreadTimes::IsTaken);
        const u32 index = IndexOf(thread);

        if (kMaxProfiledThreads == index) {
            if (!std::exchange(mHasReportedThreads, true)) {
                VERROR("The profiler can measure only {} threads at a time. What the others do is left out.", kMaxProfiledThreads);
            }

            return thread;
        }

        thread.IsTaken = true;
        mThreadCount.store(std::max(mThreadCount.load(std::memory_order_relaxed), index + 1), std::memory_order_release);

        return thread;
    }

    void ProfilerCore::ReleaseThread(ThreadTimes &thread) {
        const std::scoped_lock lock(mMutex);

        thread.IsTaken = false;
    }

    // ===========================================================================================
    // Frames
    // ===========================================================================================

    void ProfilerCore::Restart(u64 now, f64 millisecondsPerTick) {
        mStates.fill({});
        mFrameCount = 0;
        mRows.clear();
        mRowsFrameCount = 0;
        mFrame = {};
        mFrameStart = 0;
        mRestartedAt = now;
        mMillisecondsPerTick = static_cast<f32>(millisecondsPerTick);
    }

    void ProfilerCore::EndFrame(u64 now, const ThreadTimes &mainThread) {
        const u64 waited = collect(mainThread);

        if (0 != mFrameStart) {
            const u64 total = now - mFrameStart;

            mFrame.Total.Add(toMilliseconds(total));
            mFrame.Cpu.Add(toMilliseconds(total - std::min(waited, total)));

            if (mGpuFrame.has_value()) {
                mFrame.Gpu.Add(*mGpuFrame);
            }

            storeRows();
        }

        beginFrame(now);
    }

    void ProfilerCore::SkipFrame(u64 now) {
        (void)collect(UnseenThread());
        beginFrame(now);
    }

    void ProfilerCore::AddGpuFrame(u64 recordedAt, std::span<const GpuTime> times, f32 milliseconds) {
        if (recordedAt < mRestartedAt) {
            return;
        }

        mGpuFrame = milliseconds;

        for (const GpuTime &time : times) {
            RowSum &sum = mSums[time.Row];

            ++sum.GpuCalls;
            sum.GpuMilliseconds += time.Milliseconds;
        }
    }

    u64 ProfilerCore::collect(const ThreadTimes &mainThread) {
        const u32 threadCount = mThreadCount.load(std::memory_order_acquire);
        u64 waited = 0;

        for (u32 i = 0; i < threadCount; ++i) {
            ThreadTimes &thread = mThreads[i];
            Collected &collected = mCollected[i];

            if (const u32 changes = thread.Changes.load(std::memory_order_acquire); changes == std::exchange(collected.Changes, changes)) {
                continue;
            }

            // Read this after `Changes`, so that it includes every name that one of those changes was for.
            const u32 rowCount = mNameCount.load(std::memory_order_acquire);

            for (u32 row = 1; row < rowCount; ++row) {
                // The sums only grow, so nothing has to be reset while the thread may be adding to them.
                const u64 sum = std::atomic_ref{ thread.Sums[row] }.load(std::memory_order_relaxed);
                const u64 added = sum - collected.Sums[row];

                // A thread only runs a few of all the names that exist.
                if (0 == added) [[likely]] {
                    continue;
                }

                const u64 ticks = added >> kProfileCallBits;

                collected.Sums[row] = sum;
                mSums[row].Ticks += ticks;
                mSums[row].Calls += static_cast<u32>(added & ((u64{ 1 } << kProfileCallBits) - 1));

                if (&thread == &mainThread && mNames[row].IsWait) {
                    waited += ticks;
                }
            }
        }

        return waited;
    }

    void ProfilerCore::storeRows() {
        constexpr f32 kNotMeasured = -1.0f;

        const u32 rowCount = mNameCount.load(std::memory_order_acquire);

        if (rowCount > mTimesPerFrame) {
            // Round up, because every frame has to be moved when the block grows.
            const usize timesPerFrame = std::max<usize>(std::bit_ceil(rowCount), 64);
            std::vector<RowTimes> times(TimeHistory::kCapacity * timesPerFrame);

            for (usize i = 0; i < mTimes.size(); ++i) {
                times[i / mTimesPerFrame * timesPerFrame + i % mTimesPerFrame] = mTimes[i];
            }

            mTimes = std::move(times);
            mTimesPerFrame = timesPerFrame;
        }

        ++mFrameCount;
        const std::span<RowTimes> times = timesOf(mFrameCount);

        for (u32 i = 1; i < rowCount; ++i) {
            const RowSum &sum = mSums[i];
            RowState &state = mStates[i];

            state.Calls = sum.Calls;

            if ((!state.RanOnCpu && sum.Calls > 0) || (!state.RanOnGpu && sum.GpuCalls > 0)) [[unlikely]] {
                state.RanOnCpu |= sum.Calls > 0;
                state.RanOnGpu |= sum.GpuCalls > 0;
                state.FirstFrame = 0 == state.FirstFrame ? mFrameCount : state.FirstFrame;
            }

            // A row that ran before gets a 0 for a frame in which it didn't run.
            times[i] = {
                .Cpu = state.RanOnCpu ? toMilliseconds(sum.Ticks) : kNotMeasured,
                .Gpu = state.RanOnGpu && mGpuFrame.has_value() ? sum.GpuMilliseconds : kNotMeasured,
            };
        }
    }

    std::span<const ProfileRow> ProfilerCore::Rows() {
        if (mRowsFrameCount == mFrameCount) {
            return mRows;
        }

        mRowsFrameCount = mFrameCount;

        const u32 nameCount = mNameCount.load(std::memory_order_acquire);
        std::array<u32, kMaxProfileRows> order;
        usize rowCount = 0;

        for (u32 i = 1; i < nameCount; ++i) {
            if (0 != mStates[i].FirstFrame) {
                order[rowCount++] = i;
            }
        }

        const std::span rows = std::span{ order }.first(rowCount);
        std::ranges::sort(rows, {}, [this](u32 row) { return std::pair{ mStates[row].FirstFrame, row }; });
        mRows.assign(rows.size(), {});

        for (usize i = 0; i < rows.size(); ++i) {
            mRows[i].Name = mNames[rows[i]].Text;
            mRows[i].Calls = mStates[rows[i]].Calls;
        }

        const u64 oldestFrame = mFrameCount - std::min<u64>(mFrameCount, TimeHistory::kCapacity) + 1;

        for (u64 frame = oldestFrame; frame <= mFrameCount; ++frame) {
            const std::span<const RowTimes> times = timesOf(frame);

            for (usize i = 0; i < rows.size(); ++i) {
                // Before its first frame, the row may still hold times from before `Restart`.
                if (frame < mStates[rows[i]].FirstFrame) {
                    continue;
                }

                const auto &[cpu, gpu] = times[rows[i]];

                if (cpu >= 0.0f) {
                    mRows[i].Cpu.Add(cpu);
                }

                if (gpu >= 0.0f) {
                    mRows[i].Gpu.Add(gpu);
                }
            }
        }

        return mRows;
    }

    void ProfilerCore::beginFrame(u64 now) {
        std::ranges::fill(std::span{ mSums }.first(mNameCount.load(std::memory_order_acquire)), RowSum{});
        mGpuFrame.reset();
        mFrameStart = now;
    }

} // namespace Vulkyrie::detail

#endif
