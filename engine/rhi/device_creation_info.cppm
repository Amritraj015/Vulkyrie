export module vulkyrie.rhi.device_creation_info;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    /** @brief The folders a renderer uses. An empty path means that there is none. */
    struct DeviceDirectories final {
        /** @brief Where compiled pipelines are saved. If empty, nothing is saved. */
        std::filesystem::path Cache{};

        /** @brief Where compiled shaders are loaded from. If empty, none are. */
        std::filesystem::path Shaders{};
    };

    /** @brief Everything a renderer needs to start. Set members by name; the defaults suit a normal application. */
    struct DeviceCreationInfo final {
        /** @brief The application's name and version, for the driver. */
        Vulkyrie::ApplicationInfo ApplicationInfo{};

        /** @brief The window to draw in. Required unless `Headless` is set. */
        Vulkyrie::WindowHandle WindowHandle{};

        /** @brief Only GPUs whose name contains this are used, ignoring case. Empty allows every GPU. */
        std::string DeviceName{};

        /** @brief Where files are loaded from and saved to. */
        Vulkyrie::DeviceDirectories Directories{};

        /** @brief The size to draw at, in pixels. */
        Extent2D FramebufferSize{};

        /** @brief How many threads may record commands, including the main thread. Per-worker storage is sized from it. */
        u32 WorkerCount{ 1 };

        /** @brief Whether presenting waits for the display's refresh. */
        bool EnableVSync{ false };

        /** @brief Draws into an image of `FramebufferSize` instead of a window, and presents nothing. Works without a display. */
        bool Headless{ false };

        /** @brief Whether the graphics API checks the renderer's calls, and what it checks. */
        Vulkyrie::ValidationSettings ValidationSettings{};

        /** @brief Whether the driver receives the names of GPU objects and passes, for tools such as RenderDoc. It always does while
         * validation is on. The names of passes cost time in every frame, so they are left out unless the renderer finds such a tool when it
         * starts. */
        bool EnableDebugNames{ false };

        /** @brief The most buffers that can exist at once. */
        u32 MaxBuffers{ 65536 };

        /** @brief The most buffers the frame graph can own at once. */
        u32 MaxTransientBuffers{ 128 };

        /** @brief The most textures that can exist at once. */
        u32 MaxTextures{ 262144 };

        /** @brief The most textures the frame graph can own at once. */
        u32 MaxTransientTextures{ 128 };

        /** @brief The most pipelines that can exist at once. */
        u32 MaxPipelines{ 16384 };

        /** @brief The most samplers that can exist at once. */
        u32 MaxSamplers{ 256 };
    };

} // namespace Vulkyrie
