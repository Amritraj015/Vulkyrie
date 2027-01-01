module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import tests.vulkan.headless_renderer;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.device_creation_info;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::HeadlessOptions;
using Vulkyrie::Tests::HeadlessRenderer;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::SkipWithoutGpu;

namespace {

    /** @brief The list that a label was recorded into, and the text of the label. For the end of a label, the text is
     * `End`. */
    using LabelCall = std::pair<VkCommandBuffer, std::string>;

    /** @brief Records every label that the driver receives. Create it after the device, because creating the device
     * loads the functions that this replaces. */
    class LabelRecorder final {
    public:
        LabelRecorder() {
            REQUIRE(nullptr != vkCmdBeginDebugUtilsLabelEXT);
            REQUIRE(nullptr != vkCmdEndDebugUtilsLabelEXT);
            sCalls.clear();
            sBegin = std::exchange(vkCmdBeginDebugUtilsLabelEXT, &begin);
            sEnd = std::exchange(vkCmdEndDebugUtilsLabelEXT, &end);
        }

        VE_DELETE_MOVE_AND_COPY(LabelRecorder);

        ~LabelRecorder() {
            vkCmdBeginDebugUtilsLabelEXT = sBegin;
            vkCmdEndDebugUtilsLabelEXT = sEnd;
        }

        [[nodiscard]] const std::vector<LabelCall> &Calls() const {
            return sCalls;
        }

    private:
        static VKAPI_ATTR void VKAPI_CALL begin(VkCommandBuffer list, const VkDebugUtilsLabelEXT *label) {
            sCalls.emplace_back(list, label->pLabelName);
            sBegin(list, label);
        }

        static VKAPI_ATTR void VKAPI_CALL end(VkCommandBuffer list) {
            sCalls.emplace_back(list, "End");
            sEnd(list);
        }

        static inline PFN_vkCmdBeginDebugUtilsLabelEXT sBegin{ nullptr };
        static inline PFN_vkCmdEndDebugUtilsLabelEXT sEnd{ nullptr };
        static inline std::vector<LabelCall> sCalls{};
    };

    /** @brief Returns whether a tool that reads labels is attached to the newest instance. This is the case if the
     * tests run in RenderDoc. */
    [[nodiscard]] bool isToolAttached() {
        u32 count = 1;
        VkPhysicalDevice device = VK_NULL_HANDLE;
        vkEnumeratePhysicalDevices(volkGetLoadedInstance(), &count, &device);
        REQUIRE(VK_NULL_HANDLE != device);

        return HasLabelReader(device);
    }

} // namespace

TEST_CASE("Headless renderer - labels each pass while validation or another tool reads the labels", "[gpu][vulkan][headless][labels]") {
    const HeadlessOptions options = GENERATE(HeadlessOptions{ .Validation = false, .DebugNames = true },
                                             HeadlessOptions{ .Validation = true, .DebugNames = false },
                                             HeadlessOptions{ .Validation = true, .DebugNames = true });
    CAPTURE(options.Validation, options.DebugNames);

    HeadlessRenderer renderer(Extent2D{ 64, 48 }, options);

    if (!options.Validation && !isToolAttached()) {
        // The names of objects must still reach the driver, because they don't cost anything after the object was
        // created.
        REQUIRE(nullptr != vkSetDebugUtilsObjectNameEXT);
        REQUIRE(nullptr == vkCmdBeginDebugUtilsLabelEXT);
        REQUIRE(nullptr == vkCmdEndDebugUtilsLabelEXT);
        REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
        return;
    }

    const LabelRecorder labels;

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
    }

    REQUIRE(labels.Calls().size() == 6);

    for (usize i = 0; i < labels.Calls().size(); i += 2) {
        CHECK(labels.Calls()[i].second == "Triangle");
        CHECK(labels.Calls()[i + 1].second == "End");
        CHECK(labels.Calls()[i].first == labels.Calls()[i + 1].first);
    }
}

TEST_CASE("Headless renderer - without names and validation, the driver isn't asked for either", "[gpu][vulkan][headless][labels]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 }, { .Validation = false, .DebugNames = false });

    REQUIRE(nullptr == vkSetDebugUtilsObjectNameEXT);
    REQUIRE(nullptr == vkCmdBeginDebugUtilsLabelEXT);
    REQUIRE(nullptr == vkCmdEndDebugUtilsLabelEXT);
    REQUIRE(nullptr == vkCreateDebugUtilsMessengerEXT);

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
    }
}

TEST_CASE("VulkanContext - naming an object without the extension is not a failure", "[gpu][vulkan][vulkancontext][labels]") {
    DeviceCreationInfo info = MakeTestDeviceInfo();
    info.Headless = true;
    info.ValidationSettings.Enabled = false;

    VulkanContext context(info);
    const StatusCode status = context.Initialize();
    SkipWithoutGpu(status);
    REQUIRE(StatusCode::Successful == status);

    REQUIRE(nullptr == vkSetDebugUtilsObjectNameEXT);
    REQUIRE(StatusCode::Successful == context.SetDebugName("Queue", VK_OBJECT_TYPE_QUEUE, reinterpret_cast<u64>(context.GraphicsQueue().Handle())));
}

TEST_CASE("Headless renderer - draws on a driver without the extension for names", "[gpu][vulkan][headless][labels]") {
    HeadlessRenderer renderer(Extent2D{ 64, 48 }, { .Validation = true, .DebugNames = true });

    // Act as if the driver didn't have these functions.
    const FunctionOverride setName(vkSetDebugUtilsObjectNameEXT, PFN_vkSetDebugUtilsObjectNameEXT{ nullptr });
    const FunctionOverride begin(vkCmdBeginDebugUtilsLabelEXT, PFN_vkCmdBeginDebugUtilsLabelEXT{ nullptr });
    const FunctionOverride end(vkCmdEndDebugUtilsLabelEXT, PFN_vkCmdEndDebugUtilsLabelEXT{ nullptr });

    for (u32 frame = 0; frame < 3; ++frame) {
        REQUIRE(renderer.Get().Render() == FrameResult::Rendered);
    }
}
