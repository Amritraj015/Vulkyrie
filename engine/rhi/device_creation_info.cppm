export module vulkyrie.rhi.device_creation_info;

import std;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    /** @brief The folders a renderer uses. An empty path means that there is none. */
    struct DeviceDirectories final {
        /** @brief The folder in which compiled pipelines are saved. If it is empty, they aren't saved. */
        std::filesystem::path Cache{};

        /** @brief The folder from which compiled shaders are loaded. If it is empty, no shaders are loaded. */
        std::filesystem::path Shaders{};
    };

    /** @brief Everything that a renderer needs to start. Set the members by name. The default values suit a normal
     * application. */
    struct DeviceCreationInfo final {
        /** @brief The name and the version of the application, which are passed to the driver. */
        Vulkyrie::ApplicationInfo ApplicationInfo{};

        /** @brief The window to draw in. It is required unless `Headless` is set. */
        Vulkyrie::WindowHandle WindowHandle{};

        /** @brief Only GPUs whose name contains this text are used, ignoring case. If it is empty, every GPU is
         * allowed. */
        std::string DeviceName{};

        /** @brief Where files are loaded from and saved to. */
        Vulkyrie::DeviceDirectories Directories{};

        /** @brief The size to draw at, in pixels. */
        Extent2D FramebufferSize{};

        /** @brief How many threads may record commands, including the main thread. The renderer allocates its
         * per-thread storage for this many threads. */
        u32 WorkerCount{ 1 };

        /** @brief Whether presenting waits for the display's refresh. */
        bool EnableVSync{ false };

        /** @brief Whether to draw into an image of size `FramebufferSize` instead of a window. Nothing is presented
         * then, so this works without a display. */
        bool Headless{ false };

        /** @brief Whether the graphics API checks the renderer's calls, and what it checks. */
        Vulkyrie::ValidationSettings ValidationSettings{};

        /** @brief Whether the driver receives the names of GPU objects and passes, for tools such as RenderDoc. It
         * always receives them while validation is on.
         *
         * The names of passes cost time in every frame. They are therefore left out unless the renderer finds such a
         * tool when it starts. */
        bool EnableDebugNames{ false };

        /** @brief The maximum number of buffers that can exist at once. */
        u32 MaxBuffers{ 65536 };

        /** @brief The maximum number of buffers that the frame graph can own at once. */
        u32 MaxTransientBuffers{ 128 };

        /** @brief The maximum number of textures that shaders can sample. One of them is reserved for the fallback. The
         * GPU memory for all of them is allocated at startup, up to 64 bytes for each on an AMD GPU. */
        u32 MaxTextures{ 65'536 };

        /** @brief The maximum number of textures that shaders can write. A texture needs one for each mip that is written
         * separately. One of them is reserved for the fallback. */
        u32 MaxStorageTextures{ 1024 };

        /** @brief The maximum number of textures that the frame graph can own at once. */
        u32 MaxTransientTextures{ 128 };

        /** @brief The maximum number of pipelines that can exist at once. */
        u32 MaxPipelines{ 16384 };

        /** @brief The maximum number of samplers that shaders can use. One of them is reserved for the fallback. */
        u32 MaxSamplers{ 256 };
    };

} // namespace Vulkyrie
