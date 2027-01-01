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

    /** @brief The read-only access to the graph's resources that an execute function receives.
     *
     * It can only return the resource object, the descriptor or the name that belongs to a handle. It can't add passes,
     * compile the graph or acquire resources, because that would invalidate the plan that `Compile` made.
     *
     * `Get` returns a `const T &`. `Acquire` is a non-const function of every resource type, so an execute function
     * can't call it. Using a resource in a command only needs const access.
     *
     * This object doesn't own anything and must not outlive the graph. Each group of passes that is recorded together
     * has its own.
     *
     * @tparam B The renderer backend. */
    template <RendererBackend B> class FrameGraphResources final {
    public:
        VE_DELETE_MOVE_AND_COPY(FrameGraphResources);

        ~FrameGraphResources() = default;

        /** @brief Returns the resource that a handle refers to, so that the pass can use it in its commands.
         * @tparam T The resource type. Debug builds check that it matches the resource.
         * @param handle A handle that this pass's own `Create`, `Read` or `Write` returned. With any other handle, a
         * different texture may already be using the same image. Debug builds then stop, and Release builds drop
         * everything that was recorded for this frame.
         * @returns The resource. If the handle is empty or from an earlier frame, this is a default-constructed object.
         */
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

        /** @brief Returns the descriptor that a resource was declared with. A pass can read the extent or the format
         * from it, and doesn't need a copy in its pass data.
         * @tparam T The resource type.
         * @param handle The resource to look up. The pass doesn't have to declare it, because a descriptor never
         * changes.
         * @returns The descriptor. If the handle is empty or from an earlier frame, this is a default-constructed
         * object. */
        template <FrameGraphResourceType<B> T> [[nodiscard]] VE_INLINE const typename T::Descriptor &GetDescriptor(FrameGraphHandle<T> handle) const {
            if (!mCore.IsFromThisFrame(handle)) [[unlikely]] {
                mCore.ReportUndeclared(mPassNumber, handle);

                static const typename T::Descriptor empty{};
                return empty;
            }

            return entry(handle.ID).template GetDescriptor<T>();
        }

        /** @brief Returns the name that a resource was declared with, for debug labels and messages.
         * @tparam T The resource type.
         * @param handle The resource to look up. The pass doesn't have to declare it.
         * @returns The name. If the handle is empty or from an earlier frame, the name is empty. */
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

        /** @brief The number of the pass that is being recorded, which its own handles contain. The graph sets it
         * before each pass. */
        u32 mPassNumber = 0;
    };

} // namespace Vulkyrie
