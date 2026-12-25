module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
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

namespace {

    /** @brief A device to create resources on. Skips the test on a machine that can't have one. */
    class ResourceTestDevice final {
    public:
        ResourceTestDevice() {
            if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
            if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            mWindow = glfwCreateWindow(64, 64, "Vulkan resource tests", nullptr, nullptr);
            REQUIRE(nullptr != mWindow);

            DeviceCreationInfo info{};
            info.WindowHandle.NativeWindow = mWindow;
            info.ValidationSettings.Enabled = true;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            if (StatusCode::NoPhysicalDevicesFound == status || StatusCode::NoSuitablePhysicalDeviceFound == status) SKIP("No suitable GPU.");

            // Initialize stops at the pipeline, whose shaders aren't next to the tests. The device exists by then.
            REQUIRE(VK_NULL_HANDLE != mContext->Device());
        }

        VE_DELETE_MOVE_AND_COPY(ResourceTestDevice);

        ~ResourceTestDevice() {
            CHECK(mContext->ValidationErrorCount() == 0);
            CHECK_FALSE(mContext->DeviceLost());

            mContext.reset();
            glfwDestroyWindow(mWindow);

            // Every byte of GPU memory taken since the device started has been given back.
            CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == mGpuBytesBefore);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

    private:
        i64 mGpuBytesBefore{ MemoryTracker::CurrentBytes(MemoryTag::GpuVram) };
        GLFWwindow *mWindow{ nullptr };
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
