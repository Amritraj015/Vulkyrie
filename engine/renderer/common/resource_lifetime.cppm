export module vulkyrie.renderer.common.resource_lifetime;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;

export namespace Vulkyrie {

    /** @brief The execution-order interval over which a transient resource is live, as positions in the order its
     * producer walks. Two resources whose intervals are disjoint can share one underlying allocation.
     *
     * Shared between the frame graph, which derives the interval while compiling, and `TransientPool`, which uses
     * it to decide whether an existing resource can be handed out again within the same frame. */
    struct ResourceLifetime final {
        u32 FirstUse{ 0 };
        u32 LastUse{ 0 };

        [[nodiscard]] constexpr bool Valid() const noexcept {
            return LastUse >= FirstUse;
        }

        /** @brief Whether this interval and `other` never overlap, so one resource can back both. */
        [[nodiscard]] constexpr bool DisjointFrom(ResourceLifetime other) const noexcept {
            return FirstUse > other.LastUse || LastUse < other.FirstUse;
        }

        friend constexpr bool operator==(ResourceLifetime, ResourceLifetime) = default;
    };

    static_assert(std::is_trivially_copyable_v<ResourceLifetime>, "ResourceLifetime must be trivially copyable so it can be passed in registers.");

    static_assert(ResourceLifetime{} == ResourceLifetime{}); // Needed because GCC 16 crashes without it.

    /** @brief What the frame graph asks of `TransientPool` when it acquires a resource: when it's used, and how it's left. */
    struct TransientRequest final {
        /** @brief When the resource is used, which decides who can share it. */
        ResourceLifetime Lifetime{};

        /** @brief What its last pass in this frame does with it, which its next user waits for. Empty if no pass declares a
         * usage. */
        ResourceUsage FinalUsage{};
    };

} // namespace Vulkyrie
