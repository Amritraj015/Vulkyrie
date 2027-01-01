module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.pass_timer;

import std;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.rhi_types;

#if VE_PROFILING

export namespace Vulkyrie {

    /** @brief Measures how long each pass of the frame graph takes on the CPU and on the GPU, and reports that to
     * `Profiler` while it is on.
     *
     * A pass lasts from the end of the previous pass to its own end, so each pass only needs one GPU timestamp. The
     * GPU's times arrive some frames later. `BeginSlot` reads the times of the last frame that used the slot, which the
     * GPU has already finished, so it never waits.
     * @tparam B The renderer backend. */
    template <RendererBackend B> class PassTimer final {
        /** @brief What is known about a pass until the GPU's times arrive. */
        struct Pass final {
            /** @brief The row of `Profiler` that the times of this pass go to. */
            u32 Row{ 0 };

            /** @brief The index of the timestamp at the end of the pass. The timestamp before it marks the start. */
            u32 Timestamp{ 0 };
        };

    public:
        /** @brief Measures the passes of one command list in order. */
        class List final {
        public:
            VE_DELETE_MOVE_AND_COPY(List);

            ~List() = default;

            /** @brief Ends a pass and starts the next one. Call this after everything in the pass was recorded. */
            VE_INLINE void EndPass() {
                // This is null if nothing is measured.
                if (nullptr != pPass) [[unlikely]] {
                    pPass->Timestamp = ++mTimestamp;
                    mCommands.WriteTimestamp(mTimestamps, mTimestamp);
                    mTime = Profiler::AddTime(pPass->Row, mTime);
                    ++pPass;
                }
            }

        private:
            friend class PassTimer;

            /** @brief Starts the first pass.
             * @param commands The command list.
             * @param timestamps The pool that the GPU writes its timestamps to.
             * @param firstPass The first pass. It is null if nothing is measured.
             * @param firstTimestamp The index of the timestamp at the start of that pass. */
            VE_INLINE List(typename B::CommandList &commands, const typename B::TimestampPool &timestamps, Pass *firstPass, u32 firstTimestamp)
                : mCommands(commands)
                , mTimestamps(timestamps)
                , pPass(firstPass)
                , mTimestamp(firstTimestamp) {
                if (nullptr != pPass) [[unlikely]] {
                    mCommands.WriteTimestamp(mTimestamps, mTimestamp);
                    mTime = Profiler::Now();
                }
            }

            /** @brief The command list that the passes are recorded into. */
            typename B::CommandList &mCommands;

            /** @brief The pool that the GPU writes its timestamps to. */
            const typename B::TimestampPool &mTimestamps;

            /** @brief The current pass. It is null if nothing is measured. */
            Pass *pPass;

            /** @brief The index of the last timestamp that was written. */
            u32 mTimestamp;

            /** @brief When the CPU started to record the current pass. */
            u64 mTime{ 0 };
        };

        /** @brief Creates the timer. The timestamp pools are only created when they are needed.
         * @param context The backend's context. It must outlive the timer. */
        explicit PassTimer(typename B::Context &context)
            : mContext(context) {
        }

        VE_DELETE_MOVE_AND_COPY(PassTimer);

        ~PassTimer() = default;

        /** @brief Reports the GPU times of the last frame that used this slot, and then empties the slot for a new
         * frame. The GPU must have finished that last frame.
         * @param slot The slot of the new frame, in `[0, B::kFramesInFlight)`. */
        void BeginSlot(u32 slot) {
            mCurrentSlot = slot;

            Frame &frame = mFrames[slot];
            const u32 passCount = std::exchange(frame.PassCount, 0);

            if (0 == passCount) {
                return;
            }

            const u32 timestampCount = passCount + frame.ListCount;

            // The profiler was turned off after that frame was recorded, so its times aren't needed.
            if (Profiler::Enabled()) {
                const std::span milliseconds = std::span{ mMilliseconds }.first(timestampCount);

                if (frame.Timestamps.Read(milliseconds)) {
                    for (u32 i = 0; i < passCount; ++i) {
                        const Pass &pass = frame.Passes[i];

                        mGpuTimes[i] = { .Row = pass.Row, .Milliseconds = milliseconds[pass.Timestamp] - milliseconds[pass.Timestamp - 1] };
                    }

                    Profiler::AddGpuFrame(frame.RecordedAt, std::span{ mGpuTimes }.first(passCount), milliseconds.back());
                }
            }

            frame.Timestamps.Reset(timestampCount);
        }

        /** @brief Prepares to measure the frame in the current slot. Call this before any pass is recorded. It does
         * nothing while the profiler is off.
         * @param passCount The number of passes in the frame.
         * @param listCount The number of command lists that the passes are recorded into. Each list must contain at
         * least one pass.
         * @param nameOf Returns the name of a pass from its position in the execution order. */
        void BeginFrame(u32 passCount, u32 listCount, const std::invocable<u32> auto &nameOf) {
            if (!Profiler::Enabled() || 0 == passCount) {
                return;
            }

            VASSERT(listCount <= passCount, "A list without a pass writes no timestamp, which would make all times of the frame unreadable.");

            Frame &frame = mFrames[mCurrentSlot];
            const u32 timestampCount = passCount + listCount;

            if (timestampCount > frame.Passes.size()) {
                // Round the size up. Otherwise, a graph that grows by one pass at a time would need a new pool every
                // time.
                const u32 capacity = std::bit_ceil(timestampCount);

                frame.Timestamps = B::TimestampPool::Create(&mContext, QueueType::Graphics, capacity);
                frame.Passes.resize(capacity);
                mMilliseconds.resize(std::max<usize>(mMilliseconds.size(), capacity));
                mGpuTimes.resize(mMilliseconds.size());
            }

            // Do this here and not on the threads that record, so that new names always get their rows in the order of
            // the passes.
            for (u32 i = 0; i < passCount; ++i) {
                frame.Passes[i].Row = Profiler::RowOf(nameOf(i));
            }

            frame.PassCount = passCount;
            frame.ListCount = listCount;
            frame.RecordedAt = Profiler::Now();
        }

        /** @brief Discards the measurement of the frame in the current slot. Call this if the recorded commands will
         * never be submitted. */
        VE_INLINE void DropFrame() noexcept {
            mFrames[mCurrentSlot].PassCount = 0;
        }

        /** @brief Starts to measure the passes of one command list. Several threads may call this at the same time,
         * each for its own list.
         * @param commands The command list, before anything of its first pass was recorded.
         * @param list The index of the list in the frame.
         * @param firstPass The position of the list's first pass in the execution order.
         * @returns The object that measures the passes. Call its `EndPass` after each pass. */
        [[nodiscard]] VE_INLINE List BeginList(typename B::CommandList &commands, u32 list, u32 firstPass) {
            Frame &frame = mFrames[mCurrentSlot];

            // Each earlier list wrote one more timestamp than it has passes.
            return List{ commands, frame.Timestamps, 0 == frame.PassCount ? nullptr : &frame.Passes[firstPass], firstPass + list };
        }

    private:
        /** @brief The passes of the frame in one slot. */
        struct Frame final {
            /** @brief The pool with the GPU's timestamps. Each list has one for its start, followed by one for the end
             * of each of its passes. */
            typename B::TimestampPool Timestamps;

            /** @brief The passes, with room for as many as `Timestamps` has. Only the first `PassCount` belong to the
             * frame. */
            std::vector<Pass> Passes;

            /** @brief The number of measured passes. It is 0 if nothing is measured. */
            u32 PassCount{ 0 };

            /** @brief The number of command lists that the passes were recorded into. */
            u32 ListCount{ 0 };

            /** @brief When the CPU recorded the passes. */
            u64 RecordedAt{ 0 };
        };

        /** @brief The backend's context, which creates the timestamp pools. */
        typename B::Context &mContext;

        /** @brief The measurements of each slot, which are kept until the slot is used again. */
        std::array<Frame, B::kFramesInFlight> mFrames;

        /** @brief The timestamps of the frame that is being reported. This and the next one are members so that their
         * memory is reused. */
        std::vector<f32> mMilliseconds;

        /** @brief The GPU time of each pass in that frame. */
        std::vector<GpuTime> mGpuTimes;

        /** @brief The slot of the frame that is being recorded. */
        u32 mCurrentSlot{ 0 };
    };

} // namespace Vulkyrie

#endif
