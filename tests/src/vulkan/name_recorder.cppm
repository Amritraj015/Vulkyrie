module;

#include "vulkyrie_macros.hpp"

#include <volk.h>
#include <catch2/catch_test_macros.hpp>

export module tests.vulkan.name_recorder;

import std;
import vulkyrie.core.types;

export namespace Vulkyrie::Tests {

    /** @brief The name of an object, as the driver receives it. */
    struct RecordedName final {
        VkObjectType Type;
        u64 Handle;
        std::string Name;

        bool operator==(const RecordedName &) const = default;
    };

    /** @brief Records every object name that the driver receives, because Vulkan has no function that returns one.
     * Create it after the device, because creating the device loads the function that this replaces. */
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

        /** @brief Returns whether the driver received this name. */
        [[nodiscard]] bool Contains(const RecordedName &name) const {
            return std::ranges::contains(sNames, name);
        }

        /** @brief Returns whether the driver received a name for an object of this type. */
        [[nodiscard]] bool ContainsType(VkObjectType type) const {
            return std::ranges::contains(sNames, type, &RecordedName::Type);
        }

    private:
        static VKAPI_ATTR VkResult VKAPI_CALL record(VkDevice device, const VkDebugUtilsObjectNameInfoEXT *info) {
            sNames.push_back({ info->objectType, info->objectHandle, info->pObjectName });

            return sDriver(device, info);
        }

        static inline PFN_vkSetDebugUtilsObjectNameEXT sDriver{ nullptr };
        static inline std::vector<RecordedName> sNames{};
    };

} // namespace Vulkyrie::Tests
