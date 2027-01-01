module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.deletion_queue;

import std;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.jobs.job_system;
import vulkyrie.rhi.device_creation_info;

export namespace Vulkyrie {

    /** @brief Keeps deleted GPU objects until the GPU has finished with them.
     *
     * A deleted object is stored in the current frame-in-flight slot. It is destroyed when that slot is used again,
     * because the GPU has then finished every frame that could use the object. Each worker has its own bucket in every
     * slot, so adding an object needs no lock. */
    template <RendererBackend B> class DeletionQueue {
    public:
        /** @brief Creates the buckets. This doesn't need a device.
         * @param context Destroys the objects. It must outlive the queue.
         * @param info The `WorkerCount` in here must include every thread that deletes objects, so set it to
         * `JobSystem::WorkerCount()`. */
        explicit DeletionQueue(typename B::Context &context, const DeviceCreationInfo &info)
            : mContext(context)
            , mCurrentSlot(0)
            , mWorkerCount(std::max(1U, info.WorkerCount))
            , mBuckets(static_cast<usize>(B::kFramesInFlight) * mWorkerCount) {

            // This is the capacity of a single bucket. There is one bucket per worker and frame in flight, so they
            // start small and grow when needed.
            constexpr usize kInitialCapacity = 16;

            for (auto &b : mBuckets) {
                b.Images.reserve(kInitialCapacity);
                b.Buffers.reserve(kInitialCapacity);
                b.Samplers.reserve(kInitialCapacity);
                b.Pipelines.reserve(kInitialCapacity);
                b.ShaderModules.reserve(kInitialCapacity);
            }
        }

        VE_DELETE_MOVE_AND_COPY(DeletionQueue);

        /** @brief Destroys everything that is still waiting. The GPU must be idle. */
        ~DeletionQueue() {
            Flush();
        }

        /** @brief Destroys `resource` once the GPU has finished with it. Several workers may call this at the same
         * time.
         *
         * Only call it from the main thread or a job worker, while the job system is running. Any other thread has no
         * bucket, and would write out of bounds in Release.
         * @param resource The object to destroy. Pass each object only once, and don't use it in a later frame. */
        template <typename TResource> VE_INLINE void Push(TResource resource) {
            Bucket &bucket = at(mCurrentSlot, JobSystem::CurrentWorkerIndex());

            if constexpr (std::same_as<TResource, typename B::Image>) {
                bucket.Images.push_back(resource);
            } else if constexpr (std::same_as<TResource, typename B::Buffer>) {
                bucket.Buffers.push_back(resource);
            } else if constexpr (std::same_as<TResource, typename B::Sampler>) {
                bucket.Samplers.push_back(resource);
            } else if constexpr (std::same_as<TResource, typename B::Pipeline>) {
                bucket.Pipelines.push_back(resource);
            } else if constexpr (std::same_as<TResource, typename B::ShaderModule>) {
                bucket.ShaderModules.push_back(resource);
            } else {
                static_assert(false, "DeletionQueue::Push: this type isn't a GPU object the queue can free.");
            }
        }

        /** @brief Destroys everything in every slot. This is for shutdown, so the GPU must be idle and no other thread
         * may use the queue. It does nothing if the context was never initialized. */
        VE_INLINE void Flush() {
            if (!mContext.ContextCreated()) {
                return;
            }

            for (auto &b : mBuckets) {
                b.DestroyAll(mContext);
            }
        }

        /** @brief Destroys everything that was deleted while `slot` was last in use, and makes it the slot for new
         * deletions.
         *
         * Call this exactly once per submitted frame, after the GPU has finished the last frame of this slot and before
         * the new frame is recorded. If it is called earlier or twice, it destroys objects that the GPU may still be
         * using. No other thread may use the queue during the call.
         * @param slot The slot of the new frame, in `[0, B::kFramesInFlight)`. */
        VE_INLINE void BeginSlot(u32 slot) {

            for (u32 w = 0; w < mWorkerCount; ++w) {
                at(slot, w).DestroyAll(mContext);
            }

            mCurrentSlot = slot;
        }

        /** @brief Returns how many objects in all slots are waiting to be destroyed. No other thread may use the queue
         * during the call. */
        [[nodiscard]] VE_INLINE usize PendingCount() const noexcept {
            usize count = 0;

            for (const auto &b : mBuckets) {
                count += b.Images.size() + b.Buffers.size() + b.Samplers.size() + b.Pipelines.size() + b.ShaderModules.size();
            }

            return count;
        }

    private:
        /** @brief The objects that one worker deleted while one slot was in use. */
        struct Bucket final {
            std::vector<typename B::Image> Images;
            std::vector<typename B::Buffer> Buffers;
            std::vector<typename B::Sampler> Samplers;
            std::vector<typename B::Pipeline> Pipelines;
            std::vector<typename B::ShaderModule> ShaderModules;

            /** @brief Destroys every object and empties the bucket. The memory of the bucket is kept for the next
             * frame.
             * @param context Destroys the objects. It must be the context that created them. */
            VE_INLINE void DestroyAll(typename B::Context &context) {
                for (auto &r : Images) context.DestroyImage(r);
                for (auto &r : Buffers) context.DestroyBuffer(r);
                for (auto &r : Samplers) context.DestroySampler(r);
                for (auto &r : Pipelines) context.DestroyPipeline(r);
                for (auto &r : ShaderModules) context.DestroyShaderModule(r);

                Images.clear();
                Buffers.clear();
                Samplers.clear();
                Pipelines.clear();
                ShaderModules.clear();
            }
        };

        /** @brief Destroys the objects. */
        typename B::Context &mContext;

        /** @brief The slot that new deletions are stored in. */
        u32 mCurrentSlot;

        /** @brief The number of buckets in each slot. */
        u32 mWorkerCount;

        /** @brief One bucket for each slot and worker, at the index `slot * mWorkerCount + worker`. This must be
         * declared after `mWorkerCount`, which determines its size. */
        std::vector<Bucket> mBuckets;

        /** @brief Returns the bucket of a worker in a slot.
         * @param slot The frame-in-flight slot, in `[0, B::kFramesInFlight)`.
         * @param worker The index of the worker, which must be below `mWorkerCount`.
         * @returns The bucket, which belongs to this object. */
        [[nodiscard]] VE_INLINE Bucket &at(u32 slot, u32 worker) noexcept {
            VASSERT(worker < mWorkerCount, "DeletionQueue: worker index {} is out of range, there are {} workers.", worker, mWorkerCount);

            return mBuckets[slot * mWorkerCount + worker];
        }
    };

} // namespace Vulkyrie
