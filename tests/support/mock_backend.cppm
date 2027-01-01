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

// A small implementation of the RendererBackend concept from rhi/backend_concepts.cppm. With it, the tests can use the
// transient pool, the frame graph and the renderer without a GPU. Each function that creates an object returns the next
// free id.
export namespace Vulkyrie::RendererTests {

    struct MockImage final {
        /** @brief The id, which counts up from 1. An id of 0 means null. */
        u32 Id = 0;

        /** @brief The size that the image was created with. */
        Extent3D Extents{};

        /** @brief Returns whether this refers to an image. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockBuffer final {
        /** @brief The id, which counts up from 1. An id of 0 means null. */
        u32 Id = 0;

        /** @brief Returns whether this refers to a buffer. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockSampler final {
        /** @brief The id, which counts up from 1. An id of 0 means null. */
        u32 Id = 0;

        /** @brief Returns whether this refers to a sampler. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockPipeline final {
        /** @brief The id, which counts up from 1. An id of 0 means null. */
        u32 Id = 0;

        /** @brief Returns whether this refers to a pipeline. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    struct MockShaderModule final {
        /** @brief The id, which counts up from 1. An id of 0 means null. */
        u32 Id = 0;

        /** @brief Returns whether this refers to a shader module. */
        [[nodiscard]] bool Valid() const noexcept {
            return 0 != Id;
        }
    };

    static_assert(std::is_trivially_copyable_v<MockImage>);
    static_assert(std::is_trivially_copyable_v<MockBuffer>);
    static_assert(std::is_trivially_copyable_v<MockSampler>);
    static_assert(std::is_trivially_copyable_v<MockPipeline>);
    static_assert(std::is_trivially_copyable_v<MockShaderModule>);

    /** @brief A copy of the arguments of `BeginRendering`. The pointers to the images are only valid until the graph is
     * reset. */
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

        /** @brief Writes down one line per call that describes all of its barriers, so that a test can check the exact
         * order of all transitions. The line contains the layouts of each image and the stages of each buffer.
         * @param images The image barriers, which are written first.
         * @param buffers The buffer barriers, which are written after the images. */
        void EmitBarriers(std::span<const ImageBarrier<MockImage>> images, std::span<const BufferBarrier<MockBuffer>> buffers) {
            std::string line = "Batch(" + std::to_string(images.size() + buffers.size()) + "):";

            for (const ImageBarrier<MockImage> &barrier : images) {
                line += " e" + std::to_string(barrier.Image.Id) + "[" + std::to_string(std::to_underlying(barrier.Before.Layout)) + "->" +
                        std::to_string(std::to_underlying(barrier.After.Layout)) + "]";

                // A barrier that discards the old contents has no old layout. Write down the stages that it waits for
                // instead.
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

        /** @brief Writes down the size, then the ids of the color images, and then the id of the depth image. */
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

        /** @brief Counts the commands in `Commands`. */
        [[nodiscard]] CommandStatistics Statistics() const {
            const auto count = [this](std::string_view name) {
                return static_cast<u32>(std::ranges::count_if(Commands, [name](const std::string &command) { return command.starts_with(name); }));
            };

            return { .DrawCalls = count("Draw("), .BarrierBatches = count("Batch("), .PipelineBinds = count("BindPipeline(") };
        }

        /** @brief Every call since the last `Begin`, in order. The first entry is that `Begin`. */
        std::vector<std::string> Commands;

        /** @brief One entry per `EmitBarriers` call, in order. */
        std::vector<std::string> BarrierBatches;

        /** @brief Every image barrier since the list was created, in order. `BarrierBatches` only contains parts of
         * them. */
        std::vector<ImageBarrier<MockImage>> ImageBarriers;

        /** @brief The arguments of every `BeginRendering` since the list was created, in order. */
        std::vector<MockRendering> Renderings;

        /** @brief How many times `Begin` was called. */
        u32 Begins = 0;

        /** @brief How many times `End` was called. */
        u32 Ends = 0;
    };

    struct MockSemaphoreSubmit final {};

    /** @brief Records what whole frames ask of the backend, and can make its functions fail.
     *
     * A renderer owns its context, so a test can't access it. Pass the address of a MockDisplay as the `NativeDisplay`
     * of `DeviceCreationInfo::WindowHandle` instead. It must outlive the renderer. */
    struct MockDisplay final {
        /** @brief What the backend was asked to do, in order. The entries are `Wait(value)`, `Acquire(image)`,
         * `Submit(value)`, `Present(image)`, `Recreate(requested width)`, `CreateImage(id)` and `DestroyImage(id)`. A
         * failed acquire is `Acquire(0)`. */
        std::vector<std::string> Events;

        /** @brief How many command lists each submit had. */
        std::vector<usize> SubmittedLists;

        /** @brief The `Commands` of every submitted list, in order. This stays empty for lists that don't record their
         * commands. */
        std::vector<std::string> Commands;

        /** @brief The device is lost at the first event that starts with this text. If it is empty, the device is never
         * lost. */
        std::string LoseDeviceAt;

        /** @brief What `MockContext::DeviceLost` returns. */
        bool DeviceLost = false;

        /** @brief Makes `MockContext::CreateImage` fail. */
        bool FailCreateImage = false;

        /** @brief How many images `MockContext::CreateImage` creates before it fails. */
        u32 MaxImages = std::numeric_limits<u32>::max();

        /** @brief Makes `MockSwapchain::Acquire` fail, as if the window had been resized. */
        bool FailAcquire = false;

        /** @brief Makes `MockSwapchain::Present` fail, as if the window had been resized. */
        bool FailPresent = false;

        /** @brief Makes `MockSwapchain::Recreate` fail, as if there wasn't enough memory. */
        bool FailRecreate = false;

        /** @brief Makes every acquired image suboptimal. */
        bool SubOptimal = false;

        /** @brief If this isn't empty, every swapchain gets this size and not the requested one, as if the window
         * system decided. */
        Extent2D ImposedSize{};

        /** @brief The format of every new swapchain. */
        Format SwapchainFormat = Format::BGRA8Unorm;

        /** @brief Makes `MockContext::CreateGraphicsPipeline` fail. */
        bool FailCreatePipeline = false;

        /** @brief The descriptor of each image that `MockContext::CreateImage` created, in order. */
        std::vector<TextureDescriptor> CreatedImages;

        /** @brief The descriptor of each pipeline that `MockContext::CreateGraphicsPipeline` created, in order. Only
         * build pipelines on one thread if a test uses this. */
        std::vector<GraphicsPipelineDescriptor> CreatedPipelines;

        /** @brief The current VSync setting of the swapchain. */
        bool VSync = false;

        /** @brief How long `MockQueue::WaitValue` waits, as if the GPU was still busy. */
        std::chrono::milliseconds GpuWait{ 0 };

        /** @brief How long `MockSwapchain::Acquire` waits, as if the display was still using every image. */
        std::chrono::milliseconds ImageWait{ 0 };

        /** @brief The timestamps that every `MockTimestampPool` returns, in milliseconds. Reading more than there are
         * fails. */
        std::vector<f32> TimestampMs;

        /** @brief The capacity of each `MockTimestampPool`, in the order in which they were created. */
        std::vector<u32> CreatedTimestampPools;

        /** @brief How often a `MockTimestampPool` was read. */
        u32 TimestampReads = 0;

        /** @brief How many timestamps each call to `MockTimestampPool::Reset` reset, in order. */
        std::vector<u32> TimestampResets;

        /** @brief Records an event. This may also lose the device, see `LoseDeviceAt`.
         * @param name The name of the event.
         * @param argument The value or the id that belongs to the event. */
        void Record(std::string_view name, u64 argument) {
            Events.push_back(std::string(name) + "(" + std::to_string(argument) + ")");

            if (!LoseDeviceAt.empty() && Events.back().starts_with(LoseDeviceAt)) {
                DeviceLost = true;
            }
        }
    };

    class MockQueue final {
    public:
        /** @brief Creates the queue for one role.
         * @param type The role, which `Type` returns.
         * @param display Records the submits and the waits. It may be null. */
        explicit MockQueue(QueueType type, MockDisplay *display = nullptr)
            : pDisplay(display)
            , mType(type) {
        }

        /** @brief Submits command lists. This is a template, so that the queue works with the command lists of every
         * mock backend.
         * @param lists The lists. The display records how many there are, and copies their `Commands` if they have any.
         * @returns The value of this submit. The first one is 1. */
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

        /** @brief Waits for `MockDisplay::GpuWait`. Without a display, it returns immediately.
         * @param value The value to wait for. It is only recorded. */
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
        /** @brief Records the submits and the waits. It may be null. */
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

        /** @brief The ids of the shader modules that the pipeline was created with, in order. */
        std::vector<u32> ShaderModules;
    };

    /** @brief A context that returns ids and not real GPU handles. It counts how many resources of each kind it
     * created, so that a test can check whether the pool has used them again. */
    class MockContext final {
    public:
        /** @brief Creates the context.
         * @param info Only its `NativeDisplay` is used, which must be null or a `MockDisplay`. */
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

        /** @brief Returns the display that records whole frames, or null. */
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

        /** @brief Adds up the texels of every mip, layer and sample. A real driver would also add padding.
         * @param descriptor The image.
         * @returns The size and an alignment of 256. */
        [[nodiscard]] ResourceMemoryRequirements GetImageMemoryRequirements(const TextureDescriptor &descriptor) const {
            ++mMemoryQueries;

            const u32 blockDim = BlockDim(descriptor.Format);
            u64 size = 0;

            for (u32 mip = 0; mip < descriptor.Mips; ++mip) {
                const u64 blocksWide = (std::max(descriptor.Extents.Width >> mip, 1U) + blockDim - 1) / blockDim;
                const u64 blocksHigh = (std::max(descriptor.Extents.Height >> mip, 1U) + blockDim - 1) / blockDim;

                size += blocksWide * blocksHigh * std::max(descriptor.Extents.Depth >> mip, 1U) * BytesPerBlock(descriptor.Format);
            }

            // The value of each `SampleCount` is the number of samples. The only exception is `None`, which means one
            // sample.
            size *= descriptor.Layers * std::max(static_cast<u64>(descriptor.Samples), u64{ 1 });

            return ResourceMemoryRequirements{ .Size = size, .Alignment = 256 };
        }

        [[nodiscard]] ResourceMemoryRequirements GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const {
            ++mMemoryQueries;

            return ResourceMemoryRequirements{ .Size = descriptor.Size, .Alignment = 256 };
        }

        /** @brief Returns how often the backend was asked for the memory requirements of a resource. With this, a test
         * can check that the renderer only asks once per descriptor and not in every frame. */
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

        /** @brief Everything that the mock resource types of the frame graph did, in order, so that a test can check
         * the exact order. They reach it through `context.Device.Context()`, as real resource types reach their
         * backend. */
        std::vector<std::string> Events;

        /** @brief The id of every image destroyed, in order. */
        std::vector<u32> DestroyedImages;

        /** @brief The id of every shader module destroyed, in order. */
        std::vector<u32> DestroyedShaderModules;

        /** @brief The id of every pipeline destroyed, in order. */
        std::vector<u32> DestroyedPipelines;

        /** @brief Every shader module created, in order. */
        std::vector<MockShaderModuleCreation> CreatedShaderModules;

        /** @brief Every pipeline that was created. Their order isn't fixed if several threads create pipelines. */
        std::vector<MockPipelineCreation> CreatedPipelines;

        /** @brief Makes the creation of a shader module or a pipeline fail if it has one of these names. */
        std::set<std::string, std::less<>> FailingNames;

        /** @brief How many buffers, samplers, shader modules and pipelines were destroyed. */
        u32 OtherObjectsDestroyed = 0;

        /** @brief How often each command pool was reset, in the order in which the pools were created. Each pool has
         * its own entry, because several threads reset pools at the same time. */
        std::vector<u32> PoolResets;

        /** @brief Makes `CreateImage` and `CreateBuffer` fail. */
        bool FailResourceCreates = false;

        /** @brief Makes `MockCommandPool::Create` fail. */
        bool FailPoolCreates = false;

        /** @brief Makes `MockCommandPool::Acquire` fail. */
        bool FailPoolAcquires = false;

        /** @brief Makes `MockCommandPool::ResetAll` fail. */
        bool FailPoolResets = false;

        /** @brief Returns only the events that acquire a resource. */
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

        /** @brief Records whole frames. It may be null. It must be declared before the queues, because they copy it. */
        MockDisplay *pDisplay = nullptr;

        MockQueue mGraphicsQueue{ QueueType::Graphics, pDisplay };
        MockQueue mComputeQueue{ QueueType::Compute, pDisplay };
        MockQueue mTransferQueue{ QueueType::Transfer, pDisplay };

        /** @brief This is mutable because the functions that return memory requirements are const, as in a real
         * backend. */
        mutable u32 mMemoryQueries = 0;

        u32 mImagesCreated = 0;
        u32 mBuffersCreated = 0;

        /** @brief How many samplers, shader modules and pipelines were created. */
        u32 mOtherObjectsCreated = 0;

        /** @brief Locked while a pipeline is created, because several threads can do that at the same time. */
        std::mutex mPipelineMutex;

        /** @brief Creates a pipeline and records it.
         * @param name The debug name of the pipeline.
         * @param shaderModules The modules that it is created from. */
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

    /** @brief A swapchain without a window. It gets the requested size, unless `MockDisplay::ImposedSize` is set. An
     * empty size stands for a hidden window. `Create` then returns an empty swapchain, and `Recreate` fails, as in the
     * Vulkan swapchain. */
    class MockSwapchain final {
    public:
        /** @brief An image from `Acquire`. There is no GPU to wait for, so its semaphore entries are empty. */
        struct AcquiredImage final {
            /** @brief The image to render into. It is null if `Acquire` failed. */
            MockImage Image{};

            /** @brief Copied from `MockDisplay::SubOptimal`. */
            bool SubOptimal = false;

            /** @brief Returns whether `Acquire` succeeded. */
            [[nodiscard]] bool Valid() const noexcept {
                return Image.Valid();
            }

            /** @brief Returns an empty entry for the semaphores that the first submit of the frame waits for. */
            [[nodiscard]] MockSemaphoreSubmit AcquireWait() const noexcept {
                return {};
            }

            /** @brief Returns an empty entry for the semaphores that the last submit of the frame signals. */
            [[nodiscard]] MockSemaphoreSubmit PresentSignal() const noexcept {
                return {};
            }
        };

        /** @brief Creates a swapchain.
         * @param context If its display isn't null, it decides which calls fail.
         * @param extents The size.
         * @param vsync The value that `VSync` returns. It has no other effect, because nothing is displayed.
         * @returns The swapchain. It is empty if the size is empty. */
        [[nodiscard]] static std::expected<MockSwapchain, StatusCode> Create(MockContext *context, Extent2D extents, bool vsync) {
            MockSwapchain swapchain;
            swapchain.pDisplay = context->Display();
            (void)swapchain.take(extents, vsync);

            return swapchain;
        }

        /** @brief Changes the size and the VSync setting.
         * @param extents The new size.
         * @param vsync The value that `VSync` returns from now on.
         * @returns `Successful`, `InvalidSizeForVulkanSwapchain` if the size is empty, or
         * `FailedToCreateVulkanSwapchain` if the device is lost or `MockDisplay::FailRecreate` is set. After a failure,
         * both settings stay unchanged. */
        [[nodiscard]] StatusCode Recreate(Extent2D extents, bool vsync) {
            if (nullptr != pDisplay) {
                pDisplay->Record("Recreate", extents.Width);

                if (pDisplay->FailRecreate || pDisplay->DeviceLost) {
                    return StatusCode::FailedToCreateVulkanSwapchain;
                }
            }

            return take(extents, vsync);
        }

        /** @brief Returns the size. It is 0x0 after the swapchain was destroyed. */
        [[nodiscard]] Extent2D GetExtents() const noexcept {
            return mExtents;
        }

        /** @brief Returns the format of the images. It is `Format::Undefined` until the swapchain has a size. */
        [[nodiscard]] Format ImageFormat() const noexcept {
            return mFormat;
        }

        /** @brief Returns the number of images, which never changes. */
        [[nodiscard]] u32 ImageCount() const noexcept {
            return 3;
        }

        /** @brief Returns the VSync setting of the last successful `Recreate`. */
        [[nodiscard]] bool VSync() const noexcept {
            return mVSync;
        }

        /** @brief Returns the images in turn. Their ids count up from 1.
         * @returns The next image. It is invalid if the swapchain was destroyed, if the device is lost, or if
         * `MockDisplay::FailAcquire` is set. */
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

        /** @brief Records that the image was presented. Nothing is displayed.
         * @param image The image to present.
         * @returns True if the image is valid and `MockDisplay::FailPresent` isn't set. */
        [[nodiscard]] bool Present(const AcquiredImage &image) {
            if (nullptr != pDisplay) {
                pDisplay->Record("Present", image.Image.Id);
            }

            return image.Valid() && (nullptr == pDisplay || !pDisplay->FailPresent);
        }

        /** @brief Clears the size, so that `Acquire` fails from now on. */
        void Destroy() {
            mExtents = {};
        }

    private:
        /** @brief Stores the size and the VSync setting, unless the size is empty.
         * @param extents The new size.
         * @param vsync The new VSync setting.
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

        /** @brief Records what is presented, and decides which calls fail. It may be null. */
        MockDisplay *pDisplay = nullptr;

        /** @brief The size of the last successful `Recreate`. */
        Extent2D mExtents{};

        /** @brief What `ImageFormat` returns. */
        Format mFormat{ Format::Undefined };

        /** @brief The index of the image that `Acquire` returns next. */
        u32 mNextImage = 0;

        /** @brief The VSync setting of the last successful `Recreate`. */
        bool mVSync = false;
    };

    /** @brief Returns command lists that exist as long as the pool, and counts its resets in `MockContext::PoolResets`.
     * @tparam TCommandList The command list type of the backend. */
    template <typename TCommandList> class MockCommandPool final {
    public:
        /** @brief Creates a pool and adds an entry for it to `MockContext::PoolResets`. Only one thread at a time may
         * call this.
         * @param context Counts the resets and decides which calls fail. It must outlive the pool.
         * @param capacity How many lists `Acquire` can return before the next reset.
         * @returns The pool, or `FailedToCreateCommandPool` if `MockContext::FailPoolCreates` is set. */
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

        /** @brief Returns the next free list. It returns null if no list is free, or if `MockContext::FailPoolAcquires`
         * is set. */
        [[nodiscard]] TCommandList *Acquire() {
            if (pContext->FailPoolAcquires || mNextFree == mLists.size()) {
                return nullptr;
            }

            return &mLists[mNextFree++];
        }

        /** @brief Makes every list available again. If `MockContext::FailPoolResets` is set, this only counts the call.
         * The next `Acquire` then returns null, as with the Vulkan pool. */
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

    /** @brief Returns the timestamps in `MockDisplay::TimestampMs`, as milliseconds since the first one. Without a
     * display, it never has any timestamps, like a queue that doesn't support them. */
    class MockTimestampPool final {
    public:
        /** @brief Creates a pool.
         * @param context Its display provides the timestamps.
         * @param capacity How many timestamps the pool has. */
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
        /** @brief Provides the timestamps, and counts how the pool is used. It may be null. */
        MockDisplay *pDisplay = nullptr;

        /** @brief How many timestamps the pool has. */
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

    /** @brief The same as `MockBackend`, but with three frames in flight. It is used for tests of code that must work
     * with any number of them. */
    struct MockThreeFrameBackend final : MockBackend {
        static constexpr u32 kFramesInFlight = 3;
    };

    /** @brief The same as `MockBackend`, except that two resources can share the same memory. A test can run the same
     * graph with both backends to see the effect of `kHasMemoryAliasing`. If it is true, the graph plans an offset for
     * each resource and passes it to the resource type. If it is false, each resource has its own memory, and only the
     * transient pool uses resources again. */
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

    /** @brief A command list that ignores all commands, for benchmarks. `MockCommandList` creates a string for each
     * batch of barriers, so that tests can check them. In a benchmark, that would take longer than the graph itself. */
    class MockSilentCommandList final {
    public:
        // Modules don't inline these functions without `VE_INLINE`. With it, calling the command list costs nothing.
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

        /** @brief Always returns zeros, because counting would take time that the benchmark then measures. */
        [[nodiscard]] VE_INLINE CommandStatistics Statistics() const noexcept {
            return {};
        }
    };

    /** @brief A backend for benchmarks. It can record in parallel, and its command list does nothing.
     *
     * `MockBackend` isn't suitable for benchmarks. It can't record in parallel, so `RecordParallel` behaves like
     * `Execute`. Its command list also creates a string for each batch of barriers, which would hide the cost of the
     * graph. The functions of this backend cost nothing, so only the graph is measured. */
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
