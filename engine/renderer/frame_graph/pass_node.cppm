module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.renderer.frame_graph.frame_graph:pass_node;

import std;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

// Not exported, because `FrameGraphCore` is private.
namespace Vulkyrie::detail {
    class FrameGraphCore;
}

export namespace Vulkyrie {

    /** @brief What the core knows about a pass: the ranges of its resources, and the counter that is used to cull it.
     * The pass data and the execute function depend on the backend. They are in `FrameGraph<B>`, which finds them by
     * the index of the pass.
     *
     * The resources that a pass creates, reads and writes are in arrays that belong to the graph. The pass only stores
     * where its range starts and how long it is. Each range is contiguous, because the setup function of a pass ends
     * before the next one starts. This saves three heap allocations per pass, and lets compiling and recording read the
     * arrays from start to end. */
    class PassNode final {
        friend class detail::FrameGraphCore;

    public:
        PassNode() = default;

        [[nodiscard]] VE_INLINE FrameGraphPassID GetPassID() const {
            return mPassID;
        }

        /** @brief Returns whether the pass runs. It does if any of its outputs is used, or if it has side effects. */
        [[nodiscard]] VE_INLINE bool ShouldExecute() const {
            return mLiveOutputCount > 0 || mHasSideEffects;
        }

        /** @brief Returns whether the pass has side effects, which means that it is never culled. */
        [[nodiscard]] VE_INLINE bool HasSideEffects() const {
            return mHasSideEffects;
        }

        /** @brief Marks the pass as having side effects, so that it is never culled. */
        VE_INLINE void MarkSideEffect() {
            mHasSideEffects = true;
        }

    private:
        /** @brief Creates a pass without any accesses. The ranges grow while its setup function runs.
         * @param passID The index of this pass in the graph, and in the graph's array of names.
         * @param createBegin The current end of the graph's array of created resources, where the range of this pass
         * starts.
         * @param readBegin The current end of the graph's array of reads.
         * @param writeBegin The current end of the graph's array of writes. */
        VE_INLINE PassNode(FrameGraphPassID passID, u32 createBegin, u32 readBegin, u32 writeBegin)
            : mPassID{ passID }
            , mCreateBegin{ createBegin }
            , mReadBegin{ readBegin }
            , mWriteBegin{ writeBegin } {
        }

        /** @brief The ID (index) assigned by the frame graph to this pass node. */
        FrameGraphPassID mPassID{};

        /** @brief How many of the pass's outputs are still used. If this reaches zero and the pass has no side effects,
         * it is culled. */
        u32 mLiveOutputCount = 0;

        /** @brief The range of this pass in the graph's array of created resources. */
        u32 mCreateBegin = 0;
        u32 mCreateCount = 0;

        /** @brief The range of this pass in the graph's array of reads. */
        u32 mReadBegin = 0;
        u32 mReadCount = 0;

        /** @brief The range of this pass in the graph's array of writes. */
        u32 mWriteBegin = 0;
        u32 mWriteCount = 0;

        /** @brief The range of this pass in the graph's array of barriers. `Compile` fills it in. */
        u32 mBarrierBegin = 0;
        u32 mBarrierCount = 0;

        /** @brief The position of this pass in the execution order, or `~0U` if it is culled. */
        u32 mExecutionIndex = std::numeric_limits<u32>::max();

        /** @brief A pass with side effects is never culled. */
        bool mHasSideEffects = false;
    };

    static_assert(std::is_move_assignable_v<PassNode>, "PassNode must be move-assignable so the graph can reuse its node array across frames.");

    // The 48 bytes are eleven u32 values and a flag. `Compile` loops over these several times per frame, so they must
    // stay small. Data that `Compile` doesn't read is stored elsewhere: the pass data and the function pointers are in
    // `FrameGraph<B>`, and the names are in a separate array. If you add a field that makes this larger, do so
    // deliberately.
    static_assert(sizeof(PassNode) <= 48, "PassNode exceeded its 48-byte budget; see the note above before raising it.");

} // namespace Vulkyrie
