module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.renderer.frame_graph.frame_graph_types;

import std;
import vulkyrie.core.types.handle;
import vulkyrie.rhi.barrier_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    /** @brief Identifies a pass. Passes are numbered in the order in which they were added. */
    using FrameGraphPassID = Handle<struct FrameGraphPassTag>;

    /** @brief Identifies one version of a resource. */
    using FrameGraphResourceID = Handle<struct FrameGraphResourceTag>;

    /** @brief Identifies the entry of a resource, which all of its versions share.
     *
     * This is the same type as the RHI's `BarrierResourceID`, because a `ResourceBarrier` contains it. The
     * `AppendBarrier` function of the resource type replaces it with the real image or buffer before a backend receives
     * the barrier. */
    using FrameGraphResourceEntryID = BarrierResourceID;

    static_assert(sizeof(FrameGraphPassID) == sizeof(u32), "FrameGraphPassID size must be equal to sizeof(u32).");
    static_assert(sizeof(FrameGraphResourceID) == sizeof(u32), "FrameGraphResourceID size must be equal to sizeof(u32).");
    static_assert(sizeof(FrameGraphResourceEntryID) == sizeof(u32), "FrameGraphResourceEntryID size must be equal to sizeof(u32).");
    static_assert(std::is_trivially_copyable_v<FrameGraphPassID>, "FrameGraphPassID must be trivially copyable.");
    static_assert(std::is_trivially_copyable_v<FrameGraphResourceID>, "FrameGraphResourceID must be trivially copyable.");
    static_assert(std::is_trivially_copyable_v<FrameGraphResourceEntryID>, "FrameGraphResourceEntryID must be trivially copyable.");

    /** @brief The contents of a resource handle, without the type of the resource. */
    struct FrameGraphUntypedHandle {
    public:
        /** @brief The version of the resource this handle refers to. */
        FrameGraphResourceID ID{};

        /** @brief The number of the pass whose `Builder` returned this handle. If `Import` returned it, this is the
         * number that all imports of the frame share. It is 0 for an empty handle.
         *
         * A number is only used again after about two billion passes. A single comparison therefore tells whether a
         * pass may use the handle, even if the handle was kept from an earlier frame. */
        u32 DeclaredBy = 0;

        /** @brief Returns whether the handle refers to a resource. A default-constructed handle doesn't. */
        [[nodiscard]] VE_INLINE constexpr bool IsValid() const noexcept {
            return ID.IsValid();
        }
    };

    /** @brief A resource handle that knows the type of its resource. A buffer handle can therefore not be passed where
     * a texture is expected, and `FrameGraphResources::Get` can't return the wrong type.
     *
     * The type has no cost at runtime, because `TResource` isn't stored. `Builder::Read` and `Builder::Write` pass a
     * `FrameGraphUntypedHandle` on to functions that aren't templates, so each resource type only adds a few tiny
     * functions to the program.
     *
     * @tparam TResource The resource type. It deliberately has no constraint, so that a handle can be declared while
     * the type is still incomplete. The functions that use the type check `FrameGraphResourceType`. */
    template <typename TResource> struct FrameGraphHandle final : FrameGraphUntypedHandle {
    public:
        /** @brief Returns whether both handles refer to the same version of a resource, no matter which pass declared
         * them. */
        friend constexpr bool operator==(FrameGraphHandle lhs, FrameGraphHandle rhs) noexcept {
            return lhs.ID == rhs.ID;
        }
    };

    /** @brief An incomplete type, which is only used to check that the type parameter of a handle takes no memory. */
    struct FrameGraphHandleSizeProbe;

    static_assert(sizeof(FrameGraphHandle<FrameGraphHandleSizeProbe>) == 2 * sizeof(u32),
                  "FrameGraphHandle must be exactly two u32s - the resource parameter is phantom.");
    static_assert(std::is_trivially_copyable_v<FrameGraphHandle<FrameGraphHandleSizeProbe>>, "FrameGraphHandle must be trivially copyable.");

} // namespace Vulkyrie

// Nothing in this namespace is exported, so importers can't use it.
namespace Vulkyrie {

    namespace detail {

        /** @brief Returns the next id for a resource type. The ids increase for as long as the program runs.
         *
         * They start at 1, because 0 means that no type was stored, as in a default-constructed `ResourceEntry`.
         * Otherwise, such an entry would pass the type check for the first type. */
        [[nodiscard]] inline u16 NextFrameGraphTypeID() {
            static std::atomic<u16> counter{ 1 };
            return counter.fetch_add(1, std::memory_order_relaxed);
        }

    } // namespace detail

} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Returns the id of a resource type, which stays the same until the program ends. Each `ResourceEntry`
     * stores it in Debug builds, so that `GetResource<T>()` can check whether `T` is the right type. Release builds
     * don't check this. */
    template <typename T> [[nodiscard]] u16 FrameGraphTypeID() {
        static const u16 id = detail::NextFrameGraphTypeID();
        return id;
    }

    /** @brief One access of a pass to one version of a resource. All accesses are in arrays that belong to the graph,
     * and each pass stores where its range starts and how long it is. */
    struct ResourceAccess {
    public:
        FrameGraphResourceID Resource{};

        /** @brief How the pass uses the resource. It is empty if the pass didn't specify a usage, and for the read that
         * a write adds to put two passes in order. An empty usage causes no barrier, but it still counts for culling
         * and lifetimes. */
        ResourceUsage Usage{};

        friend constexpr bool operator==(const ResourceAccess &, const ResourceAccess &) = default;
    };

    /** @brief The states of an imported resource: the one in which it arrives, and the one in which the graph must
     * leave it. */
    struct ImportState final {
        /** @brief How the resource was last used. Its first pass waits for that usage. If the layout is `Undefined`,
         * the old contents of an image are lost. To keep contents from one frame to the next, this must be the `Final`
         * state of the previous frame. */
        ResourceUsage Initial{};

        /** @brief How the resource is used next, after the graph. If this is empty, the resource stays in the state in
         * which its last pass leaves it. */
        ResourceUsage Final{};
    };

    /** @brief How much memory a `FrameGraph` reserves. These values aren't limits, and a frame may exceed any of them.
     * If they are too small, the first frames allocate more memory, and later frames use it again. */
    struct FrameGraphConfig {
    public:
        u32 ExpectedPasses = 64;

        u32 ExpectedResources = 128;

        /** @brief The initial size of the frame arena. It grows if a frame needs more, and keeps the new size after
         * `Reset`. */
        size_t InitialArenaBytes = 64 * 1024;
    };

    /** @brief How much memory the aliasing plan of a compiled graph saves. */
    struct FrameGraphAliasingReport {
    public:
        /** @brief The size of all planned resources together. This is how much memory the frame would need without
         * aliasing. */
        u64 UnaliasedBytes = 0;

        /** @brief The memory that is needed if resources whose lifetimes don't overlap share it. */
        u64 AliasedBytes = 0;

        /** @brief The largest total size of all resources that are live at the same position in the execution order. No
         * plan can need less memory than this, so if `AliasedBytes` has the same value, the plan is optimal. The
         * difference is what a better plan could still save. Alignment padding isn't included, so `AliasedBytes` may be
         * larger because of padding. */
        u64 PeakLiveBytes = 0;

        /** @brief The number of resources in the plan. */
        u32 ResourceCount = 0;

        /** @brief The number of memory blocks that the plan needs, which is one for each distinct mask of memory types.
         * If there is more than one, `AliasedBytes` is the sum of several allocations. */
        u32 BlockCount = 0;

        /** @brief Returns how many bytes the plan saves, compared with separate memory for every resource. */
        [[nodiscard]] VE_INLINE u64 SavedBytes() const {
            return UnaliasedBytes - AliasedBytes;
        }
    };

    /** @brief How many passes a compiled graph has. */
    struct FrameGraphStatistics final {
        /** @brief The number of passes that were added. */
        u32 PassesDeclared{ 0 };

        /** @brief The number of passes that were culled, because nothing used their results. */
        u32 PassesCulled{ 0 };
    };

} // namespace Vulkyrie
