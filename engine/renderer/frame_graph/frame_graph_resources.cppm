module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.frame_graph:frame_graph_resources;

import std;
import :internal.frame_graph_core;
import :resource_entry;
import vulkyrie.core.types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.pipeline_cache;
import :frame_graph_concepts;
import :frame_graph_context;
import vulkyrie.renderer.frame_graph.frame_graph_types;

export namespace Vulkyrie {

    /** @brief The read-only view of a compiled graph's resources that a pass's execute function receives.
     *
     * This is everything a pass can reach of the graph, and it is deliberately very little: resolve a handle to the
     * resource object, or to the descriptor it was declared with. There is no `AddPass`, no `Compile`, no mutable
     * resource access, and no way to acquire anything - resource lifetime belongs to the graph, and a
     * pass body that tried to take part in it would corrupt the plan `Compile` just built.
     *
     * `Get` returns `const T &`, which is what closes that door: `Acquire` is a non-const member of
     * every resource type, so it is unreachable through this view. Binding a resource only needs to read its
     * handle, so the constness costs a pass nothing.
     *
     * Non-owning. Each group of passes that is recorded together has its own; it must not outlive the graph it views.
     *
     * @tparam B The renderer backend the graph was built for. */
    template <RendererBackend B> class FrameGraphResources final {
    public:
        VE_DELETE_MOVE_AND_COPY(FrameGraphResources);

        ~FrameGraphResources() = default;

        /** @brief Resolves a typed handle to the resource object it refers to. This is what lets a pass actually
         * bind the resources it declared.
         * @tparam T The resource type; validated against the entry's recorded type in Debug builds.
         * @param handle A handle that this pass's own `Create`, `Read` or `Write` returned. With any other one, another texture may
         * already be using the image: a Debug build stops, and a Release build drops everything recorded for this frame.
         * @returns The resource. With a handle that is empty or from an earlier frame, a default-constructed one. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] VE_INLINE const T &Get(FrameGraphHandle<T> handle) const {
            if (handle.DeclaredBy != mPassNumber) [[unlikely]] {
                mCore.ReportUndeclared(mPassNumber, handle);

                if (!mCore.IsFromThisFrame(handle)) {
                    static const T empty{};
                    return empty;
                }
            }

            return entry(handle.ID).template GetResource<T>();
        }

        /** @brief Returns the descriptor a resource was declared with, so a pass can read an extent or a format
         * without carrying a copy of it in its pass data.
         * @tparam T The resource type.
         * @param handle The resource to look up. The pass doesn't have to declare it, because a descriptor never changes.
         * @returns The descriptor. With a handle that is empty or from an earlier frame, a default-constructed one. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] VE_INLINE const typename T::Descriptor &GetDescriptor(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportUndeclared(mPassNumber, handle);

                static const typename T::Descriptor empty{};
                return empty;
            }

            return entry(handle.ID).template GetDescriptor<T>();
        }

        /** @brief Returns the name a resource was declared with, for debug markers and diagnostics.
         * @tparam T The resource type.
         * @param handle The resource to look up. The pass doesn't have to declare it.
         * @returns The name. With a handle that is empty or from an earlier frame, an empty one. */
        template <typename T> [[nodiscard]] VE_INLINE StaticString GetName(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportUndeclared(mPassNumber, handle);
                return {};
            }

            return mCore.GetResourceName(handle.ID);
        }

    private:
        template <RendererBackend> friend class FrameGraph;

        FrameGraphResources(const detail::FrameGraphCore &core, const std::vector<ResourceEntry<B>> &entries)
            : mCore(core)
            , mEntries(entries) {
        }

        [[nodiscard]] VE_INLINE const ResourceEntry<B> &entry(FrameGraphResourceID resourceID) const {
            return mEntries[mCore.GetEntryID(resourceID).Get()];
        }

        const detail::FrameGraphCore &mCore;
        const std::vector<ResourceEntry<B>> &mEntries;

        /** @brief The number of the pass being recorded, which its own handles carry. The graph sets it before each pass. */
        u32 mPassNumber = 0;
    };

} // namespace Vulkyrie
