module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    // With this limit, a test fails if no image becomes available, and doesn't hang.
    constexpr u64 kAcquireTimeoutNs = 5'000'000'000;

    // This is more than any of these tests submits.
    constexpr usize kMaxLists = 512;

    // A hidden window never has this size, so the window system always chooses another one.
    constexpr Extent2D kAskedFor{ 0, 0 };

    /** @brief A device for a hidden window that doesn't have a swapchain yet. Skips the test on a machine that can't
     * create one. */
    class SwapchainTestDevice final {
    public:
        explicit SwapchainTestDevice(bool enableValidation = true) {
            if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
            if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            mWindow = glfwCreateWindow(64, 64, "VulkanSwapchain tests", nullptr, nullptr);
            REQUIRE(nullptr != mWindow);

            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.WindowHandle.NativeWindow = mWindow;
            info.ValidationSettings.Enabled = enableValidation;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);
        }

        VE_DELETE_MOVE_AND_COPY(SwapchainTestDevice);

        ~SwapchainTestDevice() {
            mContext->WaitIdle();
            mPool.reset();
            CHECK(mContext->ValidationErrorCount() == 0);
            CHECK(mContext->DeviceLost() == mExpectsDeviceLost);

            mContext.reset();
            glfwDestroyWindow(mWindow);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

        /** @brief Returns a pool of graphics lists. It exists until the GPU has finished with them. */
        [[nodiscard]] VulkanCommandPool &CommandPool() {
            if (!mPool.has_value()) {
                auto pool = VulkanCommandPool::Create(&*mContext, QueueType::Graphics, kMaxLists);
                REQUIRE(pool.has_value());
                mPool = std::move(*pool);
            }

            return *mPool;
        }

        /** @brief Allows this test to lose the device. Without this call, a lost device fails the test. */
        void ExpectDeviceLost() {
            mExpectsDeviceLost = true;
        }

        /** @brief Resizes the hidden window. */
        void Resize(u32 size) {
            glfwSetWindowSize(mWindow, static_cast<int>(size), static_cast<int>(size));
            glfwPollEvents();
        }

        /** @brief Returns the size that the window system gives to a swapchain that requests `kAskedFor`. */
        [[nodiscard]] Extent2D ExpectedSize() const {
            VkSurfaceCapabilitiesKHR capabilities{};
            REQUIRE(VK_SUCCESS == vkGetPhysicalDeviceSurfaceCapabilitiesKHR(mContext->PhysicalDevice(), mContext->Surface(), &capabilities));

            // Some window systems, such as Wayland, let the application choose the size within limits.
            const bool applicationChooses = std::numeric_limits<u32>::max() == capabilities.currentExtent.width;
            const VkExtent2D size = applicationChooses ? capabilities.minImageExtent : capabilities.currentExtent;

            return Extent2D{ size.width, size.height };
        }

    private:
        GLFWwindow *mWindow{ nullptr };
        std::optional<VulkanContext> mContext;
        std::optional<VulkanCommandPool> mPool;
        bool mExpectsDeviceLost{ false };
    };

    /** @brief Checks that the swapchain and an image acquired from it both have the size `expected`. */
    void requireSize(VulkanSwapchain &swapchain, Extent2D expected) {
        REQUIRE(swapchain.GetExtents().Width == expected.Width);
        REQUIRE(swapchain.GetExtents().Height == expected.Height);

        const VulkanSwapchain::AcquiredImage acquired = swapchain.Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(acquired.Image.Extents.Width == expected.Width);
        REQUIRE(acquired.Image.Extents.Height == expected.Height);
        REQUIRE(acquired.Image.Extents.Depth == 1);
    }

    /** @brief Records the layout transition that an image needs before it can be presented. */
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

    /** @brief Submits the commands that `image` needs, and then presents it.
     * @returns The result of `Present`. */
    [[nodiscard]] bool
    submitAndPresent(VulkanContext &context, VulkanSwapchain &swapchain, VulkanCommandPool &pool, const VulkanSwapchain::AcquiredImage &image) {
        VulkanCommandList *list = pool.Acquire();
        REQUIRE(nullptr != list);
        recordTransitionToPresent(*list, image.Image.ImageHandle);

        const std::array<const VulkanCommandList *, 1> lists{ list };
        const std::array waits{ image.AcquireWait() };
        const std::array signals{ image.PresentSignal() };
        const u64 submitted = context.GraphicsQueue().Submit(lists, waits, signals);

        // Keep at most two frames in flight, as the renderer does. Otherwise, an acquire semaphore would be used again
        // too early.
        context.GraphicsQueue().WaitValue(submitted - 1);

        return swapchain.Present(image);
    }

    /** @brief Acquires an image, presents it, and checks that both succeed. */
    void requirePresentsFrame(VulkanContext &context, VulkanSwapchain &swapchain, VulkanCommandPool &pool) {
        const VulkanSwapchain::AcquiredImage acquired = swapchain.Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(submitAndPresent(context, swapchain, pool, acquired));
    }

    /** @brief The functions of the driver, which the fakes below call, and what the fakes return and receive. */
    struct Driver final {
        static inline PFN_vkAcquireNextImageKHR sAcquire{ nullptr };
        static inline PFN_vkQueuePresentKHR sPresent{ nullptr };
        static inline PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR sGetCapabilities{ nullptr };
        static inline PFN_vkCreateSwapchainKHR sCreateSwapchain{ nullptr };
        static inline PFN_vkDestroySwapchainKHR sDestroySwapchain{ nullptr };
        static inline PFN_vkDestroySemaphore sDestroySemaphore{ nullptr };
        static inline PFN_vkDestroySurfaceKHR sDestroySurface{ nullptr };
        static inline PFN_vkDeviceWaitIdle sWaitIdle{ nullptr };
        static inline PFN_vkWaitForFences sWaitForFences{ nullptr };

        /** @brief What a fake function returns if it fails. */
        static inline VkResult sResult{ VK_SUCCESS };

        /** @brief What was waited for and what was destroyed, in order. */
        static inline std::vector<std::string> sCalls{};

        /** @brief How many times waiting for a fence timed out. */
        static inline u32 sFenceTimeouts{ 0 };

        /** @brief The `oldSwapchain` of the swapchain that was created last. */
        static inline VkSwapchainKHR sOldSwapchain{ VK_NULL_HANDLE };

        /** @brief The fence of every present. It is null for a present without a fence. */
        static inline std::vector<VkFence> sPresentFences{};

        /** @brief The device that the fences belong to. */
        static inline VkDevice sDevice{ VK_NULL_HANDLE };

        /** @brief Stores the functions of the driver and clears everything that was recorded. Call it after the device
         * was created and before a function is replaced. */
        static void Reset(const VulkanContext &context) {
            sAcquire = vkAcquireNextImageKHR;
            sPresent = vkQueuePresentKHR;
            sGetCapabilities = vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
            sCreateSwapchain = vkCreateSwapchainKHR;
            sDestroySwapchain = vkDestroySwapchainKHR;
            sDestroySemaphore = vkDestroySemaphore;
            sDestroySurface = vkDestroySurfaceKHR;
            sWaitIdle = vkDeviceWaitIdle;
            sWaitForFences = vkWaitForFences;
            sResult = VK_SUCCESS;
            sCalls.clear();
            sFenceTimeouts = 0;
            sOldSwapchain = VK_NULL_HANDLE;
            sPresentFences.clear();
            sDevice = context.Device();
        }
    };

    VKAPI_ATTR VkResult VKAPI_CALL failingAcquire(VkDevice, VkSwapchainKHR, u64, VkSemaphore, VkFence, u32 *) {
        return Driver::sResult;
    }

    /** @brief Acquires an image, but reports that it doesn't match the window exactly anymore. */
    VKAPI_ATTR VkResult VKAPI_CALL suboptimalAcquire(VkDevice device, VkSwapchainKHR swapchain, u64 timeout, VkSemaphore semaphore, VkFence fence, u32 *index) {
        const VkResult result = Driver::sAcquire(device, swapchain, timeout, semaphore, fence, index);

        return VK_SUCCESS == result ? VK_SUBOPTIMAL_KHR : result;
    }

    /** @brief Fails in the same way as the driver. With some results, the present is still queued. */
    VKAPI_ATTR VkResult VKAPI_CALL failingPresent(VkQueue queue, const VkPresentInfoKHR *info) {
        const std::array queued{ VK_SUBOPTIMAL_KHR, VK_ERROR_OUT_OF_DATE_KHR, VK_ERROR_SURFACE_LOST_KHR };

        if (std::ranges::contains(queued, Driver::sResult)) {
            (void)Driver::sPresent(queue, info);
        }

        return Driver::sResult;
    }

    /** @brief Records the fence of the present, which must not be signaled yet. */
    VKAPI_ATTR VkResult VKAPI_CALL recordingPresent(VkQueue queue, const VkPresentInfoKHR *info) {
        VkFence fence = VK_NULL_HANDLE;

        if (nullptr != info->pNext) {
            const auto *fenceInfo = static_cast<const VkSwapchainPresentFenceInfoKHR *>(info->pNext);
            CHECK(fenceInfo->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR);
            CHECK(fenceInfo->swapchainCount == info->swapchainCount);
            fence = *fenceInfo->pFences;
            CHECK(VK_NOT_READY == vkGetFenceStatus(Driver::sDevice, fence));
        }

        Driver::sPresentFences.push_back(fence);

        return Driver::sPresent(queue, info);
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingGetCapabilities(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR *) {
        return Driver::sResult;
    }

    /** @brief Acts as if the window was minimized. */
    VKAPI_ATTR VkResult VKAPI_CALL hiddenGetCapabilities(VkPhysicalDevice device, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR *capabilities) {
        const VkResult result = Driver::sGetCapabilities(device, surface, capabilities);
        capabilities->currentExtent = { .width = 0, .height = 0 };

        return result;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateSwapchain(VkDevice, const VkSwapchainCreateInfoKHR *, const VkAllocationCallbacks *, VkSwapchainKHR *) {
        return Driver::sResult;
    }

    VKAPI_ATTR VkResult VKAPI_CALL recordingCreateSwapchain(VkDevice device,
                                                            const VkSwapchainCreateInfoKHR *info,
                                                            const VkAllocationCallbacks *allocator,
                                                            VkSwapchainKHR *swapchain) {
        Driver::sOldSwapchain = info->oldSwapchain;

        return Driver::sCreateSwapchain(device, info, allocator, swapchain);
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreateFence(VkDevice, const VkFenceCreateInfo *, const VkAllocationCallbacks *, VkFence *) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL recordingWaitIdle(VkDevice device) {
        Driver::sCalls.emplace_back("idle");

        return Driver::sWaitIdle(device);
    }

    VKAPI_ATTR VkResult VKAPI_CALL recordingWaitForFences(VkDevice device, u32 count, const VkFence *fences, VkBool32 waitAll, u64 timeout) {
        Driver::sCalls.emplace_back("fence");
        const VkResult result = Driver::sWaitForFences(device, count, fences, waitAll, timeout);

        if (VK_TIMEOUT == result) ++Driver::sFenceTimeouts;

        return result;
    }

    VKAPI_ATTR void VKAPI_CALL recordingDestroySwapchain(VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks *allocator) {
        Driver::sCalls.emplace_back("swapchain");
        Driver::sDestroySwapchain(device, swapchain, allocator);
    }

    VKAPI_ATTR void VKAPI_CALL recordingDestroySemaphore(VkDevice device, VkSemaphore semaphore, const VkAllocationCallbacks *allocator) {
        Driver::sCalls.emplace_back("semaphore");
        Driver::sDestroySemaphore(device, semaphore, allocator);
    }

    VKAPI_ATTR void VKAPI_CALL recordingDestroySurface(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks *allocator) {
        Driver::sCalls.emplace_back("surface");
        Driver::sDestroySurface(instance, surface, allocator);
    }

    /** @brief What must happen after a call has returned `Result`. */
    struct ErrorCase final {
        VkResult Result;
        bool LosesDevice;
        bool ReplacesSurface;
    };

    // The lost device must be the last one, because nothing works after that.
    constexpr std::array kErrorCases{
        ErrorCase{ VK_ERROR_OUT_OF_DATE_KHR, false, false },
        ErrorCase{ VK_ERROR_SURFACE_LOST_KHR, false, true },
        ErrorCase{ VK_ERROR_OUT_OF_HOST_MEMORY, false, false },
        ErrorCase{ VK_ERROR_OUT_OF_DEVICE_MEMORY, false, false },
        ErrorCase{ VK_ERROR_INITIALIZATION_FAILED, false, false },
        ErrorCase{ VK_ERROR_NATIVE_WINDOW_IN_USE_KHR, false, false },
        ErrorCase{ VK_ERROR_VALIDATION_FAILED, false, false },
        ErrorCase{ VK_ERROR_UNKNOWN, false, false },
        ErrorCase{ VK_ERROR_DEVICE_LOST, true, false },
    };

    /** @brief Recreates the swapchain after an error, and checks that it works. It must not wait for a present that
     * never happened. */
    void requireRecovers(SwapchainTestDevice &device, VulkanSwapchain &swapchain, VulkanCommandPool &pool, bool replacesSurface) {
        Driver::sCalls.clear();
        Driver::sFenceTimeouts = 0;

        {
            const FunctionOverride destroySurface(vkDestroySurfaceKHR, &recordingDestroySurface);
            const FunctionOverride waitForFences(vkWaitForFences, &recordingWaitForFences);
            REQUIRE(StatusCode::Successful == swapchain.Recreate(kAskedFor, false));
        }

        REQUIRE(std::ranges::count(Driver::sCalls, std::string{ "surface" }) == (replacesSurface ? 1 : 0));
        REQUIRE(Driver::sFenceTimeouts == 0);
        requirePresentsFrame(device.Context(), swapchain, pool);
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

TEST_CASE("AcquiredImage - is valid once it has an index, also the first", "[vulkan][vulkanswapchain]") {
    VulkanSwapchain::AcquiredImage image{};
    REQUIRE_FALSE(image.Valid());

    image.Index = 0;
    REQUIRE(image.Valid());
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

    // RendererImpl stores its swapchain in the same way.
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

        // Each image must keep its present semaphore, because the window system may still be waiting for it.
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

TEST_CASE("VulkanSwapchain - only a lost device stops rendering, whichever call reports it", "[gpu][vulkan][vulkanswapchain]") {
    const std::string call = GENERATE("acquire", "present", "query the surface", "create");
    CAPTURE(call);

    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    for (const ErrorCase &error : kErrorCases) {
        CAPTURE(std::to_underlying(error.Result));
        Driver::sResult = error.Result;

        if (error.LosesDevice) device.ExpectDeviceLost();

        if ("acquire" == call) {
            const FunctionOverride acquire(vkAcquireNextImageKHR, &failingAcquire);
            REQUIRE_FALSE(swapchain->Acquire().Valid());
        } else if ("present" == call) {
            const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);
            REQUIRE(acquired.Valid());

            const FunctionOverride present(vkQueuePresentKHR, &failingPresent);
            REQUIRE_FALSE(submitAndPresent(context, *swapchain, pool, acquired));
        } else if ("query the surface" == call) {
            const u32 imageCount = swapchain->ImageCount();
            const FunctionOverride query(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, &failingGetCapabilities);
            REQUIRE(StatusCode::FailedToQueryPhysicalDeviceSurfaceCapabilities == swapchain->Recreate(kAskedFor, false));
            REQUIRE(swapchain->ImageCount() == imageCount);
        } else {
            const FunctionOverride create(vkCreateSwapchainKHR, &failingCreateSwapchain);
            REQUIRE(StatusCode::FailedToCreateVulkanSwapchain == swapchain->Recreate(kAskedFor, false));

            // Vulkan has retired the old swapchain, so nothing may use it again.
            REQUIRE(swapchain->ImageCount() == 0);
            REQUIRE_FALSE(swapchain->Acquire().Valid());
        }

        REQUIRE(context.DeviceLost() == error.LosesDevice);

        if (!error.LosesDevice) {
            const FunctionOverride create(vkCreateSwapchainKHR, &recordingCreateSwapchain);
            requireRecovers(device, *swapchain, pool, error.ReplacesSurface);

            const bool startsOver = "create" == call || error.ReplacesSurface;
            REQUIRE((VK_NULL_HANDLE == Driver::sOldSwapchain) == startsOver);
        }
    }
}

TEST_CASE("VulkanSwapchain - acquiring too early isn't an error", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    for (const VkResult result : { VK_TIMEOUT, VK_NOT_READY }) {
        CAPTURE(std::to_underlying(result));
        Driver::sResult = result;

        {
            const FunctionOverride acquire(vkAcquireNextImageKHR, &failingAcquire);
            REQUIRE_FALSE(swapchain->Acquire().Valid());
        }

        // The swapchain must still work.
        requirePresentsFrame(context, *swapchain, pool);
    }
}

TEST_CASE("VulkanSwapchain - an image that fits badly can still be presented", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    {
        const FunctionOverride acquire(vkAcquireNextImageKHR, &suboptimalAcquire);
        const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(acquired.SubOptimal);
        REQUIRE(submitAndPresent(context, *swapchain, pool, acquired));
    }

    {
        const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE_FALSE(acquired.SubOptimal);

        Driver::sResult = VK_SUBOPTIMAL_KHR;
        const FunctionOverride present(vkQueuePresentKHR, &failingPresent);
        REQUIRE_FALSE(submitAndPresent(context, *swapchain, pool, acquired));
    }

    requireRecovers(device, *swapchain, pool, false);
}

TEST_CASE("VulkanSwapchain - a moved one still knows that its surface is lost", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto created = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(created.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    {
        Driver::sResult = VK_ERROR_SURFACE_LOST_KHR;
        const FunctionOverride acquire(vkAcquireNextImageKHR, &failingAcquire);
        REQUIRE_FALSE(created->Acquire().Valid());
    }

    VulkanSwapchain constructed{ std::move(*created) };
    VulkanSwapchain assigned;
    assigned = std::move(constructed);

    requireRecovers(device, assigned, pool, true);
}

TEST_CASE("VulkanSwapchain - a hidden window gives an empty one, and leaves an existing one alone", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    VulkanCommandPool &pool = device.CommandPool();

    std::optional<FunctionOverride<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>> hidden;
    hidden.emplace(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, &hiddenGetCapabilities);

    auto swapchain = VulkanSwapchain::Create(&context, Extent2D{ 640, 480 }, false);
    REQUIRE(swapchain.has_value());
    REQUIRE(swapchain->GetExtents().Width == 0);
    REQUIRE(swapchain->GetExtents().Height == 0);
    REQUIRE(swapchain->ImageCount() == 0);
    REQUIRE_FALSE(swapchain->Acquire().Valid());
    REQUIRE(StatusCode::InvalidSizeForVulkanSwapchain == swapchain->Recreate(Extent2D{ 640, 480 }, false));

    hidden.reset();
    REQUIRE(StatusCode::Successful == swapchain->Recreate(kAskedFor, false));
    requirePresentsFrame(context, *swapchain, pool);

    const Extent2D extents = swapchain->GetExtents();
    const u32 imageCount = swapchain->ImageCount();
    REQUIRE(extents.Width > 0);

    hidden.emplace(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, &hiddenGetCapabilities);
    REQUIRE(StatusCode::InvalidSizeForVulkanSwapchain == swapchain->Recreate(Extent2D{ 640, 480 }, true));
    REQUIRE(swapchain->GetExtents().Width == extents.Width);
    REQUIRE(swapchain->GetExtents().Height == extents.Height);
    REQUIRE(swapchain->ImageCount() == imageCount);
    REQUIRE_FALSE(swapchain->VSync());
    requirePresentsFrame(context, *swapchain, pool);

    REQUIRE_FALSE(context.DeviceLost());
}

TEST_CASE("VulkanSwapchain - every present gets its image's fence, if the device has them", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    const u32 frameCount = swapchain->ImageCount() * 3;
    VulkanCommandPool &pool = device.CommandPool();

    const FunctionOverride present(vkQueuePresentKHR, &recordingPresent);
    std::map<u32, VkFence> fences;

    for (u32 frame = 0; frame < frameCount; ++frame) {
        CAPTURE(frame);

        const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);
        REQUIRE(acquired.Valid());
        REQUIRE(submitAndPresent(context, *swapchain, pool, acquired));

        const VkFence fence = Driver::sPresentFences.back();
        REQUIRE((VK_NULL_HANDLE != fence) == context.HasPresentFences());
        REQUIRE(fences.try_emplace(acquired.Index, fence).first->second == fence);
    }

    if (context.HasPresentFences()) {
        std::set<VkFence> distinct;
        for (const auto &[index, fence] : fences) distinct.insert(fence);
        REQUIRE(distinct.size() == fences.size());
    }
}

TEST_CASE("VulkanSwapchain - destroys a swapchain after its presents are done and before its semaphores", "[gpu][vulkan][vulkanswapchain]") {
    SwapchainTestDevice device;
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    const auto expected = [&context](u32 imageCount) {
        std::vector<std::string> calls{ "idle" };
        if (context.HasPresentFences()) calls.insert(calls.end(), imageCount, "fence");
        calls.emplace_back("swapchain");
        calls.insert(calls.end(), imageCount * 2 + 1, "semaphore");

        return calls;
    };

    for (u32 frame = 0; frame < 3; ++frame) {
        requirePresentsFrame(context, *swapchain, pool);
    }

    {
        const u32 imageCount = swapchain->ImageCount();
        const FunctionOverride idle(vkDeviceWaitIdle, &recordingWaitIdle);
        const FunctionOverride waitForFences(vkWaitForFences, &recordingWaitForFences);
        const FunctionOverride destroySwapchain(vkDestroySwapchainKHR, &recordingDestroySwapchain);
        const FunctionOverride destroySemaphore(vkDestroySemaphore, &recordingDestroySemaphore);
        REQUIRE(StatusCode::Successful == swapchain->Recreate(kAskedFor, false));
        REQUIRE(Driver::sCalls == expected(imageCount));
    }

    for (u32 frame = 0; frame < 3; ++frame) {
        requirePresentsFrame(context, *swapchain, pool);
    }

    const u32 imageCount = swapchain->ImageCount();
    const FunctionOverride idle(vkDeviceWaitIdle, &recordingWaitIdle);
    const FunctionOverride waitForFences(vkWaitForFences, &recordingWaitForFences);
    const FunctionOverride destroySwapchain(vkDestroySwapchainKHR, &recordingDestroySwapchain);
    const FunctionOverride destroySemaphore(vkDestroySemaphore, &recordingDestroySemaphore);
    Driver::sCalls.clear();
    swapchain->Destroy();
    REQUIRE(Driver::sCalls == expected(imageCount));
    REQUIRE(Driver::sFenceTimeouts == 0);
}

TEST_CASE("VulkanSwapchain - presents and can be recreated without fences", "[gpu][vulkan][vulkanswapchain]") {
    // If the device supports present fences, the validation layer reports an error for recreating a swapchain without
    // them. Only this test does that.
    SwapchainTestDevice device{ false };
    VulkanContext &context = device.Context();
    Driver::Reset(context);

    const FunctionOverride createFence(vkCreateFence, &failingCreateFence);
    const FunctionOverride present(vkQueuePresentKHR, &recordingPresent);
    const FunctionOverride waitForFences(vkWaitForFences, &recordingWaitForFences);

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    for (u32 round = 0; round < 2; ++round) {
        for (u32 frame = 0; frame < 6; ++frame) {
            requirePresentsFrame(context, *swapchain, pool);
        }

        REQUIRE(StatusCode::Successful == swapchain->Recreate(kAskedFor, false));
    }

    REQUIRE(Driver::sPresentFences == std::vector<VkFence>(12, VK_NULL_HANDLE));
    REQUIRE(Driver::sCalls.empty());
}

TEST_CASE("VulkanSwapchain - survives 100 resizes with frames still on their way to the window", "[gpu][vulkan][vulkanswapchain]") {
    constexpr u32 kResizes = 100;
    constexpr u32 kFramesPerResize = 3;

    SwapchainTestDevice device;
    VulkanContext &context = device.Context();

    auto swapchain = VulkanSwapchain::Create(&context, kAskedFor, false);
    REQUIRE(swapchain.has_value());

    VulkanCommandPool &pool = device.CommandPool();

    u32 presented = 0;

    for (u32 resize = 0; resize < kResizes; ++resize) {
        CAPTURE(resize);

        const u32 size = 64 + resize * 5;
        device.Resize(size);
        REQUIRE(StatusCode::Successful == swapchain->Recreate(Extent2D{ size, size }, 0 == resize % 2));

        for (u32 frame = 0; frame < kFramesPerResize; ++frame) {
            const VulkanSwapchain::AcquiredImage acquired = swapchain->Acquire(kAcquireTimeoutNs);

            // The window system may apply the new size with a delay.
            if (!acquired.Valid()) break;

            (void)submitAndPresent(context, *swapchain, pool, acquired);
            ++presented;
        }

        REQUIRE(context.ValidationErrorCount() == 0);
    }

    REQUIRE(presented >= kResizes);
    REQUIRE_FALSE(context.DeviceLost());
}
