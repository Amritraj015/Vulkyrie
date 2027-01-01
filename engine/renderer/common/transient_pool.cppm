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

    /** @brief Provides images and buffers for the duration of a frame and takes all of them back at once. Existing
     * resources are reused, so usually nothing is created or destroyed during a frame.
     *
     * Resources are requested by `TransientTextureID` or `TransientBufferID` instead of by descriptor. The registry
     * hashed the descriptor once, when it was registered. Here, the id is an array index that leads to a linked list of
     * all resources with that descriptor, so acquiring a resource needs no hashing.
     *
     * @tparam B The renderer backend that the resources come from. */
    template <RendererBackend B> class TransientPool final {
    public:
        /** @brief What the pool contains, and what it created since the last `ResetFrame`. */
        struct Stats {
            /** @brief The GPU memory of everything in the pool, including resources that this frame doesn't use. It
             * changes as soon as something is created, unlike `ImageCount` and `BufferCount`. */
            u64 Bytes{ 0 };

            u32 ImageCount{ 0 };
            u32 BufferCount{ 0 };
            u32 ImagesCreatedThisFrame{ 0 };
            u32 BuffersCreatedThisFrame{ 0 };
        };

        /** @brief The result of acquiring an image.
         *
         * `RequiresDiscard` is false only if the pool has just created the image. A reused image still contains old
         * pixels, either from another resource in this frame or from an earlier frame. A pass that blends into the
         * image, instead of overwriting all of it, must take this into account.
         *
         * `LastUsage` is how the image was last used, in this frame or an earlier one. The first barrier must wait for
         * that usage, because the GPU may not have finished it yet. It is empty for a new image. */
        struct ImageAcquisition final {
            typename B::Image Image{};
            bool RequiresDiscard{ true };
            ResourceUsage LastUsage{};
        };

        /** @brief The result of acquiring a buffer. The members have the same meaning as in `ImageAcquisition`. */
        struct BufferAcquisition final {
            typename B::Buffer Buffer{};
            bool RequiresDiscard{ true };
            ResourceUsage LastUsage{};
        };

        /** @brief Creates an empty pool.
         * @param context The backend's context, which creates new resources.
         * @param registry Provides the descriptor of an id when a new resource must be created.
         * @param deletionQueue Destroys resources once the GPU has finished with them.
         * @param maxTransientImages The number of images to reserve memory for.
         * @param maxTransientBuffers The number of buffers to reserve memory for. */
        explicit TransientPool(typename B::Context &context,
                               TransientRegistry<B> &registry,
                               DeletionQueue<B> &deletionQueue,
                               size_t maxTransientImages,
                               size_t maxTransientBuffers) noexcept
            : mContext(context)
            , mRegistry(registry)
            , mDeletionQueue(deletionQueue) {

            // Reserve the memory now, so that later frames don't allocate.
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

        /** @brief Acquires an image for a registered descriptor.
         * @param id The id of the descriptor.
         * @param request When the image is in use, and how its last pass uses it. Two requests with the same id get the
         * same image if their lifetimes don't overlap. */
        [[nodiscard]] ImageAcquisition Acquire(TransientTextureID id, const TransientRequest &request = {}) {
            const auto acquisition = acquireFrom(
                mImages, id, request, [&] { return mContext.CreateImage("TransientImage", mRegistry.Descriptor(id)); }, mStats.ImagesCreatedThisFrame);

            return ImageAcquisition{ .Image = acquisition.Resource, .RequiresDiscard = acquisition.RequiresDiscard, .LastUsage = acquisition.LastUsage };
        }

        /** @brief Acquires a buffer for a registered descriptor.
         * @param id The id of the descriptor.
         * @param request When the buffer is in use, and how its last pass uses it. */
        [[nodiscard]] BufferAcquisition Acquire(TransientBufferID id, const TransientRequest &request = {}) {
            const auto acquisition = acquireFrom(
                mBuffers, id, request, [&] { return mContext.CreateBuffer("TransientBuffer", mRegistry.Descriptor(id)); }, mStats.BuffersCreatedThisFrame);

            return BufferAcquisition{ .Buffer = acquisition.Resource, .RequiresDiscard = acquisition.RequiresDiscard, .LastUsage = acquisition.LastUsage };
        }

        /** @brief Starts a new frame, in which every resource is available again. It also destroys everything that the
         * last `kMaxUnusedFrames` frames didn't use.
         *
         * Call this after `DeletionQueue::BeginSlot`. The destroyed resources then wait until the GPU has finished all
         * frames that may still use them. */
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

        /** @brief Returns what the pool contains and what it created. */
        [[nodiscard]] VE_INLINE const Stats &GetStatistics() const noexcept {
            return mStats;
        }

        /** @brief Returns whether a resource couldn't be created since the last `ResetFrame`, or whether the frame was
         * dropped. In both cases, the frame must not use the resources that it acquired. */
        [[nodiscard]] VE_INLINE bool Failed() const noexcept {
            return mFailed;
        }

        /** @brief Tells the pool that the GPU will never run what this frame recorded. Whoever next uses a resource
         * that the frame acquired then waits for all earlier work. */
        VE_INLINE void DropFrame() noexcept {
            mFailed = true;
        }

    private:
        static constexpr u32 kEndOfBucket = std::numeric_limits<u32>::max();

        /** @brief How many frames in a row a resource may be unused before it is destroyed. It is more than 0, because
         * a pass may skip a few frames. It is still needed, because every frame can leave behind a texture of a
         * different size while the user resizes the window. */
        static constexpr u32 kMaxUnusedFrames = 8;

        template <typename TResource> struct Entry {
            TResource Resource{};

            /** @brief How the entry was last used. The next user must wait for that usage. Unlike `Interval`, it also
             * applies in later frames. */
            ResourceUsage LastUsage{};

            u64 LastUsedFrame{ 0 };
            u64 Bytes{ 0 };

            /** @brief The lifetime for which this entry was last acquired. It is only valid if `LastUsedFrame ==
             * mFrameIndex`, because lifetimes of earlier frames can't conflict with this frame. */
            ResourceLifetime Interval{};

            /** @brief The descriptor that this entry was created from. It is needed to rebuild the linked lists after
             * entries were removed. */
            u32 RegistrationIndex{ 0 };

            /** @brief The next entry with the same descriptor, or `kEndOfBucket`. The links are stored in the entries
             * themselves, so no list needs its own allocation, and a search only reads the array of entries. */
            u32 NextInBucket{ kEndOfBucket };
        };

        /** @brief All entries of one kind of resource. `BucketHeads` is indexed by the index of the registered
         * descriptor, so the entries for a descriptor are found without hashing. */
        template <typename TResource> struct Pool {
            std::vector<Entry<TResource>> Entries;
            std::vector<u32> BucketHeads;

            /** @brief How many entries the current frame uses, each counted once. If the frame uses all of them, no
             * entry can be too old. */
            usize TakenCount = 0;
        };

        /** @brief An acquired resource, whether it contains old data, and how it was last used. */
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

                    // A user that declares no usage doesn't plan a barrier. The next user must therefore still wait for
                    // the one before it.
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

            // The resource was just created, so it contains nothing that must be discarded.
            return Acquisition<TResource>{ .Resource = e.Resource, .RequiresDiscard = false };
        }

        /** @brief Makes the next user of everything that this frame acquired wait for all earlier work. The GPU never
         * runs a failed frame, so `LastUsage` describes work that never happens, and the real last usage is no longer
         * known.
         * @param pool The images or the buffers. */
        template <typename TResource> void waitForEverything(Pool<TResource> &pool) {
            for (auto &e : pool.Entries) {
                if (e.LastUsedFrame == mFrameIndex) {
                    e.LastUsage = { .Stages = PipelineStage::AllCommands, .Access = AccessFlags::MemoryRead | AccessFlags::MemoryWrite };
                }
            }
        }

        /** @brief Destroys everything that the last `kMaxUnusedFrames` frames didn't use. It only searches the pool if
         * the previous frame left some entry unused.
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

            // Removing entries moved the others, so all linked lists are invalid. Rebuild them from back to front, so
            // that each list is in ascending order. Requests then always get the same resources.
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

        /** @brief Returned by `Failed`. */
        bool mFailed{ false };
    };

} // namespace Vulkyrie
