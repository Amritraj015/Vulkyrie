module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.common.deletion_queue;

import std;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.rhi_types;

export namespace Vulkyrie {

    template <RendererBackend B> class DeletionQueue {
    public:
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

        ~DeletionQueue() {
            Flush();
        }

        VE_INLINE void Push(B::Image image, u32 workerIndex = 0) {
            at(mCurrentSlot, workerIndex).Images.push_back(image);
        }

        VE_INLINE void Push(B::Buffer buffer, u32 workerIndex = 0) {
            at(mCurrentSlot, workerIndex).Buffers.push_back(buffer);
        }

        VE_INLINE void Push(B::Sampler sampler, u32 workerIndex = 0) {
            at(mCurrentSlot, workerIndex).Samplers.push_back(sampler);
        }

        VE_INLINE void Push(B::Pipeline pipeline, u32 workerIndex = 0) {
            at(mCurrentSlot, workerIndex).Pipelines.push_back(pipeline);
        }

        VE_INLINE void Push(B::ShaderModule shaderModule, u32 workerIndex = 0) {
            at(mCurrentSlot, workerIndex).ShaderModules.push_back(shaderModule);
        }

        VE_INLINE void Flush() {
            if (!mContext.ContextCreated()) {
                return;
            }

            for (auto &b : mBuckets) {
                b.DestroyAll(mContext);
            }
        }

        VE_INLINE void Collect(u64 completedFrameIndex) {
            const u64 slot = completedFrameIndex % B::kFramesInFlight;

            for (u32 w = 0; w < mWorkerCount; ++w) {
                at(slot, w).DestroyAll(mContext);
            }

            mCurrentSlot = (completedFrameIndex + 1) % B::kFramesInFlight;
        }

        [[nodiscard]] VE_INLINE usize PendingCount() const noexcept {
            usize count = 0;

            for (const auto &b : mBuckets) {
                count += b.Images.size() + b.Buffers.size() + b.Samplers.size() + b.Pipelines.size() + b.ShaderModules.size();
            }

            return count;
        }

    private:
        struct Bucket final {
            std::vector<typename B::Image> Images;
            std::vector<typename B::Buffer> Buffers;
            std::vector<typename B::Sampler> Samplers;
            std::vector<typename B::Pipeline> Pipelines;
            std::vector<typename B::ShaderModule> ShaderModules;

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

        typename B::Context &mContext;
        u64 mCurrentSlot;
        u32 mWorkerCount;

        /** @brief One bucket per `(slot, worker)`, flattened as `slot * mWorkerCount + worker`. Declared after `mWorkerCount`, which sizes it. */
        std::vector<Bucket> mBuckets;

        [[nodiscard]] VE_INLINE Bucket &at(u64 slot, u32 worker) noexcept {
            VASSERT(worker < mWorkerCount, "DeletionQueue: worker index {} is out of range, there are {} workers.", worker, mWorkerCount);

            return mBuckets[slot * mWorkerCount + worker];
        }
    };

} // namespace Vulkyrie
