module;

#include "vulkyrie_macros.hpp"

#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_swapchain;

import std;
import vulkyrie.rhi.constants;
import vulkyrie.rhi.formats;
import :internal.vulkan_types;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;

namespace Vulkyrie {

    class VulkanContext;

    /** @brief The window's backbuffers, and the acquire/present handshake around them.
     *
     * Owns the swapchain, one image view per backbuffer, and the semaphores that order acquire, rendering and present.
     * A frame is `Acquire` -> render -> `Present`; either end reports that the swapchain no longer matches the surface,
     * and the caller answers with `Recreate` at a frame boundary. Non-copyable, movable, and destroyed against the
     * `VulkanContext` it was built from, which must outlive it. */
    class VulkanSwapchain final {
    public:
        /** @brief One acquired backbuffer and the semaphores a frame must wait on and signal.
         * `Index` is `kInvalidRendererIndex` when the acquire failed; nothing else in the struct is then valid. */
        struct AcquiredImage final {
            /** @brief The backbuffer to render into, owned by the swapchain. */
            VulkanImage Image{};

            /** @brief Signalled once the image is safe to write; the frame's first submission must wait on it. */
            VkSemaphore AcquireSemaphore{ VK_NULL_HANDLE };

            /** @brief To be signalled by the frame's last submission and handed back to `Present`. */
            VkSemaphore PresentSemaphore{ VK_NULL_HANDLE };

            /** @brief Position in the swapchain, to be passed back to `Present`. */
            u32 Index{ kInvalidRendererIndex };

            /** @brief The swapchain still presents but no longer matches the surface; recreate at the next frame boundary. */
            bool SubOptimal{ false };

            /** @brief Returns a boolean value to indicate if the swapchain image was successfully acquired or not. */
            [[nodiscard]] VE_INLINE bool Valid() const noexcept {
                return kInvalidRendererIndex != Index;
            }

            /** @brief Makes a submit wait until the image is safe to write. For the frame's first submit.
             * @returns An entry for the submit's list of waits. */
            [[nodiscard]] VE_INLINE VulkanSemaphoreSubmit AcquireWait() const noexcept {
                return VulkanSemaphoreSubmit{ .Semaphore = AcquireSemaphore };
            }

            /** @brief Makes a submit signal that the image can be presented. For the frame's last submit.
             * @returns An entry for the submit's list of signals. */
            [[nodiscard]] VE_INLINE VulkanSemaphoreSubmit PresentSignal() const noexcept {
                return VulkanSemaphoreSubmit{ .Semaphore = PresentSemaphore };
            }
        };

        /** @brief Constructs an empty swapchain that owns nothing; only assignment from `Create` makes it usable. */
        VulkanSwapchain() = default;

        VE_DELETE_COPY(VulkanSwapchain);

        /** @brief Takes over every handle from `other`, leaving it empty and safe to destroy.
         * @param other The swapchain to move from. */
        VulkanSwapchain(VulkanSwapchain &&other) noexcept;

        /** @brief Destroys what this object holds, then takes over every handle from `other`.
         * @param other The swapchain to move from.
         * @returns This swapchain. */
        VulkanSwapchain &operator=(VulkanSwapchain &&other) noexcept;

        /** @brief Waits for the device to go idle, then destroys the swapchain, its views and its semaphores. */
        ~VulkanSwapchain();

        /** @brief Builds a swapchain for the surface owned by `context`.
         * @param context Owner of the device and surface; must outlive the swapchain.
         * @param extents Requested size, overridden by the surface whenever it reports one of its own.
         * @param vsync Whether to cap presentation to the display refresh rate.
         * @returns The swapchain, or the status code of the first step that failed. A window with no area gives an empty swapchain:
         * its size is {0, 0}, and `Acquire` returns an invalid image until `Recreate` succeeds. */
        [[nodiscard]] static std::expected<VulkanSwapchain, StatusCode> Create(VulkanContext *context, Extent2D extents, bool vsync);

        /** @brief Builds the swapchain, its views and its semaphores, replacing any it already holds.
         * Replacing waits for the device to go idle first, so this must not be called with a frame in flight. Failure
         * leaves the object destructible but unusable: `Acquire` returns an invalid image until a later call succeeds.
         * @param extents Requested size, overridden by the surface whenever it reports one of its own.
         * @param vsync Whether to cap presentation to the display refresh rate.
         * @returns `StatusCode::Successful`, or the status code of the first step that failed.
         * `InvalidSizeForVulkanSwapchain` means the surface has zero area and the caller should skip the frame; the
         * existing swapchain is untouched, and every accessor keeps describing it. */
        [[nodiscard]] StatusCode Recreate(Extent2D extents, bool vsync);

        /** @brief Extents of the swapchain images in pixels.
         * @returns The extents, {0, 0} before the first successful `Recreate`. */
        [[nodiscard]] VE_INLINE Extent2D GetExtents() const noexcept {
            return mSwapchainExtents;
        }

        /** @brief Format the backbuffers were created with.
         * @returns The format, `Format::Undefined` before the first successful `Recreate`. */
        [[nodiscard]] VE_INLINE Format ImageFormat() const noexcept {
            return mFormat;
        }

        /** @brief Number of backbuffers the driver handed out.
         * @returns The image count, 0 before the first successful `Recreate`. */
        [[nodiscard]] VE_INLINE u32 ImageCount() const noexcept {
            return static_cast<u32>(mVkSwapchainImages.size());
        }

        /** @brief Returns `true` if V-Sync is enabled else `false`.
         * @returns `true` if V-Sync is enabled else `false`.
         */
        [[nodiscard]] VE_INLINE bool VSync() const noexcept {
            return mVSync;
        }

        /** @brief Acquires the next backbuffer to render into.
         * @param timeoutNs How long to block for an available image.
         * @returns The acquired image, or one with `Index == kInvalidRendererIndex` when the caller must skip the frame and recreate. */
        [[nodiscard]] AcquiredImage Acquire(u64 timeoutNs = std::numeric_limits<u64>::max());

        /** @brief Queues an acquired backbuffer for presentation. Only call it from the thread that created the queues.
         * @param image The acquired swapchain image.
         * @returns False when the swapchain needs recreating, which a presented-but-outdated frame also reports. */
        [[nodiscard]] bool Present(const AcquiredImage &image);

        /** @brief Waits for the device to go idle, then releases everything this object owns. */
        void Destroy();

    private:
        /** @brief Records the owners an empty swapchain needs before `Recreate` can build against them.
         * @param context Owner of the device and surface.
         */
        VulkanSwapchain(VulkanContext *context);

        /** @brief The backbuffers and the view each one is rendered through. The images belong to the driver, the views to this class. */
        RendererVector<VulkanImage> mVkSwapchainImages;

        /** @brief Handed out in turn on `mSemaphoreCursor`, one deeper than the image count. */
        RendererVector<VkSemaphore> mVkAcquireSemaphores;

        /** @brief Indexed by image index, because a present may still be pending on any image. */
        RendererVector<VkSemaphore> mVkPresentSemaphores;

        /** @brief Indexed by image index. Each is signalled once the image's last present is finished with its semaphore and the
         * swapchain. Null where the device has no present fences. */
        RendererVector<VkFence> mVkPresentFences;

        /** @brief Owner of the device and surface. Null marks a moved-from object, which destroys nothing. */
        VulkanContext *pContext{ nullptr };

        /** @brief The swapchain itself, null until the first successful `Recreate`. */
        VkSwapchainKHR mVkSwapchain{ VK_NULL_HANDLE };

        /** @brief Extents (width and height) the backbuffers were built with, which the surface may have chosen instead of the caller. */
        Extent2D mSwapchainExtents{};

        /** @brief Next acquire semaphore to hand out, advanced only when an acquire actually signalled one. */
        u32 mSemaphoreCursor{ 0 };

        /** @brief Format the backbuffers were created with. */
        Format mFormat{ Format::Undefined };

        /** @brief Whether presentation is capped to the display refresh rate. */
        bool mVSync{ false };

        /** @brief Whether the surface was lost, so that `Recreate` must replace it first. */
        bool mSurfaceLost{ false };

        /** @brief Notes a lost surface or a lost device, and logs every error. Only a lost device stops rendering: after any other
         * error, the caller recreates the swapchain.
         * @param result What acquiring, presenting, querying the surface or creating the swapchain returned. */
        void handleSwapchainResult(VkResult result);

        /** @brief Waits until the window system has finished with every present, then destroys their fences. Call it before destroying
         * the swapchain, because an idle device can still be presenting. */
        void destroyPresentFences();

        /** @brief Destroys the backbuffer views and empties `mVkSwapchainImages`. The device must be idle first. */
        void destroyImageViews();

        /** @brief Destroys both semaphore sets and empties them. The device must be idle and the swapchain destroyed first, because
         * without present fences only that ends its use of them. */
        void destroySemaphores();
    };

} // namespace Vulkyrie
