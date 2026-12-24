module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.rhi.rhi_types;

using namespace Vulkyrie;

namespace {

    // What a queue reserves space for. The larger counts make it grow.
    constexpr usize kReservedLists = 128;
    constexpr usize kReservedSemaphores = 16;
    constexpr usize kManyLists = 400;
    constexpr usize kManySemaphores = 40;
    constexpr u64 kShortWaitNs = 20'000'000;

    /** @brief A device on a hidden window. Skips the test on a machine that can't have one. */
    class QueueTestDevice final {
    public:
        explicit QueueTestDevice(bool enableValidation = true) {
            if (GLFW_TRUE != glfwInit()) SKIP("GLFW can't start; is there a display?");
            if (GLFW_TRUE != glfwVulkanSupported()) SKIP("No Vulkan driver.");

            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            mWindow = glfwCreateWindow(64, 64, "VulkanQueue tests", nullptr, nullptr);
            REQUIRE(nullptr != mWindow);

            DeviceCreationInfo info{};
            info.WindowHandle.NativeWindow = mWindow;
            info.FramebufferSize = { 64, 64 };
            info.ValidationSettings.Enabled = enableValidation;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            if (StatusCode::NoPhysicalDevicesFound == status || StatusCode::NoSuitablePhysicalDeviceFound == status) SKIP("No suitable GPU.");

            // Initialize stops at the pipeline, whose shaders aren't next to the tests. The queues exist by then.
            REQUIRE(VK_NULL_HANDLE != mContext->Device());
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
            glfwDestroyWindow(mWindow);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

        /** @brief Lets this test cause validation errors; any other test fails on one. */
        void ExpectValidationErrors() {
            mExpectsValidationErrors = true;
        }

        /** @brief Creates a timeline semaphore at 0. */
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

        /** @brief Waits at most `kShortWaitNs` for `queue` to reach `value`. */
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

        /** @brief Records a graphics list that sets one new event, so a test can see that the list ran. */
        [[nodiscard]] std::pair<const VulkanCommandList *, VkEvent> RecordListWithEvent() {
            if (!mPool.has_value()) {
                auto pool = VulkanCommandPool::Create(&*mContext, mContext->GraphicsQueue().FamilyIndex(), QueueType::Graphics, &mAllocator, kManyLists);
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
        GLFWwindow *mWindow{ nullptr };
        VulkanHostAllocator mAllocator{};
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

    /** @brief Replaces a Vulkan function until the end of the scope. Create it after the device, which loads the function. */
    template <typename Function> class FunctionOverride final {
    public:
        FunctionOverride(Function &function, Function replacement)
            : mFunction(function)
            , mOriginal(std::exchange(function, replacement)) {
        }

        VE_DELETE_MOVE_AND_COPY(FunctionOverride);

        ~FunctionOverride() {
            mFunction = mOriginal;
        }

    private:
        Function &mFunction;
        Function mOriginal;
    };

    /** @brief What the fake functions below return and see. */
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

    /** @brief Times out `sTimeoutsLeft` times, then succeeds. */
    VKAPI_ATTR VkResult VKAPI_CALL slowWait(VkDevice, const VkSemaphoreWaitInfo *, u64 timeout) {
        FakeCalls::sWaitTimeouts.push_back(timeout);

        if (0 == FakeCalls::sTimeoutsLeft) {
            return VK_SUCCESS;
        }

        --FakeCalls::sTimeoutsLeft;

        return VK_TIMEOUT;
    }

    constexpr std::array kFailures{
        std::pair{ VK_ERROR_DEVICE_LOST, DeviceStatus::Lost },
        std::pair{ VK_ERROR_OUT_OF_DEVICE_MEMORY, DeviceStatus::OutOfDeviceMemory },
        std::pair{ VK_ERROR_OUT_OF_HOST_MEMORY, DeviceStatus::OutOfHostMemory },
        std::pair{ VK_ERROR_VALIDATION_FAILED, DeviceStatus::ValidationFailed },
        std::pair{ VK_ERROR_UNKNOWN, DeviceStatus::Unknown },
    };

    struct RecordedName {
        VkObjectType Type;
        u64 Handle;
        std::string Name;

        bool operator==(const RecordedName &) const = default;
    };

    /** @brief Records every object name on its way to the driver; Vulkan can't read one back. Create it after the device,
     * which loads the function this replaces. */
    class NameRecorder final {
    public:
        NameRecorder() {
            REQUIRE(nullptr != vkSetDebugUtilsObjectNameEXT);
            sNames.clear();
            sDriver = std::exchange(vkSetDebugUtilsObjectNameEXT, &record);
        }

        VE_DELETE_MOVE_AND_COPY(NameRecorder);

        ~NameRecorder() {
            vkSetDebugUtilsObjectNameEXT = sDriver;
        }

        [[nodiscard]] bool Contains(const RecordedName &name) const {
            return std::ranges::contains(sNames, name);
        }

    private:
        static VKAPI_ATTR VkResult VKAPI_CALL record(VkDevice device, const VkDebugUtilsObjectNameInfoEXT *info) {
            sNames.push_back({ info->objectType, info->objectHandle, info->pObjectName });

            return sDriver(device, info);
        }

        static inline PFN_vkSetDebugUtilsObjectNameEXT sDriver{ nullptr };
        static inline std::vector<RecordedName> sNames{};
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
    REQUIRE(device.Context().GetDeviceStatus() == DeviceStatus::Ok);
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

    // CHECK, because leaving before the last signal would hang the cleanup.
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

    // Running the first list again would set its event again, and signalling 1 again is a validation error.
    queue.WaitValue(queue.Submit({ &secondList, 1 }, {}, {}));
    REQUIRE(VK_EVENT_SET == vkGetEventStatus(device.Context().Device(), secondEvent));
    REQUIRE(VK_EVENT_RESET == vkGetEventStatus(device.Context().Device(), firstEvent));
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

    // The driver allocates too, under the same tag, so the same submit made without VulkanQueue is the baseline.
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

TEST_CASE("VulkanQueue - WaitValue returns once the device has failed", "[gpu][vulkan][vulkanqueue]") {
    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();

    const u64 value = queue.Submit({}, {}, {});
    queue.WaitValue(value);

    device.Context().SetDeviceStatus(DeviceStatus::OutOfDeviceMemory);

    // Nothing signals this value, as after a failed submit. Without the check this never returns.
    queue.WaitValue(value + 1);
    REQUIRE(device.TimelineValue(queue.Timeline()) == value);
    REQUIRE(device.Context().GetDeviceStatus() == DeviceStatus::OutOfDeviceMemory);
}

TEST_CASE("VulkanQueue - a failed submit records why and still returns its value", "[gpu][vulkan][vulkanqueue]") {
    const auto [result, status] = kFailures[GENERATE(range(usize{ 0 }, kFailures.size()))];

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 first = queue.Submit({}, {}, {});
    queue.WaitValue(first);

    FakeCalls::sResult = result;
    const FunctionOverride submit(vkQueueSubmit2, &failingSubmit);

    REQUIRE(queue.Submit({}, {}, {}) == first + 1);
    REQUIRE(device.Context().GetDeviceStatus() == status);
    REQUIRE(device.Context().DeviceLost());
}

TEST_CASE("VulkanQueue - a failed wait records why and returns", "[gpu][vulkan][vulkanqueue]") {
    const auto [result, status] = kFailures[GENERATE(range(usize{ 0 }, kFailures.size()))];

    QueueTestDevice device;
    VulkanQueue &queue = device.Context().GraphicsQueue();
    const u64 value = queue.Submit({}, {}, {});

    FakeCalls::sResult = result;
    const FunctionOverride wait(vkWaitSemaphores, &failingWait);
    queue.WaitValue(value);

    REQUIRE(device.Context().GetDeviceStatus() == status);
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

    // Never an endless wait, which would hide a hung GPU.
    REQUIRE(FakeCalls::sWaitTimeouts == std::vector<u64>(3, 5'000'000'000));
    REQUIRE(device.Context().GetDeviceStatus() == DeviceStatus::Ok);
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

    // A different number of submits per role, so a shared timeline would end on the wrong value.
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

    // Wrong on purpose: the structure type belongs to another structure.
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

TEST_CASE("VulkanContext - naming does nothing on a machine that can't store names", "[gpu][vulkan][vulkancontext]") {
    QueueTestDevice device;
    const u64 semaphore = reinterpret_cast<u64>(device.CreateTimeline());

    // How the function looks when the extension isn't available.
    const PFN_vkSetDebugUtilsObjectNameEXT driver = std::exchange(vkSetDebugUtilsObjectNameEXT, nullptr);
    const StatusCode status = device.Context().SetDebugName("TestSemaphore", VK_OBJECT_TYPE_SEMAPHORE, semaphore);
    vkSetDebugUtilsObjectNameEXT = driver;

    REQUIRE(StatusCode::Successful == status);
}
