module;

#include "vulkyrie_macros.hpp"
#include <volk.h>

export module vulkyrie.vulkan.vulkan_renderer:internal.vulkan_descriptor_heap;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;
import vulkyrie.core.status_codes;
import vulkyrie.rhi.device_creation_info;

import :internal.vulkan_types;

namespace Vulkyrie {

    class VulkanContext;

    /** @brief The slot in every array of the heap that is reserved for the fallback. It is never given to anything
     * else. */
    inline constexpr u32 kFallbackDescriptorSlot = 0;

    /** @brief The arrays of the heap. The values are the binding numbers that the shaders use. */
    enum class DescriptorArray : u8 {
        Textures = 0,
        Samplers = 1,
        StorageTextures = 2,
        Count = 3,
    };

    /** @brief One value for each array of the heap, indexed by `DescriptorArray`. */
    template <typename T> using PerDescriptorArray = std::array<T, static_cast<usize>(DescriptorArray::Count)>;

    /** @brief Assigns the slots of one array. It doesn't use the GPU.
     *
     * It isn't thread-safe. Its memory is reserved once, so assigning and freeing a slot never allocate. */
    class DescriptorSlots final {
    public:
        /** @brief Creates an array without free slots. */
        DescriptorSlots() = default;

        /** @brief Creates an array in which every slot except the fallback is free.
         * @param capacity The number of slots, including the fallback. */
        explicit DescriptorSlots(u32 capacity)
            : mCapacity(capacity) {
            mFreed.reserve(capacity);
        }

        /** @brief Assigns a free slot. The slot that was freed last is used first.
         * @returns The slot, or `kFallbackDescriptorSlot` if every slot is in use. */
        [[nodiscard]] VE_INLINE u32 Allocate() {
            if (!mFreed.empty()) {
                const u32 slot = mFreed.back();
                mFreed.pop_back();

                return slot;
            }

            return mFirstUnused < mCapacity ? mFirstUnused++ : kFallbackDescriptorSlot;
        }

        /** @brief Makes a slot available again.
         * @param slot A slot from `Allocate`, which must be freed only once. The fallback slot is ignored, because
         * everything that was created while the array was full has it. */
        VE_INLINE void Free(u32 slot) {
            if (kFallbackDescriptorSlot == slot) {
                return;
            }

            VASSERT(slot < mFirstUnused, "Descriptor slot {} was never assigned.", slot);
            VASSERT(mFreed.size() + 1 < mFirstUnused, "More descriptor slots were freed than assigned. The last one is {}.", slot);

            mFreed.push_back(slot);
        }

    private:
        /** @brief The slots that were used before and are free again. */
        RendererVector<u32> mFreed;

        /** @brief The number of slots, including the fallback. */
        u32 mCapacity{ 0 };

        /** @brief The first slot that was never assigned. Every slot after it is free too. */
        u32 mFirstUnused{ kFallbackDescriptorSlot + 1 };
    };

    /** @brief The descriptor set through which shaders access all textures and samplers by index. Shaders access buffers
     * by address, so the heap doesn't contain any.
     *
     * Only the thread that called `Initialize` may use it. A slot may be assigned while the GPU is still working on
     * earlier frames. It may only be freed once the GPU has finished every frame that uses it. */
    class VulkanDescriptorHeap final {
    public:
        /** @brief Creates a heap without a descriptor set.
         * @param context The context that owns the device. It must outlive the heap. */
        explicit VulkanDescriptorHeap(VulkanContext *context)
            : pContext(context) {
        }

        VE_DELETE_MOVE_AND_COPY(VulkanDescriptorHeap);

        /** @brief Creates the descriptor set. The device must exist already. Call `Release` before calling this again.
         * @param info The settings, which contain the size of each array. The GPU's limits can make them smaller.
         * @returns `Successful`, `FailedToCreateVulkanDescriptorSetLayout`, `FailedToCreateVulkanDescriptorPool` or
         * `FailedToAllocateVulkanDescriptorSet`. */
        [[nodiscard]] StatusCode Initialize(const DeviceCreationInfo &info);

        /** @brief Destroys the descriptor set. The GPU must be finished with it, and the device must still exist. It also
         * destroys what a failed `Initialize` left. */
        void Release();

        /** @brief Makes a texture available to shaders.
         * @param view The view that shaders sample. The image must be in `ImageLayout::ShaderReadOnly` when they do.
         * @returns The slot of the texture, or `kFallbackDescriptorSlot` if there is no free slot. */
        [[nodiscard]] u32 AllocateTexture(VkImageView view);

        /** @brief Makes a sampler available to shaders.
         * @param sampler The sampler.
         * @returns The slot of the sampler, or `kFallbackDescriptorSlot` if there is no free slot. */
        [[nodiscard]] u32 AllocateSampler(VkSampler sampler);

        /** @brief Makes a texture available to shaders that write it or read single pixels.
         * @param view The view that shaders access. They only reach its first mip, so each mip that is written needs its
         * own view. The image must be in `ImageLayout::General` when they do.
         * @returns The slot of the texture, or `kFallbackDescriptorSlot` if there is no free slot. */
        [[nodiscard]] u32 AllocateStorageTexture(VkImageView view);

        /** @brief Frees the slot of a sampler.
         * @param slot A slot from `AllocateSampler`. */
        void FreeSampler(u32 slot);

        /** @brief Frees the slot of a texture.
         * @param slot A slot from `AllocateTexture`. */
        void FreeTexture(u32 slot);

        /** @brief Frees the slot of a storage texture.
         * @param slot A slot from `AllocateStorageTexture`. */
        void FreeStorageTexture(u32 slot);

        /** @brief Returns the layout of the descriptor set, which every pipeline layout needs. */
        [[nodiscard]] VE_INLINE VkDescriptorSetLayout Layout() const noexcept {
            return mLayout;
        }

    private:
        /** @brief The context that owns the device. */
        VulkanContext *pContext{ nullptr };

        /** @brief Returned by `Layout`. */
        VkDescriptorSetLayout mLayout{ VK_NULL_HANDLE };

        /** @brief The pool that contains only `mSet`. */
        VkDescriptorPool mPool{ VK_NULL_HANDLE };

        /** @brief The descriptor set. It is freed together with its pool. */
        VkDescriptorSet mSet{ VK_NULL_HANDLE };

        /** @brief The slots of each array. */
        PerDescriptorArray<DescriptorSlots> mSlots{};

        /** @brief 1 for each array that the log already reported as full. */
        PerDescriptorArray<u8> mReportedFull{};

        /** @brief The thread that called `Initialize`. */
        std::thread::id mThread;

        /** @brief Assigns a slot and writes its descriptor.
         * @param array The array to use.
         * @param imageInfo What the descriptor refers to.
         * @returns The slot, or `kFallbackDescriptorSlot` if there is no free slot. Nothing is written then. */
        [[nodiscard]] u32 allocate(DescriptorArray array, const VkDescriptorImageInfo &imageInfo);

        /** @brief Frees a slot.
         * @param array The array that contains the slot.
         * @param slot The slot to free. */
        void free(DescriptorArray array, u32 slot);
    };

} // namespace Vulkyrie
