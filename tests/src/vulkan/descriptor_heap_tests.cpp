module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.jobs.jobs_test_support;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.name_recorder;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.jobs.job_system;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.common.deletion_queue;
import vulkyrie.rhi.constants;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.resource_types;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::NameRecorder;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    [[nodiscard]] DeviceCreationInfo headlessInfo() {
        DeviceCreationInfo info = MakeTestDeviceInfo();
        info.Headless = true;
        info.ValidationSettings.Enabled = true;
        return info;
    }

    /** @brief A device without a window. Skips the test on a machine that can't create one. */
    class HeapTestDevice final {
    public:
        explicit HeapTestDevice(const DeviceCreationInfo &info = headlessInfo())
            : mContext(info) {
            const StatusCode status = mContext.Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);
        }

        VE_DELETE_MOVE_AND_COPY(HeapTestDevice);

        ~HeapTestDevice() {
            CHECK(mContext.ValidationErrorCount() == 0);
        }

        [[nodiscard]] VulkanContext &Context() {
            return mContext;
        }

    private:
        VulkanContext mContext;
    };

    /** @brief What the driver was asked to write into the descriptor set. */
    struct RecordedWrite final {
        u32 Binding;
        u32 Slot;
        VkDescriptorType Type;
        VkDescriptorImageInfo Image;
    };

    /** @brief Passes descriptor writes to the driver and records them. */
    struct WriteRecorder final {
        static inline PFN_vkUpdateDescriptorSets sDriver{ nullptr };
        static inline std::vector<RecordedWrite> sWrites{};

        static VKAPI_ATTR void VKAPI_CALL
        Update(VkDevice device, u32 writeCount, const VkWriteDescriptorSet *writes, u32 copyCount, const VkCopyDescriptorSet *copies) {
            for (u32 i = 0; i < writeCount; ++i) {
                CHECK(writes[i].descriptorCount == 1);
                sWrites.push_back({ writes[i].dstBinding, writes[i].dstArrayElement, writes[i].descriptorType, *writes[i].pImageInfo });
            }

            sDriver(device, writeCount, writes, copyCount, copies);
        }
    };

    /** @brief The bindings of the last descriptor set layout that was created. */
    struct LayoutRecorder final {
        static inline PFN_vkCreateDescriptorSetLayout sDriver{ nullptr };
        static inline std::vector<VkDescriptorSetLayoutBinding> sBindings{};
        static inline std::vector<VkDescriptorBindingFlags> sFlags{};

        static VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice device,
                                                     const VkDescriptorSetLayoutCreateInfo *info,
                                                     const VkAllocationCallbacks *allocator,
                                                     VkDescriptorSetLayout *layout) {
            const auto *flags = static_cast<const VkDescriptorSetLayoutBindingFlagsCreateInfo *>(info->pNext);
            sBindings.assign(info->pBindings, info->pBindings + info->bindingCount);
            sFlags.assign(flags->pBindingFlags, flags->pBindingFlags + flags->bindingCount);

            return sDriver(device, info, allocator, layout);
        }
    };

    /** @brief Records the bindings and then fails, so that the driver never creates a set of this size. */
    VKAPI_ATTR VkResult VKAPI_CALL failingCreateLayout(VkDevice,
                                                       const VkDescriptorSetLayoutCreateInfo *info,
                                                       const VkAllocationCallbacks *,
                                                       VkDescriptorSetLayout *) {
        LayoutRecorder::sBindings.assign(info->pBindings, info->pBindings + info->bindingCount);

        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingCreatePool(VkDevice, const VkDescriptorPoolCreateInfo *, const VkAllocationCallbacks *, VkDescriptorPool *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingAllocateSets(VkDevice, const VkDescriptorSetAllocateInfo *, VkDescriptorSet *) {
        return VK_ERROR_OUT_OF_POOL_MEMORY;
    }

    [[nodiscard]] VulkanImage createImage(VulkanContext &context) {
        const auto image = context.CreateImage(
            "HeapTestImage",
            TextureDescriptor{ .Extents = Extent3D{ 4, 4, 1 }, .Format = Format::RGBA8Unorm, .Usage = TextureUsage::Sampled | TextureUsage::Storage });
        REQUIRE(image.has_value());
        return *image;
    }

    /** @brief Returns the smallest image with this usage. */
    [[nodiscard]] TextureDescriptor describe(TextureUsage usage) {
        return { .Extents = Extent3D{ 4, 4, 1 }, .Format = Format::RGBA8Unorm, .Usage = usage };
    }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// DescriptorSlots
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("DescriptorSlots - assigns every slot once, and never the fallback", "[vulkan][descriptorheap]") {
    DescriptorSlots slots(5);

    CHECK(slots.Allocate() == 1);
    CHECK(slots.Allocate() == 2);
    CHECK(slots.Allocate() == 3);
    CHECK(slots.Allocate() == 4);
    CHECK(slots.Allocate() == kFallbackDescriptorSlot);
    CHECK(slots.Allocate() == kFallbackDescriptorSlot);
}

TEST_CASE("DescriptorSlots - uses the slot that was freed last first", "[vulkan][descriptorheap]") {
    DescriptorSlots slots(8);
    for (u32 expected = 1; expected <= 4; ++expected) REQUIRE(slots.Allocate() == expected);

    slots.Free(2);
    slots.Free(4);

    CHECK(slots.Allocate() == 4);
    CHECK(slots.Allocate() == 2);
    CHECK(slots.Allocate() == 5);
}

TEST_CASE("DescriptorSlots - a full array has room again after a slot is freed", "[vulkan][descriptorheap]") {
    DescriptorSlots slots(3);
    REQUIRE(slots.Allocate() == 1);
    REQUIRE(slots.Allocate() == 2);
    REQUIRE(slots.Allocate() == kFallbackDescriptorSlot);

    slots.Free(1);

    CHECK(slots.Allocate() == 1);
    CHECK(slots.Allocate() == kFallbackDescriptorSlot);
}

TEST_CASE("DescriptorSlots - freeing the fallback never makes it available", "[vulkan][descriptorheap]") {
    DescriptorSlots slots(2);
    REQUIRE(slots.Allocate() == 1);
    const u32 full = slots.Allocate();
    REQUIRE(full == kFallbackDescriptorSlot);

    slots.Free(full);
    slots.Free(1);

    CHECK(slots.Allocate() == 1);
    CHECK(slots.Allocate() == kFallbackDescriptorSlot);
}

TEST_CASE("DescriptorSlots - an array without room only returns the fallback", "[vulkan][descriptorheap]") {
    const u32 capacity = GENERATE(0u, 1u);
    DescriptorSlots slots(capacity);
    CHECK(slots.Allocate() == kFallbackDescriptorSlot);

    DescriptorSlots empty;
    CHECK(empty.Allocate() == kFallbackDescriptorSlot);
}

TEST_CASE("DescriptorSlots - assigning and freeing never allocate memory", "[vulkan][descriptorheap]") {
    constexpr u32 kCapacity = 1000;
    DescriptorSlots slots(kCapacity);
    const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);

    for (u32 round = 0; round < 3; ++round) {
        for (u32 i = 1; i < kCapacity; ++i) REQUIRE(slots.Allocate() != kFallbackDescriptorSlot);
        for (u32 i = 1; i < kCapacity; ++i) slots.Free(i);
    }

    REQUIRE(MemoryTracker::TotalAllocated(MemoryTag::Rendering) == before);
}

TEST_CASE("DescriptorSlots - two objects never share a slot", "[vulkan][descriptorheap]") {
    constexpr u32 kCapacity = 64;
    DescriptorSlots slots(kCapacity);
    std::vector<u32> used;
    std::minstd_rand random{ 1234 };

    for (u32 step = 0; step < 10'000; ++step) {
        if (used.empty() || 0 != random() % 2) {
            const u32 slot = slots.Allocate();

            if (kCapacity - 1 == used.size()) {
                REQUIRE(slot == kFallbackDescriptorSlot);
                continue;
            }

            REQUIRE(slot > kFallbackDescriptorSlot);
            REQUIRE(slot < kCapacity);
            REQUIRE_FALSE(std::ranges::contains(used, slot));
            used.push_back(slot);
        } else {
            const auto freed = used.begin() + static_cast<std::ptrdiff_t>(random() % used.size());
            slots.Free(*freed);
            used.erase(freed);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// VulkanDescriptorHeap
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("VulkanDescriptorHeap - creates the three arrays that the shaders expect", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanDescriptorHeap heap{ &device.Context() };

    LayoutRecorder::sDriver = vkCreateDescriptorSetLayout;
    {
        const FunctionOverride create(vkCreateDescriptorSetLayout, &LayoutRecorder::Create);
        REQUIRE(heap.Initialize(DeviceCreationInfo{ .MaxTextures = 10, .MaxStorageTextures = 20, .MaxSamplers = 30 }) == StatusCode::Successful);
    }

    CHECK((VK_NULL_HANDLE != heap.Layout()));
    heap.Release();
    CHECK((VK_NULL_HANDLE == heap.Layout()));

    constexpr VkDescriptorBindingFlags kFlags =
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    CHECK(LayoutRecorder::sFlags == std::vector<VkDescriptorBindingFlags>(3, kFlags));

    const std::array types{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
    const std::array counts{ 10u, 30u, 20u };
    REQUIRE(LayoutRecorder::sBindings.size() == types.size());

    for (u32 i = 0; i < types.size(); ++i) {
        CAPTURE(i);
        CHECK(LayoutRecorder::sBindings[i].binding == i);
        CHECK(LayoutRecorder::sBindings[i].descriptorType == types[i]);
        CHECK(LayoutRecorder::sBindings[i].descriptorCount == counts[i]);
        CHECK(LayoutRecorder::sBindings[i].stageFlags == VK_SHADER_STAGE_ALL);
    }
}

TEST_CASE("VulkanDescriptorHeap - the GPU's limits and the fallback bound the size of each array", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    VulkanDescriptorHeap heap{ &context };
    const auto &limits = context.GetVulkanDeviceCapabilities().Descriptors;

    DeviceCreationInfo info{};
    std::array<u32, 3> expected{};

    SECTION("the settings are above the limits") {
        constexpr u32 kMaximum = std::numeric_limits<u32>::max();
        info.MaxTextures = kMaximum;
        info.MaxSamplers = kMaximum;
        info.MaxStorageTextures = kMaximum;
        expected = { limits.MaxBindlessTextures, limits.MaxBindlessSamplers, limits.MaxBindlessStorageImages };
    }

    SECTION("the settings are zero") {
        info.MaxTextures = 0;
        info.MaxSamplers = 0;
        info.MaxStorageTextures = 0;
        expected = { 1, 1, 1 };
    }

    {
        const FunctionOverride create(vkCreateDescriptorSetLayout, &failingCreateLayout);
        REQUIRE(heap.Initialize(info) == StatusCode::FailedToCreateVulkanDescriptorSetLayout);
    }

    REQUIRE(LayoutRecorder::sBindings.size() == expected.size());

    for (usize i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        CHECK(LayoutRecorder::sBindings[i].descriptorCount == expected[i]);
    }

    heap.Release();
}

TEST_CASE("VulkanDescriptorHeap - names everything it creates", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    const NameRecorder names;
    VulkanDescriptorHeap heap{ &context };
    REQUIRE(heap.Initialize(DeviceCreationInfo{}) == StatusCode::Successful);

    CHECK(names.Contains({ VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, reinterpret_cast<u64>(heap.Layout()), "DescriptorSetLayout" }));
    CHECK(names.ContainsType(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
    CHECK(names.ContainsType(VK_OBJECT_TYPE_DESCRIPTOR_SET));

    heap.Release();
}

TEST_CASE("VulkanDescriptorHeap - can be initialized again after it was released", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    const VulkanImage image = createImage(context);
    VulkanDescriptorHeap heap{ &context };

    REQUIRE(heap.Initialize(DeviceCreationInfo{}) == StatusCode::Successful);
    CHECK(heap.AllocateTexture(image.ImageViewHandle) == 1);
    heap.Release();

    REQUIRE(heap.Initialize(DeviceCreationInfo{}) == StatusCode::Successful);
    CHECK((VK_NULL_HANDLE != heap.Layout()));
    CHECK(heap.AllocateTexture(image.ImageViewHandle) == 1);

    heap.Release();
    context.DestroyImage(image);
}

TEST_CASE("VulkanDescriptorHeap - writes each object into its own array", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    const VulkanImage image = createImage(context);
    const auto sampler = context.CreateSampler("HeapTestSampler", SamplerDescriptor{});
    REQUIRE(sampler.has_value());

    VulkanDescriptorHeap heap{ &context };
    REQUIRE(heap.Initialize(DeviceCreationInfo{}) == StatusCode::Successful);

    WriteRecorder::sWrites.clear();
    WriteRecorder::sDriver = vkUpdateDescriptorSets;
    {
        const FunctionOverride update(vkUpdateDescriptorSets, &WriteRecorder::Update);

        CHECK(heap.AllocateTexture(image.ImageViewHandle) == 1);
        CHECK(heap.AllocateTexture(image.ImageViewHandle) == 2);
        CHECK(heap.AllocateSampler(sampler->SamplerHandle) == 1);
        CHECK(heap.AllocateStorageTexture(image.ImageViewHandle) == 1);

        // Each array has its own slots, so freeing a texture doesn't affect the others.
        heap.FreeTexture(1);
        CHECK(heap.AllocateSampler(sampler->SamplerHandle) == 2);
        CHECK(heap.AllocateStorageTexture(image.ImageViewHandle) == 2);
        CHECK(heap.AllocateTexture(image.ImageViewHandle) == 1);

        heap.FreeSampler(1);
        heap.FreeStorageTexture(2);
        CHECK(heap.AllocateSampler(sampler->SamplerHandle) == 1);
        CHECK(heap.AllocateStorageTexture(image.ImageViewHandle) == 2);
    }

    struct Expected final {
        u32 Binding;
        u32 Slot;
    };

    const std::array<Expected, 9> expected{ { { 0, 1 }, { 0, 2 }, { 1, 1 }, { 2, 1 }, { 1, 2 }, { 2, 2 }, { 0, 1 }, { 1, 1 }, { 2, 2 } } };
    REQUIRE(WriteRecorder::sWrites.size() == expected.size());

    for (usize i = 0; i < expected.size(); ++i) {
        CAPTURE(i);
        const RecordedWrite &write = WriteRecorder::sWrites[i];
        CHECK(write.Binding == expected[i].Binding);
        CHECK(write.Slot == expected[i].Slot);

        switch (write.Binding) {
            case 0:
                CHECK(write.Type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
                CHECK((write.Image.imageView == image.ImageViewHandle));
                CHECK(write.Image.imageLayout == VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL);
                break;
            case 1:
                CHECK(write.Type == VK_DESCRIPTOR_TYPE_SAMPLER);
                CHECK((write.Image.sampler == sampler->SamplerHandle));
                break;
            default:
                CHECK(write.Type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
                CHECK((write.Image.imageView == image.ImageViewHandle));
                CHECK(write.Image.imageLayout == VK_IMAGE_LAYOUT_GENERAL);
                break;
        }
    }

    heap.Release();
    context.DestroySampler(*sampler);
    context.DestroyImage(image);
}

TEST_CASE("VulkanDescriptorHeap - a full array returns the fallback and writes nothing", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    const VulkanImage image = createImage(context);

    VulkanDescriptorHeap heap{ &context };
    REQUIRE(heap.Initialize(DeviceCreationInfo{ .MaxTextures = 2 }) == StatusCode::Successful);

    WriteRecorder::sWrites.clear();
    WriteRecorder::sDriver = vkUpdateDescriptorSets;
    {
        const FunctionOverride update(vkUpdateDescriptorSets, &WriteRecorder::Update);

        CHECK(heap.AllocateTexture(image.ImageViewHandle) == 1);
        CHECK(heap.AllocateTexture(image.ImageViewHandle) == kFallbackDescriptorSlot);
        heap.FreeTexture(kFallbackDescriptorSlot);
        CHECK(heap.AllocateTexture(image.ImageViewHandle) == kFallbackDescriptorSlot);

        // The other arrays still have room.
        CHECK(heap.AllocateStorageTexture(image.ImageViewHandle) == 1);
    }

    CHECK(WriteRecorder::sWrites.size() == 2);

    heap.Release();
    context.DestroyImage(image);
}

TEST_CASE("VulkanDescriptorHeap - a driver failure returns the status code of what couldn't be created", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    VulkanDescriptorHeap heap{ &context };

    SECTION("layout") {
        const FunctionOverride create(vkCreateDescriptorSetLayout, &failingCreateLayout);
        CHECK(heap.Initialize(DeviceCreationInfo{}) == StatusCode::FailedToCreateVulkanDescriptorSetLayout);
    }

    SECTION("pool") {
        const FunctionOverride create(vkCreateDescriptorPool, &failingCreatePool);
        CHECK(heap.Initialize(DeviceCreationInfo{}) == StatusCode::FailedToCreateVulkanDescriptorPool);
    }

    SECTION("set") {
        const FunctionOverride allocate(vkAllocateDescriptorSets, &failingAllocateSets);
        CHECK(heap.Initialize(DeviceCreationInfo{}) == StatusCode::FailedToAllocateVulkanDescriptorSet);
    }

    // This also frees what was created before the failure.
    heap.Release();
    CHECK((VK_NULL_HANDLE == heap.Layout()));
}

TEST_CASE("VulkanDescriptorHeap - releasing a heap that was never initialized does nothing", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();
    VulkanDescriptorHeap heap{ &context };
    heap.Release();
    CHECK((VK_NULL_HANDLE == heap.Layout()));
}

TEST_CASE("VulkanContext - owns one heap, which is ready after Initialize", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanDescriptorHeap &heap = device.Context().Heap();

    CHECK((VK_NULL_HANDLE != heap.Layout()));
    CHECK(&heap == &device.Context().Heap());
}

// ---------------------------------------------------------------------------------------------------------------------
// The slots of images and samplers
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("VulkanContext::CreateImage - writes one descriptor for each way in which shaders use the image", "[gpu][vulkan][descriptorheap]") {
    struct Case final {
        TextureUsage Usage;
        std::vector<u32> Bindings;
    };

    HeapTestDevice device;
    VulkanContext &context = device.Context();
    WriteRecorder::sDriver = vkUpdateDescriptorSets;

    for (const Case &test : { Case{ TextureUsage::Sampled, { 0 } },
                              Case{ TextureUsage::Storage, { 2 } },
                              Case{ TextureUsage::Sampled | TextureUsage::Storage, { 0, 2 } },
                              Case{ TextureUsage::RenderTarget, {} },
                              Case{ TextureUsage::CopySrc | TextureUsage::CopyDst, {} } }) {
        CAPTURE(std::to_underlying(test.Usage));
        WriteRecorder::sWrites.clear();

        const FunctionOverride update(vkUpdateDescriptorSets, &WriteRecorder::Update);
        const auto image = context.CreateImage("TestImage", describe(test.Usage));
        REQUIRE(image.has_value());

        std::vector<u32> bindings;

        for (const RecordedWrite &write : WriteRecorder::sWrites) {
            bindings.push_back(write.Binding);
            CHECK((write.Image.imageView == image->ImageViewHandle));
            CHECK(write.Slot == (0 == write.Binding ? image->BindlessIndex : image->StorageBindlessIndex));
            CHECK(write.Slot != kFallbackDescriptorSlot);
        }

        CHECK(bindings == test.Bindings);
        CHECK((kInvalidRendererIndex != image->BindlessIndex) == HasFlag(test.Usage, TextureUsage::Sampled));
        CHECK((kInvalidRendererIndex != image->StorageBindlessIndex) == HasFlag(test.Usage, TextureUsage::Storage));

        context.DestroyImage(*image);
    }
}

TEST_CASE("VulkanContext::CreateImage - shaders can sample a depth image", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();

    TextureDescriptor descriptor = describe(TextureUsage::DepthStencil | TextureUsage::Sampled);
    descriptor.Format = Format::D32Float;

    const auto image = context.CreateImage("TestImage", descriptor);
    REQUIRE(image.has_value());
    CHECK(image->BindlessIndex != kInvalidRendererIndex);
    CHECK(image->BindlessIndex != kFallbackDescriptorSlot);

    context.DestroyImage(*image);
}

TEST_CASE("VulkanContext::DestroyImage - frees both slots", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();

    // The first image keeps its slots, so the second one has to get others.
    const VulkanImage kept = createImage(context);
    const VulkanImage destroyed = createImage(context);
    CHECK(destroyed.BindlessIndex != kept.BindlessIndex);
    CHECK(destroyed.StorageBindlessIndex != kept.StorageBindlessIndex);

    context.DestroyImage(destroyed);

    const VulkanImage reused = createImage(context);
    CHECK(reused.BindlessIndex == destroyed.BindlessIndex);
    CHECK(reused.StorageBindlessIndex == destroyed.StorageBindlessIndex);

    context.DestroyImage(reused);
    context.DestroyImage(kept);
}

TEST_CASE("VulkanContext::DestroySampler - frees the slot", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();

    const auto kept = context.CreateSampler("TestSampler", SamplerDescriptor{});
    const auto destroyed = context.CreateSampler("TestSampler", SamplerDescriptor{});
    REQUIRE(kept.has_value());
    REQUIRE(destroyed.has_value());
    CHECK(destroyed->BindlessIndex != kept->BindlessIndex);

    context.DestroySampler(*destroyed);

    const auto reused = context.CreateSampler("TestSampler", SamplerDescriptor{});
    REQUIRE(reused.has_value());
    CHECK(reused->BindlessIndex == destroyed->BindlessIndex);

    context.DestroySampler(*reused);
    context.DestroySampler(*kept);
}

TEST_CASE("VulkanContext::CreateImage - a sampled image gets the fallback if there is no free slot", "[gpu][vulkan][descriptorheap]") {
    DeviceCreationInfo info = headlessInfo();
    info.MaxTextures = 2;
    HeapTestDevice device(info);
    VulkanContext &context = device.Context();

    const auto first = context.CreateImage("TestImage", describe(TextureUsage::Sampled));
    const auto second = context.CreateImage("TestImage", describe(TextureUsage::Sampled));
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->BindlessIndex == 1);
    CHECK(second->BindlessIndex == kFallbackDescriptorSlot);

    // Destroying the second image must not make the fallback's slot available.
    context.DestroyImage(*second);
    const auto third = context.CreateImage("TestImage", describe(TextureUsage::Sampled));
    REQUIRE(third.has_value());
    CHECK(third->BindlessIndex == kFallbackDescriptorSlot);

    context.DestroyImage(*third);
    context.DestroyImage(*first);
}

TEST_CASE("VulkanContext::CreateImage - fails if there is no free slot for a storage image", "[gpu][vulkan][descriptorheap]") {
    DeviceCreationInfo info = headlessInfo();
    info.MaxStorageTextures = 2;
    HeapTestDevice device(info);
    VulkanContext &context = device.Context();

    const VulkanImage first = createImage(context);
    CHECK(first.StorageBindlessIndex == 1);

    // This image is large enough to get an allocation of its own, so the memory shows whether it was destroyed.
    TextureDescriptor large = describe(TextureUsage::Sampled | TextureUsage::Storage);
    large.Extents = Extent3D{ 6144, 6144, 1 };
    const i64 before = MemoryTracker::CurrentBytes(MemoryTag::GpuVram);

    const auto failed = context.CreateImage("TestImage", large);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error() == StatusCode::DescriptorHeapFull);
    CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == before);

    // The failed image must also have given back its slot for sampling.
    const auto sampled = context.CreateImage("TestImage", describe(TextureUsage::Sampled));
    REQUIRE(sampled.has_value());
    CHECK(sampled->BindlessIndex == first.BindlessIndex + 1);

    context.DestroyImage(first);
    const VulkanImage second = createImage(context);
    CHECK(second.StorageBindlessIndex == 1);

    context.DestroyImage(second);
    context.DestroyImage(*sampled);
}

TEST_CASE("DeletionQueue - a slot isn't used again before the GPU has finished with its image", "[gpu][vulkan][descriptorheap]") {
    HeapTestDevice device;
    VulkanContext &context = device.Context();

    // Running a job starts a job system without workers if there is none yet.
    const Tests::JobSystemConfigRestorer restorer;
    JobSystem::Wait(JobSystem::Run([] {}));

    DeletionQueue<VulkanBackend> queue(context, DeviceCreationInfo{ .WorkerCount = JobSystem::WorkerCount() });
    queue.BeginSlot(0);

    const VulkanImage deleted = createImage(context);
    queue.Push(deleted);

    std::vector<VulkanImage> others;

    for (u32 slot = 1; slot < VulkanBackend::kFramesInFlight; ++slot) {
        queue.BeginSlot(slot);
        others.push_back(createImage(context));
        CHECK(others.back().BindlessIndex != deleted.BindlessIndex);
        CHECK(others.back().StorageBindlessIndex != deleted.StorageBindlessIndex);
    }

    queue.BeginSlot(0);
    others.push_back(createImage(context));
    CHECK(others.back().BindlessIndex == deleted.BindlessIndex);
    CHECK(others.back().StorageBindlessIndex == deleted.StorageBindlessIndex);

    for (const VulkanImage &image : others) context.DestroyImage(image);
}
