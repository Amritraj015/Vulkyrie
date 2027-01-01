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

    /** @brief What a resource stores in the arena: its descriptor, followed by the resource object. */
    template <typename T> struct FrameGraphResourceStorage final {
    public:
        FrameGraphResourceStorage(const typename T::Descriptor &descriptor, T &&resource)
            : Descriptor(descriptor)
            , Resource(std::move(resource)) {
        }

        typename T::Descriptor Descriptor;
        T Resource;
    };

    /** @brief Stores a resource without its type: a pointer to the object, and the functions that work with it. Several
     * `ResourceNode` versions can refer to the same entry. What `Compile` knows about the resource, such as its
     * lifetime and its place in the aliasing plan, is in `detail::EntryState`.
     *
     * It uses function pointers instead of virtual functions. The object itself is in the frame arena. The pointer to
     * an optional function is null if the resource type doesn't have that function.
     *
     * @tparam B The renderer backend that resources are acquired from. */
    template <RendererBackend B> class ResourceEntry final {
        template <RendererBackend> friend class FrameGraph;
        template <RendererBackend> friend class FrameGraphResources;

    public:
        /** @brief Acquires the resource, either from the transient pool or in the memory that the aliasing plan gave
         * it. */
        using AcquireFn = void (*)(void *storage, const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context);

        /** @brief Adds the resource's image or buffer to the barriers of a pass. */
        using AppendBarrierFn = void (*)(void *storage, const ResourceBarrier &barrier, BarrierBatch<B> &batch);

        /** @brief Calls the destructor of the stored object. It is null if the object doesn't need one. */
        using DestructStorageFn = void (*)(void *storage);

        ResourceEntry() = default;

        /** @brief Returns the stored resource object.
         *
         * It is deliberately always const. `Acquire` is a non-const function of the resource type, so an execute
         * function can't call it, and only the graph decides when a resource is acquired.
         *
         * @tparam T The type that the resource was created with. Any other type triggers an assert in Debug and is
         * undefined behavior in Release. Callers should therefore use a `FrameGraphHandle<T>`, which has the right
         * type, instead of a plain id. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const T &GetResource() const {
            VASSERT(mResourceTypeID == FrameGraphTypeID<T>(), "Frame graph resource accessed as the wrong resource type.");

            return static_cast<const FrameGraphResourceStorage<T> *>(pStorage)->Resource;
        }

        /** @brief Returns the descriptor that the resource was created with.
         * @tparam T The type that the resource was created with. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] const typename T::Descriptor &GetDescriptor() const {
            VASSERT(mResourceTypeID == FrameGraphTypeID<T>(), "Frame graph resource accessed as the wrong resource type.");

            return static_cast<const FrameGraphResourceStorage<T> *>(pStorage)->Descriptor;
        }

    private:
        /** @brief Creates an entry for an object that was already constructed in the arena.
         * @param storage The object in the arena, which contains the descriptor and the resource. */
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

            // This stays null if the type doesn't have the function, so that no empty function is called.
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

        /** @brief Acquires the resource.
         * @param request When the resource is in use, and how its last pass uses it.
         * @param placement The place that the aliasing plan gave it, if it has one.
         * @param context The device and the frame. */
        VE_INLINE void acquireResource(const TransientRequest &request, ResourcePlacement placement, const FrameGraphContext<B> &context) {
            mAcquireFn(pStorage, request, placement, context);
        }

        /** @brief Adds the resource's image or buffer to the barriers of a pass, if its type has a function for that.
         * If the backend needs explicit barriers, the type must have this function, because otherwise the barrier is
         * lost.
         * @param barrier The planned barrier.
         * @param batch The barrier is added to this batch.
         * @returns False if the barrier was needed but is lost. */
        [[nodiscard]] VE_INLINE bool appendBarrier(const ResourceBarrier &barrier, BarrierBatch<B> &batch) {
            if (nullptr == mAppendBarrierFn) {
                return !B::kHasExplicitBarriers;
            }

            mAppendBarrierFn(pStorage, barrier, batch);

            return true;
        }

        /** @brief Calls the destructor of the stored object, if it has one. The arena frees the memory itself. */
        VE_INLINE void destructStorage() {
            if (nullptr != mDestructStorageFn) {
                mDestructStorageFn(pStorage);
            }
        }

        /** @brief The object in the arena, which contains the descriptor and the resource. The arena owns it. */
        void *pStorage = nullptr;

        AcquireFn mAcquireFn = nullptr;

        /** @brief The function that adds the barrier. It is null if the resource type doesn't have one. */
        AppendBarrierFn mAppendBarrierFn = nullptr;

        /** @brief The function that calls the destructor. It is null if the object doesn't need one. */
        DestructStorageFn mDestructStorageFn = nullptr;

        /** @brief The id of the resource type, which `GetResource<T>()` checks in Debug builds. */
        u16 mResourceTypeID = 0;
    };

} // namespace Vulkyrie
