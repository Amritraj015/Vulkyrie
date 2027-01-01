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

    /** @brief Everything scoped to one frame in flight: the command pools and lists the frame is recorded with, and the
     * slot that identifies which set of per-frame resources this frame owns.
     *
     * A frame is recorded in groups of passes, at most one per worker. Every `(group, queue type)` pair has its own pool and
     * list, because groups are recorded at the same time and must never touch the same one. The pairs are flattened into
     * vectors sized once at construction, so acquiring a list is an index rather than an allocation or a lock. */
    template <RendererBackend B> class FrameContext final {
    public:
        /** @brief Sizes the frame's per-group storage. Needs no device: `Initialize` creates the pools.
         * @param context The backend context the pools are created from. Must outlive this object.
         * @param slot Which frame-in-flight slot this context owns; `[0, B::kFramesInFlight)`.
         * @param workerCount How many threads may record concurrently. A backend that cannot record in parallel
         * (`B::kRecordsInParallel == false`) is clamped to one.
         * @param uploadBytes Size of this frame's upload ring. */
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

        /** @brief Creates every command pool and its one list. Call it once, after the context is initialised and before
         * the first `BeginFrame`.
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

        /** @brief Opens the frame by marking every command list unused. Makes no driver calls.
         *
         * The GPU must have finished this slot's previous frame, because `AcquireCommandList` resets the pools that
         * frame's lists came from. Must not run while a group is being recorded.
         * @param frameIndex The monotonic frame number this slot is being used for. */
        void BeginFrame(u64 frameIndex) {
            mFrameIndex = frameIndex;

            std::ranges::fill(mUsed, u8{ 0 });

            for (auto &list : mUsedLists) {
                list.clear();
            }
        }

        /** @brief Ends the command lists the frame used and collects them for `Lists`. Call it once per frame, after every
         * group has been recorded. Submission is the queue's business. */
        void EndFrame() {
            for (usize i = 0; i < mCommandLists.size(); ++i) {
                if (0 != mUsed[i]) {
                    mCommandLists[i]->End();
                    mUsedLists[i % QUEUE_TYPE_COUNT].push_back(mCommandLists[i]);
                }
            }
        }

        /** @brief Returns the command list a group of passes is recorded into for one queue, ready for recording.
         *
         * The first request of a frame resets the pair's pool and begins its list; later ones return the same list.
         * Several threads may call it at once, each with its own `group`. If the driver fails, the backend marks
         * the device lost and a list is still returned, so callers need no check.
         * @param group Which group; must be below `GetWorkerCount()`. It decides the list's place in `Lists`.
         * @param queueType Which queue the work is destined for. */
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

        /** @brief Returns how many groups of passes, and so threads, may be recorded into this frame at the same time. */
        [[nodiscard]] VE_INLINE u32 GetWorkerCount() const noexcept {
            return mWorkerCount;
        }

        /** @brief Returns this context's frame-in-flight slot. */
        [[nodiscard]] VE_INLINE u32 GetSlot() const noexcept {
            return mSlot;
        }

        /** @brief Returns the monotonic frame number set by the last `BeginFrame`. */
        [[nodiscard]] VE_INLINE u64 GetFrameIndex() const noexcept {
            return mFrameIndex;
        }

        /** @brief Returns the command lists the frame used for one queue, in the order of their groups, ready to submit. Empty until
         * `EndFrame`, and valid until the next `BeginFrame`.
         * @param queueType Which queue the lists are for. */
        [[nodiscard]] VE_INLINE std::span<const typename B::CommandList *const> Lists(QueueType queueType) const {
            return mUsedLists[static_cast<usize>(queueType)];
        }

        /** @brief Returns how much the frame recorded, over all of its command lists. All zeros until `EndFrame`. */
        [[nodiscard]] CommandCounts GetStatistics() const noexcept {
            CommandCounts counts{};

            for (const auto &usedList : mUsedLists) {
                for (const typename B::CommandList *cl : usedList) {
                    counts += cl->Counts();
                }
            }

            return counts;
        }

    private:
        static constexpr usize QUEUE_TYPE_COUNT = static_cast<size_t>(QueueType::Count);

        typename B::Context &mContext;

        /** @brief One command pool per `(group, queue type)`, flattened as `group * QUEUE_TYPE_COUNT + queueType`. */
        std::vector<typename B::CommandPool> mCommandPools;

        /** @brief The list each pool handed out, indexed like `mCommandPools`. The pools own them. */
        std::vector<typename B::CommandList *> mCommandLists;

        /** @brief 1 once a list was asked for this frame, indexed like `mCommandPools`. Not `std::vector<bool>`: groups
         * write to it at the same time, and its flags share bytes. */
        std::vector<u8> mUsed;

        /** @brief What `Lists` returns, per queue type. Reserved for every group, so `EndFrame` never allocates. */
        std::array<std::vector<const typename B::CommandList *>, QUEUE_TYPE_COUNT> mUsedLists;

        u32 mSlot = 0;
        u32 mWorkerCount = 1;
        u64 mFrameIndex = 0;
        u64 mUploadBytes = 0;
    };

} // namespace Vulkyrie
