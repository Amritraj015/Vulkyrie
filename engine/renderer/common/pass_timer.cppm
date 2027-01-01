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

    /** @brief Tells `Profiler` how long each pass of the frame graph takes, on the CPU and on the GPU, while that is on.
     *
     * A pass lasts from the end of the one before it to its own end, so it needs only one GPU timestamp. The GPU's times arrive some frames
     * later: `BeginSlot` reads what the slot's last frame measured, so it never waits.
     * @tparam B The renderer backend. */
    template <RendererBackend B> class PassTimer final {
        /** @brief One pass, until the GPU's times arrive. */
        struct Pass final {
            /** @brief Where `Profiler` adds its times. */
            u32 Row{ 0 };

            /** @brief The timestamp that is written when it ends. The one before it is when it started. */
            u32 Timestamp{ 0 };
        };

    public:
        /** @brief Measures the passes of one command list, in order. */
        class List final {
        public:
            VE_DELETE_MOVE_AND_COPY(List);

            ~List() = default;

            /** @brief Ends a pass, and with that starts the next one. Call it after everything the pass recorded. */
            VE_INLINE void EndPass() {
                // Null while nothing is measured.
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
             * @param commands The list.
             * @param timestamps Where the GPU writes its times.
             * @param firstPass The first pass. Null if nothing is measured.
             * @param firstTimestamp The timestamp for when it starts. */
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

            /** @brief The list that the passes are recorded into. */
            typename B::CommandList &mCommands;

            /** @brief Where the GPU writes its times. */
            const typename B::TimestampPool &mTimestamps;

            /** @brief The current pass. Null if nothing is measured. */
            Pass *pPass;

            /** @brief The last timestamp that was written. */
            u32 mTimestamp;

            /** @brief When the current pass started, on the CPU. */
            u64 mTime{ 0 };
        };

        /** @brief Creates nothing yet.
         * @param context The backend. Must outlive the timer. */
        explicit PassTimer(typename B::Context &context)
            : mContext(context) {
        }

        VE_DELETE_MOVE_AND_COPY(PassTimer);

        ~PassTimer() = default;

        /** @brief Passes on what the GPU took for the slot's last frame, then empties the slot for a new one. The GPU must be finished with it.
         * @param slot The new frame's slot; `[0, B::kFramesInFlight)`. */
        void BeginSlot(u32 slot) {
            mCurrentSlot = slot;

            Frame &frame = mFrames[slot];
            const u32 passCount = std::exchange(frame.PassCount, 0);

            if (0 == passCount) {
                return;
            }

            const u32 timestampCount = passCount + frame.ListCount;

            // Off since that frame was recorded: nobody wants its times.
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

        /** @brief Gets ready to measure the current slot's frame. Call it before recording any pass. Does nothing while the profiler is off.
         * @param passCount How many passes the frame has.
         * @param listCount How many lists they are recorded into. Each must get at least one.
         * @param nameOf Returns the name of a pass by its place in the execution order. */
        void BeginFrame(u32 passCount, u32 listCount, const std::invocable<u32> auto &nameOf) {
            if (!Profiler::Enabled() || 0 == passCount) {
                return;
            }

            VASSERT(listCount <= passCount, "A list without a pass writes no timestamp, which would make all times of the frame unreadable.");

            Frame &frame = mFrames[mCurrentSlot];
            const u32 timestampCount = passCount + listCount;

            if (timestampCount > frame.Passes.size()) {
                // Rounded up, or a graph that grows pass by pass would need a new pool each time.
                const u32 capacity = std::bit_ceil(timestampCount);

                frame.Timestamps = B::TimestampPool::Create(&mContext, QueueType::Graphics, capacity);
                frame.Passes.resize(capacity);
                mMilliseconds.resize(std::max<usize>(mMilliseconds.size(), capacity));
                mGpuTimes.resize(mMilliseconds.size());
            }

            // Here instead of on the threads that record, so that new names always get their rows in the order of the passes.
            for (u32 i = 0; i < passCount; ++i) {
                frame.Passes[i].Row = Profiler::RowOf(nameOf(i));
            }

            frame.PassCount = passCount;
            frame.ListCount = listCount;
            frame.RecordedAt = Profiler::Now();
        }

        /** @brief Forgets the current slot's frame. Call it if what was recorded will never reach the GPU. */
        VE_INLINE void DropFrame() noexcept {
            mFrames[mCurrentSlot].PassCount = 0;
        }

        /** @brief Starts measuring the passes of one list. Several threads may call it at once, each for its own list.
         * @param commands The list, before anything of its first pass is recorded.
         * @param list Which of the frame's lists it is.
         * @param firstPass The first pass's place in the execution order.
         * @returns What measures them. Call its `EndPass` after each pass. */
        [[nodiscard]] VE_INLINE List BeginList(typename B::CommandList &commands, u32 list, u32 firstPass) {
            Frame &frame = mFrames[mCurrentSlot];

            // Each list before this one wrote one timestamp more than it has passes.
            return List{ commands, frame.Timestamps, 0 == frame.PassCount ? nullptr : &frame.Passes[firstPass], firstPass + list };
        }

    private:
        /** @brief The passes of one slot's frame. */
        struct Frame final {
            /** @brief The GPU's times: for each list one for its start, then one for the end of each of its passes. */
            typename B::TimestampPool Timestamps;

            /** @brief As many as `Timestamps` has. Only the first `PassCount` belong to the frame. */
            std::vector<Pass> Passes;

            /** @brief How many passes are measured. 0 if nothing is. */
            u32 PassCount{ 0 };

            /** @brief How many lists they were recorded into. */
            u32 ListCount{ 0 };

            /** @brief When the CPU recorded them. */
            u64 RecordedAt{ 0 };
        };

        /** @brief The backend, which creates the timestamps. */
        typename B::Context &mContext;

        /** @brief What each slot's frame measured, until the slot comes round again. */
        std::array<Frame, B::kFramesInFlight> mFrames;

        /** @brief The timestamps of the frame being passed on. A member only to keep its memory, like the next one. */
        std::vector<f32> mMilliseconds;

        /** @brief What each pass of that frame took. */
        std::vector<GpuTime> mGpuTimes;

        /** @brief The slot of the frame being recorded. */
        u32 mCurrentSlot{ 0 };
    };

} // namespace Vulkyrie

#endif
