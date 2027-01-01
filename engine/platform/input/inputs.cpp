module;

#include "vulkyrie_macros.hpp"

#include <GLFW/glfw3.h>

module vulkyrie.platform.platform;

import std;
import vulkyrie.core.logger;

namespace Vulkyrie {

    namespace {

        /** @brief The window that the input functions read from. `BindInputWindow` sets it. */
        GLFWwindow *gInputWindow = nullptr;

    } // namespace

    [[nodiscard]] bool IsKeyPressed(const KeyCode key) {
        VASSERT(nullptr != gInputWindow, "Input polled with no window bound.");
        return glfwGetKey(gInputWindow, static_cast<u16>(key)) == GLFW_PRESS;
    }

    [[nodiscard]] bool IsMouseButtonPressed(const MouseButton button) {
        VASSERT(nullptr != gInputWindow, "Input polled with no window bound.");
        return glfwGetMouseButton(gInputWindow, static_cast<u8>(button)) == GLFW_PRESS;
    }

    [[nodiscard]] std::pair<f32, f32> GetMousePosition() {
        VASSERT(nullptr != gInputWindow, "Input polled with no window bound.");

        double xpos, ypos;

        glfwGetCursorPos(gInputWindow, &xpos, &ypos);

        return { static_cast<f32>(xpos), static_cast<f32>(ypos) };
    }

    void BindInputWindow(void *nativeWindow) noexcept {
        gInputWindow = static_cast<GLFWwindow *>(nativeWindow);
    }

} // namespace Vulkyrie
