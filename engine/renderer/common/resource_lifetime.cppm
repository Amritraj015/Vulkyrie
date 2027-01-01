export module vulkyrie.renderer.common.resource_lifetime;

import std;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;

export namespace Vulkyrie {

    /** @brief The time during which a transient resource is in use, as the positions of its first and last pass in the
     * execution order. Two resources whose lifetimes don't overlap can share one allocation.
     *
     * The frame graph calculates it during compilation. `TransientPool` uses it to decide whether an existing resource
     * can be used again in the same frame. */
    struct ResourceLifetime final {
        u32 FirstUse{ 0 };
        u32 LastUse{ 0 };

        [[nodiscard]] constexpr bool Valid() const noexcept {
            return LastUse >= FirstUse;
        }

        /** @brief Returns whether the two lifetimes don't overlap, so that one resource can be used for both. */
        [[nodiscard]] constexpr bool DisjointFrom(ResourceLifetime other) const noexcept {
            return FirstUse > other.LastUse || LastUse < other.FirstUse;
        }

        friend constexpr bool operator==(ResourceLifetime, ResourceLifetime) = default;
    };

    static_assert(std::is_trivially_copyable_v<ResourceLifetime>, "ResourceLifetime must be trivially copyable so it can be passed in registers.");

    // GCC 16 crashes without this line.
    static_assert(ResourceLifetime{} == ResourceLifetime{});

    /** @brief What the frame graph tells `TransientPool` when it acquires a resource. */
    struct TransientRequest final {
        /** @brief When the resource is in use. Two requests can only share a resource if their lifetimes don't overlap.
         */
        ResourceLifetime Lifetime{};

        /** @brief How the last pass of this frame uses the resource. The next user must wait for it. It is empty if no
         * pass declares a usage. */
        ResourceUsage FinalUsage{};
    };

} // namespace Vulkyrie
