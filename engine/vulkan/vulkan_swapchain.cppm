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

    /** @brief The images of the window, and the functions to acquire and present them.
     *
     * It owns the swapchain, one view per image, and the semaphores that put acquiring, rendering and presenting in
     * order. Each frame calls `Acquire`, renders, and calls `Present`. Both functions report if the swapchain doesn't
     * match the surface anymore. The caller must then call `Recreate` between two frames.
     *
     * A swapchain can be moved but not copied. The `VulkanContext` that it was created with must outlive it. */
    class VulkanSwapchain final {
    public:
        /** @brief An acquired image, and the semaphores that the frame must wait for and signal. If acquiring failed,
         * `Index` is `kInvalidRendererIndex` and all other members are invalid. */
        struct AcquiredImage final {
            /** @brief The image to render into, which the swapchain owns. */
            VulkanImage Image{};

            /** @brief Signaled once the image may be written to. The first submit of the frame must wait for it. */
            VkSemaphore AcquireSemaphore{ VK_NULL_HANDLE };

            /** @brief The last submit of the frame must signal this. `Present` waits for it. */
            VkSemaphore PresentSemaphore{ VK_NULL_HANDLE };

            /** @brief The index of the image in the swapchain, which `Present` needs. */
            u32 Index{ kInvalidRendererIndex };

            /** @brief Whether the swapchain doesn't match the surface exactly anymore. It can still present, but should
             * be recreated before the next frame. */
            bool SubOptimal{ false };

            /** @brief Returns whether the image was acquired successfully. */
            [[nodiscard]] VE_INLINE bool Valid() const noexcept {
                return kInvalidRendererIndex != Index;
            }

            /** @brief Makes a submit wait until the image may be written to. Use it for the first submit of the frame.
             * @returns An element for the list of waits of the submit. */
            [[nodiscard]] VE_INLINE VulkanSemaphoreSubmit AcquireWait() const noexcept {
                return VulkanSemaphoreSubmit{ .Semaphore = AcquireSemaphore };
            }

            /** @brief Makes a submit signal that the image can be presented. Use it for the last submit of the frame.
             * @returns An element for the list of signals of the submit. */
            [[nodiscard]] VE_INLINE VulkanSemaphoreSubmit PresentSignal() const noexcept {
                return VulkanSemaphoreSubmit{ .Semaphore = PresentSemaphore };
            }
        };

        /** @brief Creates an empty swapchain. It can't be used until the result of `Create` is assigned to it. */
        VulkanSwapchain() = default;

        VE_DELETE_COPY(VulkanSwapchain);

        /** @brief Takes over everything from `other`, which is empty afterwards.
         * @param other The swapchain to move from. */
        VulkanSwapchain(VulkanSwapchain &&other) noexcept;

        /** @brief Destroys the current swapchain, and then takes over everything from `other`.
         * @param other The swapchain to move from.
         * @returns This swapchain. */
        VulkanSwapchain &operator=(VulkanSwapchain &&other) noexcept;

        /** @brief Waits until the device is idle, then destroys the swapchain, its views and its semaphores. */
        ~VulkanSwapchain();

        /** @brief Creates a swapchain for the surface of `context`.
         * @param context The context that owns the device and the surface. It must outlive the swapchain.
         * @param extents The requested size. If the surface reports a size, that one is used instead.
         * @param vsync Whether to limit presenting to the refresh rate of the display.
         * @returns The swapchain, or the status code of the first step that failed. If the window has no area, the
         * swapchain is empty. Its size is then {0, 0}, and `Acquire` returns an invalid image until `Recreate` has
         * succeeded. */
        [[nodiscard]] static std::expected<VulkanSwapchain, StatusCode> Create(VulkanContext *context, Extent2D extents, bool vsync);

        /** @brief Creates the swapchain, its views and its semaphores, and replaces the existing ones. This waits until
         * the device is idle, so don't call it while a frame is being recorded. After a failure, `Acquire` returns an
         * invalid image until a later call succeeds.
         * @param extents The requested size. If the surface reports a size, that one is used instead.
         * @param vsync Whether to limit presenting to the refresh rate of the display.
         * @returns `StatusCode::Successful`, or the status code of the first step that failed.
         * `InvalidSizeForVulkanSwapchain` means that the surface has no area and the caller should skip the frame. In
         * that case, the existing swapchain stays unchanged. */
        [[nodiscard]] StatusCode Recreate(Extent2D extents, bool vsync);

        /** @brief Returns the size of the images in pixels.
         * @returns The size. It is {0, 0} before `Recreate` has succeeded for the first time. */
        [[nodiscard]] VE_INLINE Extent2D GetExtents() const noexcept {
            return mSwapchainExtents;
        }

        /** @brief Returns the format of the images.
         * @returns The format. It is `Format::Undefined` before `Recreate` has succeeded for the first time. */
        [[nodiscard]] VE_INLINE Format ImageFormat() const noexcept {
            return mFormat;
        }

        /** @brief Returns the number of images that the driver has created.
         * @returns The number. It is 0 before `Recreate` has succeeded for the first time. */
        [[nodiscard]] VE_INLINE u32 ImageCount() const noexcept {
            return static_cast<u32>(mVkSwapchainImages.size());
        }

        /** @brief Returns `true` if V-Sync is enabled else `false`.
         * @returns `true` if V-Sync is enabled else `false`.
         */
        [[nodiscard]] VE_INLINE bool VSync() const noexcept {
            return mVSync;
        }

        /** @brief Acquires the next image to render into.
         * @param timeoutNs How long to wait for an available image, in nanoseconds.
         * @returns The acquired image. If its `Index` is `kInvalidRendererIndex`, the caller must skip the frame and
         * recreate the swapchain. */
        [[nodiscard]] AcquiredImage Acquire(u64 timeoutNs = std::numeric_limits<u64>::max());

        /** @brief Presents an acquired image. Only the thread that created the queues may call it.
         * @param image The acquired image.
         * @returns False if the swapchain must be recreated. The image may still have been presented in that case. */
        [[nodiscard]] bool Present(const AcquiredImage &image);

        /** @brief Waits until the device is idle, and then destroys everything that this object owns. */
        void Destroy();

    private:
        /** @brief Creates an empty swapchain that `Recreate` can fill.
         * @param context The context that owns the device and the surface.
         */
        VulkanSwapchain(VulkanContext *context);

        /** @brief The images and their views. The driver owns the images, and this class owns the views. */
        RendererVector<VulkanImage> mVkSwapchainImages;

        /** @brief The semaphores for acquiring, which are used in turn. There is one more of them than there are
         * images. */
        RendererVector<VkSemaphore> mVkAcquireSemaphores;

        /** @brief The semaphores for presenting, indexed by image, because a present may still be pending for any
         * image. */
        RendererVector<VkSemaphore> mVkPresentSemaphores;

        /** @brief One fence for each image, indexed by image. A fence is signaled once the last present of its image
         * doesn't use its semaphore and the swapchain anymore. It is null if the device doesn't support present fences.
         */
        RendererVector<VkFence> mVkPresentFences;

        /** @brief The context that owns the device and the surface. It is null after this object was moved from, which
         * then destroys nothing. */
        VulkanContext *pContext{ nullptr };

        /** @brief The Vulkan swapchain. It is null before `Recreate` has succeeded for the first time. */
        VkSwapchainKHR mVkSwapchain{ VK_NULL_HANDLE };

        /** @brief The size of the images. The surface may have chosen a different size than the caller. */
        Extent2D mSwapchainExtents{};

        /** @brief The index of the next acquire semaphore. It only advances after an acquire has signaled the current
         * one. */
        u32 mSemaphoreCursor{ 0 };

        /** @brief The format of the images. */
        Format mFormat{ Format::Undefined };

        /** @brief Whether presenting is limited to the refresh rate of the display. */
        bool mVSync{ false };

        /** @brief Whether the surface was lost. `Recreate` must then replace it first. */
        bool mSurfaceLost{ false };

        /** @brief Checks a result, remembers whether the surface or the device was lost, and logs every error. Only a
         * lost device stops rendering. After any other error, the caller recreates the swapchain.
         * @param result The result of acquiring, presenting, querying the surface or creating the swapchain. */
        void handleSwapchainResult(VkResult result);

        /** @brief Waits until the window system has finished every present, and then destroys the fences. Call this
         * before the swapchain is destroyed, because the window system may still be presenting even if the device is
         * idle. */
        void destroyPresentFences();

        /** @brief Destroys the image views and empties `mVkSwapchainImages`. The device must be idle. */
        void destroyImageViews();

        /** @brief Destroys all semaphores. The device must be idle, and the swapchain must already be destroyed.
         * Without present fences, only destroying the swapchain guarantees that it doesn't use the semaphores anymore.
         */
        void destroySemaphores();
    };

} // namespace Vulkyrie
