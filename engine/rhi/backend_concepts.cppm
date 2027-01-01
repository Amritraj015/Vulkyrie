export module vulkyrie.rhi.backend_concepts;

import std;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.shader_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.viewport_types;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;

// Not exported: importers can't name anything in here.
namespace Vulkyrie {

    namespace detail {

        /** @brief The types a backend must name. */
        template <typename B>
        concept RendererBackendTypes = requires {
            // Objects that do the work.
            typename B::Context;
            typename B::Queue;
            typename B::CommandList;
            typename B::CommandPool;
            typename B::Swapchain;

            // Handles to GPU objects.
            typename B::Image;
            typename B::Buffer;
            typename B::Sampler;
            typename B::Pipeline;
            typename B::ShaderModule;

            // One semaphore for `Submit` to wait on or signal.
            typename B::SemaphoreSubmit;
        };

        /** @brief Handles are copied freely, and only the context frees what they name, so a handle must not own anything. */
        template <typename B>
        concept RendererBackendHandlesArePOD = std::is_trivially_copyable_v<typename B::Image> && std::is_trivially_copyable_v<typename B::Buffer> &&
                                               std::is_trivially_copyable_v<typename B::Sampler> && std::is_trivially_copyable_v<typename B::Pipeline> &&
                                               std::is_trivially_copyable_v<typename B::ShaderModule>;

        /** @brief The constants that describe a backend. They never depend on which GPU is used. */
        template <typename B>
        concept RendererBackendConstants = requires {
            { B::kName } -> std::convertible_to<StaticString>;  /** The name of the renderer as a `StaticString`. */
            { B::kType } -> std::convertible_to<GraphicsAPI>;   /** The type of the renderer (represented by `GraphicsAPI`). */
            { B::kFramesInFlight } -> std::convertible_to<u32>; /** How many frames can be in progress at once, counting the one being recorded. */
            {
                B::kHasExplicitBarriers
            } -> std::convertible_to<bool>;                         /** False if the API orders reads and writes by itself. `EmitBarriers` then does nothing. */
            { B::kHasMemoryAliasing } -> std::convertible_to<bool>; /** True if two resources can share the same memory. */
            { B::kRecordsInParallel } -> std::convertible_to<bool>; /** False if only one thread can record commands. */
        };

        /** @brief What the context must do. It owns the device and the queues, and creates and frees GPU resources.
         *
         * The `Destroy` functions free at once, so the GPU must be finished with the resource. `DeletionQueue` delays them until then. */
        template <typename B>
        concept RendererBackendContextOps = requires(typename B::Context &c,
                                                     const typename B::Context &cb,
                                                     const TextureDescriptor &td,
                                                     const BufferDescriptor &bd,
                                                     const SamplerDescriptor &sd,
                                                     const ShaderBlob &blob,
                                                     const GraphicsPipelineDescriptor &gpd,
                                                     const ComputePipelineDescriptor &cpd,
                                                     const typename B::Image &image,
                                                     const typename B::Buffer &buffer,
                                                     const typename B::Sampler &sampler,
                                                     const typename B::Pipeline &pipeline,
                                                     const typename B::ShaderModule &shaderModule,
                                                     std::string_view name,
                                                     const std::span<const typename B::ShaderModule> shaderModules) {
            { c.Initialize() } -> std::same_as<StatusCode>; /** Creates the device and its queues. Call it before anything that uses the GPU. */
            { c.CreateImage(name, td) } -> std::same_as<std::expected<typename B::Image, StatusCode>>;
            { c.CreateBuffer(name, bd) } -> std::same_as<std::expected<typename B::Buffer, StatusCode>>;
            { c.CreateSampler(name, sd) } -> std::same_as<std::expected<typename B::Sampler, StatusCode>>;
            { c.CreateShaderModule(name, blob) } -> std::same_as<std::expected<typename B::ShaderModule, StatusCode>>;

            /** Needs one shader module for each shader key that the descriptor fills in, in the order in which the
             * descriptor declares those keys. Several threads may call this at the same time.
             */
            { c.CreateGraphicsPipeline(name, gpd, shaderModules) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;
            { c.CreateComputePipeline(name, cpd, shaderModule) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;

            { c.DestroyImage(image) } -> std::same_as<void>;
            { c.DestroyBuffer(buffer) } -> std::same_as<void>;
            { c.DestroySampler(sampler) } -> std::same_as<void>;
            { c.DestroyShaderModule(shaderModule) } -> std::same_as<void>;
            { c.DestroyPipeline(pipeline) } -> std::same_as<void>;

            /** Returns how much memory an image needs, without creating it. The answer must come from the driver. If it
             * is too small, two resources that share memory overwrite each other. Only a backend without
             * `kHasMemoryAliasing` may return an estimate.
             */
            { cb.GetImageMemoryRequirements(td) } -> std::same_as<ResourceMemoryRequirements>;

            /** Returns how much memory a buffer needs, without creating it. The same rules apply as for images. */
            { cb.GetBufferMemoryRequirements(bd) } -> std::same_as<ResourceMemoryRequirements>;

            /** Blocks until the GPU has finished all work. Only the thread that created the queues may call it. */
            { cb.WaitIdle() } -> std::same_as<void>;

            /** Returns what the chosen GPU supports. */
            { cb.QueryCapabilities() } -> std::convertible_to<const DeviceCapabilities &>;

            /** Returns true after any submit, wait or recording has failed. From then on, rendering must stop for good.
             */
            { cb.DeviceLost() } -> std::same_as<bool>;

            /** Makes `DeviceLost` return true from now on. Any thread may call it. */
            { c.MarkDeviceLost() } -> std::same_as<void>;

            /** Returns whether `Initialize` has succeeded. */
            { cb.ContextCreated() } -> std::same_as<bool>;

            // Several of these can use the same GPU queue, so only the thread that created them may use any of them.
            { c.GraphicsQueue() } -> std::same_as<typename B::Queue &>;
            { c.ComputeQueue() } -> std::same_as<typename B::Queue &>;
            { c.TransferQueue() } -> std::same_as<typename B::Queue &>;
        };

        /** @brief What a command list must do. Only one thread at a time may record into it. */
        template <typename B>
        concept RendererBackendCommandListOps = requires(typename B::CommandList &cl,
                                                         const typename B::CommandList &ccl,
                                                         std::span<const ImageBarrier<typename B::Image>> ibs,
                                                         std::span<const BufferBarrier<typename B::Buffer>> bbs,
                                                         const RenderingInfo<typename B::Image> &ri,
                                                         const ViewportRect &vr,
                                                         const ScissorRect &sr,
                                                         const typename B::Pipeline &p,
                                                         u32 vc,
                                                         u32 ic,
                                                         u32 fv,
                                                         u32 fi,
                                                         StaticString ln) {
            // Opens the list for recording. If the list was used before, its pool must have been reset since then.
            { cl.Begin() } -> std::same_as<void>;
            // Closes the list. Only closed lists can be submitted.
            { cl.End() } -> std::same_as<void>;
            // Records every barrier that a pass needs. It is called at most once per pass.
            { cl.EmitBarriers(ibs, bbs) } -> std::same_as<void>;
            // Starts drawing into the given images. Until `EndRendering`, no barriers or copies may be recorded.
            { cl.BeginRendering(ri) } -> std::same_as<void>;
            // Ends what `BeginRendering` started.
            { cl.EndRendering() } -> std::same_as<void>;
            // Sets the viewport. A new list has none, so this must be called before the first draw.
            { cl.SetViewport(vr) } -> std::same_as<void>;
            // Sets the scissor rectangle. A new list has none, so this must be called before the first draw.
            { cl.SetScissor(sr) } -> std::same_as<void>;
            // Sets the pipeline for the following draws. Its formats must match the images of `BeginRendering`.
            { cl.BindPipeline(p) } -> std::same_as<void>;
            // Draws. The parameters are the vertex count, the instance count, the first vertex and the first instance.
            // It is only allowed between `BeginRendering` and `EndRendering`.
            { cl.Draw(vc, ic, fv, fi) } -> std::same_as<void>;
            // Groups all commands until `EndLabel` under a name, for tools such as RenderDoc.
            { cl.BeginLabel(ln) } -> std::same_as<void>;
            // Ends the last label that began in the same list.
            { cl.EndLabel() } -> std::same_as<void>;
            // Returns how much was recorded since the last `Begin`.
            { ccl.Statistics() } -> std::same_as<CommandStatistics>;
        };

        /** @brief What a queue must do. Only the thread that created it may submit. */
        template <typename B>
        concept RendererBackendQueueOps = requires(B::Queue &b,
                                                   const B::Queue &cb,
                                                   std::span<const typename B::CommandList *const> lists,
                                                   std::span<const typename B::SemaphoreSubmit> waits,
                                                   std::span<const typename B::SemaphoreSubmit> signals,
                                                   u64 v) {
            /** Submits the lists to the GPU, which runs them in order. Returns a value that can be passed to
             * `WaitValue` to wait for them. */
            { b.Submit(lists, waits, signals) } -> std::same_as<u64>;

            /** Returns which type of queue this is. */
            { cb.Type() } noexcept -> std::same_as<QueueType>;

            /** Blocks until the submit that returned `v` has finished. It must also return if the device is lost,
             * because a failed submit never finishes. */
            { b.WaitValue(v) } -> std::same_as<void>;
        };

        /** @brief What a command pool must do. Only one thread at a time may use a pool or record into its lists. */
        template <typename B>
        concept RendererBackendCommandPoolOps = requires(B::CommandPool &pool, B::Context &context, QueueType queueType, usize capacity) {
            /** `capacity` is how many lists the pool can hand out between resets. */
            { B::CommandPool::Create(&context, queueType, capacity) } -> std::same_as<std::expected<typename B::CommandPool, StatusCode>>;

            /** Returns a command list, which still belongs to the pool. Returns null if no list is left, or if the
             * driver fails. */
            { pool.Acquire() } -> std::same_as<typename B::CommandList *>;

            /** Takes all lists back. The GPU must be finished with them. */
            { pool.ResetAll() } -> std::same_as<void>;
        };

        /** @brief What a swapchain must do. It owns the window's images, and the window system may choose their size. */
        template <typename B>
        concept RendererBackendSwapchainOps = requires(typename B::Swapchain &s,
                                                       const typename B::Swapchain &cs,
                                                       typename B::Context &context,
                                                       Extent2D extents,
                                                       bool vSync,
                                                       const typename B::Swapchain::AcquiredImage &image) {
            /** Creates the swapchain. `extents` is only a request, and `GetExtents` returns the actual size. That size
             * is 0x0 while the window has no area. A window can only have one swapchain at a time.
             */
            { B::Swapchain::Create(&context, extents, vSync) } -> std::same_as<std::expected<typename B::Swapchain, StatusCode>>;

            /** Replaces the images once the GPU has finished with the old ones. While the window has no area, for
             * example because it is minimized, this keeps the old images and returns `InvalidSizeForVulkanSwapchain`.
             */
            { s.Recreate(extents, vSync) } -> std::same_as<StatusCode>;

            { cs.GetExtents() } -> std::same_as<Extent2D>;                         // The size of the images in pixels.
            { cs.ImageFormat() } -> std::same_as<Format>;                          // The format of the images.
            { cs.ImageCount() } -> std::same_as<u32>;                              // How many images there are.
            { cs.VSync() } -> std::same_as<bool>;                                  // True if presenting waits for the display's refresh.
            { s.Acquire() } -> std::same_as<typename B::Swapchain::AcquiredImage>; // Acquires a swapchain image.
            { s.Present(image) } -> std::same_as<bool>;                            // Presents a swapchain image.
            { s.Destroy() } -> std::same_as<void>;                                 // Waits for the GPU to finish everything, then frees the images.
            { image.Image } -> std::same_as<const typename B::Image &>;
            { image.SubOptimal } -> std::convertible_to<bool>;
            { image.Valid() } -> std::same_as<bool>;
            { image.AcquireWait() } -> std::same_as<typename B::SemaphoreSubmit>;
            { image.PresentSignal() } -> std::same_as<typename B::SemaphoreSubmit>;
        };

        /** @brief What an image handle must provide. `Valid` returns false for a default-constructed handle, which
         * doesn't refer to an image. */
        template <typename B>
        concept RendererBackendImageOps = requires(const typename B::Image &c) {
            { c.Valid() } -> std::same_as<bool>;
            { c.Extents } -> std::same_as<const Extent3D &>; // The size of the largest mip, in pixels.
        };

        /** @brief What a buffer handle must provide. `Valid` works as in an image handle. */
        template <typename B>
        concept RendererBackendBufferOps = requires(const typename B::Buffer &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief What a sampler handle must provide. `Valid` works as in an image handle. */
        template <typename B>
        concept RendererBackendSamplerOps = requires(const typename B::Sampler &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief What a pipeline handle must provide. `Valid` works as in an image handle. */
        template <typename B>
        concept RendererBackendPipelineOps = requires(const typename B::Pipeline &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief What a shader module handle must provide. `Valid` works as in an image handle. */
        template <typename B>
        concept RendererBackendShaderModuleOps = requires(const typename B::ShaderModule &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

#if VE_PROFILING
        /** @brief What the profiler needs to measure GPU time. A `TimestampPool` stores timestamps that the GPU writes
         * and the CPU reads, and `WriteTimestamp` records the command that writes one. A default-constructed pool never
         * contains any timestamps. */
        template <typename B>
        concept RendererBackendTimestampOps =
            std::default_initializable<typename B::TimestampPool> && std::movable<typename B::TimestampPool> &&
            requires(typename B::TimestampPool &pool, typename B::Context &context, QueueType queueType, u32 count, std::span<f32> milliseconds) {
                /** Creates a pool with room for `count` timestamps from lists of the given queue type. If the GPU
                 * doesn't support timestamps, the pool never contains any. */
                { B::TimestampPool::Create(&context, queueType, count) } -> std::same_as<typename B::TimestampPool>;

                /** Fills the span with the first timestamps, in milliseconds relative to timestamp 0. It never waits,
                 * and returns false if one of them isn't available yet. */
                { pool.Read(milliseconds) } -> std::same_as<bool>;

                /** Resets the first `count` timestamps, so they can be written again. The GPU must be finished with
                 * them. */
                { pool.Reset(count) } -> std::same_as<void>;
            } && requires(typename B::CommandList &list, const typename B::TimestampPool &pool, u32 index) {
                /** Writes a timestamp once the GPU has finished all earlier commands in the list. It does nothing if
                 * the pool has no room for timestamps. */
                { list.WriteTimestamp(pool, index) } -> std::same_as<void>;
            };
#endif

    } // namespace detail
} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Everything that the renderer needs from a graphics API.
     *
     * If you change this concept, also change `VulkanBackend` and the mocks in `tests/support/mock_backend.cppm`. */
    template <typename B>
    concept RendererBackend = detail::RendererBackendTypes<B> && detail::RendererBackendHandlesArePOD<B> && detail::RendererBackendConstants<B> &&
#if VE_PROFILING
                              detail::RendererBackendTimestampOps<B> &&
#endif
                              detail::RendererBackendContextOps<B> && detail::RendererBackendCommandListOps<B> && detail::RendererBackendQueueOps<B> &&
                              detail::RendererBackendCommandPoolOps<B> && detail::RendererBackendSwapchainOps<B> && detail::RendererBackendImageOps<B> &&
                              detail::RendererBackendBufferOps<B> && detail::RendererBackendSamplerOps<B> && detail::RendererBackendPipelineOps<B> &&
                              detail::RendererBackendShaderModuleOps<B>;

} // namespace Vulkyrie
