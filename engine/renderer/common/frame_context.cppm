module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.common.frame_context;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.rendering_types;

export namespace Vulkyrie {

    /** @brief Everything that belongs to one frame in flight: its slot, and the command pools and command lists that
     * the frame is recorded with.
     *
     * A frame is recorded in groups of passes, with at most one group per worker. The groups are recorded at the same
     * time, so each pair of group and queue type has its own pool and list. They are stored in vectors that are sized
     * once in the constructor, so getting a list needs no allocation and no lock. */
    template <RendererBackend B> class FrameContext final {
    public:
        /** @brief Allocates the storage for every group. This doesn't need a device, because `Initialize` creates the
         * pools.
         * @param context The backend context that creates the pools. It must outlive this object.
         * @param slot The frame-in-flight slot of this context, in `[0, B::kFramesInFlight)`.
         * @param workerCount The number of threads that may record at the same time. If the backend can't record in
         * parallel (`B::kRecordsInParallel == false`), this is reduced to one.
         * @param uploadBytes The size of this frame's upload ring. */
        FrameContext(typename B::Context &context, u32 slot, u32 workerCount, u64 uploadBytes)
            : mContext(context)
            , mSlot(slot)
            , mWorkerCount(B::kRecordsInParallel ? std::max(1U, workerCount) : 1U)
            , mUploadBytes(uploadBytes) {

            VASSERT(slot < B::kFramesInFlight, "FrameContext slot is outside the frames-in-flight range.");

            const usize count = static_cast<usize>(mWorkerCount) * QUEUE_TYPE_COUNT;

            mCommandPools.reserve(count);
            mCommandLists.resize(count);
            mUsed.resize(count);

            for (auto &lists : mUsedLists) {
                lists.reserve(mWorkerCount);
            }
        }

        VE_DELETE_MOVE_AND_COPY(FrameContext);

        ~FrameContext() = default;

        /** @brief Creates every command pool and its command list. Call this once, after the context is initialized and
         * before the first `BeginFrame`.
         * @returns The first error, or `Successful`. */
        [[nodiscard]] StatusCode Initialize() {
            for (usize i = 0; i < mCommandLists.size(); ++i) {
                auto expectedPool = B::CommandPool::Create(&mContext, static_cast<QueueType>(i % QUEUE_TYPE_COUNT), 1);

                if (!expectedPool.has_value()) {
                    return expectedPool.error();
                }

                mCommandPools.push_back(std::move(*expectedPool));
                mCommandLists[i] = mCommandPools[i].Acquire();

                if (nullptr == mCommandLists[i]) {
                    return StatusCode::FailedToAllocateCommandBuffer;
                }
            }

            return StatusCode::Successful;
        }

        /** @brief Starts a new frame by marking every command list as unused. This makes no driver calls.
         *
         * The GPU must have finished the previous frame of this slot, because `AcquireCommandList` resets that frame's
         * pools. No group may be recorded during this call.
         * @param frameIndex The number of the frame, which increases with every frame. */
        void BeginFrame(u64 frameIndex) {
            mFrameIndex = frameIndex;

            std::ranges::fill(mUsed, u8{ 0 });

            for (auto &list : mUsedLists) {
                list.clear();
            }
        }

        /** @brief Ends the command lists that the frame used, and collects them for `Lists`. Call this once per frame,
         * after every group has been recorded. It doesn't submit anything. */
        void EndFrame() {
            for (usize i = 0; i < mCommandLists.size(); ++i) {
                if (0 != mUsed[i]) {
                    mCommandLists[i]->End();
                    mUsedLists[i % QUEUE_TYPE_COUNT].push_back(mCommandLists[i]);
                }
            }
        }

        /** @brief Returns the command list for a group of passes and a queue, ready for recording.
         *
         * The first call in a frame resets the pool and begins the list. Later calls return the same list. Several
         * threads may call this at the same time, each with its own `group`. If the driver fails, the backend marks the
         * device as lost and this still returns a list, so callers don't have to check for errors.
         * @param group The index of the group, which must be below `GetWorkerCount()`. It also determines the position
         * of the list in `Lists`.
         * @param queueType The type of the queue that will run the commands. */
        [[nodiscard]] VE_INLINE typename B::CommandList &AcquireCommandList(u32 group, QueueType queueType) {
            VASSERT(group < mWorkerCount, "FrameContext::AcquireCommandList: group is out of range.");
            VASSERT(queueType != QueueType::Count, "FrameContext::AcquireCommandList: QueueType::Count is not a queue.");

            const usize i = static_cast<usize>(group) * QUEUE_TYPE_COUNT + static_cast<usize>(queueType);

            if (0 == mUsed[i]) {
                mUsed[i] = 1;
                mCommandPools[i].ResetAll();

                if (auto *list = mCommandPools[i].Acquire()) {
                    mCommandLists[i] = list;
                }

                mCommandLists[i]->Begin();
            }

            return *mCommandLists[i];
        }

        /** @brief Returns how many groups of passes can be recorded into this frame at the same time. Each group needs
         * its own thread. */
        [[nodiscard]] VE_INLINE u32 GetWorkerCount() const noexcept {
            return mWorkerCount;
        }

        /** @brief Returns this context's frame-in-flight slot. */
        [[nodiscard]] VE_INLINE u32 GetSlot() const noexcept {
            return mSlot;
        }

        /** @brief Returns the frame number that was passed to the last `BeginFrame`. */
        [[nodiscard]] VE_INLINE u64 GetFrameIndex() const noexcept {
            return mFrameIndex;
        }

        /** @brief Returns the command lists that the frame used for a queue, in the order of their groups and ready to
         * submit. The result is empty until `EndFrame`, and valid until the next `BeginFrame`.
         * @param queueType The type of the queue. */
        [[nodiscard]] VE_INLINE std::span<const typename B::CommandList *const> Lists(QueueType queueType) const {
            return mUsedLists[static_cast<usize>(queueType)];
        }

        /** @brief Returns how much the frame recorded in all of its command lists. All values are 0 until `EndFrame`.
         */
        [[nodiscard]] CommandStatistics GetStatistics() const noexcept {
            CommandStatistics statistics{};

            for (const auto &usedList : mUsedLists) {
                for (const typename B::CommandList *cl : usedList) {
                    statistics += cl->Statistics();
                }
            }

            return statistics;
        }

    private:
        static constexpr usize QUEUE_TYPE_COUNT = static_cast<size_t>(QueueType::Count);

        typename B::Context &mContext;

        /** @brief One command pool for each group and queue type, at the index `group * QUEUE_TYPE_COUNT + queueType`.
         */
        std::vector<typename B::CommandPool> mCommandPools;

        /** @brief The command list of each pool, with the same indices as `mCommandPools`. The pools own them. */
        std::vector<typename B::CommandList *> mCommandLists;

        /** @brief Whether each list was requested in this frame, as 1 or 0, with the same indices as `mCommandPools`.
         * This isn't a `std::vector<bool>`, because there several flags share a byte, and different threads write to
         * them at the same time. */
        std::vector<u8> mUsed;

        /** @brief The lists that `Lists` returns for each queue type. There is room for every group, so `EndFrame`
         * never allocates. */
        std::array<std::vector<const typename B::CommandList *>, QUEUE_TYPE_COUNT> mUsedLists;

        u32 mSlot = 0;
        u32 mWorkerCount = 1;
        u64 mFrameIndex = 0;
        u64 mUploadBytes = 0;
    };

} // namespace Vulkyrie
