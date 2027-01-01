module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.name_recorder;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.rhi_types;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::NameRecorder;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    // A queue reserves memory for this many elements. With the larger numbers below, its arrays must grow.
    constexpr usize kReservedLists = 128;
    constexpr usize kReservedSemaphores = 16;
    constexpr usize kManyLists = 400;
    constexpr usize kManySemaphores = 40;
    constexpr u64 kShortWaitNs = 20'000'000;

    /** @brief A device without a window. Skips the test on a machine that can't create one. */
    class QueueTestDevice final {
    public:
        explicit QueueTestDevice(bool enableValidation = true) {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.Headless = true;
            info.ValidationSettings.Enabled = enableValidation;
            info.EnableDebugNames = true;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);
            REQUIRE(VK_NULL_HANDLE != mContext->GraphicsQueue().Handle());
        }

        VE_DELETE_MOVE_AND_COPY(QueueTestDevice);

        ~QueueTestDevice() {
            mContext->WaitIdle();

            if (!mExpectsValidationErrors) {
                CHECK(mContext->ValidationErrorCount() == 0);
            }

            for (const VkSemaphore semaphore : mSemaphores) {
                vkDestroySemaphore(mContext->Device(), semaphore, nullptr);
            }

            for (const VkEvent event : mEvents) {
                vkDestroyEvent(mContext->Device(), event, nullptr);
            }

            mPool.reset();
            mContext.reset();
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

        /** @brief Allows validation errors in this test. Without this call, every validation error fails the test. */
        void ExpectValidationErrors() {
            mExpectsValidationErrors = true;
        }

        /** @brief Creates a timeline semaphore that starts at 0. */
        [[nodiscard]] VkSemaphore CreateTimeline() {
            const VkSemaphoreTypeCreateInfo typeInfo{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                .pNext = nullptr,
                .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
                .initialValue = 0,
            };
            const VkSemaphoreCreateInfo info{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &typeInfo, .flags = 0 };

            VkSemaphore semaphore = VK_NULL_HANDLE;
            REQUIRE(VK_SUCCESS == vkCreateSemaphore(mContext->Device(), &info, nullptr, &semaphore));

            return mSemaphores.emplace_back(semaphore);
        }

        [[nodiscard]] u64 TimelineValue(VkSemaphore semaphore) const {
            u64 value = 0;
            REQUIRE(VK_SUCCESS == vkGetSemaphoreCounterValue(mContext->Device(), semaphore, &value));

            return value;
        }

        void Signal(VkSemaphore semaphore, u64 value) const {
            const VkSemaphoreSignalInfo info{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, .pNext = nullptr, .semaphore = semaphore, .value = value };
            REQUIRE(VK_SUCCESS == vkSignalSemaphore(mContext->Device(), &info));
        }

        /** @brief Waits until `queue` reaches `value`, but never longer than `kShortWaitNs`. */
        [[nodiscard]] VkResult WaitBriefly(const VulkanQueue &queue, u64 value) const {
            const VkSemaphore timeline = queue.Timeline();
            const VkSemaphoreWaitInfo info{
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                .pNext = nullptr,
                .flags = 0,
                .semaphoreCount = 1,
                .pSemaphores = &timeline,
                .pValues = &value,
            };

            return vkWaitSemaphores(mContext->Device(), &info, kShortWaitNs);
        }

        /** @brief Records a graphics list that sets a new event, so that a test can check whether the list ran. */
        [[nodiscard]] std::pair<const VulkanCommandList *, VkEvent> RecordListWithEvent() {
            if (!mPool.has_value()) {
                auto pool = VulkanCommandPool::Create(&*mContext, QueueType::Graphics, kManyLists);
                REQUIRE(pool.has_value());
                mPool = std::move(*pool);
            }

            const VkEventCreateInfo eventInfo{ .sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO, .pNext = nullptr, .flags = 0 };
            VkEvent event = VK_NULL_HANDLE;
            REQUIRE(VK_SUCCESS == vkCreateEvent(mContext->Device(), &eventInfo, nullptr, &event));
            mEvents.push_back(event);

            const VulkanCommandList *list = mPool->Acquire();
            REQUIRE(nullptr != list);

            const VkCommandBufferBeginInfo beginInfo{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .pNext = nullptr,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                .pInheritanceInfo = nullptr,
            };
            REQUIRE(VK_SUCCESS == vkBeginCommandBuffer(list->Handle(), &beginInfo));
            vkCmdSetEvent(list->Handle(), event, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            REQUIRE(VK_SUCCESS == vkEndCommandBuffer(list->Handle()));

            return { list, event };
        }

    private:
        std::optional<VulkanContext> mContext;
        std::optional<VulkanCommandPool> mPool;
        std::vector<VkSemaphore> mSemaphores;
        std::vector<VkEvent> mEvents;
        bool mExpectsValidationErrors{ false };
    };

    [[nodiscard]] bool ValidationLayerInstalled() {
        u32 count = 0;
        vkEnumerateInstanceLayerProperties(&count, nullptr);
        std::vector<VkLayerProperties> layers(count);
        vkEnumerateInstanceLayerProperties(&count, layers.data());

        return std::ranges::any_of(layers, [](const VkLayerProperties &layer) { return std::string_view{ layer.layerName } == "VK_LAYER_KHRONOS_validation"; });
    }

    /** @brief What the fake functions below return, and what they receive. */
    struct FakeCalls final {
        static inline VkResult sResult{ VK_SUCCESS };
        static inline u32 sTimeoutsLeft{ 0 };
        static inline std::vector<u64> sWaitTimeouts{};
    };

    VKAPI_ATTR VkResult VKAPI_CALL failingSubmit(VkQueue, u32, const VkSubmitInfo2 *, VkFence) {
        return FakeCalls::sResult;
    }

    VKAPI_ATTR VkResult VKAPI_CALL failingWait(VkDevice, const VkSemaphoreWaitInfo *, u64) {
        return FakeCalls::sResult;
    }

    /** @brief Acts as if the wait had timed out `sTimeoutsLeft` times, and then succeeds. */
    VKAPI_ATTR VkResult VKAPI_CALL slowWait(VkDevice, const VkSemaphoreWaitInfo *, u64 timeout) {
        FakeCalls::sWaitTimeouts.push_back(timeout);

        if (0 == FakeCalls::sTimeoutsLeft) {
            return VK_SUCCESS;
        }

        --FakeCalls::sTimeoutsLeft;

        return VK_TIMEOUT;
    }

    constexpr std::array kFailures{
        VK_ERROR_DEVICE_LOST, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_VALIDATION_FAILED, VK_ERROR_UNKNOWN,
    };

} // namespace

TEST_CASE("QueueDebugName - names a queue after every role its family serves", "[vulkan][vulkanqueue]") {
    VulkanDeviceQueueCapabilities families{};

    const auto assign = [&families](u32 graphics, u32 compute, u32 transfer) {
        families.GraphicsFamily = graphics;
        families.ComputeFamily = compute;
        families.TransferFamily = transfer;
    };

    assign(0, 1, 2);
    REQUIRE(QueueDebugName(families, 0).View() == "GraphicsQueue");
    REQUIRE(QueueDebugName(families, 1).View() == "ComputeQueue");
    REQUIRE(QueueDebugName(families, 2).View() == "TransferQueue");
    REQUIRE(QueueDebugName(families, 3).View().empty());

    assign(0, 0, 1);
    REQUIRE(QueueDebugName(families, 0).View() == "GraphicsQueue | ComputeQueue");
    REQUIRE(QueueDebugName(families, 1).View() == "TransferQueue");

    assign(0, 1, 0);
    REQUIRE(QueueDebugName(families, 0).View() == "GraphicsQueue | TransferQueue");
    REQUIRE(QueueDebugName(families, 1).View() == "ComputeQueue");

    assign(0, 1, 1);
    REQUIRE(QueueDebugName(families, 0).View() == "GraphicsQueue");
    REQUIRE(QueueDebugName(families, 1).View() == "ComputeQueue | TransferQueue");

    assign(0, 0, 0);
    REQUIRE(QueueDebugName(families, 0).View() == "GraphicsQueue | ComputeQueue | TransferQueue");
}

TEST_CASE("VulkanQueue - every submit signals the next timeline value", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    REQUIRE(device.TimelineValue(queue.Timeline()) == VulkanBackend::kFramesInFlight);

    const u64 first = queue.Submit({}, {}, {});
    const u64 second = queue.Submit({}, {}, {});
    REQUIRE(first == VulkanBackend::kFramesInFlight + 1);
    REQUIRE(second == first + 1);

    queue.WaitValue(second);
    REQUIRE(device.TimelineValue(queue.Timeline()) == second);
    REQUIRE_FALSE(device.Context().DeviceLost());
}

TEST_CASE("VulkanQueue - runs every list, even more than it reserves space for", "[gpu][vulkan][vulkanqueue]") {
    const usize listCount = GENERATE(usize{ 1 }, kReservedLists, kManyLists);

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    std::vector<const VulkanCommandList *> lists;
    std::vector<VkEvent> events;

    for (usize i = 0; i < listCount; ++i) {
        const auto [list, event] = device.RecordListWithEvent();
        lists.push_back(list);
        events.push_back(event);
        REQUIRE(VK_EVENT_RESET == vkGetEventStatus(device.Context().Device(), event));
    }

    queue.WaitValue(queue.Submit(lists, {}, {}));

    for (const VkEvent event : events) {
        REQUIRE(VK_EVENT_SET == vkGetEventStatus(device.Context().Device(), event));
    }
}

TEST_CASE("VulkanQueue - signals every semaphore, even more than it reserves space for", "[gpu][vulkan][vulkanqueue]") {
    const usize signalCount = GENERATE(usize{ 1 }, kReservedSemaphores, kManySemaphores);

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    std::vector<VulkanSemaphoreSubmit> signals;
    for (usize i = 0; i < signalCount; ++i) {
        signals.push_back({ .Semaphore = device.CreateTimeline(), .Value = 7 + i });
    }

    queue.WaitValue(queue.Submit({}, {}, signals));

    for (const VulkanSemaphoreSubmit &signal : signals) {
        REQUIRE(device.TimelineValue(signal.Semaphore) == signal.Value);
    }
}

TEST_CASE("VulkanQueue - waits for every semaphore, even more than it reserves space for", "[gpu][vulkan][vulkanqueue]") {
    const usize waitCount = GENERATE(usize{ 1 }, kReservedSemaphores, kManySemaphores);

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    std::vector<VulkanSemaphoreSubmit> waits;
    for (usize i = 0; i < waitCount; ++i) {
        waits.push_back({ .Semaphore = device.CreateTimeline(), .Value = 1 });
    }

    const u64 value = queue.Submit({}, waits, {});

    for (usize i = 0; i + 1 < waitCount; ++i) {
        device.Signal(waits[i].Semaphore, 1);
    }

    // This is a CHECK and not a REQUIRE. If the test ended before the last signal, the cleanup would wait forever.
    CHECK(VK_TIMEOUT == device.WaitBriefly(queue, value));

    device.Signal(waits.back().Semaphore, 1);
    queue.WaitValue(value);
    REQUIRE(device.TimelineValue(queue.Timeline()) == value);
}

TEST_CASE("VulkanQueue - skips null semaphores and keeps the others", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    const VkSemaphore waited = device.CreateTimeline();
    const VkSemaphore signalled = device.CreateTimeline();

    const std::array waits{ VulkanSemaphoreSubmit{}, VulkanSemaphoreSubmit{ .Semaphore = waited, .Value = 1 }, VulkanSemaphoreSubmit{} };
    const std::array signals{ VulkanSemaphoreSubmit{}, VulkanSemaphoreSubmit{ .Semaphore = signalled, .Value = 7 }, VulkanSemaphoreSubmit{} };

    const u64 value = queue.Submit({}, waits, signals);

    CHECK(VK_TIMEOUT == device.WaitBriefly(queue, value));
    CHECK(device.TimelineValue(signalled) == 0);

    device.Signal(waited, 1);
    queue.WaitValue(value);
    REQUIRE(device.TimelineValue(signalled) == 7);
}

TEST_CASE("VulkanQueue - a submit carries nothing over from the one before", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    const auto [firstList, firstEvent] = device.RecordListWithEvent();
    const auto [secondList, secondEvent] = device.RecordListWithEvent();

    const VulkanSemaphoreSubmit wait{ .Semaphore = device.CreateTimeline(), .Value = 1 };
    const VulkanSemaphoreSubmit signal{ .Semaphore = device.CreateTimeline(), .Value = 1 };
    device.Signal(wait.Semaphore, 1);

    queue.WaitValue(queue.Submit({ &firstList, 1 }, { &wait, 1 }, { &signal, 1 }));
    REQUIRE(VK_EVENT_SET == vkGetEventStatus(device.Context().Device(), firstEvent));
    REQUIRE(VK_SUCCESS == vkResetEvent(device.Context().Device(), firstEvent));

    // If the first list ran again, it would set its event again. Signaling 1 a second time would also be a validation
    // error.
    queue.WaitValue(queue.Submit({ &secondList, 1 }, {}, {}));
    REQUIRE(VK_EVENT_SET == vkGetEventStatus(device.Context().Device(), secondEvent));
    REQUIRE(VK_EVENT_RESET == vkGetEventStatus(device.Context().Device(), firstEvent));
}

TEST_CASE("VulkanQueue - asks the driver to wait only for values it hasn't seen yet", "[gpu][vulkan][vulkanqueue]") {
    static std::vector<u64> sWaits;
    sWaits.clear();
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 first = queue.Submit({}, {}, {});
    const u64 second = queue.Submit({}, {}, {});
    const u64 third = queue.Submit({}, {}, {});

    static PFN_vkWaitSemaphores sDriver = nullptr;
    sDriver = vkWaitSemaphores;
    const FunctionOverride wait(vkWaitSemaphores, PFN_vkWaitSemaphores{ [](VkDevice handle, const VkSemaphoreWaitInfo *info, u64 timeout) {
                                    sWaits.push_back(*info->pValues);
                                    return sDriver(handle, info, timeout);
                                } });

    // The timeline starts at 0, so this value is always reached.
    queue.WaitValue(0);
    REQUIRE(sWaits.empty());

    queue.WaitValue(second);
    queue.WaitValue(second);
    queue.WaitValue(first);
    queue.WaitValue(third);
    REQUIRE(sWaits == std::vector<u64>{ second, third });
}

TEST_CASE("VulkanQueue - allocates nothing for a submit it reserved space for", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device(false);
    VulkanQueue &queue = device.Context().GraphicsQueue();

    std::vector<VulkanSemaphoreSubmit> waits;
    std::vector<VulkanSemaphoreSubmit> signals;
    for (usize i = 0; i < kReservedSemaphores; ++i) {
        waits.push_back({ .Semaphore = device.CreateTimeline(), .Value = 1 });
        device.Signal(waits.back().Semaphore, 1);
        signals.push_back({ .Semaphore = device.CreateTimeline(), .Value = 0 });
    }

    const auto recordLists = [&device] {
        std::vector<const VulkanCommandList *> lists;
        for (usize i = 0; i < kReservedLists; ++i) {
            lists.push_back(device.RecordListWithEvent().first);
        }

        return lists;
    };

    const auto raiseSignals = [&signals] {
        for (VulkanSemaphoreSubmit &signal : signals) {
            ++signal.Value;
        }
    };

    // The driver also allocates memory, and it uses the same tag. To know how much that is, make the same submit
    // without VulkanQueue.
    const VkSemaphore baselineTimeline = device.CreateTimeline();
    const auto submitDirectly = [&](u64 value) {
        const std::vector<const VulkanCommandList *> lists = recordLists();
        raiseSignals();

        std::vector<VkCommandBufferSubmitInfo> listInfos;
        for (const VulkanCommandList *list : lists) {
            listInfos.push_back({ .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = list->Handle(), .deviceMask = 0 });
        }

        const auto toInfo = [](const VulkanSemaphoreSubmit &submit) {
            return VkSemaphoreSubmitInfo{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                          .pNext = nullptr,
                                          .semaphore = submit.Semaphore,
                                          .value = submit.Value,
                                          .stageMask = submit.StageFlags,
                                          .deviceIndex = 0 };
        };
        std::vector<VkSemaphoreSubmitInfo> waitInfos;
        std::vector<VkSemaphoreSubmitInfo> signalInfos;
        std::ranges::transform(waits, std::back_inserter(waitInfos), toInfo);
        std::ranges::transform(signals, std::back_inserter(signalInfos), toInfo);
        signalInfos.push_back(toInfo({ .Semaphore = baselineTimeline, .Value = value }));

        VkSubmitInfo2 info{};
        info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        info.waitSemaphoreInfoCount = static_cast<u32>(waitInfos.size());
        info.pWaitSemaphoreInfos = waitInfos.data();
        info.commandBufferInfoCount = static_cast<u32>(listInfos.size());
        info.pCommandBufferInfos = listInfos.data();
        info.signalSemaphoreInfoCount = static_cast<u32>(signalInfos.size());
        info.pSignalSemaphoreInfos = signalInfos.data();

        const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
        REQUIRE(VK_SUCCESS == vkQueueSubmit2(queue.Handle(), 1, &info, VK_NULL_HANDLE));
        const i64 allocated = MemoryTracker::TotalAllocated(MemoryTag::Rendering) - before;

        REQUIRE(VK_SUCCESS == vkQueueWaitIdle(queue.Handle()));

        return allocated;
    };

    const i64 baseline = submitDirectly(1);
    REQUIRE(submitDirectly(2) == baseline);

    const std::vector<const VulkanCommandList *> lists = recordLists();
    raiseSignals();

    const i64 before = MemoryTracker::TotalAllocated(MemoryTag::Rendering);
    const u64 value = queue.Submit(lists, waits, signals);
    const i64 allocated = MemoryTracker::TotalAllocated(MemoryTag::Rendering) - before;

    queue.WaitValue(value);
    REQUIRE(allocated == baseline);
}

TEST_CASE("VulkanQueue - WaitValue returns once the device is lost", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    const u64 value = queue.Submit({}, {}, {});
    queue.WaitValue(value);

    device.Context().MarkDeviceLost();

    // Nothing will ever signal this value, as if a submit had failed. WaitValue must check whether the device is lost,
    // or it would wait forever.
    queue.WaitValue(value + 1);
    REQUIRE(device.TimelineValue(queue.Timeline()) == value);
    REQUIRE(device.Context().DeviceLost());
}

TEST_CASE("VulkanQueue - a failed submit marks the device lost and still returns its value", "[gpu][vulkan][vulkanqueue]") {
    const VkResult result = kFailures[GENERATE(range(usize{ 0 }, kFailures.size()))];

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 first = queue.Submit({}, {}, {});
    queue.WaitValue(first);

    FakeCalls::sResult = result;
    const FunctionOverride submit(vkQueueSubmit2, &failingSubmit);

    REQUIRE(queue.Submit({}, {}, {}) == first + 1);
    REQUIRE(device.Context().DeviceLost());
}

TEST_CASE("VulkanQueue - a failed wait marks the device lost and returns", "[gpu][vulkan][vulkanqueue]") {
    const VkResult result = kFailures[GENERATE(range(usize{ 0 }, kFailures.size()))];

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 value = queue.Submit({}, {}, {});

    FakeCalls::sResult = result;
    const FunctionOverride wait(vkWaitSemaphores, &failingWait);
    queue.WaitValue(value);

    REQUIRE(device.Context().DeviceLost());
}

TEST_CASE("VulkanQueue - WaitValue keeps waiting after a timeout", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 value = queue.Submit({}, {}, {});

    FakeCalls::sTimeoutsLeft = 2;
    FakeCalls::sWaitTimeouts.clear();
    const FunctionOverride wait(vkWaitSemaphores, &slowWait);
    queue.WaitValue(value);

    // Each wait must have a time limit. An endless wait would hide that the GPU hangs.
    REQUIRE(FakeCalls::sWaitTimeouts == std::vector<u64>(3, 5'000'000'000));
    REQUIRE_FALSE(device.Context().DeviceLost());
}

TEST_CASE("VulkanContext - every role submits on its own timeline, even when roles share a GPU queue", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    VulkanContext &context = device.Context();
    const VulkanDeviceQueueCapabilities &families = context.GetVulkanDeviceCapabilities().Queues;

    REQUIRE(context.GraphicsQueue().FamilyIndex() == families.GraphicsFamily);
    REQUIRE(context.ComputeQueue().FamilyIndex() == families.ComputeFamily);
    REQUIRE(context.TransferQueue().FamilyIndex() == families.TransferFamily);

    REQUIRE(context.GraphicsQueue().Type() == QueueType::Graphics);
    REQUIRE(context.ComputeQueue().Type() == QueueType::Compute);
    REQUIRE(context.TransferQueue().Type() == QueueType::Transfer);

    const std::array queues{ &context.GraphicsQueue(), &context.ComputeQueue(), &context.TransferQueue() };

    // Each role makes a different number of submits. If two of them shared a timeline, it would end with the wrong
    // value.
    for (usize i = 0; i < queues.size(); ++i) {
        for (usize submit = 0; submit <= i; ++submit) {
            queues[i]->WaitValue(queues[i]->Submit({}, {}, {}));
        }
    }

    for (usize i = 0; i < queues.size(); ++i) {
        REQUIRE(VK_NULL_HANDLE != queues[i]->Handle());
        REQUIRE(device.TimelineValue(queues[i]->Timeline()) == VulkanBackend::kFramesInFlight + i + 1);
    }
}

TEST_CASE("VulkanContext - reports validation errors made after startup", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    if (!ValidationLayerInstalled()) SKIP("The Vulkan validation layer isn't installed.");

    device.ExpectValidationErrors();
    REQUIRE(device.Context().ValidationErrorCount() == 0);

    // This is wrong on purpose: the structure type belongs to another structure.
    const VkEventCreateInfo info{ .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pNext = nullptr, .flags = 0 };
    VkEvent event = VK_NULL_HANDLE;
    vkCreateEvent(device.Context().Device(), &info, nullptr, &event);
    vkDestroyEvent(device.Context().Device(), event, nullptr);

    REQUIRE(device.Context().ValidationErrorCount() == 1);
}

TEST_CASE("VulkanContext - starts and submits with validation off", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device(false);
    VulkanQueue &queue = device.Context().GraphicsQueue();

    const auto [list, event] = device.RecordListWithEvent();
    const std::array lists{ list };
    queue.WaitValue(queue.Submit(lists, {}, {}));

    REQUIRE(VK_EVENT_SET == vkGetEventStatus(device.Context().Device(), event));
}

TEST_CASE("VulkanContext - names objects whether or not validation is on", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device(GENERATE(true, false));
    const NameRecorder names;

    const u64 semaphore = reinterpret_cast<u64>(device.CreateTimeline());
    REQUIRE(StatusCode::Successful == device.Context().SetDebugName("TestSemaphore", VK_OBJECT_TYPE_SEMAPHORE, semaphore));
    REQUIRE(names.Contains({ VK_OBJECT_TYPE_SEMAPHORE, semaphore, "TestSemaphore" }));

    const VulkanCommandList *list = device.RecordListWithEvent().first;
    REQUIRE(names.Contains({ VK_OBJECT_TYPE_COMMAND_BUFFER, reinterpret_cast<u64>(list->Handle()), "GraphicsQueueCommandBuffer" }));
}

TEST_CASE("VulkanContext - naming a null object fails without reaching the driver", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    const NameRecorder names;

    REQUIRE(StatusCode::FailedToCreateVulkanObjectDebugName == device.Context().SetDebugName("Nothing", VK_OBJECT_TYPE_SEMAPHORE, 0));
    REQUIRE_FALSE(names.Contains({ VK_OBJECT_TYPE_SEMAPHORE, 0, "Nothing" }));
}

TEST_CASE("VulkanContext - a long name is cut off between two characters", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    const NameRecorder names;
    const u64 semaphore = reinterpret_cast<u64>(device.CreateTimeline());

    const auto arrivesAs = [&](std::string_view name, const std::string &expected) {
        REQUIRE(StatusCode::Successful == device.Context().SetDebugName(name, VK_OBJECT_TYPE_SEMAPHORE, semaphore));

        return names.Contains({ VK_OBJECT_TYPE_SEMAPHORE, semaphore, expected });
    };

    // The name is a part of a longer string, so there is no null character at its end.
    CHECK(arrivesAs(std::string_view{ "ShadowMapAtlas" }.substr(0, 9), "ShadowMap"));
    CHECK(arrivesAs("", ""));

    CHECK(arrivesAs(std::string(255, 'a'), std::string(255, 'a')));
    CHECK(arrivesAs(std::string(256, 'b'), std::string(255, 'b')));

    // These are characters with two and four bytes, which end exactly at the limit or cross it.
    const std::string twoBytes = "\xC3\xA9";
    const std::string fourBytes = "\xF0\x9F\x98\x80";
    CHECK(arrivesAs(std::string(253, 'c') + twoBytes, std::string(253, 'c') + twoBytes));
    CHECK(arrivesAs(std::string(254, 'd') + twoBytes, std::string(254, 'd')));
    CHECK(arrivesAs(std::string(251, 'e') + fourBytes, std::string(251, 'e') + fourBytes));
    CHECK(arrivesAs(std::string(252, 'f') + fourBytes, std::string(252, 'f')));
}

TEST_CASE("VulkanContext - naming does nothing on a machine that can't store names", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    const u64 semaphore = reinterpret_cast<u64>(device.CreateTimeline());

    // Without the extension, this function pointer is null.
    const PFN_vkSetDebugUtilsObjectNameEXT driver = std::exchange(vkSetDebugUtilsObjectNameEXT, nullptr);
    const StatusCode status = device.Context().SetDebugName("TestSemaphore", VK_OBJECT_TYPE_SEMAPHORE, semaphore);
    vkSetDebugUtilsObjectNameEXT = driver;

    REQUIRE(StatusCode::Successful == status);
}
