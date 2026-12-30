module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.frame_graph:resource_entry;

import std;
import vulkyrie.core.logger;
import :frame_graph_concepts;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.transient_pool;
import :frame_graph_context;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.renderer.common.resource_lifetime;

export namespace Vulkyrie {

    /** @brief The arena block a resource owns: its descriptor followed by the resource object. */
    template <typename T> struct FrameGraphResourceStorage final {
    public:
        FrameGraphResourceStorage(const typename T::Descriptor &descriptor, T &&resource)
            : Descriptor(descriptor)
            , Resource(std::move(resource)) {
        }

        typename T::Descriptor Descriptor;
        T Resource;
    };

    /** @brief The backing store for one resource: the type-erased resource object and the trampolines that reach
     * it. Several `ResourceNode` versions can point at a single entry, and the entry's compile-time state -
     * lifetime, alias placement, whether it's imported - lives beside it in `detail::EntryState`.
     *
     * Type erasure is by function pointer rather than by virtual dispatch: the storage lives in the frame arena and
     * the entry holds trampolines for it. Optional hooks are null when the resource type does not implement them.
     *
     * @tparam B The renderer backend resources are acquired against. */
    template <RendererBackend B> class ResourceEntry final {
        template <RendererBackend> friend class FrameGraph;
        template <RendererBackend> friend class FrameGraphResources;

    public:
        /** @brief Takes the resource from the transient pool, or binds it to the storage the aliasing plan gave it. */
        using AcquireFn = void (*)(void *storage, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context);

        /** @brief Adds the resource's image or buffer to a pass's barriers. */
        using AppendBarrierFn = void (*)(void *storage, const ResourceBarrier &barrier, BarrierBatch<B> &batch);

        /** @brief Runs the storage block's destructor; null when it is trivially destructible. */
        using DestructStorageFn = void (*)(void *storage);

        ResourceEntry() = default;

        /** @brief Returns the stored resource object.
         *
         * Const only, and deliberately so. `Acquire` is a non-const member of the resource type, so a pass body holding
         * one of these cannot acquire a resource behind the graph's back - the lifetime is the graph's to manage, and
         * the compiler enforces that rather than a comment asking nicely.
         *
         * @tparam T The type the resource was created with. Naming a different type is a programming error; it is
         * caught by an assertion in Debug and is undefined behavior in Release, which is why callers should come
         * through a typed `FrameGraphHandle<T>` rather than a raw id. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const T &GetResource() const {
            VASSERT(mResourceTypeID == FrameGraphTypeID<T>(), "Frame graph resource accessed as the wrong resource type.");

            return static_cast<const FrameGraphResourceStorage<T> *>(pStorage)->Resource;
        }

        /** @brief Returns the descriptor the resource was created with.
         * @tparam T The type the resource was created with. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const typename T::Descriptor &GetDescriptor() const {
            VASSERT(mResourceTypeID == FrameGraphTypeID<T>(), "Frame graph resource accessed as the wrong resource type.");

            return static_cast<const FrameGraphResourceStorage<T> *>(pStorage)->Descriptor;
        }

    private:
        /** @brief Wires an entry to an arena-constructed storage block of a concrete resource type.
         * @param storage The arena block holding the descriptor and resource object. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] static ResourceEntry create(FrameGraphResourceStorage<T> *storage) {
            using Storage = FrameGraphResourceStorage<T>;

            ResourceEntry entry;
            entry.pStorage = storage;
            entry.mResourceTypeID = FrameGraphTypeID<T>();

            entry.mAcquireFn = [](void *s, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
                auto *typed = static_cast<Storage *>(s);

                if constexpr (HasPlacedAcquire<T, B>) {
                    typed->Resource.Acquire(typed->Descriptor, request, placement, context);
                } else {
                    (void)placement;
                    typed->Resource.Acquire(typed->Descriptor, request, context);
                }
            };

            // Null rather than an empty body, so a type without the hook costs no indirect call.
            if constexpr (HasAppendBarrier<T, B>) {
                entry.mAppendBarrierFn = [](void *s, const ResourceBarrier &barrier, BarrierBatch<B> &batch) {
                    static_cast<Storage *>(s)->Resource.AppendBarrier(barrier, batch);
                };
            }

            if constexpr (!std::is_trivially_destructible_v<Storage>) {
                entry.mDestructStorageFn = [](void *s) { std::destroy_at(static_cast<Storage *>(s)); };
            }

            return entry;
        }

        /** @brief Takes the resource from the pool.
         * @param request When the resource is used and how it's left, for the pool.
         * @param placement Where the byte-packing plan put it, if anywhere.
         * @param context The device and the frame. */
        VE_INLINE void acquireResource(const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            mAcquireFn(pStorage, request, placement, context);
        }

        /** @brief Adds the resource's image or buffer to a pass's barriers, if the type implements the hook. On a backend with
         * explicit barriers the type must: without the hook the barrier is lost.
         * @param barrier The planned barrier.
         * @param batch Receives the barrier.
         * @returns False if the barrier was needed and is lost. */
        [[nodiscard]] VE_INLINE bool appendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) {
            if (nullptr == mAppendBarrierFn) {
                return !B::kHasExplicitBarriers;
            }

            mAppendBarrierFn(pStorage, barrier, batch);

            return true;
        }

        /** @brief Runs the storage block's destructor if it has one. The arena releases the storage itself. */
        VE_INLINE void destructStorage() {
            if (nullptr != mDestructStorageFn) {
                mDestructStorageFn(pStorage);
            }
        }

        /** @brief Arena block holding `{ Descriptor, T }`. Not owned - the arena owns it. */
        void *pStorage = nullptr;

        AcquireFn mAcquireFn = nullptr;

        /** @brief Barrier hook, or null when the resource type does not implement one. */
        AppendBarrierFn mAppendBarrierFn = nullptr;

        /** @brief Storage destructor, or null when the storage block is trivially destructible. */
        DestructStorageFn mDestructStorageFn = nullptr;

        /** @brief Resource type id, used to validate `GetResource<T>()` in Debug builds. */
        u16 mResourceTypeID = 0;
    };

} // namespace Vulkyrie
