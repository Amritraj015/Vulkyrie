module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.common.transient_pool;

import std;
import vulkyrie.core.logger;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.common.resource_lifetime;
import vulkyrie.core.types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.shader_types;
import vulkyrie.rhi.barrier_types;

export namespace Vulkyrie {

    /** @brief Hands out backend resources for the duration of a frame and reclaims them in bulk, so nothing is
     * created or destroyed per frame.
     *
     * Keyed by `TransientTextureID` / `TransientBufferID` rather than by descriptor. That is what keeps acquisition
     * free of hashing: the registry established the descriptor's identity once, so a bucket is an array index and
     * the candidates in it are an intrusive chain through the entry array. A frame declaring the same resources it
     * declared last frame performs no hash and touches no hash map.
     *
     * @tparam B The renderer backend the resources come from. */
    template <RendererBackend B> class TransientPool final {
    public:
        /** @brief What the pool holds, and what it created since the last `ResetFrame`. */
        struct Stats {
            /** @brief The GPU memory of everything in the pool, also of what this frame doesn't use. Unlike `ImageCount` and `BufferCount`, it
             * changes as soon as something is created. */
            u64 Bytes{ 0 };

            u32 ImageCount{ 0 };
            u32 BufferCount{ 0 };
            u32 ImagesCreatedThisFrame{ 0 };
            u32 BuffersCreatedThisFrame{ 0 };
        };

        /** @brief One image handed out, and whether its contents belong to something else.
         *
         * `RequiresDiscard` is false only for an image the pool created on the spot. Anything reused holds either
         * another resource's pixels from earlier this frame or its own from a previous frame, and a pass that
         * blends into it rather than fully overwriting it has to know the difference.
         *
         * `LastUsage` is what the image's previous user did with it, in this frame or an earlier one. The first barrier
         * must wait for it, because the GPU may still be busy with that user. Empty for a new image. */
        struct ImageAcquisition final {
            typename B::Image Image{};
            bool RequiresDiscard{ true };
            ResourceUsage LastUsage{};
        };

        /** @brief The buffer counterpart of `ImageAcquisition`; same contract, same reason. */
        struct BufferAcquisition final {
            typename B::Buffer Buffer{};
            bool RequiresDiscard{ true };
            ResourceUsage LastUsage{};
        };

        /** @brief Constructs an empty pool.
         * @param context The backend that creates resources on a miss.
         * @param registry Resolves an id back to the descriptor a new resource must be created from.
         * @param deletionQueue Where trimmed and destroyed resources go.
         * @param maxTransientImages Reserve hint for live images.
         * @param maxTransientBuffers Reserve hint for live buffers. */
        explicit TransientPool(typename B::Context &context,
                               TransientRegistry<B> &registry,
                               DeletionQueue<B> &deletionQueue,
                               size_t maxTransientImages,
                               size_t maxTransientBuffers) noexcept
            : mContext(context)
            , mRegistry(registry)
            , mDeletionQueue(deletionQueue) {

            // Reserve so there are no steady state allocations.
            mImages.Entries.reserve(maxTransientImages);
            mBuffers.Entries.reserve(maxTransientBuffers);
        }

        VE_DELETE_MOVE_AND_COPY(TransientPool);

        ~TransientPool() {
            for (auto &e : mImages.Entries) {
                mDeletionQueue.Push(e.Resource);
            }

            for (auto &e : mBuffers.Entries) {
                mDeletionQueue.Push(e.Resource);
            }
        }

        /** @brief Takes an image for a registered descriptor.
         * @param id The registered descriptor to take an image for.
         * @param request When the image is needed and how it's left. Two requests for the same id with disjoint
         * lifetimes are served by one image. */
        [[nodiscard]] ImageAcquisition Acquire(TransientTextureID id, const TransientRequest &request = {}) {
            const auto acquisition = acquireFrom(
                mImages, id, request, [&] { return mContext.CreateImage("TransientImage", mRegistry.Descriptor(id)); }, mStats.ImagesCreatedThisFrame);

            return ImageAcquisition{ .Image = acquisition.Resource, .RequiresDiscard = acquisition.RequiresDiscard, .LastUsage = acquisition.LastUsage };
        }

        /** @brief Takes a buffer for a registered descriptor.
         * @param id The registered descriptor to take a buffer for.
         * @param request When the buffer is needed and how it's left. */
        [[nodiscard]] BufferAcquisition Acquire(TransientBufferID id, const TransientRequest &request = {}) {
            const auto acquisition = acquireFrom(
                mBuffers, id, request, [&] { return mContext.CreateBuffer("TransientBuffer", mRegistry.Descriptor(id)); }, mStats.BuffersCreatedThisFrame);

            return BufferAcquisition{ .Buffer = acquisition.Resource, .RequiresDiscard = acquisition.RequiresDiscard, .LastUsage = acquisition.LastUsage };
        }

        /** @brief Starts a new frame, in which everything can be taken again. Frees what the last `kMaxUnusedFrames` frames didn't take.
         *
         * Call it after `DeletionQueue::BeginSlot`, so that what it frees waits for the frames that may still use it. */
        void ResetFrame() {
            if (mFailed) {
                waitForEverything(mImages);
                waitForEverything(mBuffers);
            }

            ++mFrameIndex;
            mFailed = false;

            freeUnused(mImages);
            freeUnused(mBuffers);

            mStats.ImagesCreatedThisFrame = 0;
            mStats.BuffersCreatedThisFrame = 0;

            mStats.ImageCount = static_cast<u32>(mImages.Entries.size());
            mStats.BufferCount = static_cast<u32>(mBuffers.Entries.size());
        }

        /** @brief Returns what the pool holds and what it created. */
        [[nodiscard]] VE_INLINE const Stats &GetStatistics() const noexcept {
            return mStats;
        }

        /** @brief Returns whether a resource couldn't be created since the last `ResetFrame`, or the frame was dropped. The frame then must
         * not use what it took. */
        [[nodiscard]] VE_INLINE bool Failed() const noexcept {
            return mFailed;
        }

        /** @brief Says that nothing the frame recorded will run. The next user of what it took then waits for all earlier work. */
        VE_INLINE void DropFrame() noexcept {
            mFailed = true;
        }

    private:
        static constexpr u32 kEndOfBucket = std::numeric_limits<u32>::max();

        /** @brief For how many frames in a row a resource may go unused before it's freed. More than 0, because a pass may skip a few
         * frames. While someone drags the window, every frame can leave a texture of another size behind. */
        static constexpr u32 kMaxUnusedFrames = 8;

        template <typename TResource> struct Entry {
            TResource Resource{};

            /** @brief What the entry's last user does with it, for the next user to wait for. Counts in every later frame,
             * unlike `Interval`. */
            ResourceUsage LastUsage{};

            u64 LastUsedFrame{ 0 };
            u64 Bytes{ 0 };

            /** @brief The execution-order interval this entry was last handed out for. Only meaningful when
             * `LastUsedFrame == mFrameIndex`; an entry from an earlier frame carries no interval that this
             * frame's requests could conflict with. */
            ResourceLifetime Interval{};

            /** @brief Which registered descriptor this entry belongs to. Kept so trimming can rebuild the chains. */
            u32 RegistrationIndex{ 0 };

            /** @brief Next entry for the same registration, or `kEndOfBucket`. An intrusive chain rather than a
             * vector per bucket: one array, no per-bucket allocation, and the walk stays in the entry array that
             * the interval test is reading anyway. */
            u32 NextInBucket{ kEndOfBucket };
        };

        /** @brief All entries of one resource kind. `BucketHeads` is indexed directly by registration index, so
         * finding the candidates for a descriptor is an array read - no hashing, no probing. */
        template <typename TResource> struct Pool {
            std::vector<Entry<TResource>> Entries;
            std::vector<u32> BucketHeads;

            /** @brief How many entries the current frame has taken, each counted once. If that's all of them, none can be too old. */
            usize TakenCount = 0;
        };

        /** @brief One resource handed out, whether whatever it holds belongs to someone else, and its last usage. */
        template <typename TResource> struct Acquisition final {
            TResource Resource{};
            bool RequiresDiscard{ true };
            ResourceUsage LastUsage{};
        };

        template <typename TResource, typename TID, typename CreateFn>
        Acquisition<TResource> acquireFrom(Pool<TResource> &pool, TID id, const TransientRequest &request, CreateFn &&create, u32 &createdCounter) {
            VASSERT(request.Lifetime.Valid(), "TransientPool::Acquire: the lifetime's LastUse must be >= its FirstUse.");

            const u32 registrationIndex = id.Get();

            if (pool.BucketHeads.size() <= registrationIndex) {
                pool.BucketHeads.resize(static_cast<size_t>(registrationIndex) + 1, kEndOfBucket);
            }

            for (u32 index = pool.BucketHeads[registrationIndex]; index != kEndOfBucket; index = pool.Entries[index].NextInBucket) {
                Entry<TResource> &e = pool.Entries[index];

                const bool fromEarlierFrame = e.LastUsedFrame != mFrameIndex;
                const bool disjointThisFrame = request.Lifetime.DisjointFrom(e.Interval);

                if (fromEarlierFrame || disjointThisFrame) {
                    pool.TakenCount += fromEarlierFrame ? 1 : 0;
                    e.LastUsedFrame = mFrameIndex;

                    const ResourceUsage lastUsage = e.LastUsage;

                    e.Interval = request.Lifetime;

                    // A user that declares no usage plans no barrier, so the next one must still wait for the user before it.
                    if (ResourceUsage{} != request.FinalUsage) {
                        e.LastUsage = request.FinalUsage;
                    }

                    return Acquisition<TResource>{ .Resource = e.Resource, .RequiresDiscard = true, .LastUsage = lastUsage };
                }
            }

            const auto maybeResource = create();

            if (!maybeResource.has_value()) {
                VERROR("Could not create a transient resource: status code - {}", std::to_underlying(maybeResource.error()));
                mFailed = true;

                return Acquisition<TResource>{};
            }

            Entry<TResource> e{};
            e.Bytes = mRegistry.Requirements(id).Size;
            e.Resource = *maybeResource;
            e.LastUsedFrame = mFrameIndex;
            e.Interval = request.Lifetime;
            e.LastUsage = request.FinalUsage;
            e.RegistrationIndex = registrationIndex;
            e.NextInBucket = pool.BucketHeads[registrationIndex];

            pool.Entries.push_back(e);
            pool.BucketHeads[registrationIndex] = static_cast<u32>(pool.Entries.size() - 1);
            ++pool.TakenCount;
            ++createdCounter;

            mStats.Bytes += e.Bytes;

            // Brand new: nothing has ever been in it, so there is nothing to discard.
            return Acquisition<TResource>{ .Resource = e.Resource, .RequiresDiscard = false };
        }

        /** @brief Makes the next user of everything that this frame took wait for all earlier work. A failed frame never used what it
         * took, so `LastUsage` names work that didn't happen, and the real last use is lost.
         * @param pool The images or the buffers. */
        template <typename TResource> void waitForEverything(Pool<TResource> &pool) {
            for (auto &e : pool.Entries) {
                if (e.LastUsedFrame == mFrameIndex) {
                    e.LastUsage = { .Stages = PipelineStage::AllCommands, .Access = AccessFlags::MemoryRead | AccessFlags::MemoryWrite };
                }
            }
        }

        /** @brief Frees everything that the last `kMaxUnusedFrames` frames didn't take. Only searches the pool if the frame before left
         * something in it.
         * @param pool The images or the buffers. */
        template <typename TResource> void freeUnused(Pool<TResource> &pool) {
            if (std::exchange(pool.TakenCount, 0) == pool.Entries.size()) {
                return;
            }

            u32 write = 0;

            for (u32 read = 0; read < pool.Entries.size(); ++read) {
                const Entry<TResource> &e = pool.Entries[read];

                if (mFrameIndex - e.LastUsedFrame > kMaxUnusedFrames) {
                    mDeletionQueue.Push(e.Resource);
                    mStats.Bytes -= e.Bytes;
                    continue;
                }

                if (write != read) {
                    pool.Entries[write] = e;
                }

                ++write;
            }

            if (write == pool.Entries.size()) {
                return;
            }

            pool.Entries.resize(write);

            // Compaction moved entries, so every chain is stale. Rebuilt back to front so each bucket ends up in
            // ascending index order, which keeps acquisition deterministic.
            std::ranges::fill(pool.BucketHeads, kEndOfBucket);

            for (u32 i = static_cast<u32>(pool.Entries.size()); i > 0; --i) {
                Entry<TResource> &e = pool.Entries[i - 1];

                e.NextInBucket = pool.BucketHeads[e.RegistrationIndex];
                pool.BucketHeads[e.RegistrationIndex] = i - 1;
            }
        }

        typename B::Context &mContext;
        TransientRegistry<B> &mRegistry;
        DeletionQueue<B> &mDeletionQueue;
        Pool<typename B::Image> mImages;
        Pool<typename B::Buffer> mBuffers;
        Stats mStats{};
        u64 mFrameIndex{ 0 };

        /** @brief What `Failed` returns. */
        bool mFailed{ false };
    };

} // namespace Vulkyrie
