module;

#include "vulkyrie_macros.hpp"

export module tests.support.mock_backend;

import std;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.handle;

// A minimal RendererBackend conformant to renderer/backend_concepts.cppm, so the transient pool and the frame graph
// can be exercised without a real graphics device. Every create call hands out a fresh incrementing id; nothing
// touches the GPU.
export namespace Vulkyrie::RendererTests {

    struct MockImage final {
        /** @brief Counts up from 1. 0 is null. */
        u32 Id = 0;

        /** @brief Returns whether this names a created object. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockBuffer final {
        /** @brief Counts up from 1. 0 is null. */
        u32 Id = 0;

        /** @brief Returns whether this names a created object. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockSampler final {
        /** @brief Counts up from 1. 0 is null. */
        u32 Id = 0;

        /** @brief Returns whether this names a created object. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockPipeline final {
        /** @brief Counts up from 1. 0 is null. */
        u32 Id = 0;

        /** @brief Returns whether this names a created object. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockShaderModule final {
        /** @brief Counts up from 1. 0 is null. */
        u32 Id = 0;

        /** @brief Returns whether this names a created object. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    static_assert(std::is_trivially_copyable_v<MockImage>);
    static_assert(std::is_trivially_copyable_v<MockBuffer>);
    static_assert(std::is_trivially_copyable_v<MockSampler>);
    static_assert(std::is_trivially_copyable_v<MockPipeline>);
    static_assert(std::is_trivially_copyable_v<MockShaderModule>);

    class MockCommandList final {
    public:
        void Begin() {
            ++Begins;
        }

        void End() {
            ++Ends;
        }

        /** @brief Records one entry per call describing the batch it carried, so a test can assert on the exact
         * sequence of transitions rather than on individual flags. */
        void EmitBarriers(std::span<const ResourceBarrier> barriers) {
            std::string line = "Batch(" + std::to_string(barriers.size()) + "):";

            for (const ResourceBarrier &barrier : barriers) {
                line += " e" + std::to_string(barrier.Entry.Get()) + "[" + std::to_string(std::to_underlying(barrier.Before.Layout)) + "->" +
                        std::to_string(std::to_underlying(barrier.After.Layout)) + "]";

                // A discard names the stages it waits on rather than a layout it comes from, so print those instead.
                if (barrier.AliasingTransition) {
                    line += "{discard,waitStages=" + std::to_string(std::to_underlying(barrier.Before.Stages)) + "}";
                }
            }

            BarrierBatches.push_back(std::move(line));
        }

        /** @brief One entry per `EmitBarriers` call, in order. */
        std::vector<std::string> BarrierBatches;

        /** @brief How many times `Begin` was called. */
        u32 Begins = 0;

        /** @brief How many times `End` was called. */
        u32 Ends = 0;
    };

    struct MockSemaphoreSubmit final {};

    class MockQueue final {
    public:
        /** @brief Constructs the queue for one role.
         * @param type The role `Type` returns. */
        explicit MockQueue(QueueType type)
            : mType(type) {
        }

        /** @brief Templated on the list type so one queue serves every mock backend, whichever command list it
         * pairs with. */
        template <typename TCommandList>
        [[nodiscard]] u64 Submit(std::span<const TCommandList *const>, std::span<const MockSemaphoreSubmit>, std::span<const MockSemaphoreSubmit>) {
            return 0;
        }

        void WaitValue(u64) const {
        }

        [[nodiscard]] QueueType Type() const noexcept {
            return mType;
        }

    private:
        QueueType mType;
    };

    class MockSwapchain;

    /** @brief Hands out ids rather than real GPU handles, and counts how many of each resource kind it created -
     * that count is what the pool tests assert on to prove reuse actually happened. */
    class MockContext final {
    public:
        explicit MockContext(const DeviceCreationInfo &) {
        }

        [[nodiscard]] StatusCode Initialize() {
            return StatusCode::Successful;
        }

        [[nodiscard]] std::expected<MockImage, StatusCode> CreateImage(const TextureDescriptor &) {
            if (FailResourceCreates) {
                return std::unexpected(StatusCode::FailedToCreateVulkanImage);
            }

            return MockImage{ .Id = ++mImagesCreated };
        }

        [[nodiscard]] std::expected<MockBuffer, StatusCode> CreateBuffer(const BufferDescriptor &) {
            if (FailResourceCreates) {
                return std::unexpected(StatusCode::FailedToCreateVulkanImage);
            }

            return MockBuffer{ .Id = ++mBuffersCreated };
        }

        [[nodiscard]] std::expected<MockSampler, StatusCode> CreateSampler(const SamplerDescriptor &) {
            return MockSampler{ .Id = ++mOtherObjectsCreated };
        }

        [[nodiscard]] std::expected<MockShaderModule, StatusCode> CreateShaderModule(const ShaderBlob &) {
            return MockShaderModule{ .Id = ++mOtherObjectsCreated };
        }

        [[nodiscard]] std::expected<MockPipeline, StatusCode> CreateGraphicsPipeline(const GraphicsPipelineDescriptor &) {
            return MockPipeline{ .Id = ++mOtherObjectsCreated };
        }

        [[nodiscard]] std::expected<MockPipeline, StatusCode> CreateComputePipeline(const ComputePipelineDescriptor &) {
            return MockPipeline{ .Id = ++mOtherObjectsCreated };
        }

        void DestroyImage(MockImage image) {
            DestroyedImages.push_back(image.Id);
        }

        void DestroyBuffer(MockBuffer) {
            ++OtherObjectsDestroyed;
        }

        void DestroySampler(MockSampler) {
            ++OtherObjectsDestroyed;
        }

        void DestroyShaderModule(MockShaderModule) {
            ++OtherObjectsDestroyed;
        }

        void DestroyPipeline(MockPipeline) {
            ++OtherObjectsDestroyed;
        }

        void WaitIdle() const {
        }

        void MarkDeviceLost() {
        }

        /** @brief Templated on the list type for the same reason as `MockQueue::Submit`. */
        template <typename TCommandList> void test(TCommandList &, MockSwapchain &, const MockImage &) {
        }

        [[nodiscard]] MockQueue &GraphicsQueue() {
            return mGraphicsQueue;
        }

        [[nodiscard]] MockQueue &ComputeQueue() {
            return mComputeQueue;
        }

        [[nodiscard]] MockQueue &TransferQueue() {
            return mTransferQueue;
        }

        /** @brief Adds up the texels of every mip, layer and sample. A real driver also adds padding.
         * @param descriptor The image to size.
         * @returns Its size, with an alignment of 256. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const {
            ++mMemoryQueries;

            const u32 blockDim = BlockDim(descriptor.Format);
            u64 size = 0;

            for (u32 mip = 0; mip < descriptor.Mips; ++mip) {
                const u64 blocksWide = (std::max(descriptor.Extents.Width >> mip, 1U) + blockDim - 1) / blockDim;
                const u64 blocksHigh = (std::max(descriptor.Extents.Height >> mip, 1U) + blockDim - 1) / blockDim;

                size += blocksWide * blocksHigh * std::max(descriptor.Extents.Depth >> mip, 1U) * BytesPerBlock(descriptor.Format);
            }

            // Each `SampleCount` value is the number of samples, except `None`, which means one.
            size *= descriptor.Layers * std::max(static_cast<u64>(descriptor.Samples), u64{ 1 });

            return ResourceMemoryRequirements{ .Size = size, .Alignment = 256 };
        }

        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const {
            ++mMemoryQueries;

            return ResourceMemoryRequirements{ .Size = descriptor.Size, .Alignment = 256 };
        }

        /** @brief How many times the backend was actually asked to size something, so a test can prove the
         * per-descriptor cache in `Device` is doing its job rather than the driver being hit every frame. */
        [[nodiscard]] u32 MemoryQueries() const {
            return mMemoryQueries;
        }

        [[nodiscard]] const DeviceCapabilities &QueryCapabilities() const {
            return mCapabilities;
        }

        [[nodiscard]] bool DeviceLost() const {
            return false;
        }

        [[nodiscard]] bool ContextCreated() const {
            return true;
        }

        [[nodiscard]] u32 ImagesCreated() const {
            return mImagesCreated;
        }

        [[nodiscard]] u32 BuffersCreated() const {
            return mBuffersCreated;
        }

        /** @brief Everything the frame graph's mock resource types did, in order, so a test can assert on the exact
         * sequence rather than on individual flags. Reached the same way a real resource type reaches its backend:
         * `context.Device.Context()`. */
        std::vector<std::string> Events;

        /** @brief The id of every image destroyed, in order. */
        std::vector<u32> DestroyedImages;

        /** @brief How many buffers, samplers, shader modules and pipelines were destroyed. */
        u32 OtherObjectsDestroyed = 0;

        /** @brief How many times each command pool was reset, in creation order. One entry per pool rather than one total,
         * because workers reset their own pools at the same time. */
        std::vector<u32> PoolResets;

        /** @brief Makes `CreateImage` and `CreateBuffer` fail. */
        bool FailResourceCreates = false;

        /** @brief Makes `MockCommandPool::Create` fail. */
        bool FailPoolCreates = false;

        /** @brief Makes `MockCommandPool::Acquire` fail. */
        bool FailPoolAcquires = false;

        /** @brief Makes `MockCommandPool::ResetAll` fail. */
        bool FailPoolResets = false;

        /** @brief Returns only the acquire/release events, for lifetime assertions that should not be disturbed by
         * the access hooks. */
        [[nodiscard]] std::vector<std::string> Lifecycle() const {
            std::vector<std::string> filtered;

            for (const std::string &event : Events) {
                if (event.starts_with("Acquire") || event.starts_with("Release")) {
                    filtered.push_back(event);
                }
            }

            return filtered;
        }

    private:
        DeviceCapabilities mCapabilities{};

        MockQueue mGraphicsQueue{ QueueType::Graphics };
        MockQueue mComputeQueue{ QueueType::Compute };
        MockQueue mTransferQueue{ QueueType::Transfer };

        /** @brief Mutable because the sizing queries are const, the way a real backend's are. */
        mutable u32 mMemoryQueries = 0;

        u32 mImagesCreated = 0;
        u32 mBuffersCreated = 0;

        /** @brief How many samplers, shader modules and pipelines were created. */
        u32 mOtherObjectsCreated = 0;
    };

    /** @brief A swapchain with no window. It takes exactly the size it is asked for, and refuses an empty one, as a minimised
     * window makes the Vulkan swapchain do. */
    class MockSwapchain final {
    public:
        /** @brief One image from `Acquire`. There is no GPU to wait for, so its semaphore entries are empty. */
        struct AcquiredImage final {
            /** @brief The image to draw into. Null if `Acquire` failed. */
            MockImage Image{};

            /** @brief Always false: the size never stops matching a window. */
            bool SubOptimal = false;

            /** @brief Returns whether `Acquire` succeeded. */
            [[nodiscard]] bool Valid() const noexcept {
                return Image.Valid();
            }

            /** @brief Returns an empty entry for the frame's first submit to wait on. */
            [[nodiscard]] MockSemaphoreSubmit AcquireWait() const noexcept {
                return {};
            }

            /** @brief Returns an empty entry for the frame's last submit to signal. */
            [[nodiscard]] MockSemaphoreSubmit PresentSignal() const noexcept {
                return {};
            }
        };

        /** @brief Creates a swapchain.
         * @param context Ignored, because there is no device to create anything on.
         * @param extents The size to take.
         * @param vsync What `VSync` returns. Nothing is presented, so it changes nothing else.
         * @returns The swapchain, or `InvalidSizeForVulkanSwapchain` if the size is empty. */
        [[nodiscard]] static std::expected<MockSwapchain, StatusCode> Create([[maybe_unused]] MockContext *context, Extent2D extents, bool vsync) {
            MockSwapchain swapchain;

            if (const StatusCode code = swapchain.Recreate(extents, vsync); StatusCode::Successful != code) {
                return std::unexpected(code);
            }

            return swapchain;
        }

        /** @brief Changes the size and the VSync setting.
         * @param extents The size to take.
         * @param vsync What `VSync` returns from now on.
         * @returns `Successful`, or `InvalidSizeForVulkanSwapchain` if the size is empty, which leaves both as they were. */
        [[nodiscard]] StatusCode Recreate(Extent2D extents, bool vsync) {
            if (0 == extents.Width || 0 == extents.Height) {
                return StatusCode::InvalidSizeForVulkanSwapchain;
            }

            mExtents = extents;
            mVSync = vsync;

            return StatusCode::Successful;
        }

        /** @brief Returns the size, or 0x0 once destroyed. */
        [[nodiscard]] Extent2D GetExtents() const noexcept {
            return mExtents;
        }

        /** @brief Returns the format of the images, which never changes. */
        [[nodiscard]] Format ImageFormat() const noexcept {
            return Format::BGRA8Unorm;
        }

        /** @brief Returns the number of images, which never changes. */
        [[nodiscard]] u32 ImageCount() const noexcept {
            return 3;
        }

        /** @brief Returns the VSync setting last accepted by `Recreate`. */
        [[nodiscard]] bool VSync() const noexcept {
            return mVSync;
        }

        /** @brief Hands out the images in turn, with ids counting up from 1.
         * @returns The next image, or an invalid one once destroyed. */
        [[nodiscard]] AcquiredImage Acquire() {
            if (0 == mExtents.Width) {
                return {};
            }

            const u32 id = mNextImage + 1;
            mNextImage = id % ImageCount();

            return AcquiredImage{ .Image = MockImage{ .Id = id } };
        }

        /** @brief Shows nothing.
         * @param image The image to present.
         * @returns Whether the image is valid. */
        [[nodiscard]] bool Present(const AcquiredImage &image) {
            return image.Valid();
        }

        /** @brief Forgets the size, so `Acquire` fails. */
        void Destroy() {
            mExtents = {};
        }

    private:
        /** @brief The size last accepted by `Recreate`. */
        Extent2D mExtents{};

        /** @brief Position of the image `Acquire` hands out next. */
        u32 mNextImage = 0;

        /** @brief The VSync setting last accepted by `Recreate`. */
        bool mVSync = false;
    };

    /** @brief Hands out command lists that live as long as the pool, and reports its resets to `MockContext::PoolResets`.
     * @tparam TCommandList The backend's command list. */
    template <typename TCommandList> class MockCommandPool final {
    public:
        /** @brief Creates a pool and gives it the next entry in `MockContext::PoolResets`. Not safe to call from several threads.
         * @param context Counts the resets and decides which calls fail. Must outlive the pool.
         * @param capacity How many lists `Acquire` can hand out between resets.
         * @returns `FailedToCreateCommandPool` if `MockContext::FailPoolCreates` is set. */
        [[nodiscard]] static std::expected<MockCommandPool, StatusCode> Create(MockContext *context, QueueType, usize capacity) {
            if (context->FailPoolCreates) {
                return std::unexpected(StatusCode::FailedToCreateCommandPool);
            }

            MockCommandPool pool;
            pool.pContext = context;
            pool.mIndex = context->PoolResets.size();
            pool.mLists.resize(capacity);

            context->PoolResets.push_back(0);

            return pool;
        }

        /** @brief Returns the next free list, or null if all of them are handed out or `MockContext::FailPoolAcquires` is set. */
        [[nodiscard]] TCommandList *Acquire() {
            if (pContext->FailPoolAcquires || mNextFree == mLists.size()) {
                return nullptr;
            }

            return &mLists[mNextFree++];
        }

        /** @brief Makes every list free again. If `MockContext::FailPoolResets` is set, it only counts the call, so the next
         * `Acquire` returns null, like the Vulkan pool. */
        void ResetAll() {
            ++pContext->PoolResets[mIndex];

            if (!pContext->FailPoolResets) {
                mNextFree = 0;
            }
        }

    private:
        MockContext *pContext = nullptr;
        std::vector<TCommandList> mLists;
        usize mIndex = 0;
        usize mNextFree = 0;
    };

    struct MockBackend {
        using Context = MockContext;
        using Queue = MockQueue;
        using CommandList = MockCommandList;
        using CommandPool = MockCommandPool<MockCommandList>;
        using Swapchain = MockSwapchain;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "Mock";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kUsesBindlessHeap = false;
        static constexpr bool kHasTimelineSync = false;
        static constexpr bool kHasExplicitBarriers = false;
        static constexpr bool kHasMemoryAliasing = false;
        static constexpr bool kRecordsInParallel = false;
    };

    /** @brief `MockBackend` with one more frame in flight, for anything that must work with any number of them. */
    struct MockThreeFrameBackend final : MockBackend {
        static constexpr u32 kFramesInFlight = 3;
    };

    /** @brief `MockBackend`, but able to bind two resources to one allocation. Everything else is identical, so a
     * test can run the same graph on both and see exactly what `kHasMemoryAliasing` gates: whether the frame
     * graph's byte-offset plan is handed to resource types, or whether they are left to take their own storage and
     * let the transient pool do the reuse. */
    struct MockAliasingBackend final {
        using Context = MockContext;
        using Queue = MockQueue;
        using CommandList = MockCommandList;
        using CommandPool = MockCommandPool<MockCommandList>;
        using Swapchain = MockSwapchain;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "MockAliasing";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kUsesBindlessHeap = false;
        static constexpr bool kHasTimelineSync = false;
        static constexpr bool kHasExplicitBarriers = true;
        static constexpr bool kHasMemoryAliasing = true;
        static constexpr bool kRecordsInParallel = false;
    };

    /** @brief A command list that discards barriers rather than recording them, the way a real backend without
     * barrier objects does. `MockCommandList` builds a string per batch so tests can assert on the exact sequence -
     * useful there, but it makes the mock the dominant cost in anything measuring the graph. */
    class MockSilentCommandList final {
    public:
        // `VE_INLINE` so the graph's calls fold away, as a free backend's would: a module doesn't inline these otherwise.
        VE_INLINE void Begin() {
        }

        VE_INLINE void End() {
        }

        VE_INLINE void EmitBarriers(std::span<const ResourceBarrier> barriers) {
            (void)barriers;
        }
    };

    /** @brief A backend that records in parallel and whose command list does nothing.
     *
     * For benchmarks: `MockBackend` cannot record in parallel, so `RecordParallel` against it degrades to `Record`
     * and measures the wrong path entirely; and its command list allocates a string per barrier batch, which buries
     * whatever the graph costs. This one models a backend where the backend's own work is free, so what is left in
     * the measurement is the graph. */
    struct MockParallelBackend final {
        using Context = MockContext;
        using Queue = MockQueue;
        using CommandList = MockSilentCommandList;
        using CommandPool = MockCommandPool<MockSilentCommandList>;
        using Swapchain = MockSwapchain;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "MockParallel";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kUsesBindlessHeap = false;
        static constexpr bool kHasTimelineSync = false;
        static constexpr bool kHasExplicitBarriers = true;
        static constexpr bool kHasMemoryAliasing = false;
        static constexpr bool kRecordsInParallel = true;
    };

    static_assert(RendererBackend<MockBackend>, "MockBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockThreeFrameBackend>, "MockThreeFrameBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockParallelBackend>, "MockParallelBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockAliasingBackend>, "MockAliasingBackend must satisfy the RendererBackend concept.");

} // namespace Vulkyrie::RendererTests
