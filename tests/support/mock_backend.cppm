module;

#include "vulkyrie_macros.hpp"

export module tests.support.mock_backend;

import std;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.capabilities;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.rendering_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.shader_types;
import vulkyrie.rhi.viewport_types;
import vulkyrie.rhi.device_creation_info;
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

        /** @brief The size it was created with. */
        Extent3D Extents{};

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

    /** @brief A copy of what `BeginRendering` was given. The pointers to the images are only valid until the graph is reset. */
    struct MockRendering final {
        Extent2D Extents{};
        std::vector<ColorAttachment<MockImage>> Colors;
        DepthAttachment<MockImage> Depth{};
    };

    class MockTimestampPool;

    class MockCommandList final {
    public:
        void Begin() {
            ++Begins;

            Commands.clear();
            Commands.emplace_back("Begin");
        }

        void End() {
            ++Ends;

            Commands.emplace_back("End");
        }

        /** @brief Records one entry per call describing the batch it carried, so a test can assert on the exact
         * sequence of transitions rather than on individual flags. An image prints its layouts, a buffer its stages.
         * @param images Printed first.
         * @param buffers Printed after the images. */
        void EmitBarriers(std::span<const ImageBarrier<MockImage>> images, std::span<const BufferBarrier<MockBuffer>> buffers) {
            std::string line = "Batch(" + std::to_string(images.size() + buffers.size()) + "):";

            for (const ImageBarrier<MockImage> &barrier : images) {
                line += " e" + std::to_string(barrier.Image.Id) + "[" + std::to_string(std::to_underlying(barrier.Before.Layout)) + "->" +
                        std::to_string(std::to_underlying(barrier.After.Layout)) + "]";

                // A discard names the stages it waits on rather than a layout it comes from, so print those instead.
                if (ImageLayout::Undefined == barrier.Before.Layout && PipelineStage::None != barrier.Before.Stages) {
                    line += "{discard,waitStages=" + std::to_string(std::to_underlying(barrier.Before.Stages)) + "}";
                }
            }

            for (const BufferBarrier<MockBuffer> &barrier : buffers) {
                line += " b" + std::to_string(barrier.Buffer.Id) + "[" + std::to_string(std::to_underlying(barrier.Before.Stages)) + "->" +
                        std::to_string(std::to_underlying(barrier.After.Stages)) + "]";
            }

            Commands.push_back(line);
            BarrierBatches.push_back(std::move(line));
            ImageBarriers.append_range(images);
        }

        /** @brief Prints the size, then the ids of the color images and of the depth image. */
        void BeginRendering(const RenderingInfo<MockImage> &info) {
            std::string line = std::format("BeginRendering({}x{}):", info.Extents.Width, info.Extents.Height);

            for (const ColorAttachment<MockImage> &color : info.Colors) {
                line += std::format(" color {}", color.Image->Id);
            }

            if (nullptr != info.Depth.Image) {
                line += std::format(" depth {}", info.Depth.Image->Id);
            }

            Commands.push_back(std::move(line));
            Renderings.push_back({ .Extents = info.Extents, .Colors = { info.Colors.begin(), info.Colors.end() }, .Depth = info.Depth });
        }

        void EndRendering() {
            Commands.emplace_back("EndRendering");
        }

        void SetViewport(const ViewportRect &rect) {
            Commands.push_back(std::format("SetViewport({}, {}, {}, {})", rect.X, rect.Y, rect.Width, rect.Height));
        }

        void SetScissor(const ScissorRect &rect) {
            Commands.push_back(std::format("SetScissor({}, {}, {}, {})", rect.X, rect.Y, rect.Width, rect.Height));
        }

        void BindPipeline(const MockPipeline &pipeline) {
            Commands.push_back(std::format("BindPipeline({})", pipeline.Id));
        }

        void Draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) {
            Commands.push_back(std::format("Draw({}, {}, {}, {})", vertexCount, instanceCount, firstVertex, firstInstance));
        }

        void WriteTimestamp(const MockTimestampPool &, u32 index) {
            Commands.push_back(std::format("WriteTimestamp({})", index));
        }

        void BeginLabel(StaticString name) {
            Commands.push_back(std::format("BeginLabel({})", name));
        }

        void EndLabel() {
            Commands.emplace_back("EndLabel");
        }

        /** @brief Counts what `Commands` holds. */
        [[nodiscard]] CommandCounts Counts() const {
            const auto count = [this](std::string_view name) {
                return static_cast<u32>(std::ranges::count_if(Commands, [name](const std::string &command) { return command.starts_with(name); }));
            };

            return { .DrawCalls = count("Draw("), .BarrierBatches = count("Batch("), .PipelineBinds = count("BindPipeline(") };
        }

        /** @brief Every call since the last `Begin`, in order, starting with that `Begin`. */
        std::vector<std::string> Commands;

        /** @brief One entry per `EmitBarriers` call, in order. */
        std::vector<std::string> BarrierBatches;

        /** @brief Every image barrier since the list was created, in order. `BarrierBatches` prints only parts of them. */
        std::vector<ImageBarrier<MockImage>> ImageBarriers;

        /** @brief What every `BeginRendering` since the list was created was given, in order. */
        std::vector<MockRendering> Renderings;

        /** @brief How many times `Begin` was called. */
        u32 Begins = 0;

        /** @brief How many times `End` was called. */
        u32 Ends = 0;
    };

    struct MockSemaphoreSubmit final {};

    /** @brief Records what whole frames ask of the backend, and makes things go wrong.
     *
     * A renderer owns its context, so a test can't reach it. Pass the address of one of these as
     * `DeviceCreationInfo::WindowHandle`'s `NativeDisplay` instead. It must outlive the renderer. */
    struct MockDisplay final {
        /** @brief What the backend was asked to do, in order: `Wait(value)`, `Acquire(image)`, `Submit(value)`, `Present(image)`,
         * `Recreate(width asked for)`, `CreateImage(id)` and `DestroyImage(id)`. A failed acquire is `Acquire(0)`. */
        std::vector<std::string> Events;

        /** @brief How many command lists each submit had. */
        std::vector<usize> SubmittedLists;

        /** @brief The `Commands` of every submitted list, in order. Empty for lists that don't record them. */
        std::vector<std::string> Commands;

        /** @brief The device is lost by the first event that starts with this. Empty never loses it. */
        std::string LoseDeviceAt;

        /** @brief What `MockContext::DeviceLost` returns. */
        bool DeviceLost = false;

        /** @brief Makes `MockContext::CreateImage` fail. */
        bool FailCreateImage = false;

        /** @brief How many images `MockContext::CreateImage` creates before it fails. */
        u32 MaxImages = std::numeric_limits<u32>::max();

        /** @brief Makes `MockSwapchain::Acquire` fail, as when the window was resized. */
        bool FailAcquire = false;

        /** @brief Makes `MockSwapchain::Present` fail, as when the window was resized. */
        bool FailPresent = false;

        /** @brief Makes `MockSwapchain::Recreate` fail, as when memory runs out. */
        bool FailRecreate = false;

        /** @brief Makes acquired images suboptimal. */
        bool SubOptimal = false;

        /** @brief If not empty, the size every swapchain gets, whatever it asks for, as when the window system decides. */
        Extent2D ImposedSize{};

        /** @brief The format every new swapchain gets. */
        Format SwapchainFormat = Format::BGRA8Unorm;

        /** @brief Makes `MockContext::CreateGraphicsPipeline` fail. */
        bool FailCreatePipeline = false;

        /** @brief What each image from `MockContext::CreateImage` was created with, in order. */
        std::vector<TextureDescriptor> CreatedImages;

        /** @brief What each pipeline from `MockContext::CreateGraphicsPipeline` was created with, in order. Build them on one thread. */
        std::vector<GraphicsPipelineDescriptor> CreatedPipelines;

        /** @brief The VSync setting of the swapchain. */
        bool VSync = false;

        /** @brief How long `MockQueue::WaitValue` waits, as if the GPU was still busy. */
        std::chrono::milliseconds GpuWait{ 0 };

        /** @brief How long `MockSwapchain::Acquire` waits, as if the display was still showing every image. */
        std::chrono::milliseconds ImageWait{ 0 };

        /** @brief The times that every `MockTimestampPool` reads, in milliseconds. Reading more than there are fails. */
        std::vector<f32> TimestampMs;

        /** @brief The capacity of each `MockTimestampPool` that was created, in order. */
        std::vector<u32> CreatedTimestampPools;

        /** @brief How many times a `MockTimestampPool` was read. */
        u32 TimestampReads = 0;

        /** @brief How many times each reset of a `MockTimestampPool` made it forget, in order. */
        std::vector<u32> TimestampResets;

        /** @brief Adds an event, which may lose the device.
         * @param name What happened.
         * @param argument The value or id it happened to. */
        void Record(std::string_view name, u64 argument) {
            Events.push_back(std::string(name) + "(" + std::to_string(argument) + ")");

            if (!LoseDeviceAt.empty() && Events.back().starts_with(LoseDeviceAt)) {
                DeviceLost = true;
            }
        }
    };

    class MockQueue final {
    public:
        /** @brief Constructs the queue for one role.
         * @param type The role `Type` returns.
         * @param display Records the submits and waits. May be null. */
        explicit MockQueue(QueueType type, MockDisplay *display = nullptr)
            : pDisplay(display)
            , mType(type) {
        }

        /** @brief Templated on the list type so one queue serves every mock backend, whichever command list it
         * pairs with.
         * @param lists Counted. If they record their `Commands`, the display gets a copy.
         * @returns The submit's value. The first is 1. */
        template <typename TCommandList>
        [[nodiscard]] u64 Submit(std::span<const TCommandList *const> lists, std::span<const MockSemaphoreSubmit>, std::span<const MockSemaphoreSubmit>) {
            ++mLastValue;

            if (nullptr != pDisplay) {
                pDisplay->SubmittedLists.push_back(lists.size());
                pDisplay->Record("Submit", mLastValue);

                if constexpr (requires(const TCommandList &list) { list.Commands; }) {
                    for (const TCommandList *list : lists) {
                        pDisplay->Commands.append_range(list->Commands);
                    }
                }
            }

            return mLastValue;
        }

        /** @brief Waits for `MockDisplay::GpuWait`, or returns at once without a display.
         * @param value Only recorded. */
        void WaitValue(u64 value) const {
            if (nullptr != pDisplay) {
                std::this_thread::sleep_for(pDisplay->GpuWait);
                pDisplay->Record("Wait", value);
            }
        }

        [[nodiscard]] QueueType Type() const noexcept {
            return mType;
        }

    private:
        /** @brief Records the submits and waits. May be null. */
        MockDisplay *pDisplay = nullptr;

        /** @brief The value of the last submit. */
        u64 mLastValue = 0;

        QueueType mType;
    };

    /** @brief A shader module that `MockContext` created. */
    struct MockShaderModuleCreation final {
        u32 Id;
        std::string Name;
        ShaderStage Stage;
    };

    /** @brief A pipeline that `MockContext` created. */
    struct MockPipelineCreation final {
        u32 Id;
        std::string Name;

        /** @brief The ids of the modules it was given, in order. */
        std::vector<u32> ShaderModules;
    };

    /** @brief Hands out ids rather than real GPU handles, and counts how many of each resource kind it created -
     * that count is what the pool tests assert on to prove reuse actually happened. */
    class MockContext final {
    public:
        /** @brief Constructs the context.
         * @param info Its `NativeDisplay` is null or a `MockDisplay`. The rest is ignored. */
        explicit MockContext(const DeviceCreationInfo &info)
            : pDisplay(static_cast<MockDisplay *>(info.WindowHandle.NativeDisplay)) {
        }

        [[nodiscard]] StatusCode Initialize() {
            return StatusCode::Successful;
        }

        [[nodiscard]] std::expected<MockImage, StatusCode> CreateImage(std::string_view, const TextureDescriptor &descriptor) {
            if (FailResourceCreates || (nullptr != pDisplay && (pDisplay->FailCreateImage || mImagesCreated >= pDisplay->MaxImages))) {
                return std::unexpected(StatusCode::FailedToCreateVulkanImage);
            }

            ++mImagesCreated;

            if (nullptr != pDisplay) {
                pDisplay->CreatedImages.push_back(descriptor);
                pDisplay->Record("CreateImage", mImagesCreated);
            }

            return MockImage{ .Id = mImagesCreated, .Extents = descriptor.Extents };
        }

        [[nodiscard]] std::expected<MockBuffer, StatusCode> CreateBuffer(std::string_view, const BufferDescriptor &) {
            if (FailResourceCreates) {
                return std::unexpected(StatusCode::FailedToCreateVulkanImage);
            }

            return MockBuffer{ .Id = ++mBuffersCreated };
        }

        [[nodiscard]] std::expected<MockSampler, StatusCode> CreateSampler(std::string_view, const SamplerDescriptor &) {
            return MockSampler{ .Id = ++mOtherObjectsCreated };
        }

        [[nodiscard]] std::expected<MockShaderModule, StatusCode> CreateShaderModule(std::string_view name, const ShaderBlob &blob) {
            if (FailingNames.contains(name)) {
                return std::unexpected(StatusCode::FailedToCreateVulkanShaderModule);
            }

            CreatedShaderModules.push_back({ .Id = ++mOtherObjectsCreated, .Name = std::string{ name }, .Stage = blob.Stage });

            return MockShaderModule{ .Id = mOtherObjectsCreated };
        }

        [[nodiscard]] std::expected<MockPipeline, StatusCode>
        CreateGraphicsPipeline(std::string_view name, const GraphicsPipelineDescriptor &descriptor, std::span<const MockShaderModule> shaderModules) {
            if (FailingNames.contains(name) || (nullptr != pDisplay && pDisplay->FailCreatePipeline)) {
                return std::unexpected(StatusCode::FailedToCreateVulkanGraphicsPipeline);
            }

            if (nullptr != pDisplay) {
                pDisplay->CreatedPipelines.push_back(descriptor);
            }

            return createPipeline(name, shaderModules);
        }

        [[nodiscard]] std::expected<MockPipeline, StatusCode>
        CreateComputePipeline(std::string_view name, const ComputePipelineDescriptor &, const MockShaderModule &shaderModule) {
            if (FailingNames.contains(name)) {
                return std::unexpected(StatusCode::FailedToCreateVulkanComputePipeline);
            }

            return createPipeline(name, { &shaderModule, 1 });
        }

        void DestroyImage(MockImage image) {
            DestroyedImages.push_back(image.Id);

            if (nullptr != pDisplay && image.Valid()) {
                pDisplay->Record("DestroyImage", image.Id);
            }
        }

        void DestroyBuffer(MockBuffer) {
            ++OtherObjectsDestroyed;
        }

        void DestroySampler(MockSampler) {
            ++OtherObjectsDestroyed;
        }

        void DestroyShaderModule(MockShaderModule shaderModule) {
            DestroyedShaderModules.push_back(shaderModule.Id);
            ++OtherObjectsDestroyed;
        }

        void DestroyPipeline(MockPipeline pipeline) {
            DestroyedPipelines.push_back(pipeline.Id);
            ++OtherObjectsDestroyed;
        }

        void WaitIdle() const {
        }

        void MarkDeviceLost() {
        }

        /** @brief Returns what records whole frames, or null. */
        [[nodiscard]] MockDisplay *Display() const noexcept {
            return pDisplay;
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
            return nullptr != pDisplay && pDisplay->DeviceLost;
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

        /** @brief The id of every shader module destroyed, in order. */
        std::vector<u32> DestroyedShaderModules;

        /** @brief The id of every pipeline destroyed, in order. */
        std::vector<u32> DestroyedPipelines;

        /** @brief Every shader module created, in order. */
        std::vector<MockShaderModuleCreation> CreatedShaderModules;

        /** @brief Every pipeline created. In no fixed order if several threads created them. */
        std::vector<MockPipelineCreation> CreatedPipelines;

        /** @brief Creating a shader module or a pipeline with one of these names fails. */
        std::set<std::string, std::less<>> FailingNames;

        /** @brief How many buffers, samplers, shader modules and pipelines were destroyed. */
        u32 OtherObjectsDestroyed = 0;

        /** @brief How many times each command pool was reset, in creation order. One entry per pool rather than one total,
         * because threads reset pools at the same time. */
        std::vector<u32> PoolResets;

        /** @brief Makes `CreateImage` and `CreateBuffer` fail. */
        bool FailResourceCreates = false;

        /** @brief Makes `MockCommandPool::Create` fail. */
        bool FailPoolCreates = false;

        /** @brief Makes `MockCommandPool::Acquire` fail. */
        bool FailPoolAcquires = false;

        /** @brief Makes `MockCommandPool::ResetAll` fail. */
        bool FailPoolResets = false;

        /** @brief Returns only the events of resources being acquired. */
        [[nodiscard]] std::vector<std::string> Acquisitions() const {
            std::vector<std::string> filtered;

            for (const std::string &event : Events) {
                if (event.starts_with("Acquire")) {
                    filtered.push_back(event);
                }
            }

            return filtered;
        }

    private:
        DeviceCapabilities mCapabilities{};

        /** @brief Records whole frames. May be null. Declared before the queues, which copy it. */
        MockDisplay *pDisplay = nullptr;

        MockQueue mGraphicsQueue{ QueueType::Graphics, pDisplay };
        MockQueue mComputeQueue{ QueueType::Compute, pDisplay };
        MockQueue mTransferQueue{ QueueType::Transfer, pDisplay };

        /** @brief Mutable because the sizing queries are const, the way a real backend's are. */
        mutable u32 mMemoryQueries = 0;

        u32 mImagesCreated = 0;
        u32 mBuffersCreated = 0;

        /** @brief How many samplers, shader modules and pipelines were created. */
        u32 mOtherObjectsCreated = 0;

        /** @brief Held while creating a pipeline, because several threads can do that at once. */
        std::mutex mPipelineMutex;

        /** @brief Creates a pipeline and records it.
         * @param name Its debug name.
         * @param shaderModules What it is created from. */
        [[nodiscard]] MockPipeline createPipeline(std::string_view name, std::span<const MockShaderModule> shaderModules) {
            const std::lock_guard lock(mPipelineMutex);

            CreatedPipelines.push_back({
                .Id = ++mOtherObjectsCreated,
                .Name = std::string{ name },
                .ShaderModules = shaderModules | std::views::transform(&MockShaderModule::Id) | std::ranges::to<std::vector>(),
            });

            return MockPipeline{ .Id = mOtherObjectsCreated };
        }
    };

    /** @brief A swapchain with no window. It takes the size it is asked for, unless `MockDisplay::ImposedSize` is set. An empty size is
     * a hidden window: `Create` returns an empty swapchain, and `Recreate` refuses it, as the Vulkan swapchain does. */
    class MockSwapchain final {
    public:
        /** @brief One image from `Acquire`. There is no GPU to wait for, so its semaphore entries are empty. */
        struct AcquiredImage final {
            /** @brief The image to draw into. Null if `Acquire` failed. */
            MockImage Image{};

            /** @brief Copied from `MockDisplay::SubOptimal`. */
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
         * @param context Its display decides which calls fail, if it has one.
         * @param extents The size to take.
         * @param vsync What `VSync` returns. Nothing is presented, so it changes nothing else.
         * @returns The swapchain, which is empty if the size is. */
        [[nodiscard]] static std::expected<MockSwapchain, StatusCode> Create(MockContext *context, Extent2D extents, bool vsync) {
            MockSwapchain swapchain;
            swapchain.pDisplay = context->Display();
            (void)swapchain.take(extents, vsync);

            return swapchain;
        }

        /** @brief Changes the size and the VSync setting.
         * @param extents The size to take.
         * @param vsync What `VSync` returns from now on.
         * @returns `Successful`, `InvalidSizeForVulkanSwapchain` if the size is empty, or `FailedToCreateVulkanSwapchain` if the device is
         * lost or `MockDisplay::FailRecreate` is set. A failure leaves both as they were. */
        [[nodiscard]] StatusCode Recreate(Extent2D extents, bool vsync) {
            if (nullptr != pDisplay) {
                pDisplay->Record("Recreate", extents.Width);

                if (pDisplay->FailRecreate || pDisplay->DeviceLost) {
                    return StatusCode::FailedToCreateVulkanSwapchain;
                }
            }

            return take(extents, vsync);
        }

        /** @brief Returns the size, or 0x0 once destroyed. */
        [[nodiscard]] Extent2D GetExtents() const noexcept {
            return mExtents;
        }

        /** @brief Returns the format of the images, or `Format::Undefined` before the first size was accepted. */
        [[nodiscard]] Format ImageFormat() const noexcept {
            return mFormat;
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
         * @returns The next image, or an invalid one once destroyed, once the device is lost, or if `MockDisplay::FailAcquire` is set. */
        [[nodiscard]] AcquiredImage Acquire() {
            const bool fails = 0 == mExtents.Width || (nullptr != pDisplay && pDisplay->FailAcquire);
            const u32 id = fails ? 0 : mNextImage + 1;

            if (nullptr != pDisplay) {
                std::this_thread::sleep_for(pDisplay->ImageWait);
                pDisplay->Record("Acquire", id);
            }

            if (fails || (nullptr != pDisplay && pDisplay->DeviceLost)) {
                return {};
            }

            mNextImage = id % ImageCount();

            return AcquiredImage{ .Image = MockImage{ .Id = id, .Extents = Extent3D{ mExtents, 1 } },
                                  .SubOptimal = nullptr != pDisplay && pDisplay->SubOptimal };
        }

        /** @brief Shows nothing.
         * @param image The image to present.
         * @returns Whether the image is valid and `MockDisplay::FailPresent` isn't set. */
        [[nodiscard]] bool Present(const AcquiredImage &image) {
            if (nullptr != pDisplay) {
                pDisplay->Record("Present", image.Image.Id);
            }

            return image.Valid() && (nullptr == pDisplay || !pDisplay->FailPresent);
        }

        /** @brief Forgets the size, so `Acquire` fails. */
        void Destroy() {
            mExtents = {};
        }

    private:
        /** @brief Stores the size and the VSync setting, unless the size is empty.
         * @param extents The size to take.
         * @param vsync The VSync setting to take.
         * @returns `Successful` or `InvalidSizeForVulkanSwapchain`. */
        [[nodiscard]] StatusCode take(Extent2D extents, bool vsync) {
            if (0 == extents.Width || 0 == extents.Height) {
                return StatusCode::InvalidSizeForVulkanSwapchain;
            }

            mExtents = extents;
            mFormat = Format::BGRA8Unorm;
            mVSync = vsync;

            if (nullptr != pDisplay) {
                pDisplay->VSync = vsync;
                mFormat = pDisplay->SwapchainFormat;

                if (0 != pDisplay->ImposedSize.Width) {
                    mExtents = pDisplay->ImposedSize;
                }
            }

            return StatusCode::Successful;
        }

        /** @brief Records what is shown and decides which calls fail. May be null. */
        MockDisplay *pDisplay = nullptr;

        /** @brief The size last accepted by `Recreate`. */
        Extent2D mExtents{};

        /** @brief What `ImageFormat` returns. */
        Format mFormat{ Format::Undefined };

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

    /** @brief Returns the times in `MockDisplay::TimestampMs`, as milliseconds since the first of them. Without a display it never has any, like
     * a queue without timestamps. */
    class MockTimestampPool final {
    public:
        /** @brief Creates a pool.
         * @param context Its display has the times.
         * @param capacity How many times it holds. */
        [[nodiscard]] static MockTimestampPool Create(MockContext *context, QueueType, u32 capacity) {
            MockTimestampPool pool;
            pool.pDisplay = context->Display();
            pool.mCapacity = capacity;

            if (nullptr != pool.pDisplay) {
                pool.pDisplay->CreatedTimestampPools.push_back(capacity);
            }

            return pool;
        }

        void Reset(u32 count) {
            if (nullptr != pDisplay) {
                pDisplay->TimestampResets.push_back(count);
            }
        }

        [[nodiscard]] bool Read(std::span<f32> milliseconds) {
            if (nullptr == pDisplay) {
                return false;
            }

            ++pDisplay->TimestampReads;

            if (milliseconds.empty() || milliseconds.size() > pDisplay->TimestampMs.size() || milliseconds.size() > mCapacity) {
                return false;
            }

            for (usize i = 0; i < milliseconds.size(); ++i) {
                milliseconds[i] = pDisplay->TimestampMs[i] - pDisplay->TimestampMs[0];
            }

            return true;
        }

    private:
        /** @brief Has the times, and counts what is done to them. May be null. */
        MockDisplay *pDisplay = nullptr;

        /** @brief How many times the pool holds. */
        usize mCapacity = 0;
    };

    struct MockBackend {
        using Context = MockContext;
        using Queue = MockQueue;
        using CommandList = MockCommandList;
        using CommandPool = MockCommandPool<MockCommandList>;
        using Swapchain = MockSwapchain;
        using TimestampPool = MockTimestampPool;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "Mock";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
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
        using TimestampPool = MockTimestampPool;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "MockAliasing";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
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

        VE_INLINE void EmitBarriers(std::span<const ImageBarrier<MockImage>> images, std::span<const BufferBarrier<MockBuffer>> buffers) {
            (void)images;
            (void)buffers;
        }

        VE_INLINE void BeginRendering(const RenderingInfo<MockImage> &) {
        }

        VE_INLINE void EndRendering() {
        }

        VE_INLINE void SetViewport(const ViewportRect &) {
        }

        VE_INLINE void SetScissor(const ScissorRect &) {
        }

        VE_INLINE void BindPipeline(const MockPipeline &) {
        }

        VE_INLINE void Draw(u32, u32, u32, u32) {
        }

        VE_INLINE void WriteTimestamp(const MockTimestampPool &, u32) {
        }

        VE_INLINE void BeginLabel(StaticString) {
        }

        VE_INLINE void EndLabel() {
        }

        /** @brief Always zeros: counting would be work that a benchmark measures. */
        [[nodiscard]] VE_INLINE CommandCounts Counts() const noexcept {
            return {};
        }
    };

    /** @brief A backend that records in parallel and whose command list does nothing.
     *
     * For benchmarks: `MockBackend` cannot record in parallel, so `RecordParallel` against it is `Execute`
     * and measures the wrong path entirely; and its command list allocates a string per barrier batch, which buries
     * whatever the graph costs. This one models a backend where the backend's own work is free, so what is left in
     * the measurement is the graph. */
    struct MockParallelBackend final {
        using Context = MockContext;
        using Queue = MockQueue;
        using CommandList = MockSilentCommandList;
        using CommandPool = MockCommandPool<MockSilentCommandList>;
        using Swapchain = MockSwapchain;
        using TimestampPool = MockTimestampPool;

        using Image = MockImage;
        using Buffer = MockBuffer;
        using Sampler = MockSampler;
        using Pipeline = MockPipeline;
        using ShaderModule = MockShaderModule;
        using SemaphoreSubmit = MockSemaphoreSubmit;

        static constexpr StaticString kName = "MockParallel";
        static constexpr GraphicsAPI kType = GraphicsAPI::None;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kHasExplicitBarriers = true;
        static constexpr bool kHasMemoryAliasing = false;
        static constexpr bool kRecordsInParallel = true;
    };

    static_assert(RendererBackend<MockBackend>, "MockBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockThreeFrameBackend>, "MockThreeFrameBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockParallelBackend>, "MockParallelBackend must satisfy the RendererBackend concept.");
    static_assert(RendererBackend<MockAliasingBackend>, "MockAliasingBackend must satisfy the RendererBackend concept.");

} // namespace Vulkyrie::RendererTests
