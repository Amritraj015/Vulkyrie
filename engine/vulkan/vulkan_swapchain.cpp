module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"

#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.handle;
import vulkyrie.core.types.static_string;
import vulkyrie.rhi.constants;
import vulkyrie.rhi.formats;

namespace Vulkyrie {

    namespace {

        constexpr inline std::array<VkFormat, 2> kPreferredSurfaceFormats{
            VK_FORMAT_B8G8R8A8_UNORM,
            VK_FORMAT_R8G8B8A8_UNORM,
        };

        // Limits a wait for the window system, which may never answer.
        constexpr inline u64 kPresentTimeoutNs = 1'000'000'000;

        [[nodiscard]] std::expected<VkSurfaceFormatKHR, StatusCode> tryChooseSurfaceFormat(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface) {
            u32 surfaceFormatCount = 0;
            VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &surfaceFormatCount, nullptr),
                                               StatusCode::FailedToQueryPhysicalDeviceSurfaceFormats);

            RendererVector<VkSurfaceFormatKHR> surfaceFormats(surfaceFormatCount);
            VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &surfaceFormatCount, surfaceFormats.data()),
                                               StatusCode::FailedToQueryPhysicalDeviceSurfaceFormats);

            for (const VkFormat preferredFormat : kPreferredSurfaceFormats) {
                for (const VkSurfaceFormatKHR &availableFormat : surfaceFormats) {
                    if (availableFormat.format == preferredFormat && availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                        return availableFormat;
                    }
                }
            }

            VERROR("Surface does not support the required swapchain format/color space combination.");

            return std::unexpected(StatusCode::RequiredSwapchainSurfaceFormatNotSupported);
        }

        [[nodiscard]] std::expected<VkPresentModeKHR, StatusCode> tryChoosePresentMode(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, bool vsync) {
            if (vsync) {
                return VK_PRESENT_MODE_FIFO_KHR;
            }

            u32 count = 0;
            VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &count, nullptr),
                                               StatusCode::FailedToQueryPhysicalDevicePresentModes);

            RendererVector<VkPresentModeKHR> presentModes(count);
            VE_VK_RETURN_UNEXPECTED_ON_FAILURE(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &count, presentModes.data()),
                                               StatusCode::FailedToQueryPhysicalDevicePresentModes);

            bool hasMailbox = false;
            bool hasImmediate = false;

            for (const VkPresentModeKHR mode : presentModes) {
                if (VK_PRESENT_MODE_MAILBOX_KHR == mode) hasMailbox = true;
                if (VK_PRESENT_MODE_IMMEDIATE_KHR == mode) hasImmediate = true;
            }

            if (hasMailbox) return VK_PRESENT_MODE_MAILBOX_KHR;
            if (hasImmediate) return VK_PRESENT_MODE_IMMEDIATE_KHR;

            return VK_PRESENT_MODE_FIFO_KHR;
        }

        [[nodiscard]] VkSemaphore tryCreateBinarySemaphore(VulkanContext *context) {
            const VkSemaphoreCreateInfo semaphoreCreateInfo{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                .pNext = VK_NULL_HANDLE,
                .flags = 0,
            };

            VkSemaphore semaphore = VK_NULL_HANDLE;

            vkCreateSemaphore(context->Device(), &semaphoreCreateInfo, context->HostAllocator().Callbacks(), &semaphore);

            return semaphore;
        }

        /** @brief Creates a signalled fence, as if its image had been presented already.
         * @returns The fence, or null if it can't be created, which only means presenting without one. */
        [[nodiscard]] VkFence tryCreatePresentFence(VulkanContext *context) {
            const VkFenceCreateInfo fenceCreateInfo{
                .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
                .pNext = VK_NULL_HANDLE,
                .flags = VK_FENCE_CREATE_SIGNALED_BIT,
            };

            VkFence fence = VK_NULL_HANDLE;

            vkCreateFence(context->Device(), &fenceCreateInfo, context->HostAllocator().Callbacks(), &fence);

            return fence;
        }

    } // namespace

    VulkanSwapchain::VulkanSwapchain(VulkanContext *context)
        : pContext(context) {
    }

    VulkanSwapchain::VulkanSwapchain(VulkanSwapchain &&other) noexcept
        : mVkSwapchainImages(std::move(other.mVkSwapchainImages))
        , mVkAcquireSemaphores(std::move(other.mVkAcquireSemaphores))
        , mVkPresentSemaphores(std::move(other.mVkPresentSemaphores))
        , mVkPresentFences(std::move(other.mVkPresentFences))
        , pContext(other.pContext)
        , mVkSwapchain(other.mVkSwapchain)
        , mSwapchainExtents(other.mSwapchainExtents)
        , mSemaphoreCursor(other.mSemaphoreCursor)
        , mFormat(other.mFormat)
        , mVSync(other.mVSync)
        , mSurfaceLost(other.mSurfaceLost) {
        other.pContext = nullptr;
        other.mVkSwapchain = VK_NULL_HANDLE;
    }

    VulkanSwapchain &VulkanSwapchain::operator=(VulkanSwapchain &&other) noexcept {
        if (this == &other) {
            return *this;
        }

        // Since another swapchain is being move assigned to this object,
        // we need to make sure that the "this" swapchain is destroyed
        // before the "other" swapchain is moved to "this" one.
        Destroy();

        mVkSwapchainImages = std::move(other.mVkSwapchainImages);
        mVkAcquireSemaphores = std::move(other.mVkAcquireSemaphores);
        mVkPresentSemaphores = std::move(other.mVkPresentSemaphores);
        mVkPresentFences = std::move(other.mVkPresentFences);
        pContext = other.pContext;
        mVkSwapchain = other.mVkSwapchain;
        mSwapchainExtents = other.mSwapchainExtents;
        mSemaphoreCursor = other.mSemaphoreCursor;
        mFormat = other.mFormat;
        mVSync = other.mVSync;
        mSurfaceLost = other.mSurfaceLost;

        other.pContext = nullptr;
        other.mVkSwapchain = VK_NULL_HANDLE;

        return *this;
    }

    VulkanSwapchain::~VulkanSwapchain() {
        Destroy();
    }

    std::expected<VulkanSwapchain, StatusCode> VulkanSwapchain::Create(VulkanContext *context, Extent2D extents, bool vsync) {
        VulkanSwapchain swapchain{ context };

        const StatusCode code = swapchain.Recreate(extents, vsync);

        // A window can start hidden. Its swapchain stays empty until it has a size.
        if (StatusCode::Successful != code && StatusCode::InvalidSizeForVulkanSwapchain != code) {
            return std::unexpected(code);
        }

        return swapchain;
    }

    StatusCode VulkanSwapchain::Recreate(Extent2D extents, bool vsync) {
        if (mSurfaceLost) {
            // A surface can't be destroyed while it has a swapchain.
            Destroy();

            // Try and re-create the surface.
            VE_RETURN_ON_FAILURE(pContext->RecreateSurface());

            mSurfaceLost = false;
        }

        const VkPhysicalDevice physicalDevice = pContext->PhysicalDevice();
        const VkSurfaceKHR surface = pContext->Surface();

        // Try to query surface capabilities.
        VkSurfaceCapabilitiesKHR capabilities{};

        if (const VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities); VK_SUCCESS != result) {
            handleSwapchainResult(result);

            return StatusCode::FailedToQueryPhysicalDeviceSurfaceCapabilities;
        }

        VkExtent2D imageExtents = { .width = extents.Width, .height = extents.Height };
        if (capabilities.currentExtent.width != std::numeric_limits<u32>::max()) {
            imageExtents = capabilities.currentExtent;
        } else {
            imageExtents.width = std::clamp(extents.Width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
            imageExtents.height = std::clamp(extents.Height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
        }

        // The resolved extent, not the caller's: a minimized window reports 0x0
        // while the caller still holds the last non-zero size. The existing
        // swapchain is left intact and every accessor keeps describing it, so the
        // caller sees one consistent state and skips the frame on this status.
        if (0 == imageExtents.width || 0 == imageExtents.height) {
            return StatusCode::InvalidSizeForVulkanSwapchain;
        }

        // Try to figure out the surface image format and present mode to use.
        const std::expected<VkSurfaceFormatKHR, StatusCode> surfaceFormat = tryChooseSurfaceFormat(physicalDevice, surface);
        const std::expected<VkPresentModeKHR, StatusCode> presentMode = tryChoosePresentMode(physicalDevice, surface, vsync);

        if (!surfaceFormat.has_value()) {
            return surfaceFormat.error();
        } else if (!presentMode.has_value()) {
            return presentMode.error();
        }

        u32 imageCount = capabilities.minImageCount + 1;

        if (0 != capabilities.maxImageCount) {
            imageCount = std::min(imageCount, capabilities.maxImageCount);
        }

        // TRANSFER_DST for a blit-to-screen path, and TRANSFER_SRC so the frame can
        // be read back for a screenshot.
        constexpr VkImageUsageFlags kRequiredImageUsage =
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

        // Only COLOR_ATTACHMENT is guaranteed; creation is invalid if any other is missing.
        if (kRequiredImageUsage != (capabilities.supportedUsageFlags & kRequiredImageUsage)) {
            VERROR("Surface does not support the required swapchain image usage flags.");

            return StatusCode::RequiredSwapchainImageUsageNotSupported;
        }

        if (0 == (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)) {
            VERROR("Surface does not support opaque composite alpha.");

            return StatusCode::RequiredSwapchainCompositeAlphaNotSupported;
        }

        VkSwapchainKHR oldSwapchain = mVkSwapchain;

        // Part of the extension for present fences, and only valid with it. The mode never changes without a new swapchain.
        const VkSwapchainPresentModesCreateInfoKHR presentModesInfo{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODES_CREATE_INFO_KHR,
            .pNext = VK_NULL_HANDLE,
            .presentModeCount = 1,
            .pPresentModes = &*presentMode,
        };

        // New swapchain creation info.
        const VkSwapchainCreateInfoKHR swapchainCreateInfo{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .pNext = pContext->HasPresentFences() ? &presentModesInfo : VK_NULL_HANDLE,
            .flags = 0,
            .surface = surface,
            .minImageCount = imageCount,
            .imageFormat = surfaceFormat->format,
            .imageColorSpace = surfaceFormat->colorSpace,
            .imageExtent = imageExtents,
            .imageArrayLayers = 1,
            .imageUsage = kRequiredImageUsage,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = VK_NULL_HANDLE,
            .preTransform = capabilities.currentTransform,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = *presentMode,
            .clipped = VK_TRUE,
            .oldSwapchain = oldSwapchain,
        };

        VkSwapchainKHR newSwapchain = VK_NULL_HANDLE;

        // Try to create the new swapchain.
        const VkResult result = vkCreateSwapchainKHR(pContext->Device(), &swapchainCreateInfo, pContext->HostAllocator().Callbacks(), &newSwapchain);

        if (VK_SUCCESS != result) {
            handleSwapchainResult(result);

            // Vulkan retires the old swapchain even when this fails, so the next try can't pass it again.
            Destroy();

            return StatusCode::FailedToCreateVulkanSwapchain;
        }

        pContext->SetDebugName("Swapchain", VK_OBJECT_TYPE_SWAPCHAIN_KHR, reinterpret_cast<u64>(newSwapchain));

        mVkSwapchain = newSwapchain;
        mFormat = ToRhiFormat(surfaceFormat->format);
        mSwapchainExtents = Extent2D{ imageExtents.width, imageExtents.height };
        mVSync = vsync;

        // In-flight submissions and the presentation engine can still reference the
        // retired views and semaphores.
        if (VK_NULL_HANDLE != oldSwapchain) {
            pContext->WaitIdle();

            destroyPresentFences();
            destroyImageViews();

            vkDestroySwapchainKHR(pContext->Device(), oldSwapchain, pContext->HostAllocator().Callbacks());

            destroySemaphores();
        }

        // Try to get swapchain images.
        u32 swapchainImageCount = 0;
        VE_VK_RETURN_STATUS_ON_FAILURE(vkGetSwapchainImagesKHR(pContext->Device(), newSwapchain, &swapchainImageCount, nullptr),
                                       StatusCode::FailedToGetVulkanSwapchainImages);
        RendererVector<VkImage> rawImages(swapchainImageCount);
        VE_VK_RETURN_STATUS_ON_FAILURE(vkGetSwapchainImagesKHR(pContext->Device(), newSwapchain, &swapchainImageCount, rawImages.data()),
                                       StatusCode::FailedToGetVulkanSwapchainImages);

        mVkSwapchainImages.resize(swapchainImageCount);

        // Re-create new image views.
        for (usize i = 0; i < mVkSwapchainImages.size(); ++i) {
            const VkImageViewCreateInfo imageViewCreateInfo{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .pNext = VK_NULL_HANDLE,
                .flags = 0,
                .image = rawImages[i],
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = surfaceFormat->format,
                .components =
                    VkComponentMapping{
                        .r = VK_COMPONENT_SWIZZLE_IDENTITY,
                        .g = VK_COMPONENT_SWIZZLE_IDENTITY,
                        .b = VK_COMPONENT_SWIZZLE_IDENTITY,
                        .a = VK_COMPONENT_SWIZZLE_IDENTITY,
                    },
                .subresourceRange =
                    VkImageSubresourceRange{
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .baseMipLevel = 0,
                        .levelCount = 1,
                        .baseArrayLayer = 0,
                        .layerCount = 1,
                    },
            };

            VkImageView imageView = VK_NULL_HANDLE;

            VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateImageView(pContext->Device(), &imageViewCreateInfo, pContext->HostAllocator().Callbacks(), &imageView),
                                           StatusCode::FailedToCreateVulkanSwapchainImageView);

            pContext->SetDebugName("SwapchainImage", VK_OBJECT_TYPE_IMAGE, reinterpret_cast<u64>(rawImages[i]));
            pContext->SetDebugName("SwapchainImageView", VK_OBJECT_TYPE_IMAGE_VIEW, reinterpret_cast<u64>(imageView));

            mVkSwapchainImages[i] = VulkanImage{
                .ImageHandle = rawImages[i],
                .ImageViewHandle = imageView,
                .ImageAllocation = VK_NULL_HANDLE,
                .Format = surfaceFormat->format,
                .Extents = Extent3D{ mSwapchainExtents, 1 },
                .BindlessIndex = kInvalidRendererIndex,
                .Mips = 1,
                .Layers = 1,
            };
        }

        // Present semaphores are indexed BY IMAGE INDEX: the wait belongs to the
        // image being presented, and a present may still be pending on any image
        // the driver has not reclaimed.
        //
        // Acquire semaphores are NOT, and this is the asymmetry worth remembering:
        // vkAcquireNextImageKHR needs the semaphore BEFORE it returns the index, so
        // indexing them by image is impossible. They cycle on their own cursor,
        // sized one deeper than the image count so a cursor wrap can never reuse a
        // semaphore whose acquire has not yet been waited on.
        //
        // Both sets are rebuilt on every recreate, never reused on a matching count:
        // a dropped frame leaves its acquire semaphore signalled forever, and
        // vkAcquireNextImageKHR requires an un-signalled one.
        mVkPresentSemaphores.reserve(swapchainImageCount);
        mVkPresentFences.assign(swapchainImageCount, VK_NULL_HANDLE);

        for (u32 i = 0; i < swapchainImageCount; ++i) {
            const VkSemaphore semaphore = tryCreateBinarySemaphore(pContext);

            if (VK_NULL_HANDLE == semaphore) {
                return StatusCode::FailedToCreateVulkanPresentSemaphore;
            }

            pContext->SetDebugName("SwapchainPresentSemaphore", VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<u64>(semaphore));

            mVkPresentSemaphores.push_back(semaphore);

            if (pContext->HasPresentFences()) {
                mVkPresentFences[i] = tryCreatePresentFence(pContext);
            }
        }

        const u32 acquireCount = swapchainImageCount + 1;
        mVkAcquireSemaphores.reserve(acquireCount);

        for (u32 i = 0; i < acquireCount; ++i) {
            const VkSemaphore semaphore = tryCreateBinarySemaphore(pContext);

            if (VK_NULL_HANDLE == semaphore) {
                return StatusCode::FailedToCreateVulkanAcquireSwapchainImageSemaphore;
            }

            pContext->SetDebugName("SwapchainAcquireSemaphore", VK_OBJECT_TYPE_SEMAPHORE, reinterpret_cast<u64>(semaphore));

            mVkAcquireSemaphores.push_back(semaphore);
        }

        mSemaphoreCursor = 0;

        return StatusCode::Successful;
    }

    VulkanSwapchain::AcquiredImage VulkanSwapchain::Acquire(u64 timeoutNs) {
        // A failed Recreate leaves neither swapchain nor semaphores.
        if (VK_NULL_HANDLE == mVkSwapchain || mVkAcquireSemaphores.empty()) {
            return AcquiredImage{};
        }

        const VkSemaphore acquireSemaphore = mVkAcquireSemaphores[mSemaphoreCursor];
        u32 index = 0;

        const VkResult result = vkAcquireNextImageKHR(pContext->Device(), mVkSwapchain, timeoutNs, acquireSemaphore, VK_NULL_HANDLE, &index);

        // Suboptimal still hands back a usable image; the caller decides when to recreate.
        if (VK_SUCCESS == result || VK_SUBOPTIMAL_KHR == result) {
            mSemaphoreCursor = (mSemaphoreCursor + 1) % static_cast<u32>(mVkAcquireSemaphores.size());

            return AcquiredImage{
                .Image = mVkSwapchainImages[index],
                .AcquireSemaphore = acquireSemaphore,
                .PresentSemaphore = mVkPresentSemaphores[index],
                .Index = index,
                .SubOptimal = (VK_SUBOPTIMAL_KHR == result),
            };
        }

        // The cursor stays put below: nothing signalled the semaphore, so it is still
        // pristine. Advancing here is the leak that shows up as a hang after enough
        // resizes, the next acquire waiting on a semaphore nothing will ever signal.
        handleSwapchainResult(result);

        return AcquiredImage{};
    }

    bool VulkanSwapchain::Present(const AcquiredImage &image) {
        VASSERT(image.Valid(), "Cannot present invalid swapchain image.");

        pContext->GraphicsQueue().AssertThread();

        VkFence fence = mVkPresentFences[image.Index];

        // The image could be acquired again, so its last present is done and this rarely waits. If the fence is still in use,
        // present without one.
        if (VK_NULL_HANDLE != fence && (VK_SUCCESS != vkWaitForFences(pContext->Device(), 1, &fence, VK_TRUE, kPresentTimeoutNs) ||
                                        VK_SUCCESS != vkResetFences(pContext->Device(), 1, &fence))) {
            fence = VK_NULL_HANDLE;
        }

        const VkSwapchainPresentFenceInfoKHR fenceInfo{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR,
            .pNext = VK_NULL_HANDLE,
            .swapchainCount = 1,
            .pFences = &fence,
        };

        const VkPresentInfoKHR presentInfo{
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .pNext = VK_NULL_HANDLE != fence ? &fenceInfo : VK_NULL_HANDLE,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &image.PresentSemaphore,
            .swapchainCount = 1,
            .pSwapchains = &mVkSwapchain,
            .pImageIndices = &image.Index,
            .pResults = VK_NULL_HANDLE,
        };

        const VkResult result = vkQueuePresentKHR(pContext->GraphicsQueue().Handle(), &presentInfo);

        // These still queue the present, so its semaphore is waited on and its fence is signalled.
        const bool queued = VK_SUCCESS == result || VK_SUBOPTIMAL_KHR == result || VK_ERROR_OUT_OF_DATE_KHR == result || VK_ERROR_SURFACE_LOST_KHR == result;

        // Nothing will signal this fence, so nothing may wait for it.
        if (!queued && VK_NULL_HANDLE != fence) {
            vkDestroyFence(pContext->Device(), fence, pContext->HostAllocator().Callbacks());
            mVkPresentFences[image.Index] = VK_NULL_HANDLE;
        }

        handleSwapchainResult(result);

        return VK_SUCCESS == result;
    }

    void VulkanSwapchain::Destroy() {
        if (nullptr == pContext || VK_NULL_HANDLE == pContext->Device()) {
            return;
        }

        pContext->WaitIdle();

        destroyPresentFences();
        destroyImageViews();

        if (VK_NULL_HANDLE != mVkSwapchain) {
            vkDestroySwapchainKHR(pContext->Device(), mVkSwapchain, pContext->HostAllocator().Callbacks());
        }

        destroySemaphores();

        mVkSwapchain = VK_NULL_HANDLE;
    }

    void VulkanSwapchain::handleSwapchainResult(VkResult result) {
        switch (result) {
            case VK_SUCCESS:
            case VK_SUBOPTIMAL_KHR:
            case VK_ERROR_OUT_OF_DATE_KHR:
            case VK_TIMEOUT:
            case VK_NOT_READY:
                return;
            case VK_ERROR_SURFACE_LOST_KHR:
                mSurfaceLost = true;
                break;
            case VK_ERROR_DEVICE_LOST:
                pContext->MarkDeviceLost();
                break;
            default:
                break; // The caller recreates the swapchain on the next frame.
        }

        VERROR("Vulkan Error Code: {}", std::to_underlying(result));
    }

    void VulkanSwapchain::destroyPresentFences() {
        for (const VkFence fence : mVkPresentFences) {
            if (VK_NULL_HANDLE == fence) {
                continue;
            }

            if (VK_TIMEOUT == vkWaitForFences(pContext->Device(), 1, &fence, VK_TRUE, kPresentTimeoutNs)) {
                VWARN("The window system still hasn't finished with a presented image. Destroying its swapchain anyway.");
            }

            vkDestroyFence(pContext->Device(), fence, pContext->HostAllocator().Callbacks());
        }

        mVkPresentFences.clear();
    }

    void VulkanSwapchain::destroyImageViews() {
        for (const VulkanImage &image : mVkSwapchainImages) {
            if (VK_NULL_HANDLE != image.ImageViewHandle) {
                vkDestroyImageView(pContext->Device(), image.ImageViewHandle, pContext->HostAllocator().Callbacks());
            }
        }

        mVkSwapchainImages.clear();
    }

    void VulkanSwapchain::destroySemaphores() {
        for (const VkSemaphore semaphore : mVkAcquireSemaphores) {
            if (VK_NULL_HANDLE != semaphore) {
                vkDestroySemaphore(pContext->Device(), semaphore, pContext->HostAllocator().Callbacks());
            }
        }

        for (const VkSemaphore semaphore : mVkPresentSemaphores) {
            if (VK_NULL_HANDLE != semaphore) {
                vkDestroySemaphore(pContext->Device(), semaphore, pContext->HostAllocator().Callbacks());
            }
        }

        mVkAcquireSemaphores.clear();
        mVkPresentSemaphores.clear();
    }

} // namespace Vulkyrie
