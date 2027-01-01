module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

export module tests.vulkan.headless_renderer;

import std;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;
import vulkyrie.memory.memory_tag;
import vulkyrie.memory.memory_tracker;
import vulkyrie.renderer.renderer;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.vulkan.vulkan_renderer;

namespace Vulkyrie::Tests {

    /** @brief Every message of the validation layer. This starts after the renderer was initialized, and ends when its
     * instance is destroyed. */
    struct Messages final {
        static inline std::vector<std::string> sTexts{};
        static inline VkDebugUtilsMessengerEXT sMessenger{ VK_NULL_HANDLE };
        static inline PFN_vkDestroyInstance sDestroyInstance{ nullptr };
    };

    VKAPI_ATTR VkBool32 VKAPI_CALL collectMessage(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                                  VkDebugUtilsMessageTypeFlagsEXT,
                                                  const VkDebugUtilsMessengerCallbackDataEXT *data,
                                                  void *) {
        Messages::sTexts.emplace_back(data->pMessage);

        return VK_FALSE;
    }

    /** @brief Stops collecting messages right before the instance is destroyed, so that the messages about objects that
     * were never destroyed are included. */
    VKAPI_ATTR void VKAPI_CALL destroyMessengerThenInstance(VkInstance instance, const VkAllocationCallbacks *allocator) {
        vkDestroyDebugUtilsMessengerEXT(instance, Messages::sMessenger, nullptr);
        Messages::sDestroyInstance(instance, allocator);
    }

    /** @brief What to turn on for a `HeadlessRenderer`. */
    export struct HeadlessOptions final {
        bool Validation{ true };
        bool DebugNames{ false };
    };

    /** @brief A renderer without a window that uses the shaders of the engine. Skips the test if the machine can't run
     * one.
     *
     * The destructor checks that all GPU memory was freed. If validation is on, it also checks that the validation
     * layer didn't report anything. */
    export class HeadlessRenderer final {
    public:
        explicit HeadlessRenderer(Extent2D size, HeadlessOptions options = {})
            : mOptions(options) {
            DeviceCreationInfo info = MakeTestDeviceInfo();
            info.FramebufferSize = size;
            info.Headless = true;
            info.ValidationSettings.Enabled = options.Validation;
            info.EnableDebugNames = options.DebugNames;
            info.Directories.Shaders = std::filesystem::path{ VULKYRIE_TESTS_DIRECTORY } / "assets" / "shaders";
            mRenderer = CreateVulkanRenderer(info);

            const StatusCode status = mRenderer->InitializeContext();
            SkipWithoutGpu(status);
            REQUIRE(StatusCode::Successful == status);

            Messages::sTexts.clear();

            if (!options.Validation) return;

            Messages::sDestroyInstance = vkDestroyInstance;

            VkDebugUtilsMessengerCreateInfoEXT messengerInfo{};
            messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            messengerInfo.messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            messengerInfo.pfnUserCallback = &collectMessage;
            REQUIRE(VK_SUCCESS == vkCreateDebugUtilsMessengerEXT(volkGetLoadedInstance(), &messengerInfo, nullptr, &Messages::sMessenger));
        }

        VE_DELETE_MOVE_AND_COPY(HeadlessRenderer);

        ~HeadlessRenderer() {
            if (mOptions.Validation) {
                const FunctionOverride destroyInstance(vkDestroyInstance, &destroyMessengerThenInstance);
                mRenderer.reset();
            } else {
                mRenderer.reset();
            }

            CHECK(Messages::sTexts == std::vector<std::string>{});
            CHECK(MemoryTracker::CurrentBytes(MemoryTag::GpuVram) == mGpuBytesBefore);
        }

        [[nodiscard]] Renderer &Get() {
            return *mRenderer;
        }

    private:
        i64 mGpuBytesBefore{ MemoryTracker::CurrentBytes(MemoryTag::GpuVram) };
        HeadlessOptions mOptions;
        Scope<Renderer> mRenderer;
    };

} // namespace Vulkyrie::Tests
