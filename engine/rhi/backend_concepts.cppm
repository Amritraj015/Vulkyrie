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

            /**
             * Takes one module for each shader key that the description fills in, in the order it declares them. Several
             * threads may call it at once.
             */
            { c.CreateGraphicsPipeline(name, gpd, shaderModules) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;
            { c.CreateComputePipeline(name, cpd, shaderModule) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;

            { c.DestroyImage(image) } -> std::same_as<void>;
            { c.DestroyBuffer(buffer) } -> std::same_as<void>;
            { c.DestroySampler(sampler) } -> std::same_as<void>;
            { c.DestroyShaderModule(shaderModule) } -> std::same_as<void>;
            { c.DestroyPipeline(pipeline) } -> std::same_as<void>;

            /**
             * How much memory an image needs, asked without creating one. The answer must come from the driver:
             * if it is too small, two resources that share memory overwrite each other. Only a backend without
             * `kHasMemoryAliasing` may estimate it.
             */
            { cb.GetImageMemoryRequirements(td) } -> std::same_as<ResourceMemoryRequirements>;

            /** The same for a buffer. */
            { cb.GetBufferMemoryRequirements(bd) } -> std::same_as<ResourceMemoryRequirements>;

            /** Blocks until the GPU has finished everything. Only call it from the thread that created the queues. */
            { cb.WaitIdle() } -> std::same_as<void>;

            /** What the chosen GPU supports. */
            { cb.QueryCapabilities() } -> std::convertible_to<const DeviceCapabilities &>;

            /** True once rendering must stop for good, after any failed submit, wait or recording. */
            { cb.DeviceLost() } -> std::same_as<bool>;

            /** Makes `DeviceLost` return true from now on. Any thread may call it. */
            { c.MarkDeviceLost() } -> std::same_as<void>;

            /** True once `Initialize` has succeeded. */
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
            { cl.Begin() } -> std::same_as<void>;                // Opens the list for recording. If it was used before, its pool must have been reset since.
            { cl.End() } -> std::same_as<void>;                  // Closes the list. Only closed lists can be submitted.
            { cl.EmitBarriers(ibs, bbs) } -> std::same_as<void>; // Called at most once per pass, with every barrier the pass needs.
            { cl.BeginRendering(ri) } -> std::same_as<void>;     // Every draw until `EndRendering` goes to these images. No barriers or copies in between.
            { cl.EndRendering() } -> std::same_as<void>;         // Ends what `BeginRendering` started.
            { cl.SetViewport(vr) } -> std::same_as<void>;        // Undefined in every new list, so set it before the first draw.
            { cl.SetScissor(sr) } -> std::same_as<void>;         // The same.
            { cl.BindPipeline(p) } -> std::same_as<void>;        // The next draws use it. Its formats must match the images of `BeginRendering`.
            { cl.Draw(vc, ic, fv, fi) } -> std::same_as<void>;   // Vertex and instance count, first vertex and instance. Only while rendering.
            { cl.BeginLabel(ln) } -> std::same_as<void>;         // Groups the commands until `EndLabel` under a name, for tools such as RenderDoc.
            { cl.EndLabel() } -> std::same_as<void>;             // Ends the last label that began in the same list.
            { ccl.Counts() } -> std::same_as<CommandCounts>;     // How much was recorded since the last `Begin`.
        };

        /** @brief What a queue must do. Only the thread that created it may submit. */
        template <typename B>
        concept RendererBackendQueueOps = requires(B::Queue &b,
                                                   const B::Queue &cb,
                                                   std::span<const typename B::CommandList *const> lists,
                                                   std::span<const typename B::SemaphoreSubmit> waits,
                                                   std::span<const typename B::SemaphoreSubmit> signals,
                                                   u64 v) {
            /** Runs the lists in order on the GPU. Returns the value that `WaitValue` takes to wait for them. */
            { b.Submit(lists, waits, signals) } -> std::same_as<u64>;

            /** The role the queue serves. */
            { cb.Type() } noexcept -> std::same_as<QueueType>;

            /** Blocks until the submit that returned `v` has finished. Must also return once the device is lost: a failed submit never finishes. */
            { b.WaitValue(v) } -> std::same_as<void>;
        };

        /** @brief What a command pool must do. Only one thread at a time may use a pool or record into its lists. */
        template <typename B>
        concept RendererBackendCommandPoolOps = requires(B::CommandPool &pool, B::Context &context, QueueType queueType, usize capacity) {
            /** `capacity` is how many lists the pool can hand out between resets. */
            { B::CommandPool::Create(&context, queueType, capacity) } -> std::same_as<std::expected<typename B::CommandPool, StatusCode>>;

            /** Hands out a list, which the pool still owns. Null if none is left or the driver fails. */
            { pool.Acquire() } -> std::same_as<typename B::CommandList *>;

            /** Takes every list back. The GPU must be finished with all of them. */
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
            /**
             * `extents` is only a request; `GetExtents` has the real size, which is 0x0 while the window has no area. A window can
             * have only one swapchain at a time.
             */
            { B::Swapchain::Create(&context, extents, vSync) } -> std::same_as<std::expected<typename B::Swapchain, StatusCode>>;

            /**
             * Replaces the images, once the GPU has finished with the old ones. Returns `InvalidSizeForVulkanSwapchain` and
             * keeps the old images while the window has no area, as when it is minimized.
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

        /** @brief What an image handle must do. `Valid` is false for a default-constructed handle, which names no image. */
        template <typename B>
        concept RendererBackendImageOps = requires(const typename B::Image &c) {
            { c.Valid() } -> std::same_as<bool>;
            { c.Extents } -> std::same_as<const Extent3D &>; // The size of the largest mip, in pixels.
        };

        /** @brief The same for a buffer handle. */
        template <typename B>
        concept RendererBackendBufferOps = requires(const typename B::Buffer &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief The same for a sampler handle. */
        template <typename B>
        concept RendererBackendSamplerOps = requires(const typename B::Sampler &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief The same for a pipeline handle. */
        template <typename B>
        concept RendererBackendPipelineOps = requires(const typename B::Pipeline &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

        /** @brief The same for a shader module handle. */
        template <typename B>
        concept RendererBackendShaderModuleOps = requires(const typename B::ShaderModule &c) {
            { c.Valid() } -> std::same_as<bool>;
        };

#if VE_PROFILING
        /** @brief What the profiler needs to know how long the GPU takes: `TimestampPool`, for times that the GPU writes and the CPU reads, and a
         * command that writes one. A default-constructed pool never has any times. */
        template <typename B>
        concept RendererBackendTimestampOps =
            std::default_initializable<typename B::TimestampPool> && std::movable<typename B::TimestampPool> &&
            requires(typename B::TimestampPool &pool, typename B::Context &context, QueueType queueType, u32 count, std::span<f32> milliseconds) {
                /** Room for `count` times of this queue's lists. If the GPU can't write them, the pool never has any. */
                { B::TimestampPool::Create(&context, queueType, count) } -> std::same_as<typename B::TimestampPool>;

                /** Fills the span with the first times, each as the milliseconds since time 0. Never waits. False if one is missing. */
                { pool.Read(milliseconds) } -> std::same_as<bool>;

                /** Forgets the first `count` times, so they can be written again. The GPU must be finished with them. */
                { pool.Reset(count) } -> std::same_as<void>;
            } && requires(typename B::CommandList &list, const typename B::TimestampPool &pool, u32 index) {
                /** Stores when the GPU has finished everything before it in the list. Not if the pool has no times. */
                { list.WriteTimestamp(pool, index) } -> std::same_as<void>;
            };
#endif

    } // namespace detail
} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Everything the renderer needs from a graphics API.
     *
     * Change it together with `VulkanBackend` and the mocks in `tests/support/mock_backend.cppm`. */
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
