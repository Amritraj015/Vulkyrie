module;

#include "vulkyrie_macros.hpp"
#include "vulkan_macros.hpp"
#include <volk.h>

module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.rhi.barrier_types;
import vulkyrie.rhi.device_creation_info;

namespace Vulkyrie {

    namespace {

        inline constexpr PerDescriptorArray<VkDescriptorType> kDescriptorTypes{
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_SAMPLER,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        };

        // The setting that raises the size of each array, for the log.
        inline constexpr PerDescriptorArray<std::string_view> kSizeSettings{
            "MaxTextures",
            "MaxSamplers",
            "MaxStorageTextures",
        };

    } // namespace

    StatusCode VulkanDescriptorHeap::Initialize(const DeviceCreationInfo &info) {
        VASSERT(VK_NULL_HANDLE == mLayout, "The descriptor heap has already been initialized.");

        mThread = std::this_thread::get_id();
        const auto &capabilities = pContext->GetVulkanDeviceCapabilities().Descriptors;

        const PerDescriptorArray<u32> sizes = {
            std::max(1u, std::min(info.MaxTextures, capabilities.MaxBindlessTextures)),
            std::max(1u, std::min(info.MaxSamplers, capabilities.MaxBindlessSamplers)),
            std::max(1u, std::min(info.MaxStorageTextures, capabilities.MaxBindlessStorageImages)),
        };

        PerDescriptorArray<VkDescriptorSetLayoutBinding> bindings{};
        PerDescriptorArray<VkDescriptorPoolSize> poolSizes{};

        // Together, these flags allow a slot to be written while the set is bound and while the GPU is using other
        // slots. They also allow slots to stay empty as long as no shader reads them.
        const PerDescriptorArray<VkDescriptorBindingFlags> bindingFlags{
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
            VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
        };

        for (u32 i = 0; i < bindings.size(); ++i) {
            bindings[i].binding = i;
            bindings[i].descriptorType = kDescriptorTypes[i];
            bindings[i].descriptorCount = sizes[i];
            bindings[i].stageFlags = VK_SHADER_STAGE_ALL;

            poolSizes[i] = { .type = kDescriptorTypes[i], .descriptorCount = sizes[i] };
            mSlots[i] = DescriptorSlots(sizes[i]);
        }

        const VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .bindingCount = static_cast<u32>(bindingFlags.size()),
            .pBindingFlags = bindingFlags.data(),
        };

        const VkDescriptorSetLayoutCreateInfo layoutInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = &flagsInfo,
            .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
            .bindingCount = static_cast<u32>(bindings.size()),
            .pBindings = bindings.data(),
        };

        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateDescriptorSetLayout(pContext->Device(), &layoutInfo, pContext->HostAllocator().Callbacks(), &mLayout),
                                       StatusCode::FailedToCreateVulkanDescriptorSetLayout);

        VkDescriptorPoolCreateInfo poolInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
            .maxSets = 1,
            .poolSizeCount = static_cast<u32>(poolSizes.size()),
            .pPoolSizes = poolSizes.data(),
        };

        VE_VK_RETURN_STATUS_ON_FAILURE(vkCreateDescriptorPool(pContext->Device(), &poolInfo, pContext->HostAllocator().Callbacks(), &mPool),
                                       StatusCode::FailedToCreateVulkanDescriptorPool);

        VkDescriptorSetAllocateInfo setInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = VK_NULL_HANDLE,
            .descriptorPool = mPool,
            .descriptorSetCount = 1,
            .pSetLayouts = &mLayout,
        };

        VE_VK_RETURN_STATUS_ON_FAILURE(vkAllocateDescriptorSets(pContext->Device(), &setInfo, &mSet), StatusCode::FailedToAllocateVulkanDescriptorSet);

        pContext->SetDebugName("DescriptorSetLayout", VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, reinterpret_cast<u64>(mLayout));
        pContext->SetDebugName("DescriptorSetPool", VK_OBJECT_TYPE_DESCRIPTOR_POOL, reinterpret_cast<u64>(mPool));
        pContext->SetDebugName("DescriptorSet", VK_OBJECT_TYPE_DESCRIPTOR_SET, reinterpret_cast<u64>(mSet));

        return StatusCode::Successful;
    }

    void VulkanDescriptorHeap::Release() {
        // Vulkan ignores null handles here, which are left if `Initialize` failed.
        vkDestroyDescriptorPool(pContext->Device(), mPool, pContext->HostAllocator().Callbacks());
        vkDestroyDescriptorSetLayout(pContext->Device(), mLayout, pContext->HostAllocator().Callbacks());

        mSet = VK_NULL_HANDLE;
        mPool = VK_NULL_HANDLE;
        mLayout = VK_NULL_HANDLE;
    }

    u32 VulkanDescriptorHeap::AllocateTexture(VkImageView view) {
        return allocate(DescriptorArray::Textures,
                        {
                            .sampler = VK_NULL_HANDLE,
                            .imageView = view,
                            .imageLayout = ToVkImageLayout(ImageLayout::ShaderReadOnly),
                        });
    }

    u32 VulkanDescriptorHeap::AllocateSampler(VkSampler sampler) {
        return allocate(DescriptorArray::Samplers,
                        {
                            .sampler = sampler,
                            .imageView = VK_NULL_HANDLE,
                            .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                        });
    }

    u32 VulkanDescriptorHeap::AllocateStorageTexture(VkImageView view) {
        return allocate(DescriptorArray::StorageTextures,
                        {
                            .sampler = VK_NULL_HANDLE,
                            .imageView = view,
                            .imageLayout = ToVkImageLayout(ImageLayout::General),
                        });
    }

    void VulkanDescriptorHeap::FreeSampler(u32 slot) {
        free(DescriptorArray::Samplers, slot);
    }

    void VulkanDescriptorHeap::FreeTexture(u32 slot) {
        free(DescriptorArray::Textures, slot);
    }

    void VulkanDescriptorHeap::FreeStorageTexture(u32 slot) {
        free(DescriptorArray::StorageTextures, slot);
    }

    u32 VulkanDescriptorHeap::allocate(DescriptorArray array, const VkDescriptorImageInfo &imageInfo) {
        VASSERT(std::this_thread::get_id() == mThread, "Only the thread that created the descriptor heap may use it.");

        const auto index = static_cast<usize>(array);
        const u32 slot = mSlots[index].Allocate();

        if (kFallbackDescriptorSlot == slot) {
            if (std::exchange(mReportedFull[index], 1) != 1) {
                VERROR("The descriptor heap is full, so some objects are drawn with the fallback. Raise DeviceCreationInfo::{}", kSizeSettings[index]);
            }

            return slot;
        }

        const VkWriteDescriptorSet write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = VK_NULL_HANDLE,
            .dstSet = mSet,
            .dstBinding = static_cast<u32>(array),
            .dstArrayElement = slot,
            .descriptorCount = 1,
            .descriptorType = kDescriptorTypes[index],
            .pImageInfo = &imageInfo,
            .pBufferInfo = VK_NULL_HANDLE,
            .pTexelBufferView = VK_NULL_HANDLE,
        };

        vkUpdateDescriptorSets(pContext->Device(), 1, &write, 0, nullptr);

        return slot;
    }

    void VulkanDescriptorHeap::free(DescriptorArray array, u32 slot) {
        VASSERT(std::this_thread::get_id() == mThread, "Only the thread that created the descriptor heap may use it.");

        mSlots[static_cast<u32>(array)].Free(slot);
    }

} // namespace Vulkyrie
