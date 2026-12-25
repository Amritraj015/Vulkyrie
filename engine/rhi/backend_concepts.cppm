export module vulkyrie.rhi.backend_concepts;

import std;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.formats;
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
            {
                /** The name of the renderer as a `StaticString`. */
                B::kName
            } -> std::convertible_to<StaticString>;

            {
                /** The type of the renderer (represented by `GraphicsAPI`). */
                B::kType
            } -> std::convertible_to<GraphicsAPI>;

            {
                /** How many frames can be in progress at once, counting the one being recorded. */
                B::kFramesInFlight
            } -> std::convertible_to<u32>;

            {
                /** True if shaders reach every resource through one big table. A GPU that can't do that is rejected at startup. */
                B::kUsesBindlessHeap
            } -> std::convertible_to<bool>;

            {
                /** TODO: remove this, nothing reads it. True if a queue counts its submits for `WaitValue`. */
                B::kHasTimelineSync
            } -> std::convertible_to<bool>;

            {
                /** False if the API orders reads and writes by itself. `EmitBarriers` then does nothing. */
                B::kHasExplicitBarriers
            } -> std::convertible_to<bool>;

            {
                /** True if two resources can share the same memory. */
                B::kHasMemoryAliasing
            } -> std::convertible_to<bool>;

            {
                /** False if only one thread can record commands. */
                B::kRecordsInParallel
            } -> std::convertible_to<bool>;
        };

        /** @brief What the context must do. It owns the device and the queues, and creates and frees GPU resources.
         *
         * The `Destroy` functions free at once, so the GPU must be finished with the resource. `DeletionQueue` delays them until then. */
        template <typename B>
        concept RendererBackendContextOps = requires(typename B::Context &c,
                                                     typename B::CommandList &cl,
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

                                                     /** -------------------------------------------------------------- */
                                                     // TODO: remove this once test function is removed.
                                                     typename B::Swapchain &s
                                                     /** -------------------------------------------------------------- */
        ) {
            {
                /** Creates the device and its queues. Call it before anything that uses the GPU. */
                c.Initialize()
            } -> std::same_as<StatusCode>;

            { c.CreateImage(td) } -> std::same_as<std::expected<typename B::Image, StatusCode>>;
            { c.CreateBuffer(bd) } -> std::same_as<std::expected<typename B::Buffer, StatusCode>>;
            { c.CreateSampler(sd) } -> std::same_as<std::expected<typename B::Sampler, StatusCode>>;
            { c.CreateShaderModule(blob) } -> std::same_as<std::expected<typename B::ShaderModule, StatusCode>>;
            { c.CreateGraphicsPipeline(gpd) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;
            { c.CreateComputePipeline(cpd) } -> std::same_as<std::expected<typename B::Pipeline, StatusCode>>;

            { c.DestroyImage(image) } -> std::same_as<void>;
            { c.DestroyBuffer(buffer) } -> std::same_as<void>;
            { c.DestroySampler(sampler) } -> std::same_as<void>;
            { c.DestroyShaderModule(shaderModule) } -> std::same_as<void>;
            { c.DestroyPipeline(pipeline) } -> std::same_as<void>;

            {
                /**
                 * How much memory an image needs, asked without creating one. The answer must come from the driver:
                 * if it is too small, two resources that share memory overwrite each other. Only a backend without
                 * `kHasMemoryAliasing` may estimate it.
                 */
                cb.GetImageMemoryRequirements(td)
            } -> std::same_as<ResourceMemoryRequirements>;

            {
                /** The same for a buffer. */
                cb.GetBufferMemoryRequirements(bd)
            } -> std::same_as<ResourceMemoryRequirements>;

            {
                /** Blocks until the GPU has finished everything. Only call it from the thread that created the queues. */
                cb.WaitIdle()
            } -> std::same_as<void>;

            {
                /** What the chosen GPU supports. */
                cb.QueryCapabilities()
            } -> std::convertible_to<const DeviceCapabilities &>;

            {
                /** True once rendering must stop for good, after any failed submit, wait or recording. */
                cb.DeviceLost()
            } -> std::same_as<bool>;

            {
                /** Makes `DeviceLost` return true from now on. Any thread may call it. */
                c.MarkDeviceLost()
            } -> std::same_as<void>;

            {
                /** True once `Initialize` has succeeded. */
                cb.ContextCreated()
            } -> std::same_as<bool>;

            // Several of these can use the same GPU queue, so only the thread that created them may use any of them.
            { c.GraphicsQueue() } -> std::same_as<typename B::Queue &>;
            { c.ComputeQueue() } -> std::same_as<typename B::Queue &>;
            { c.TransferQueue() } -> std::same_as<typename B::Queue &>;

            // TODO: remove this.
            { c.test(cl, s, image) } -> std::same_as<void>;
        };

        /** @brief What a command list must do. Only one thread at a time may record into it. */
        template <typename B>
        concept RendererBackendCommandOps = requires(typename B::CommandList &cl, std::span<const ResourceBarrier> barriers) {
            {
                /** Opens the list for recording. If it was used before, its pool must have been reset since. */
                cl.Begin()
            } -> std::same_as<void>;

            {
                /** Closes the list. Only closed lists can be submitted. */
                cl.End()
            } -> std::same_as<void>;

            {
                /** Called at most once per pass, with every barrier the pass needs. */
                cl.EmitBarriers(barriers)
            } -> std::same_as<void>;
        };

        /** @brief What a queue must do. Only the thread that created it may submit. */
        template <typename B>
        concept RendererBackendQueueOps = requires(B::Queue &b,
                                                   const B::Queue &cb,
                                                   std::span<const typename B::CommandList *const> lists,
                                                   std::span<const typename B::SemaphoreSubmit> waits,
                                                   std::span<const typename B::SemaphoreSubmit> signals,
                                                   u64 v) {
            {
                /** Runs the lists in order on the GPU. Returns the value that `WaitValue` takes to wait for them. */
                b.Submit(lists, waits, signals)
            } -> std::same_as<u64>;

            {
                /** The role the queue serves. */
                cb.Type()
            } noexcept -> std::same_as<QueueType>;

            {
                /** Blocks until the submit that returned `v` has finished. Must also return once the device is lost: a failed submit never finishes. */
                cb.WaitValue(v)
            } -> std::same_as<void>;
        };

        /** @brief What a command pool must do. Only one thread at a time may use a pool or record into its lists. */
        template <typename B>
        concept RendererBackendCommandPoolOps = requires(B::CommandPool &pool, B::Context &context, QueueType queueType, usize capacity) {
            {
                /** `capacity` is how many lists the pool can hand out between resets. */
                B::CommandPool::Create(&context, queueType, capacity)
            } -> std::same_as<std::expected<typename B::CommandPool, StatusCode>>;

            {
                /** Hands out a list, which the pool still owns. Null if none is left or the driver fails. */
                pool.Acquire()
            } -> std::same_as<typename B::CommandList *>;

            {
                /** Takes every list back. The GPU must be finished with all of them. */
                pool.ResetAll()
            } -> std::same_as<void>;
        };

        /** @brief What a swapchain must do. It owns the window's images, and the window system may choose their size. */
        template <typename B>
        concept RendererBackendSwapchainOps = requires(typename B::Swapchain &s,
                                                       const typename B::Swapchain &cs,
                                                       typename B::Context &context,
                                                       Extent2D extents,
                                                       bool vSync,
                                                       const typename B::Swapchain::AcquiredImage &image) {
            {
                /** `extents` is only a request; `GetExtents` has the real size. A window can have only one swapchain at a time. */
                B::Swapchain::Create(&context, extents, vSync)
            } -> std::same_as<std::expected<typename B::Swapchain, StatusCode>>;

            {
                /**
                 * Replaces the images, once the GPU has finished with the old ones. Returns `InvalidSizeForVulkanSwapchain` and
                 * keeps the old images while the window has no area, as when it is minimised.
                 */
                s.Recreate(extents, vSync)
            } -> std::same_as<StatusCode>;

            {
                /** The size of the images in pixels. */
                cs.GetExtents()
            } -> std::same_as<Extent2D>;

            {
                /** The format of the images. */
                cs.ImageFormat()
            } -> std::same_as<Format>;

            {
                /** How many images there are. */
                cs.ImageCount()
            } -> std::same_as<u32>;

            {
                /** True if presenting waits for the display's refresh. */
                cs.VSync()
            } -> std::same_as<bool>;

            { s.Acquire() } -> std::same_as<typename B::Swapchain::AcquiredImage>;
            { s.Present(image) } -> std::same_as<bool>;

            {
                /** Waits for the GPU to finish everything, then frees the images. */
                s.Destroy()
            } -> std::same_as<void>;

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

    } // namespace detail
} // namespace Vulkyrie

export namespace Vulkyrie {

    /** @brief Everything the renderer needs from a graphics API.
     *
     * Change it together with `VulkanBackend` and the mocks in `tests/support/mock_backend.cppm`. */
    template <typename B>
    concept RendererBackend = detail::RendererBackendTypes<B> && detail::RendererBackendHandlesArePOD<B> && detail::RendererBackendConstants<B> &&
                              detail::RendererBackendContextOps<B> && detail::RendererBackendCommandOps<B> && detail::RendererBackendQueueOps<B> &&
                              detail::RendererBackendCommandPoolOps<B> && detail::RendererBackendSwapchainOps<B> && detail::RendererBackendImageOps<B> &&
                              detail::RendererBackendBufferOps<B> && detail::RendererBackendSamplerOps<B> && detail::RendererBackendPipelineOps<B> &&
                              detail::RendererBackendShaderModuleOps<B>;

} // namespace Vulkyrie
