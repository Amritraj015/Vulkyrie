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

    /** @brief Holds deleted GPU objects until the GPU has finished with them.
     *
     * A deleted object goes into the current frame-in-flight slot. It is freed when that slot comes round again, because the GPU
     * has then finished every frame that could use it. Each worker has its own bucket in every slot, so pushing takes no lock. */
    template <RendererBackend B> class DeletionQueue {
    public:
        /** @brief Creates the buckets. Needs no device.
         * @param context Frees the objects. Must outlive the queue.
         * @param info Its `WorkerCount` must cover every thread that pushes: pass `JobSystem::WorkerCount()`. */
        explicit DeletionQueue(typename B::Context &context, const DeviceCreationInfo &info)
            : mContext(context)
            , mCurrentSlot(0)
            , mWorkerCount(std::max(1U, info.WorkerCount))
            , mBuckets(static_cast<usize>(B::kFramesInFlight) * mWorkerCount) {

            // Per bucket, and there is one bucket per worker per frame in flight, so buckets start small and grow.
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

        /** @brief Frees everything still waiting. The GPU must be idle. */
        ~DeletionQueue() {
            Flush();
        }

        /** @brief Frees `resource` once the GPU has finished with it. Several workers may call it at once.
         *
         * Call it only from the main thread or a job worker, while the job system is running. Any other thread has no bucket, and
         * writes out of bounds in Release.
         * @param resource The object to free. Push it once, and don't use it in a later frame. */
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

        /** @brief Frees everything in every slot, for shutdown. The GPU must be idle, and no thread may push meanwhile. Does
         * nothing if the context was never initialised. */
        VE_INLINE void Flush() {
            if (!mContext.ContextCreated()) {
                return;
            }

            for (auto &b : mBuckets) {
                b.DestroyAll(mContext);
            }
        }

        /** @brief Frees everything deleted while `slot` was last current, and directs new deletions to it.
         *
         * Call it exactly once per submitted frame, after waiting for the GPU to finish the slot's last frame and before recording
         * the new one. Any earlier, or twice, frees objects the GPU may still be using. No thread may push meanwhile.
         * @param slot The new frame's slot; `[0, B::kFramesInFlight)`. */
        VE_INLINE void BeginSlot(u32 slot) {

            for (u32 w = 0; w < mWorkerCount; ++w) {
                at(slot, w).DestroyAll(mContext);
            }

            mCurrentSlot = slot;
        }

        /** @brief Returns how many objects are waiting to be freed, in every slot. No thread may push meanwhile. */
        [[nodiscard]] VE_INLINE usize PendingCount() const noexcept {
            usize count = 0;

            for (const auto &b : mBuckets) {
                count += b.Images.size() + b.Buffers.size() + b.Samplers.size() + b.Pipelines.size() + b.ShaderModules.size();
            }

            return count;
        }

    private:
        /** @brief What one worker deleted during one slot. */
        struct Bucket final {
            std::vector<typename B::Image> Images;
            std::vector<typename B::Buffer> Buffers;
            std::vector<typename B::Sampler> Samplers;
            std::vector<typename B::Pipeline> Pipelines;
            std::vector<typename B::ShaderModule> ShaderModules;

            /** @brief Frees every object and empties the bucket, but keeps its memory for the next frame.
             * @param context Frees the objects. Must be the one that created them. */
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

        /** @brief Frees the objects. */
        typename B::Context &mContext;

        /** @brief The slot new deletions go into. */
        u32 mCurrentSlot;

        /** @brief How many buckets each slot has. */
        u32 mWorkerCount;

        /** @brief One bucket per `(slot, worker)`, flattened as `slot * mWorkerCount + worker`. Declared after `mWorkerCount`, which sizes it. */
        std::vector<Bucket> mBuckets;

        /** @brief Finds one worker's bucket in one slot.
         * @param slot The frame-in-flight slot; `[0, B::kFramesInFlight)`.
         * @param worker The worker's index; must be below `mWorkerCount`.
         * @returns The bucket, which this object owns. */
        [[nodiscard]] VE_INLINE Bucket &at(u32 slot, u32 worker) noexcept {
            VASSERT(worker < mWorkerCount, "DeletionQueue: worker index {} is out of range, there are {} workers.", worker, mWorkerCount);

            return mBuckets[slot * mWorkerCount + worker];
        }
    };

} // namespace Vulkyrie
