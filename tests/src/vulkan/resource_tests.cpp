module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.gpu_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    /** @brief A device without a window, to create resources on. Skips the test on a machine that can't have one. */
    class ResourceTestDevice final {
    public:
        ResourceTestDevice() {
            DeviceCreationInfo info{};
            info.Headless = true;
            info.ValidationSettings.Enabled = true;
            mContext.emplace(info);

            SkipWithoutGpu(mContext->Initialize());

            // Without the triangle's shaders in the working directory, Initialize stops at the pipeline. The device exists by then.
            REQUIRE(VK_NULL_HANDLE != mContext->Device());
        }

        VE_DELETE_MOVE_AND_COPY(ResourceTestDevice);

        ~ResourceTestDevice() {
            CHECK(mContext->ValidationErrorCount() == 0);
            CHECK_FALSE(mContext->DeviceLost());

            mContext.reset();

            // Every byte of GPU memory taken since the device started has been given back.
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
            { "only copied",
              TextureDescriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::CopySrc | TextureUsage::CopyDst },
              false },
        };
    }

    /** @brief Copies `source` to `middle` and `middle` to `target` on the GPU, and waits until the CPU can read `target`. */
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

} // namespace

TEST_CASE("VulkanContext::CreateImage - creates every kind of image and frees it", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;

    for (const ImageCase &test : imageCases()) {
        CAPTURE(test.Name);

        const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage(test.Descriptor);
        REQUIRE(image.has_value());

        CHECK(image->Valid());
        CHECK((VK_NULL_HANDLE != image->ImageAllocation));
        CHECK((VK_NULL_HANDLE != image->ImageViewHandle) == test.HasView);
        CHECK(image->Format == ToVkFormat(test.Descriptor.Format));
        CHECK(image->Extents == test.Descriptor.Extents);
        CHECK(image->Mips == test.Descriptor.Mips);
        CHECK(image->Layers == test.Descriptor.Layers);

        device.Context().DestroyImage(*image);
    }
}

TEST_CASE("VulkanContext::DestroyImage - gives a depth image's memory back at once", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const TextureDescriptor descriptor{ .Extents = Extent3D{ 256, 256, 1 }, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    // As on every resize, so nothing may add up.
    for (u32 i = 0; i < 3; ++i) {
        const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage(descriptor);
        REQUIRE(image.has_value());
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) >= before + 256 * 256 * 4);

        device.Context().DestroyImage(*image);
        REQUIRE(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);
    }
}

TEST_CASE("VulkanContext::CreateImage - frees the image when its view can't be created", "[gpu][vulkan][vulkanresources]") {
    ResourceTestDevice device;
    const TextureDescriptor descriptor{ .Extents = Extent3D{ 256, 256, 1 }, .Format = Format::D32Float, .Usage = TextureUsage::DepthStencil };
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    const PFN_vkCreateImageView driver = std::exchange(vkCreateImageView, &failingCreateImageView);
    const std::expected<VulkanImage, StatusCode> image = device.Context().CreateImage(descriptor);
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

// No device function is loaded yet, so reaching one would crash.
TEST_CASE("VulkanContext::DestroyImage - ignores a null image without a device", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    context.DestroyImage(VulkanImage{});

    REQUIRE_FALSE(context.DeviceLost());
}

TEST_CASE("VulkanContext::GetImageMemoryRequirements - asks the driver, which never answers 0", "[gpu][vulkan][vulkanresources]") {
    // None means 1, like the default.
    const SampleCount samples = GENERATE(TextureDescriptor{}.Samples, SampleCount::None);
    ResourceTestDevice device;

    const TextureDescriptor descriptor{ .Extents = Extent3D{ 64, 64, 1 }, .Format = Format::RGBA8Unorm, .Samples = samples };
    const ResourceMemoryRequirements requirements = device.Context().GetImageMemoryRequirements(descriptor);

    REQUIRE(requirements.Size >= 64 * 64 * 4);
    REQUIRE(std::has_single_bit(requirements.Alignment));
    REQUIRE(requirements.MemoryTypeBits != 0);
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

            // A size no driver would round to.
            const std::expected<VulkanBuffer, StatusCode> buffer =
                device.Context().CreateBuffer(BufferDescriptor{ .Size = 1001, .Usage = usage, .Domain = domain });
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

    const auto upload = context.CreateBuffer(BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopySrc, .Domain = uploadDomain });
    const auto local = context.CreateBuffer(BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopySrc | BufferUsage::CopyDst });
    const auto readback =
        context.CreateBuffer(BufferDescriptor{ .Size = sizeof(written), .Usage = BufferUsage::CopyDst, .Domain = MemoryDomain::HostReadback });

    REQUIRE(upload.has_value());
    REQUIRE(local.has_value());
    REQUIRE(readback.has_value());
    REQUIRE(nullptr != upload->Mapped);
    REQUIRE(nullptr != readback->Mapped);

    // Nothing is flushed or invalidated: desktop drivers only offer coherent memory to the CPU.
    std::memcpy(upload->Mapped, written.data(), sizeof(written));
    copyThrough(context, *upload, *local, *readback);

    std::array<u32, 1024> read{};
    std::memcpy(read.data(), readback->Mapped, sizeof(read));
    CHECK((read == written));

    context.DestroyBuffer(*readback);
    context.DestroyBuffer(*local);
    context.DestroyBuffer(*upload);
}

// ResourceTestDevice checks that the memory is given back.
TEST_CASE("VulkanContext::CreateBuffer - counts its memory as GPU memory", "[gpu][vulkan][vulkanresources]") {
    constexpr i64 kSize = 1024 * 1024;

    ResourceTestDevice device;
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    const std::expected<VulkanBuffer, StatusCode> buffer =
        device.Context().CreateBuffer(BufferDescriptor{ .Size = static_cast<u64>(kSize), .Usage = BufferUsage::Storage });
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

// There is no allocator yet, so reaching it would crash.
TEST_CASE("VulkanContext::DestroyBuffer - ignores a null buffer without a device", "[vulkan][vulkanresources]") {
    VulkanContext context(DeviceCreationInfo{});
    REQUIRE(context.Device() == VK_NULL_HANDLE);

    context.DestroyBuffer(VulkanBuffer{});

    REQUIRE_FALSE(context.DeviceLost());
}
