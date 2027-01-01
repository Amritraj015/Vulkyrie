export module vulkyrie.renderer.frame_graph.frame_graph:frame_graph_concepts;

import std;
import :frame_graph_context;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.renderer.common.device;
import vulkyrie.renderer.common.transient_pool;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.renderer.common.resource_lifetime;

export namespace Vulkyrie {

    template <RendererBackend B> class FrameGraph;
    template <RendererBackend B> class FrameGraphResources;

    /** @brief The setup function of a pass, which is called as `setup(Builder &, TPassData &)`.
     *
     * The builder is a template parameter, because `FrameGraph::Builder` is a nested type and can't be named before
     * `FrameGraph` is defined. `AddPass` always uses its own `Builder`.
     *
     * The setup function runs immediately and is never stored. Unlike the execute function, it may therefore capture
     * anything. */
    template <typename TSetup, typename TBuilder, typename TPassData>
    concept FrameGraphSetupFn = std::invocable<TSetup, TBuilder &, TPassData &>;

    /** @brief The execute function of a pass, which is called as `execute(const TPassData &, FrameGraphPassContext<B>
     * &)`.
     *
     * This concept only checks the signature. `AddPass` also requires that the function converts to a plain function
     * pointer, which rejects captures. That check is a `static_assert` outside of this concept, so that the error
     * message can explain the rule. */
    template <typename TExecute, typename TPassData, typename B>
    concept FrameGraphExecuteFn = std::invocable<TExecute, const TPassData &, FrameGraphPassContext<B> &>;

    /** @brief A resource type whose `Acquire` takes no placement. It gets its memory from the transient pool, and the
     * graph's aliasing plan doesn't affect it. */
    template <typename T, typename B>
    concept HasPlainAcquire = requires(T a) {
        { a.Acquire(std::declval<const typename T::Descriptor &>(), TransientRequest{}, std::declval<const FrameGraphContext<B> &>()) } -> std::same_as<void>;
    };

    /** @brief A resource type whose `Acquire` also takes a placement, which is the offset that the graph's aliasing
     * plan chose. The resource can then use memory that it shares with others, which only works if the backend supports
     * memory aliasing (`B::kHasMemoryAliasing`).
     *
     * Such a type must use the placement. The graph only guarantees that two resources in the same memory are never in
     * use at the same time. Both can still exist at the same time, because every resource is acquired before the first
     * pass runs. */
    template <typename T, typename B>
    concept HasPlacedAcquire = requires(T a) {
        {
            a.Acquire(std::declval<const typename T::Descriptor &>(), TransientRequest{}, ResourcePlacement{}, std::declval<const FrameGraphContext<B> &>())
        } -> std::same_as<void>;
    };

    /** @brief A type that the graph can manage. It needs a descriptor and one of the two forms of `Acquire`. Everything
     * else is optional, as `HasAppendBarrier` and `HasMemoryRequirements` describe.
     *
     * The function is called `Acquire` and not `Create`, because `TransientPool` provides existing `B::Image` and
     * `B::Buffer` objects and takes all of them back in `ResetFrame`. The resource type never has to release anything.
     *
     * Which form of `Acquire` a type has is decided at compile time, so a type without a placement has no extra cost.
     *
     * @tparam T The resource type.
     * @tparam B The renderer backend that the resource is acquired from. */
    template <typename T, typename B>
    concept FrameGraphResourceType = std::is_default_constructible_v<T> && std::is_move_constructible_v<T> && requires { typename T::Descriptor; } &&
                                     (HasPlainAcquire<T, B> || HasPlacedAcquire<T, B>);

    /** @brief Whether the type can add its image or buffer to the barriers of a pass. A type without this function gets
     * no barriers. */
    template <typename TResource, typename B>
    concept HasAppendBarrier = requires(const TResource &r, const ResourceBarrier &rb, BarrierBatch<B> &b) {
        { r.AppendBarrier(rb, b) } -> std::same_as<void>;
    };

    /** @brief Whether the type can report how much memory its resources need. The aliasing plan needs this to put two
     * resources into the same memory.
     *
     * The size must come from the driver and must not be calculated from the descriptor. If it is too small, two
     * resources overlap. This function is optional, and a type without it isn't part of the plan. */
    template <typename T, typename B>
    concept HasMemoryRequirements = requires(T a) {
        {
            a.GetMemoryRequirements(std::declval<const typename T::Descriptor &>(), std::declval<const Device<B> &>())
        } -> std::same_as<ResourceMemoryRequirements>;
    };

    /** @brief Whether a pass can draw into the type. `Image()` must return the same object before and after `Acquire`,
     * because the graph already stores a pointer to it when a pass declares the attachment. */
    template <typename T, typename B>
    concept HasImage = requires(const T &resource) {
        { resource.Image() } -> std::same_as<const typename B::Image &>;
    };

} // namespace Vulkyrie
