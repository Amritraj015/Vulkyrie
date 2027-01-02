module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.name_recorder;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.memory_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::kShaderCode;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::NameRecorder;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    /** @brief Counts the errors that the validation layer has reported once the device is destroyed. That is when it
     * reports objects that still exist. */
    struct DeviceTeardown final {
        static inline const VulkanContext *sContext{ nullptr };
        static inline PFN_vkDestroyDevice sDestroyDevice{ nullptr };
        static inline u32 sErrorCount{ 0 };
    };

    VKAPI_ATTR void VKAPI_CALL destroyDeviceThenCount(VkDevice device, const VkAllocationCallbacks *allocator) {
        DeviceTeardown::sDestroyDevice(device, allocator);
        DeviceTeardown::sErrorCount = DeviceTeardown::sContext->ValidationErrorCount();
    }

    /** @brief A buffer that its context never destroys. */
    struct LeakedBuffer final {
        static inline VkBuffer sBuffer{ VK_NULL_HANDLE };
        static inline PFN_vkDestroyDevice sDestroyDevice{ nullptr };
    };

    /** @brief Destroys the leaked buffer right before the device. In a Debug build, a buffer that still exists when its
     * device is destroyed stops the program. */
    VKAPI_ATTR void VKAPI_CALL destroyLeakedBufferThenDevice(VkDevice device, const VkAllocationCallbacks *allocator) {
        vkDestroyBuffer(device, std::exchange(LeakedBuffer::sBuffer, VK_NULL_HANDLE), allocator);
        LeakedBuffer::sDestroyDevice(device, allocator);
    }

    /** @brief A device without a window, for creating resources. Skips the test on a machine that can't create one. */
    class ResourceTestDevice final {
    public:
        ResourceTestDevice() {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.Headless = true;
            info.ValidationSettings.Enabled = true;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);
        }

        VE_DELETE_MOVE_AND_COPY(ResourceTestDevice);

        ~ResourceTestDevice() {
            CHECK(mContext->ValidationErrorCount() == 0);
            CHECK_FALSE(mContext->DeviceLost());

            DeviceTeardown::sContext = &*mContext;
            DeviceTeardown::sDestroyDevice = vkDestroyDevice;
            DeviceTeardown::sErrorCount = 0;

            {
                const FunctionOverride destroyDevice(vkDestroyDevice, &destroyDeviceThenCount);
                mContext.reset();
            }

            // Everything that the test created must be destroyed.
            CHECK(DeviceTeardown::sErrorCount == 0);

            // All GPU memory that was allocated since the device was created must be freed.
            CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == mGpuBytesBefore);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

    private:
        i64 mGpuBytesBefore{ MemoryTracker::CurrentBytes(MemoryTag::GpuVram) };
        std::optional<VulkanContext> mContext;
    };

    struct ImageCase final {
        const char *Name;
        TextureDescriptor Descriptor;
        bool HasView;
    };

    [[nodiscard]] std::vector<ImageCase> imageCases() {
        return {
            { "colour target",
              TextureDescriptor{ .Extents = Extent3D{ 128, 64, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::RenderTarget | TextureUsage::Sampled },
              true },
            { "depth", TextureDescriptor{ .Extents = Extent3D{ 128, 64, 1 }, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil }, true },
            { "every mip of a texture",
              TextureDescriptor{
                  .Extents = Extent3D{ 64, 64, 1 }, .Mips = 7, .Format = Format::RGBA8Srgb, .Usage = TextureUsage::Sampled | TextureUsage::CopyDst },
              true },
            { "one-element array",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Dimension = TextureDimensions::Texture2DArray },
              true },
            { "cube map",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Layers = 6, .Format = Format::RGBA8Unorm, .Dimension = TextureDimensions::CubeMap },
              true },
            { "cube map array",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Layers = 12, .Format = Format::RGBA8Unorm, .Dimension = TextureDimensions::CubeMapArray },
              true },
            { "3D", TextureDescriptor{ .Extents = Extent3D{ 16, 16, 16 }, .Format = Format::RGBA8Unorm, .Dimension = TextureDimensions::Texture3D }, true },
            { "sampled and written by shaders",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::Sampled | TextureUsage::Storage },
              true },
            { "only copied",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::CopySrc | TextureUsage::CopyDst },
              false },
        };
    }

    /** @brief Copies `source` to `middle` and `middle` to `target` on the GPU. It waits until the CPU can read
     * `target`. */
    void copyThrough(VulkanContext &context, const VulkanBuffer &source, const VulkanBuffer &middle, const VulkanBuffer &target) {
        auto pool = VulkanCommandPool::Create(&context, QueueType::Graphics, 1);
        REQUIRE(pool.has_value());

        VulkanCommandList *list = pool->Acquire();
        REQUIRE(nullptr != list);

        const auto addBarrier = [&](VkPipelineStageFlags2 nextStage, VkAccessFlags2 nextAccess) {
            VkMemoryBarrier2 barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            barrier.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
            barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            barrier.dstStageMask = nextStage;
            barrier.dstAccessMask = nextAccess;

            VkDependencyInfo dependency{};
            dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &barrier;

            vkCmdPipelineBarrier2(list->Handle(), &dependency);
        };

        const VkBufferCopy region{ .srcOffset = 0, .dstOffset = 0, .size = source.Size };

        list->Begin();
        {
            vkCmdCopyBuffer(list->Handle(), source.BufferHandle, middle.BufferHandle, 1, &region);
            addBarrier(VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            vkCmdCopyBuffer(list->Handle(), middle.BufferHandle, target.BufferHandle, 1, &region);
            addBarrier(VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        }
        list->End();

        const std::array<const VulkanCommandList *, 1> lists{ list };
        context.GraphicsQueue().WaitValue(context.GraphicsQueue().Submit(lists, {}, {}));
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateImageView(VkDevice, const VkImageViewCreateInfo *, const VkAllocationCallbacks *, VkImageView *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateSampler(VkDevice, const VkSamplerCreateInfo *, const VkAllocationCallbacks *, VkSampler *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateShaderModule(VkDevice, const VkShaderModuleCreateInfo *, const VkAllocationCallbacks *, VkShaderModule *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL
    failingCreateGraphicsPipelines(VkDevice, VkPipelineCache, u32, const VkGraphicsPipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL
    failingCreateComputePipelines(VkDevice, VkPipelineCache, u32, const VkComputePipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    /** @brief Counts the pipeline layouts that are created. */
    struct LayoutCount final {
        static inline std::atomic<u32> sCount{ 0 };
        static inline PFN_vkCreatePipelineLayout sCreatePipelineLayout{ nullptr };
    };

    /** @brief Creates a pipeline layout slowly. All threads can then ask for the layout before the first one has
     * created it. */
    VKAPI_ATTR VkResult VKAPI_CALL slowlyCreatePipelineLayout(VkDevice device,
                                                              const VkPipelineLayoutCreateInfo *info,
                                                              const VkAllocationCallbacks *allocator,
                                                              VkPipelineLayout *layout) {
        ++LayoutCount::sCount;
        std::this_thread::sleep_for(std::chrono::milliseconds{ 20 });

        return LayoutCount::sCreatePipelineLayout(device, info, allocator, layout);
    }

    /** @brief The arguments of the last call to `recordingCreateSampler`. */
    struct SamplerRequest final {
        static inline VkSamplerCreateInfo sInfo{};
        static inline PFN_vkCreateSampler sCreateSampler{ nullptr };
    };

    VKAPI_ATTR VkResult VKAPI_CALL recordingCreateSampler(VkDevice device,
                                                          const VkSamplerCreateInfo *info,
                                                          const VkAllocationCallbacks *allocator,
                                                          VkSampler *sampler) {
        SamplerRequest::sInfo = *info;

        return SamplerRequest::sCreateSampler(device, info, allocator, sampler);
    }

    /** @brief Creates and destroys a sampler.
     * @returns The create info that `CreateSampler` passed to the driver. */
    [[nodiscard]] VkSamplerCreateInfo requestFor(VulkanContext &context, const SamplerDescriptor &descriptor) {
        SamplerRequest::sCreateSampler = vkCreateSampler;
        const FunctionOverride createSampler(vkCreateSampler, &recordingCreateSampler);

        const std::expected<VulkanSampler, StatusCode> sampler = context.CreateSampler("TestSampler", descriptor);
        REQUIRE(sampler.has_value());
        context.DestroySampler(*sampler);

        return SamplerRequest::sInfo;
    }

    [[nodiscard]] VulkanShaderModule createShaderModule(VulkanContext &context, ShaderStage stage, const char *entryPoint) {
        const std::expected<VulkanShaderModule, StatusCode> shaderModule =
            context.CreateShaderModule(entryPoint, ShaderBlob{ .Bytes = std::as_bytes(std::span{ kShaderCode }), .Stage = stage, .EntryPoint = entryPoint });
        REQUIRE(shaderModule.has_value());

        return *shaderModule;
    }

    [[nodiscard]] ShaderKey shaderKey(ShaderStage stage) {
        return ShaderKey{ .SourceHash = 1, .ShaderStage = stage, .ShaderTarget = ShaderTarget::SpirV };
    }

    /** @brief Returns a pipeline with a vertex and a fragment shader that only writes depth. `Samples` keeps its
     * default, which is `None`. */
    [[nodiscard]] GraphicsPipelineDescriptor graphicsDescriptor(u32 pushConstantBytes = 0) {
        GraphicsPipelineDescriptor descriptor{};
        descriptor.VertexShader = shaderKey(ShaderStage::Vertex);
        descriptor.FragmentShader = shaderKey(ShaderStage::Fragment);
        descriptor.RenderTargetLayout.DepthFormat = Format::D32Float;
        descriptor.PushConstantBytes = pushConstantBytes;

        return descriptor;
    }

    [[nodiscard]] ComputePipelineDescriptor computeDescriptor(u32 pushConstantBytes = 0) {
        return ComputePipelineDescriptor{ .ComputeShader = shaderKey(ShaderStage::Compute), .PushConstantBytes = pushConstantBytes };
    }

} // namespace

TEST_CASE("VulkanContext::CreateImage - creates every kind of image and frees it", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    for (const ImageCase &test : imageCases()) {
        CAPTURE(test.Name);

        const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage(test.Name, test.Descriptor);
        REQUIRE(image.has_value());

        CHECK(image->Valid());
        CHECK((VK_NULL_HANDLE != image->ImageAllocation));
        CHECK((VK_NULL_HANDLE != image->ImageViewHandle) == test.HasView);
        CHECK(image->Format == ToVkFormat(test.Descriptor.Format));
        CHECK(image->Extents == test.Descriptor.Extents);
        CHECK(image->Mips == test.Descriptor.Mips);
        CHECK(image->Layers == test.Descriptor.Layers);
        CHECK((kInvalidRendererIndex != image->BindlessIndex) == HasFlag(test.Descriptor.Usage, TextureUsage::Sampled));
        CHECK((kInvalidRendererIndex != image->StorageBindlessIndex) == HasFlag(test.Descriptor.Usage, TextureUsage::Storage));

        device.Context().DestroyImage(*image);
    }
}

TEST_CASE("VulkanContext::DestroyImage - gives a depth image's memory back at once", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    // This image is large enough to get an allocation of its own.
    const TextureDescriptor descriptor{ .Extents = Extent3D{ 6144, 6144, 1 }, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    // Create and destroy it several times, as if the window was resized. The memory in use must not grow.
    for (u32 i = 0; i < 3; ++i) {
        const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage("TestImage", descriptor);
        REQUIRE(image.has_value());
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) >= before + 6144 * 6144 * 4);

        device.Context().DestroyImage(*image);
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);
    }
}

TEST_CASE("VulkanContext::CreateImage - small images to draw into share memory", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const TextureUsage usage = GENERATE(TextureUsage::DepthStencil, TextureUsage::RenderTarget);
    const TextureDescriptor descriptor{
        .Extents = Extent3D{ 64, 64, 1 },
        .Format = TextureUsage::DepthStencil == usage ? Format::D32Float : Format::RGBA8Unorm,
        .Usage = usage,
    };

    const std::expected<VulkanImage, StatusCode> first = device.Context().CreateImage("TestImage", descriptor);
    REQUIRE(first.has_value());
    const i64 shared = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    // Creating more images, also repeatedly, must not allocate any more memory from the GPU.
    for (u32 i = 0; i < 8; ++i) {
        const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage("TestImage", descriptor);
        REQUIRE(image.has_value());
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == shared);

        device.Context().DestroyImage(*image);
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == shared);
    }

    device.Context().DestroyImage(*first);
}

TEST_CASE("VulkanContext::CreateImage - frees the image when its view can't be created", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    // This image is large enough to get an allocation of its own.
    const TextureDescriptor descriptor{ .Extents = Extent3D{ 6144, 6144, 1 }, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    const PFN_vkCreateImageView driver = std::exchange(vkCreateImageView, &failingCreateImageView);
    const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage("TestImage", descriptor);
    vkCreateImageView = driver;

    REQUIRE_FALSE(image.has_value());
    REQUIRE(image.error() == StatusCode::FailedToCreateVulkanImageView);
    REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);
}

TEST_CASE("VulkanContext::DestroyImage - ignores a null image", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    device.Context().DestroyImage(VulkanImage{});

    REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);
}

// No device functions are loaded yet, so calling one would crash.
TEST_CASE("VulkanContext::DestroyImage - ignores a null image without a device", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    context.DestroyImage(VulkanImage{});

    REQUIRE_FALSE(context.DeviceLost());
}

TEST_CASE("VulkanContext::GetImageMemoryRequirements - asks the driver, which never answers 0", "[gpu][vulkan][vulkanresources]") {
    // `None` means one sample, like the default.
    const SampleCount samples = GENERATE(TextureDescriptor{}.Samples, SampleCount::None);
    ResourceTestDevice device;

    const TextureDescriptor descriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Samples = samples };
    const ResourceMemoryRequirements requirements = device.Context().GetImageMemoryRequirements(descriptor);

    REQUIRE(requirements.Size >= 64 * 64 * 4);
    REQUIRE(std::has_single_bit(requirements.Alignment));
    REQUIRE(requirements.MemoryTypeBits != 0);
}

TEST_CASE("VulkanContext::GetBufferMemoryRequirements - answers what a created buffer needs", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    for (const BufferUsage usage : { BufferUsage::Vertex,
                                     BufferUsage::Index,
                                     BufferUsage::Uniform,
                                     BufferUsage::Storage,
                                     BufferUsage::Indirect,
                                     BufferUsage::CopySrc,
                                     BufferUsage::CopyDst,
                                     BufferUsage::DeviceAddress }) {
        CAPTURE(std::to_underlying(usage));

        const BufferDescriptor descriptor{ .Size = 1001, .Usage = usage };
        const ResourceMemoryRequirements requirements = device.Context().GetBufferMemoryRequirements(descriptor);

        CHECK(requirements.Size >= descriptor.Size);
        CHECK(std::has_single_bit(requirements.Alignment));
        CHECK(requirements.MemoryTypeBits != 0);

        const std::expected<VulkanBuffer, StatusCode> buffer = device.Context().CreateBuffer("TestBuffer", descriptor);
        REQUIRE(buffer.has_value());

        VkMemoryRequirements created{};
        vkGetBufferMemoryRequirements(device.Context().Device(), buffer->BufferHandle, &created);

        CHECK(requirements.Size == created.size);
        CHECK(requirements.Alignment == created.alignment);
        CHECK(requirements.MemoryTypeBits == created.memoryTypeBits);

        device.Context().DestroyBuffer(*buffer);
    }
}

TEST_CASE("VulkanContext::CreateBuffer - creates every usage in every memory domain", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    for (const MemoryDomain domain : { MemoryDomain::DeviceLocal, MemoryDomain::HostUpload, MemoryDomain::HostReadback, MemoryDomain::DeviceUpload }) {
        for (const BufferUsage usage : { BufferUsage::Vertex,
                                         BufferUsage::Index,
                                         BufferUsage::Uniform,
                                         BufferUsage::Storage,
                                         BufferUsage::Indirect,
                                         BufferUsage::CopySrc,
                                         BufferUsage::CopyDst,
                                         BufferUsage::DeviceAddress }) {
            CAPTURE(std::to_underlying(domain), std::to_underlying(usage));

            // No driver would return this size on its own, because it isn't a round number.
            const std::expected<VulkanBuffer, StatusCode> buffer =
                device.Context().CreateBuffer("TestBuffer", BufferDescriptor{ .Size = 1001, .Usage = usage, .Domain = domain });
            REQUIRE(buffer.has_value());

            CHECK(buffer->Valid());
            CHECK((VK_NULL_HANDLE != buffer->BufferAllocation));
            CHECK(buffer->Size == 1001);
            CHECK((nullptr != buffer->Mapped) == (MemoryDomain::DeviceLocal != domain));
            CHECK((0 != buffer->Address) == (BufferUsage::DeviceAddress == usage));

            device.Context().DestroyBuffer(*buffer);
        }
    }
}

TEST_CASE("VulkanContext::CreateBuffer - what the CPU writes reaches the GPU and comes back", "[gpu][vulkan][vulkanresources]") {
    const MemoryDomain uploadDomain = GENERATE(MemoryDomain::HostUpload, MemoryDomain::DeviceUpload);
    CAPTURE(std::to_underlying(uploadDomain));

    std::array<u32, 1024> written{};
    std::iota(written.begin(), written.end(), 1u);

    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const auto upload = context.CreateBuffer("TestBuffer", BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopySrc, .Domain = uploadDomain });
    const auto local = context.CreateBuffer("TestBuffer", BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopySrc | BufferUsage::CopyDst });
    const auto readback =
        context.CreateBuffer("TestBuffer", BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopyDst, .Domain = MemoryDomain::HostReadback });

    REQUIRE(upload.has_value());
    REQUIRE(local.has_value());
    REQUIRE(readback.has_value());
    REQUIRE(nullptr != upload->Mapped);
    REQUIRE(nullptr != readback->Mapped);

    // This doesn't flush or invalidate any memory. On desktop GPUs, all memory that the CPU can access is coherent.
    std::memcpy(upload->Mapped, written.data(), sizeof(written));
    copyThrough(context, *upload, *local, *readback);

    std::array<u32, 1024> read{};
    std::memcpy(read.data(), readback->Mapped, sizeof(read));
    CHECK((read == written));

    context.DestroyBuffer(*readback);
    context.DestroyBuffer(*local);
    context.DestroyBuffer(*upload);
}

// The destructor of ResourceTestDevice checks that the memory is freed.
TEST_CASE("VulkanContext::CreateBuffer - counts its memory as GPU memory", "[gpu][vulkan][vulkanresources]") {
    constexpr i64 kSize = 1024 * 1024;

    ResourceTestDevice device;
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    const std::expected<VulkanBuffer, StatusCode> buffer =
        device.Context().CreateBuffer("TestBuffer", BufferDescriptor{ .Size = static_cast<u64>(kSize), .Usage = BufferUsage::Storage });
    REQUIRE(buffer.has_value());
    CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) >= before + kSize);

    device.Context().DestroyBuffer(*buffer);
}

TEST_CASE("VulkanContext::DestroyBuffer - ignores a null buffer", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    device.Context().DestroyBuffer(VulkanBuffer{});

    REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);
}

// There is no allocator yet, so using it would crash.
TEST_CASE("VulkanContext::DestroyBuffer - ignores a null buffer without a device", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    context.DestroyBuffer(VulkanBuffer{});

    REQUIRE_FALSE(context.DeviceLost());
}

TEST_CASE("VulkanContext::CreateSampler - creates every filter, address mode and border color", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    for (const Filter filter : { Filter::Nearest, Filter::Linear }) {
        for (const MipmapMode mipmapMode : { MipmapMode::Nearest, MipmapMode::Linear }) {
            for (const AddressMode address : { AddressMode::Repeat, AddressMode::MirroredRepeat, AddressMode::ClampToEdge, AddressMode::ClampToBorder }) {
                for (const BorderColor border : { BorderColor::TransparentBlack, BorderColor::OpaqueBlack, BorderColor::OpaqueWhite }) {
                    CAPTURE(std::to_underlying(filter), std::to_underlying(mipmapMode), std::to_underlying(address), std::to_underlying(border));

                    const std::expected<VulkanSampler, StatusCode> sampler = device.Context().CreateSampler("TestSampler",
                                                                                                            SamplerDescriptor{
                                                                                                                .MinFilter = filter,
                                                                                                                .MagFilter = filter,
                                                                                                                .MipmapMode = mipmapMode,
                                                                                                                .AddressU = address,
                                                                                                                .AddressV = address,
                                                                                                                .AddressW = address,
                                                                                                                .BorderColor = border,
                                                                                                            });
                    REQUIRE(sampler.has_value());

                    CHECK(sampler->Valid());
                    CHECK(sampler->BindlessIndex != kInvalidRendererIndex);
                    CHECK(sampler->BindlessIndex != kFallbackDescriptorSlot);

                    device.Context().DestroySampler(*sampler);
                }
            }
        }
    }
}

TEST_CASE("VulkanContext::CreateSampler - takes every value from the descriptor", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    const VkSamplerCreateInfo info = requestFor(device.Context(),
                                                SamplerDescriptor{
                                                    .MipLodBias = 0.5f,
                                                    .MaxAnisotropy = 2.0f,
                                                    .MinLod = 1.0f,
                                                    .MaxLod = 4.0f,
                                                    .MinFilter = Filter::Nearest,
                                                    .MagFilter = Filter::Linear,
                                                    .MipmapMode = MipmapMode::Nearest,
                                                    .AddressU = AddressMode::MirroredRepeat,
                                                    .AddressV = AddressMode::ClampToEdge,
                                                    .AddressW = AddressMode::ClampToBorder,
                                                    .BorderColor = BorderColor::OpaqueWhite,
                                                    .CompareOp = CompareOp::LessEqual,
                                                    .CompareEnable = true,
                                                });

    CHECK(info.mipLodBias == 0.5f);
    CHECK(info.anisotropyEnable == VK_TRUE);
    CHECK(info.maxAnisotropy == 2.0f);
    CHECK(info.minLod == 1.0f);
    CHECK(info.maxLod == 4.0f);
    CHECK(info.minFilter == VK_FILTER_NEAREST);
    CHECK(info.magFilter == VK_FILTER_LINEAR);
    CHECK(info.mipmapMode == VK_SAMPLER_MIPMAP_MODE_NEAREST);
    CHECK(info.addressModeU == VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
    CHECK(info.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    CHECK(info.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER);
    CHECK(info.borderColor == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE);
    CHECK(info.compareOp == VK_COMPARE_OP_LESS_OR_EQUAL);
    CHECK(info.compareEnable == VK_TRUE);
    CHECK(info.unnormalizedCoordinates == VK_FALSE);
}

TEST_CASE("VulkanContext::CreateSampler - filters anisotropically only above 1, and no more than the GPU allows", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const f32 limit = device.Context().GetVulkanDeviceCapabilities().Limits.MaxSamplerAnisotropy;
    REQUIRE(limit > 1.0f);

    CHECK(requestFor(device.Context(), SamplerDescriptor{}).anisotropyEnable == VK_FALSE);
    CHECK(requestFor(device.Context(), SamplerDescriptor{ .MaxAnisotropy = 0.0f }).anisotropyEnable == VK_FALSE);
    CHECK(requestFor(device.Context(), SamplerDescriptor{ .MaxAnisotropy = 1.0f }).anisotropyEnable == VK_FALSE);

    const VkSamplerCreateInfo atLimit = requestFor(device.Context(), SamplerDescriptor{ .MaxAnisotropy = limit });
    CHECK(atLimit.anisotropyEnable == VK_TRUE);
    CHECK(atLimit.maxAnisotropy == limit);

    const VkSamplerCreateInfo aboveLimit = requestFor(device.Context(), SamplerDescriptor{ .MaxAnisotropy = limit * 2.0f });
    CHECK(aboveLimit.anisotropyEnable == VK_TRUE);
    CHECK(aboveLimit.maxAnisotropy == limit);
}

TEST_CASE("VulkanContext::CreateShaderModule - keeps the entry point name", "[gpu][vulkan][vulkanresources]") {
    static constexpr const char *kEntryPoint = "computeMain";

    ResourceTestDevice device;
    const VulkanShaderModule shaderModule = createShaderModule(device.Context(), ShaderStage::Compute, kEntryPoint);

    CHECK(shaderModule.Valid());
    CHECK((shaderModule.EntryPoint == kEntryPoint));

    device.Context().DestroyShaderModule(shaderModule);
}

// There is no device yet, so the function would crash if it continued after its check.
TEST_CASE("VulkanContext::CreateShaderModule - rejects a blob that can't be a shader", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    const std::span<const std::byte> code = std::as_bytes(std::span{ kShaderCode });

    for (const usize size : { 0uz, 1uz, 2uz, 3uz, 5uz, code.size() - 1 }) {
        CAPTURE(size);

        const std::expected<VulkanShaderModule, StatusCode> shaderModule =
            context.CreateShaderModule("TestShaderModule", ShaderBlob{ .Bytes = code.first(size) });
        REQUIRE_FALSE(shaderModule.has_value());
        CHECK(shaderModule.error() == StatusCode::FailedToReadSpirvShader);
    }

    const std::expected<VulkanShaderModule, StatusCode> unnamed =
        context.CreateShaderModule("TestShaderModule", ShaderBlob{ .Bytes = code, .EntryPoint = nullptr });
    REQUIRE_FALSE(unnamed.has_value());
    CHECK(unnamed.error() == StatusCode::FailedToReadSpirvShader);
}

TEST_CASE("VulkanContext::CreateGraphicsPipeline - starts each stage at its module's entry point", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };
    const std::expected<VulkanPipeline, StatusCode> pipeline = context.CreateGraphicsPipeline("TestGraphicsPipeline", graphicsDescriptor(), shaderModules);

    context.DestroyShaderModule(shaderModules[0]);
    context.DestroyShaderModule(shaderModules[1]);

    REQUIRE(pipeline.has_value());
    CHECK(pipeline->Valid());
    CHECK((VK_NULL_HANDLE != pipeline->LayoutHandle));
    CHECK_FALSE(pipeline->IsCompute);

    context.DestroyPipeline(*pipeline);
}

TEST_CASE("VulkanContext::CreateComputePipeline - starts at the module's entry point", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const VulkanShaderModule shaderModule = createShaderModule(context, ShaderStage::Compute, "computeMain");
    const std::expected<VulkanPipeline, StatusCode> pipeline = context.CreateComputePipeline("TestComputePipeline", computeDescriptor(), shaderModule);

    context.DestroyShaderModule(shaderModule);

    REQUIRE(pipeline.has_value());
    CHECK(pipeline->Valid());
    CHECK((VK_NULL_HANDLE != pipeline->LayoutHandle));
    CHECK(pipeline->IsCompute);

    context.DestroyPipeline(*pipeline);
}

TEST_CASE("VulkanContext::CreateGraphicsPipeline - needs one module for each shader key", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const VulkanShaderModule vertex = createShaderModule(context, ShaderStage::Vertex, "vertexMain");
    const VulkanShaderModule fragment = createShaderModule(context, ShaderStage::Fragment, "fragmentMain");

    const auto errorOf = [&](const GraphicsPipelineDescriptor &descriptor, std::initializer_list<VulkanShaderModule> shaderModules) {
        const std::expected<VulkanPipeline, StatusCode> pipeline =
            context.CreateGraphicsPipeline("TestGraphicsPipeline", descriptor, std::span{ shaderModules });
        REQUIRE_FALSE(pipeline.has_value());

        return pipeline.error();
    };

    CHECK(errorOf(graphicsDescriptor(), {}) == StatusCode::FailedToCreateVulkanGraphicsPipeline);
    CHECK(errorOf(graphicsDescriptor(), { vertex }) == StatusCode::FailedToCreateVulkanGraphicsPipeline);
    CHECK(errorOf(graphicsDescriptor(), { vertex, VulkanShaderModule{} }) == StatusCode::FailedToCreateVulkanGraphicsPipeline);
    CHECK(errorOf(graphicsDescriptor(), { vertex, fragment, fragment }) == StatusCode::FailedToCreateVulkanGraphicsPipeline);
    CHECK(errorOf(GraphicsPipelineDescriptor{}, {}) == StatusCode::FailedToCreateVulkanGraphicsPipeline);

    context.DestroyShaderModule(fragment);
    context.DestroyShaderModule(vertex);
}

TEST_CASE("VulkanContext::CreateComputePipeline - rejects a null module", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    const std::expected<VulkanPipeline, StatusCode> pipeline =
        device.Context().CreateComputePipeline("TestComputePipeline", computeDescriptor(), VulkanShaderModule{});

    REQUIRE_FALSE(pipeline.has_value());
    CHECK(pipeline.error() == StatusCode::FailedToCreateVulkanComputePipeline);
}

TEST_CASE("VulkanContext - a pipeline with too many push constants returns the layout's status code", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();
    const u32 tooMany = context.GetVulkanDeviceCapabilities().Limits.MaxPushConstantBytes + 4;

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };
    const VulkanShaderModule computeModule = createShaderModule(context, ShaderStage::Compute, "computeMain");

    const std::expected<VulkanPipeline, StatusCode> graphics =
        context.CreateGraphicsPipeline("TestGraphicsPipeline", graphicsDescriptor(tooMany), shaderModules);
    const std::expected<VulkanPipeline, StatusCode> compute = context.CreateComputePipeline("TestComputePipeline", computeDescriptor(tooMany), computeModule);

    context.DestroyShaderModule(computeModule);
    context.DestroyShaderModule(shaderModules[1]);
    context.DestroyShaderModule(shaderModules[0]);

    REQUIRE_FALSE(graphics.has_value());
    CHECK(graphics.error() == StatusCode::FailedToCreateVulkanPipelineLayoutPushConstantByteLimitExceeded);
    REQUIRE_FALSE(compute.has_value());
    CHECK(compute.error() == StatusCode::FailedToCreateVulkanPipelineLayoutPushConstantByteLimitExceeded);
}

TEST_CASE("VulkanContext::DestroyPipeline - leaves the layout to the pipelines that share it", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();
    const VulkanShaderModule shaderModule = createShaderModule(context, ShaderStage::Compute, "computeMain");

    const std::expected<VulkanPipeline, StatusCode> first = context.CreateComputePipeline("TestComputePipeline", computeDescriptor(16), shaderModule);
    const std::expected<VulkanPipeline, StatusCode> other = context.CreateComputePipeline("TestComputePipeline", computeDescriptor(32), shaderModule);
    REQUIRE(first.has_value());
    REQUIRE(other.has_value());
    CHECK((first->LayoutHandle != other->LayoutHandle));

    context.DestroyPipeline(*first);

    // If the first layout had been destroyed, the validation layer would report this.
    const std::expected<VulkanPipeline, StatusCode> second = context.CreateComputePipeline("TestComputePipeline", computeDescriptor(16), shaderModule);
    REQUIRE(second.has_value());
    CHECK((second->LayoutHandle == first->LayoutHandle));

    context.DestroyPipeline(*second);
    context.DestroyPipeline(*other);
    context.DestroyShaderModule(shaderModule);
}

TEST_CASE("VulkanContext::CreateGraphicsPipeline - threads that build at once share one layout", "[gpu][vulkan][vulkanresources]") {
    constexpr u32 kThreadCount = 8;

    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };

    // No other pipeline of this device uses this size, so its layout doesn't exist yet.
    const GraphicsPipelineDescriptor descriptor = graphicsDescriptor(52);
    std::array<std::expected<VulkanPipeline, StatusCode>, kThreadCount> pipelines{};

    LayoutCount::sCount = 0;
    LayoutCount::sCreatePipelineLayout = vkCreatePipelineLayout;

    {
        const FunctionOverride createPipelineLayout(vkCreatePipelineLayout, &slowlyCreatePipelineLayout);
        std::barrier start{ static_cast<std::ptrdiff_t>(kThreadCount) };
        std::vector<std::jthread> threads;

        for (auto &pipeline : pipelines) {
            threads.emplace_back([&] {
                start.arrive_and_wait();
                pipeline = context.CreateGraphicsPipeline("TestGraphicsPipeline", descriptor, shaderModules);
            });
        }
    }

    context.DestroyShaderModule(shaderModules[0]);
    context.DestroyShaderModule(shaderModules[1]);

    CHECK(LayoutCount::sCount == 1);

    for (const auto &pipeline : pipelines) {
        REQUIRE(pipeline.has_value());
        CHECK(pipeline->Valid());
        CHECK((pipeline->LayoutHandle == pipelines[0]->LayoutHandle));
    }

    for (const auto &pipeline : pipelines) {
        context.DestroyPipeline(*pipeline);
    }
}

TEST_CASE("VulkanContext - a driver failure returns the status code of what couldn't be created", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };
    const VulkanShaderModule computeModule = createShaderModule(context, ShaderStage::Compute, "computeMain");

    {
        const FunctionOverride createSampler(vkCreateSampler, &failingCreateSampler);
        const FunctionOverride createModule(vkCreateShaderModule, &failingCreateShaderModule);
        const FunctionOverride createGraphicsPipelines(vkCreateGraphicsPipelines, &failingCreateGraphicsPipelines);
        const FunctionOverride createComputePipelines(vkCreateComputePipelines, &failingCreateComputePipelines);

        CHECK(context.CreateSampler("TestSampler", SamplerDescriptor{}).error_or(StatusCode::Successful) == StatusCode::FailedToCreateVulkanSampler);
        CHECK(context.CreateShaderModule("TestShaderModule", ShaderBlob{ .Bytes = std::as_bytes(std::span{ kShaderCode }) }).error_or(StatusCode::Successful) ==
              StatusCode::FailedToCreateVulkanShaderModule);
        CHECK(context.CreateGraphicsPipeline("TestGraphicsPipeline", graphicsDescriptor(), shaderModules).error_or(StatusCode::Successful) ==
              StatusCode::FailedToCreateVulkanGraphicsPipeline);
        CHECK(context.CreateComputePipeline("TestComputePipeline", computeDescriptor(), computeModule).error_or(StatusCode::Successful) ==
              StatusCode::FailedToCreateVulkanComputePipeline);
    }

    context.DestroyShaderModule(computeModule);
    context.DestroyShaderModule(shaderModules[1]);
    context.DestroyShaderModule(shaderModules[0]);
}

TEST_CASE("VulkanContext - names everything it creates", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();
    const NameRecorder names;

    const auto image = context.CreateImage("Image", TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm });
    const auto copiedImage = context.CreateImage(
        "CopiedImage",
        TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::CopySrc | TextureUsage::CopyDst });
    const auto buffer = context.CreateBuffer("Buffer", BufferDescriptor{ .Size = 1001, .Usage = BufferUsage::Storage });
    const auto sampler = context.CreateSampler("Sampler", SamplerDescriptor{});

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };
    const VulkanShaderModule computeModule = createShaderModule(context, ShaderStage::Compute, "computeMain");
    const auto graphicsPipeline = context.CreateGraphicsPipeline("GraphicsPipeline", graphicsDescriptor(), shaderModules);
    const auto computePipeline = context.CreateComputePipeline("ComputePipeline", computeDescriptor(), computeModule);

    REQUIRE(image.has_value());
    REQUIRE(copiedImage.has_value());
    REQUIRE(buffer.has_value());
    REQUIRE(sampler.has_value());
    REQUIRE(graphicsPipeline.has_value());
    REQUIRE(computePipeline.has_value());

    CHECK(names.Contains({ VK_OBJECT_TYPE_IMAGE, reinterpret_cast<u64>(image->ImageHandle), "Image" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<u64>(image->ImageViewHandle), "Image" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_IMAGE, reinterpret_cast<u64>(copiedImage->ImageHandle), "CopiedImage" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_BUFFER, reinterpret_cast<u64>(buffer->BufferHandle), "Buffer" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_SAMPLER, reinterpret_cast<u64>(sampler->SamplerHandle), "Sampler" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_SHADER_MODULE, reinterpret_cast<u64>(computeModule.ModuleHandle), "computeMain" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<u64>(graphicsPipeline->PipelineHandle), "GraphicsPipeline" }));
    CHECK(names.Contains({ VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<u64>(computePipeline->PipelineHandle), "ComputePipeline" }));

    context.DestroyPipeline(*computePipeline);
    context.DestroyPipeline(*graphicsPipeline);
    context.DestroyShaderModule(computeModule);
    context.DestroyShaderModule(shaderModules[1]);
    context.DestroyShaderModule(shaderModules[0]);
    context.DestroySampler(*sampler);
    context.DestroyBuffer(*buffer);
    context.DestroyImage(*copiedImage);
    context.DestroyImage(*image);
}

TEST_CASE("VulkanContext - names nothing when a pipeline can't be created", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    VulkanContext &context = device.Context();

    const std::array<VulkanShaderModule, 2> shaderModules{
        createShaderModule(context, ShaderStage::Vertex, "vertexMain"),
        createShaderModule(context, ShaderStage::Fragment, "fragmentMain"),
    };
    const VulkanShaderModule computeModule = createShaderModule(context, ShaderStage::Compute, "computeMain");

    {
        const FunctionOverride createGraphicsPipelines(vkCreateGraphicsPipelines, &failingCreateGraphicsPipelines);
        const FunctionOverride createComputePipelines(vkCreateComputePipelines, &failingCreateComputePipelines);
        const NameRecorder names;

        CHECK_FALSE(context.CreateGraphicsPipeline("GraphicsPipeline", graphicsDescriptor(), shaderModules).has_value());
        CHECK_FALSE(context.CreateComputePipeline("ComputePipeline", computeDescriptor(), computeModule).has_value());
        CHECK_FALSE(names.ContainsType(VK_OBJECT_TYPE_PIPELINE));
    }

    context.DestroyShaderModule(computeModule);
    context.DestroyShaderModule(shaderModules[1]);
    context.DestroyShaderModule(shaderModules[0]);
}

// The validation layer only reports leaked objects when the device is destroyed, so the shutdown must get that far.
TEST_CASE("VulkanContext - a leaked buffer doesn't stop shutdown before the device is destroyed", "[gpu][vulkan][vulkanresources]") {
    std::optional<ResourceTestDevice> device;
    device.emplace();

    const auto buffer = device->Context().CreateBuffer("LeakedBuffer", BufferDescriptor{ .Size = 256, .Usage = BufferUsage::Storage });
    REQUIRE(buffer.has_value());

    LeakedBuffer::sBuffer = buffer->BufferHandle;
    LeakedBuffer::sDestroyDevice = vkDestroyDevice;

    const FunctionOverride destroyDevice(vkDestroyDevice, &destroyLeakedBufferThenDevice);
    device.reset();

    CHECK(VK_NULL_HANDLE == LeakedBuffer::sBuffer);
}

// There is no device, so calling Vulkan would crash.
TEST_CASE("VulkanContext - destroying a null sampler, shader module or pipeline without a device does nothing", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    context.DestroySampler(VulkanSampler{});
    context.DestroyShaderModule(VulkanShaderModule{});
    context.DestroyPipeline(VulkanPipeline{});

    REQUIRE_FALSE(context.DeviceLost());
}
