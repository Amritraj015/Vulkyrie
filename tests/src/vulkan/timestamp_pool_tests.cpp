module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.support.profiler_session;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.headless_renderer;
import vulkyrie.core.debug.profile_times;
import vulkyrie.core.debug.profiler;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.rhi_types;

#if VE_PROFILING

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::GetRow;
using Vulkyrie::Tests::HeadlessOptions;
using Vulkyrie::Tests::HeadlessRenderer;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::ProfilerSession;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    /** @brief A device without a window. Skips the test on a machine that can't create one. */
    class TimestampTestDevice final {
    public:
        TimestampTestDevice() {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.Headless = true;
            info.ValidationSettings.Enabled = true;
            mContext.emplace(info);

            const StatusCode status = mContext->Initialize();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);
        }

        VE_DELETE_MOVE_AND_COPY(TimestampTestDevice);

        ~TimestampTestDevice() {
            mContext->WaitIdle();
            CHECK(mContext->ValidationErrorCount() == 0);
        }

        [[nodiscard]] VulkanContext &Context() {
            return *mContext;
        }

        /** @brief Returns how many bits the timestamps of a queue have. */
        [[nodiscard]] u32 ValidBits(QueueType type) {
            const u32 family = (QueueType::Graphics == type  ? mContext->GraphicsQueue()
                                : QueueType::Compute == type ? mContext->ComputeQueue()
                                                             : mContext->TransferQueue())
                                   .FamilyIndex();

            for (const VulkanQueueFamilyCapabilities &capabilities : mContext->GetVulkanDeviceCapabilities().Queues.Families) {
                if (family == capabilities.FamilyIndex) return capabilities.TimestampValidBits;
            }

            FAIL("The queue has no family.");
            return 0;
        }

    private:
        std::optional<VulkanContext> mContext;
    };

    /** @brief Passes timestamps on to the driver, and records which stages each one waits for. */
    struct TimestampRecorder final {
        static inline PFN_vkCmdWriteTimestamp2 sDriver{ nullptr };
        static inline std::vector<VkPipelineStageFlags2> sStages{};

        static VKAPI_ATTR void VKAPI_CALL Write(VkCommandBuffer list, VkPipelineStageFlags2 stage, VkQueryPool pool, u32 index) {
            sStages.push_back(stage);
            sDriver(list, stage, pool, index);
        }
    };

    u32 sReads = 0;

    VKAPI_ATTR VkResult VKAPI_CALL countRead(VkDevice, VkQueryPool, u32, u32, size_t, void *, VkDeviceSize, VkQueryResultFlags) {
        ++sReads;

        return VK_SUCCESS;
    }

    /** @brief Returns the squares of 1,000, 1,001 and so on as timestamps. */
    VKAPI_ATTR VkResult VKAPI_CALL readSquares(VkDevice, VkQueryPool, u32 first, u32 count, size_t, void *data, VkDeviceSize, VkQueryResultFlags) {
        for (u64 i = first; i < first + count; ++i) {
            static_cast<u64 *>(data)[i] = (1'000 + i) * (1'000 + i);
        }

        return VK_SUCCESS;
    }

    /** @brief Renders frames and tells the profiler about them, as `Engine` does. */
    void renderFrames(HeadlessRenderer &renderer, u32 count) {
        for (u32 frame = 0; frame < count; ++frame) {
            REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
            Profiler::EndFrame();
        }
    }

    template <VkResult Result> VKAPI_ATTR VkResult VKAPI_CALL failRead(VkDevice, VkQueryPool, u32, u32, size_t, void *, VkDeviceSize, VkQueryResultFlags) {
        return Result;
    }

    u32 sCreates = 0;
    PFN_vkCreateQueryPool sDriverCreate = nullptr;

    VKAPI_ATTR VkResult VKAPI_CALL countCreate(VkDevice device, const VkQueryPoolCreateInfo *info, const VkAllocationCallbacks *allocator, VkQueryPool *pool) {
        ++sCreates;

        return sDriverCreate(device, info, allocator, pool);
    }

    VKAPI_ATTR VkResult VKAPI_CALL failCreate(VkDevice, const VkQueryPoolCreateInfo *, const VkAllocationCallbacks *, VkQueryPool *) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

} // namespace

TEST_CASE("TimestampsToMilliseconds - multiplies the difference by the length of a tick", "[vulkan][timestamps]") {
    CHECK(TimestampsToMilliseconds(0, 0, 64, 1.0F) == 0.0F);
    CHECK(TimestampsToMilliseconds(5'000'000, 6'500'000, 64, 1.0F) == 1.5F);
    CHECK(TimestampsToMilliseconds(100, 100'100, 64, 10.0F) == 1.0F);
    CHECK(TimestampsToMilliseconds(0, 19'200, 36, 52.083332F) == Catch::Approx(1.0F));
}

TEST_CASE("TimestampsToMilliseconds - survives the counter starting over", "[vulkan][timestamps]") {
    const u32 bits = GENERATE(36U, 48U, 63U, 64U);
    CAPTURE(bits);
    const u64 highest = 64 == bits ? ~u64{ 0 } : (u64{ 1 } << bits) - 1;

    // The counter starts again at 0 after 400,000 ticks. Another 600,000 ticks follow.
    CHECK(TimestampsToMilliseconds(highest - 399'999, 600'000, bits, 1.0F) == 1.0F);
    CHECK(TimestampsToMilliseconds(highest, 0, bits, 1'000'000.0F) == 1.0F);
}

TEST_CASE("TimestampsToMilliseconds - ignores the bits that don't count", "[vulkan][timestamps]") {
    const u64 garbage = u64{ 0xABCDEF } << 40;

    CHECK(TimestampsToMilliseconds(garbage | 1'000'000, 3'000'000, 40, 1.0F) == 2.0F);
    CHECK(TimestampsToMilliseconds(1'000'000, garbage | 3'000'000, 40, 1.0F) == 2.0F);
}

TEST_CASE("VulkanTimestampPool - without a query pool it has no times, and nothing reaches the driver", "[vulkan][timestamps]") {
    // There is no device, so a call to Vulkan would crash.
    VulkanTimestampPool pool;
    VulkanCommandList list;
    std::array milliseconds{ 7.0F, 8.0F };

    REQUIRE(VK_NULL_HANDLE == pool.Handle());
    REQUIRE_FALSE(pool.Read({}));
    REQUIRE_FALSE(pool.Read(milliseconds));
    REQUIRE(milliseconds == std::array{ 7.0F, 8.0F });
    pool.Reset(0);
    pool.Reset(2);
    list.WriteTimestamp(pool, 0);
}

TEST_CASE("VulkanTimestampPool - only a queue with timestamps gets a query pool", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;

    for (const QueueType type : { QueueType::Graphics, QueueType::Compute, QueueType::Transfer }) {
        CAPTURE(std::to_underlying(type));
        VulkanTimestampPool pool = VulkanTimestampPool::Create(&device.Context(), type, 4);

        const bool hasTimestamps = VK_NULL_HANDLE != pool.Handle();
        REQUIRE(hasTimestamps == (0 != device.ValidBits(type)));

        // No timestamp was written yet, so reading must fail before and after the reset.
        std::array<f32, 4> milliseconds{};
        REQUIRE_FALSE(pool.Read(milliseconds));
        pool.Reset(4);
    }
}

TEST_CASE("VulkanTimestampPool - times what the GPU did, once per reset", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");

    VulkanContext &context = device.Context();
    VulkanTimestampPool pool = VulkanTimestampPool::Create(&context, QueueType::Graphics, 4);
    auto commandPool = VulkanCommandPool::Create(&context, QueueType::Graphics, 1);
    REQUIRE(commandPool.has_value());

    TimestampRecorder::sDriver = vkCmdWriteTimestamp2;
    TimestampRecorder::sStages.clear();
    const FunctionOverride writeTimestamp(vkCmdWriteTimestamp2, &TimestampRecorder::Write);

    std::array<f32, 4> milliseconds{};
    const std::span firstTwo = std::span{ milliseconds }.first(2);

    // A pool can be used again after each reset. If a timestamp is written twice without a reset, the validation layer
    // reports an error.
    for (u32 round = 0; round < 3; ++round) {
        CAPTURE(round);
        commandPool->ResetAll();
        VulkanCommandList *list = commandPool->Acquire();
        REQUIRE(nullptr != list);
        list->Begin();
        list->WriteTimestamp(pool, 0);
        list->WriteTimestamp(pool, 1);
        list->End();

        // Not submitted yet.
        milliseconds.fill(-1.0F);
        REQUIRE_FALSE(pool.Read(firstTwo));
        REQUIRE(milliseconds == std::array{ -1.0F, -1.0F, -1.0F, -1.0F });

        const std::array<const VulkanCommandList *, 1> lists{ list };
        VulkanQueue &queue = context.GraphicsQueue();
        queue.WaitValue(queue.Submit(lists, {}, {}));

        REQUIRE(pool.Read(firstTwo));
        CHECK(milliseconds[0] == 0.0F);
        CHECK(milliseconds[1] >= 0.0F);
        CHECK(milliseconds[1] < 1000.0F);

        // The other two timestamps were never written.
        REQUIRE_FALSE(pool.Read(milliseconds));

        pool.Reset(2);
        REQUIRE_FALSE(pool.Read(firstTwo));
    }

    // With any other stage, the timestamp could be written before the work of the pass has finished.
    REQUIRE(TimestampRecorder::sStages == std::vector<VkPipelineStageFlags2>(6, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT));
}

TEST_CASE("VulkanTimestampPool - forgets only as many times as it is told to", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");

    VulkanContext &context = device.Context();
    VulkanTimestampPool pool = VulkanTimestampPool::Create(&context, QueueType::Graphics, 4);
    auto commandPool = VulkanCommandPool::Create(&context, QueueType::Graphics, 1);
    REQUIRE(commandPool.has_value());

    VulkanCommandList *list = commandPool->Acquire();
    REQUIRE(nullptr != list);
    list->Begin();

    for (u32 i = 0; i < 4; ++i) {
        list->WriteTimestamp(pool, i);
    }

    list->End();

    const std::array<const VulkanCommandList *, 1> lists{ list };
    VulkanQueue &queue = context.GraphicsQueue();
    queue.WaitValue(queue.Submit(lists, {}, {}));

    /** @brief Returns whether the driver has a value for the timestamp with this index. */
    const auto hasTime = [&](u32 index) {
        u64 ticks = 0;

        return VK_SUCCESS == vkGetQueryPoolResults(context.Device(), pool.Handle(), index, 1, sizeof(ticks), &ticks, sizeof(ticks), VK_QUERY_RESULT_64_BIT);
    };

    REQUIRE((hasTime(0) && hasTime(1) && hasTime(2) && hasTime(3)));
    pool.Reset(3);
    REQUIRE_FALSE((hasTime(0) || hasTime(1) || hasTime(2)));
    REQUIRE(hasTime(3));
}

TEST_CASE("VulkanTimestampPool - returns the milliseconds since the first time", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");

    VulkanTimestampPool pool = VulkanTimestampPool::Create(&device.Context(), QueueType::Graphics, 8);
    const FunctionOverride read(vkGetQueryPoolResults, &readSquares);

    std::array<f32, 8> milliseconds{};
    milliseconds.fill(-1.0F);
    REQUIRE(pool.Read(std::span{ milliseconds }.first(5)));

    for (u64 i = 0; i < 5; ++i) {
        CAPTURE(i);
        const f64 ticks = static_cast<f64>((1'000 + i) * (1'000 + i) - 1'000'000);
        const f64 expected = ticks * static_cast<f64>(device.Context().GetVulkanDeviceCapabilities().Limits.TimestampPeriodNs) / 1'000'000.0;
        CHECK(milliseconds[i] == Catch::Approx(expected));
    }

    // These weren't requested, so they must not change.
    CHECK(std::ranges::all_of(std::span{ milliseconds }.subspan(5), [](f32 time) { return -1.0F == time; }));
}

TEST_CASE("VulkanTimestampPool - moves without destroying the query pool twice", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    VulkanTimestampPool first = VulkanTimestampPool::Create(&device.Context(), QueueType::Graphics, 2);
    VulkanTimestampPool second = VulkanTimestampPool::Create(&device.Context(), QueueType::Graphics, 2);

    const VkQueryPool handle = first.Handle();
    VulkanTimestampPool moved{ std::move(first) };
    REQUIRE(moved.Handle() == handle);

    // `PassTimer` replaces a pool that is too small in the same way.
    second = std::move(moved);
    REQUIRE(second.Handle() == handle);
}

TEST_CASE("VulkanTimestampPool - missing times and errors only mean that there are no times", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");

    VulkanTimestampPool pool = VulkanTimestampPool::Create(&device.Context(), QueueType::Graphics, 2);
    std::array<f32, 2> milliseconds{};

    {
        // Vulkan doesn't allow a count of 0, so this must not call the driver.
        sReads = 0;
        const FunctionOverride read(vkGetQueryPoolResults, &countRead);
        REQUIRE_FALSE(pool.Read({}));
        REQUIRE(sReads == 0);
        REQUIRE(pool.Read(milliseconds));
        REQUIRE(sReads == 1);
    }

    const FunctionOverride read(
        vkGetQueryPoolResults,
        GENERATE(as<PFN_vkGetQueryPoolResults>{}, &failRead<VK_NOT_READY>, &failRead<VK_ERROR_DEVICE_LOST>, &failRead<VK_ERROR_OUT_OF_HOST_MEMORY>));
    milliseconds.fill(7.0F);
    REQUIRE_FALSE(pool.Read(milliseconds));
    REQUIRE(milliseconds == std::array{ 7.0F, 7.0F });
    REQUIRE_FALSE(device.Context().DeviceLost());
}

TEST_CASE("VulkanTimestampPool - a pool that can't be created never has any times", "[gpu][vulkan][timestamps]") {
    TimestampTestDevice device;
    if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");

    const FunctionOverride create(vkCreateQueryPool, &failCreate);
    VulkanTimestampPool pool = VulkanTimestampPool::Create(&device.Context(), QueueType::Graphics, 2);
    REQUIRE(VK_NULL_HANDLE == pool.Handle());

    std::array<f32, 2> milliseconds{};
    REQUIRE_FALSE(pool.Read(milliseconds));
    pool.Reset(2);
}

TEST_CASE("Headless renderer - creates timestamps only while it measures, and reports how long the triangle took", "[gpu][vulkan][headless][timestamps]") {
    {
        TimestampTestDevice device;
        if (0 == device.ValidBits(QueueType::Graphics)) SKIP("This GPU's graphics queue has no timestamps.");
    }

    // Two of the cases have no validation, because names are always on with validation.
    const HeadlessOptions options =
        GENERATE(HeadlessOptions{ .Validation = false, .DebugNames = true }, HeadlessOptions{ .Validation = false, .DebugNames = false }, HeadlessOptions{});
    CAPTURE(options.Validation, options.DebugNames);
    HeadlessRenderer renderer(Extent2D{ 640, 480 }, options);

    sCreates = 0;
    sDriverCreate = vkCreateQueryPool;
    const FunctionOverride create(vkCreateQueryPool, &countCreate);

    renderFrames(renderer, 3);
    REQUIRE(sCreates == 0);

    for (u32 round = 0; round < 2; ++round) {
        CAPTURE(round);
        const ProfilerSession session;
        renderFrames(renderer, 6);
        REQUIRE(sCreates == VulkanBackend::kFramesInFlight);

        const ProfileRow &triangle = GetRow("Triangle");

        // The GPU times of the last two frames weren't read yet.
        const FrameTimes &times = Profiler::Frame();
        REQUIRE(triangle.Gpu.Count() == 4);
        REQUIRE(triangle.Cpu.Count() == 5);
        REQUIRE(times.Gpu.Count() == 4);
        REQUIRE(times.Total.Count() == 5);
        REQUIRE(times.Cpu.Count() == 5);
        REQUIRE(triangle.Gpu.Summarize().Average > 0.0F);
        REQUIRE(triangle.Gpu.Summarize().Worst < 1000.0F);

        // The frame only has one pass, so both must take the same time.
        REQUIRE(times.Gpu.Latest() == triangle.Gpu.Latest());

        Profiler::SetEnabled(false);
        renderFrames(renderer, 3);
        REQUIRE(times.Gpu.Count() == 4);
    }
}

TEST_CASE("Headless renderer - draws and measures the CPU without a pool for the GPU's times", "[gpu][vulkan][headless][timestamps]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 });
    const FunctionOverride create(vkCreateQueryPool, &failCreate);
    const ProfilerSession session;
    renderFrames(renderer, 6);

    REQUIRE(Profiler::Frame().Gpu.Count() == 0);
    REQUIRE(Profiler::Frame().Total.Count() == 5);
    REQUIRE(GetRow("Triangle").Gpu.Count() == 0);
    REQUIRE(GetRow("Triangle").Cpu.Count() == 5);
}

#endif
