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

    /** @brief Identifies a pass, in declaration order. */
    using FrameGraphPassID = Handle<struct FrameGraphPassTag>;

    /** @brief Identifies one version of a resource. */
    using FrameGraphResourceID = Handle<struct FrameGraphResourceTag>;

    /** @brief Identifies the entry backing a resource, shared by all its versions.
     *
     * The same type as the RHI's `BarrierResourceID`, because it is the id that a `ResourceBarrier` carries. A resource type's
     * `AppendBarrier` replaces it with the real image or buffer before a backend sees the barrier. */
    using FrameGraphResourceEntryID = BarrierResourceID;

    static_assert(sizeof(FrameGraphPassID) == sizeof(u32), "FrameGraphPassID size must be equal to sizeof(u32).");
    static_assert(sizeof(FrameGraphResourceID) == sizeof(u32), "FrameGraphResourceID size must be equal to sizeof(u32).");
    static_assert(sizeof(FrameGraphResourceEntryID) == sizeof(u32), "FrameGraphResourceEntryID size must be equal to sizeof(u32).");
    static_assert(std::is_trivially_copyable_v<FrameGraphPassID>, "FrameGraphPassID must be trivially copyable.");
    static_assert(std::is_trivially_copyable_v<FrameGraphResourceID>, "FrameGraphResourceID must be trivially copyable.");
    static_assert(std::is_trivially_copyable_v<FrameGraphResourceEntryID>, "FrameGraphResourceEntryID must be trivially copyable.");

    /** @brief What a resource handle holds, without the resource's type. */
    struct FrameGraphUntypedHandle {
    public:
        /** @brief The version of the resource this handle refers to. */
        FrameGraphResourceID ID{};

        /** @brief The number of the pass whose `Builder` returned this handle, or the number that the frame's imports share if
         * `Import` did. 0 if empty.
         *
         * Numbers are only repeated after about two billion passes. So one comparison tells whether a pass may use the handle, also
         * for a handle that was kept from an earlier frame. */
        u32 DeclaredBy = 0;

        /** @brief Checks whether the handle refers to a resource rather than being default-constructed. */
        [[nodiscard]] VE_INLINE constexpr bool IsValid() const noexcept {
            return ID.IsValid();
        }
    };

    /** @brief A resource handle carrying the type it was created with, so a buffer handle cannot be passed where a
     * texture is expected and `FrameGraphResources::Get` cannot reinterpret the wrong type.
     *
     * `TResource` is phantom, so the type costs nothing. The templates stop at the API boundary - `Builder::Read`/`Write`
     * strip the handle down to a `FrameGraphUntypedHandle` and tail-call a non-template implementation - so nothing is
     * instantiated per resource type beyond the trivial wrappers.
     *
     * @tparam TResource The resource type this handle refers to. Deliberately unconstrained so the handle stays
     * usable with an incomplete type; `FrameGraphResourceType` is applied at the methods that touch the type. */
    template <typename TResource> struct FrameGraphHandle final : FrameGraphUntypedHandle {
    public:
        /** @brief Whether both refer to the same version of a resource, whichever pass declared them. */
        friend constexpr bool operator==(FrameGraphHandle lhs, FrameGraphHandle rhs) noexcept {
            return lhs.ID == rhs.ID;
        }
    };

    /** @brief Incomplete probe type used only to assert the phantom parameter costs nothing. */
    struct FrameGraphHandleSizeProbe;

    static_assert(sizeof(FrameGraphHandle<FrameGraphHandleSizeProbe>) == 2 * sizeof(u32),
                  "FrameGraphHandle must be exactly two u32s - the resource parameter is phantom.");
    static_assert(std::is_trivially_copyable_v<FrameGraphHandle<FrameGraphHandleSizeProbe>>, "FrameGraphHandle must be trivially copyable.");

} // namespace Vulkyrie

// Not exported: importers can't name anything in here.
namespace Vulkyrie {

    namespace detail {

        /** @brief Hands out the next frame-graph resource type id. Monotonic across the process.
         *
         * Starts at 1 so that 0 stays reserved for "no type recorded", which is what a default-constructed
         * `ResourceEntry` carries - otherwise the first type registered in the process validates clean against an
         * entry that was never wired up. */
        [[nodiscard]] inline u16 NextFrameGraphTypeID() {
            static std::atomic<u16> counter{ 1 };
            return counter.fetch_add(1, std::memory_order_relaxed);
        }

    } // namespace detail

} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Returns a stable, process-unique id for a resource type. Used as a Debug-only tag on `ResourceEntry`
     * so `GetResource<T>()` can validate that `T` matches what is actually stored, closing the unchecked-downcast
     * hazard at zero release cost. */
    template <typename T> [[nodiscard]] u16 FrameGraphTypeID() {
        static const u16 id = detail::NextFrameGraphTypeID();
        return id;
    }

    /** @brief One pass's access to one resource version. Lives in graph-level arrays rather than per-pass vectors;
     * a pass refers to its accesses by a `(begin, count)` range. */
    struct ResourceAccess {
    public:
        FrameGraphResourceID Resource{};

        /** @brief What the pass does with the resource. Empty if the pass didn't say, and for the read that writing a resource adds
         * to order the two writers. An empty usage plans no barrier, but still counts for culling and lifetimes. */
        ResourceUsage Usage{};

        friend constexpr bool operator==(const ResourceAccess &, const ResourceAccess &) = default;
    };

    /** @brief How a resource that the graph doesn't own arrives, and how the graph must leave it. */
    struct ImportState final {
        /** @brief What its last user did with it, which its first pass waits for. If the layout is `Undefined`, an image's old contents
         * are lost. To keep contents from one frame to the next, this must be the `Final` of the frame before. */
        ResourceUsage Initial{};

        /** @brief What its next user will do with it. If empty, it stays as its last pass leaves it. */
        ResourceUsage Final{};
    };

    /** @brief Up-front sizing for a `FrameGraph` reused across frames. These are reserve hints, not limits: a frame
     * may exceed any of them. Reserving is what makes the steady state allocation-free - frame 1 grows the arena
     * and the node vectors, every later frame runs off the retained capacity. */
    struct FrameGraphConfig {
    public:
        u32 ExpectedPasses = 64;

        u32 ExpectedResources = 128;

        /** @brief The arena grows by chunking if a frame exceeds it, and keeps the grown capacity across `Reset`,
         * so an undersized value costs allocations only until steady state. */
        size_t InitialArenaBytes = 64 * 1024;
    };

    /** @brief What the transient aliasing plan achieved for one compiled graph. */
    struct FrameGraphAliasingReport {
    public:
        /** @brief Sum of every planned transient's size, i.e. what the frame would cost with no aliasing. */
        u64 UnaliasedBytes = 0;

        /** @brief Bytes actually required once resources with disjoint lifetimes share storage. */
        u64 AliasedBytes = 0;

        /** @brief The largest total size of the transients live at any one point in the execution order. No packing
         * can do better than this, so it is the yardstick `AliasedBytes` is measured against: equal means the plan
         * is optimal, and the gap between them is what a better packer could still recover. Alignment padding is
         * not counted, so `AliasedBytes` may exceed it by the padding the placements needed. */
        u64 PeakLiveBytes = 0;

        /** @brief Number of transient resources included in the plan. */
        u32 ResourceCount = 0;

        /** @brief How many separate blocks the plan needed - one per distinct memory-type mask among the planned
         * resources. More than one means some transients cannot be backed by the same memory as the others, so
         * `AliasedBytes` is the sum of several allocations rather than one. */
        u32 BlockCount = 0;

        /** @brief Returns the bytes aliasing saved over allocating every transient separately. */
        [[nodiscard]] VE_INLINE u64 SavedBytes() const {
            return UnaliasedBytes - AliasedBytes;
        }
    };

    /** @brief How many passes one compiled graph has. */
    struct FrameGraphStatistics final {
        /** @brief How many passes were added. */
        u32 PassesDeclared{ 0 };

        /** @brief How many of them were left out, because nothing used their results. */
        u32 PassesCulled{ 0 };
    };

} // namespace Vulkyrie
