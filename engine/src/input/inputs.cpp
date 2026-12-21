module;

#include "vulkyrie_macros.h"

#include <utility>

#include <GLFW/glfw3.h>

module vulkyrie.input.inputs;

import vulkyrie.core.application;

namespace Vulkyrie {

    [[nodiscard]] bool IsKeyPressed(const KeyCode key) {
        return glfwGetKey(static_cast<GLFWwindow *>(Application::GetSingleton().GetWindowHandle()), static_cast<u16>(key)) == GLFW_PRESS;
    }

    [[nodiscard]] bool IsMouseButtonPressed(const MouseButton button) {
        return glfwGetMouseButton(static_cast<GLFWwindow *>(Application::GetSingleton().GetWindowHandle()), static_cast<u8>(button)) == GLFW_PRESS;
    }

    [[nodiscard]] std::pair<f32, f32> GetMousePosition() {
        double xpos, ypos;

        glfwGetCursorPos(static_cast<GLFWwindow *>(Application::GetSingleton().GetWindowHandle()), &xpos, &ypos);

        return { static_cast<f32>(xpos), static_cast<f32>(ypos) };
    }

} // namespace Vulkyrie
