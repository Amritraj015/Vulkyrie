module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;

namespace {

    // So that a test fails instead of hanging when no image becomes free.
    constexpr u64 kAcquireTimeoutNs = 5'000'000'000;

    // A hidden window never has this size, so the window system always overrides it.
    constexpr Extent2D kAskedFor{ 0, 0 };

    /** @brief A device on a hidden window that has no swapchain yet. Skips the test on a machine that can't have one. */
    class SwapchainTestDevice final {
    public:
        SwapchainTestDevice() {
            if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
            if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            mWindow = glfwCreateWindow(64, 64, "VulkanSwapchain tests", nullptr, nullptr);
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

        VE_DELETE_MOVE_AND_COPY(SwapchainTestDevice);

        ~SwapchainTestDevice() {
            mContext->WaitIdle();
            CHECK(mContext->ValidationErrorCount() == 0);
            CHECK_FALSE(mContext->DeviceLost());

            mContext.reset();
            glfwDestroyWindow(mWindow);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

        /** @brief Returns the size the window system gives a swapchain that asks for `kAskedFor`. */
        [[nodiscard]] Extent2D ExpectedSize() const {
            VkSurfaceCapabilitiesKHR capabilities{};
            REQUIRE(VK_SUCCESS == vkGetPhysicalDeviceSurfaceCapabilitiesKHR(mContext->PhysicalDevice(), mContext->Surface(), &capabilities));

            // The window system may leave the size to the application, within limits. Wayland does.
            const bool applicationChooses = std::numeric_limits<u32>::max() == capabilities.currentExtent.width;
            const VkExtent2D size = applicationChooses ? capabilities.minImageExtent : capabilities.currentExtent;

            return Extent2D{ size.width, size.height };
        }

    private:
        GLFWwindow *mWindow{ nullptr };
        std::optional<VulkanContext> mContext;
    };

    /** @brief Checks that both the swapchain and an image acquired from it have `expected` as their size. */
    void requireSize(VulkanSwapchain &swapchain, Extent2D expected) {
        REQUIRE(swapchain.GetExtents().Width == expected.Width);
        REQUIRE(swapchain.GetExtents().Height == expected.Height);

        const VulkanSwapchain::AcquiredImage acquired = swapchain.Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(acquired.Image.Extents.Width == expected.Width);
        REQUIRE(acquired.Image.Extents.Height == expected.Height);
        REQUIRE(acquired.Image.Extents.Depth == 1);
    }

    /** @brief Records the one thing an image needs before it can be presented. */
    void recordTransitionToPresent(VulkanCommandList &list, VkImage image) {
        const VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .pNext = nullptr,
            .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .srcAccessMask = VK_ACCESS_2_NONE,
            .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .dstAccessMask = VK_ACCESS_2_NONE,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1 },
        };

        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;

        list.Begin();
        vkCmdPipelineBarrier2(list.Handle(), &dependency);
        list.End();
    }

} // namespace

TEST_CASE("VulkanSwapchain - an empty one has no size and acquires nothing", "[vulkan][vulkanswapchain]") {
    VulkanSwapchain swapchain;

    REQUIRE(swapchain.GetExtents().Width == 0);
    REQUIRE(swapchain.GetExtents().Height == 0);
    REQUIRE(swapchain.ImageCount() == 0);
    REQUIRE(swapchain.ImageFormat() == Format::Undefined);
    REQUIRE_FALSE(swapchain.Acquire().Valid());
}

TEST_CASE("AcquiredImage - turns each semaphore into its own submit entry", "[vulkan][vulkanswapchain]") {
    const VkSemaphore acquireSemaphore = reinterpret_cast<VkSemaphore>(u64{ 1 });
    const VkSemaphore presentSemaphore = reinterpret_cast<VkSemaphore>(u64{ 2 });

    VulkanSwapchain::AcquiredImage image{};
    REQUIRE_FALSE(image.Valid());

    image.AcquireSemaphore = acquireSemaphore;
    image.PresentSemaphore = presentSemaphore;

    REQUIRE(image.AcquireWait().Semaphore == acquireSemaphore);
    REQUIRE(image.PresentSignal().Semaphore == presentSemaphore);
}

TEST_CASE("VulkanSwapchain - stores the size the window system chose, not the size asked for", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    const Extent2D expected = device.ExpectedSize();
    REQUIRE(expected.Width > kAskedFor.Width);
    REQUIRE(expected.Height > kAskedFor.Height);

    auto swapchain = VulkanSwapchain::Create(&device.Context(), kAskedFor, false);
    REQUIRE(swapchain.has_value());

    requireSize(*swapchain, expected);
}

TEST_CASE("VulkanSwapchain - can be recreated while an image is acquired", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    const Extent2D expected = device.ExpectedSize();

    auto swapchain = VulkanSwapchain::Create(&device.Context(), kAskedFor, false);
    REQUIRE(swapchain.has_value());
    REQUIRE_FALSE(swapchain->VSync());
    REQUIRE(swapchain->Acquire(kAcquireTimeoutNs).Valid());

    REQUIRE(StatusCode::Successful == swapchain->Recreate(kAskedFor, true));
    REQUIRE(swapchain->VSync());

    requireSize(*swapchain, expected);
}

TEST_CASE("VulkanSwapchain - a moved one keeps working", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    const Extent2D expected = device.ExpectedSize();

    auto created = VulkanSwapchain::Create(&device.Context(), kAskedFor, false);
    REQUIRE(created.has_value());

    // How RendererImpl stores it.
    std::optional<VulkanSwapchain> swapchain;
    swapchain = std::move(*created);

    requireSize(*swapchain, expected);
}

TEST_CASE("VulkanSwapchain - presents every frame, and reuses an acquire semaphore only after all the others", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    auto swapchain = VulkanSwapchain::Create(&device.Context(), kAskedFor, false);
    REQUIRE(swapchain.has_value());

    const u32 acquireSemaphoreCount = swapchain->ImageCount() + 1;
    const u32 frameCount = acquireSemaphoreCount * 2;
    std::vector<VkSemaphore> acquireSemaphores;
    std::map<u32, VkSemaphore> presentSemaphores;

    auto pool = VulkanCommandPool::Create(&device.Context(), QueueType::Graphics, frameCount);
    REQUIRE(pool.has_value());

    for (u32 frame = 0; frame < frameCount; ++frame) {
        CAPTURE(frame);

        const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(acquired.Index < swapchain->ImageCount());

        if (frame < acquireSemaphoreCount) {
            REQUIRE_FALSE(std::ranges::contains(acquireSemaphores, acquired.AcquireSemaphore));
        } else {
            REQUIRE(acquired.AcquireSemaphore == acquireSemaphores[frame - acquireSemaphoreCount]);
        }

        acquireSemaphores.push_back(acquired.AcquireSemaphore);

        // An image keeps its present semaphore, because the window system may still be waiting on it.
        REQUIRE(presentSemaphores.try_emplace(acquired.Index, acquired.PresentSemaphore).first->second == acquired.PresentSemaphore);

        VulkanCommandList *list = pool->Acquire();
        REQUIRE(nullptr != list);
        recordTransitionToPresent(*list, acquired.Image.ImageHandle);

        const std::array<const VulkanCommandList *, 1> lists{ list };
        const std::array waits{ acquired.AcquireWait() };
        const std::array signals{ acquired.PresentSignal() };
        const u64 submitted = queue.Submit(lists, waits, signals);

        REQUIRE(swapchain->Present(acquired));
        queue.WaitValue(submitted);
    }
}
