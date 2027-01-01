module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.frame_graph:resource_node;

import std;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

// Not exported, because `FrameGraphCore` is private.
namespace Vulkyrie::detail {
    class FrameGraphCore;
}

export namespace Vulkyrie {

    /** @brief One version of a resource. Each write creates a new `ResourceNode` for the same `ResourceEntry`, so that
     * the graph can put the passes that modify the resource in order. The id of the node identifies the version.
     * `FrameGraphCore` stores which version of each resource is the latest one, and detects a stale handle by comparing
     * the two.
     *
     * This struct must not have `const` members, because the graph uses its array of nodes again in every frame, which
     * requires move assignment. */
    class ResourceNode final {
        friend class detail::FrameGraphCore;

    public:
        ResourceNode() = default;

        /** @brief Gets the ID (index) assigned to this resource by the frame graph. */
        [[nodiscard]] VE_INLINE FrameGraphResourceID GetResourceID() const {
            return mResourceID;
        }

        /** @brief Returns the entry of the resource that this is a version of. */
        [[nodiscard]] VE_INLINE FrameGraphResourceEntryID GetResourceEntryID() const {
            return mResourceEntryID;
        }

        /** @brief Returns the pass that produced this version. The id is invalid for an imported resource that no pass
         * has written yet. */
        [[nodiscard]] VE_INLINE FrameGraphPassID GetProducer() const {
            return mProducer;
        }

    private:
        /** @brief Creates a version of a resource.
         * @param resourceID The index of this node in the graph, and in the graph's array of names.
         * @param resourceEntryID The entry of the resource that this is a version of.
         * @param producer The pass that produces this version. The id is invalid for an import. */
        VE_INLINE ResourceNode(FrameGraphResourceID resourceID, FrameGraphResourceEntryID resourceEntryID, FrameGraphPassID producer)
            : mResourceID(resourceID)
            , mResourceEntryID(resourceEntryID)
            , mProducer{ producer } {
        }

        /** @brief The ID (index) assigned to this resource by the frame graph. */
        FrameGraphResourceID mResourceID{};

        /** @brief The ID (index) of the entry of the resource that this is a version of. */
        FrameGraphResourceEntryID mResourceEntryID{};

        /** @brief How many passes use this version. A version that nobody uses can't keep its producer from being
         * culled. */
        u32 mTotalConsumers = 0;

        /** @brief The ID of the pass that produced this version. */
        FrameGraphPassID mProducer{};
    };

    static_assert(std::is_move_assignable_v<ResourceNode>, "ResourceNode must be move-assignable so the graph can reuse its node array across frames.");

    // The 16 bytes are four u32 values. `Compile` reads this whole array, so every additional field costs time for
    // every resource in every frame.
    static_assert(sizeof(ResourceNode) <= 16, "ResourceNode exceeded its 16-byte budget; see the note above before raising it.");

} // namespace Vulkyrie
