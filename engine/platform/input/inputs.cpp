module;

#include "vulkyrie_macros.h"

#include <GLFW/glfw3.h>

module vulkyrie.platform.input.inputs;

import std;
import vulkyrie.core.logger;

namespace Vulkyrie {

    namespace {

        /** @brief The window the input functions poll; set by `detail::BindInputWindow`. */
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

    void detail::BindInputWindow(void *nativeWindow) noexcept {
        gInputWindow = static_cast<GLFWwindow *>(nativeWindow);
    }

} // namespace Vulkyrie
