export module vulkyrie.core.types.application_types;

import std;
import vulkyrie.core.types;
import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    struct WindowHandle final {
        WindowHandle(void *nativeWindow = nullptr, void *nativeDisplay = nullptr)
            : NativeWindow(nativeWindow)
            , NativeDisplay(nativeDisplay) {
        }

        void *NativeWindow;
        void *NativeDisplay;
    };

    struct Extent2D {
        u32 Width{ 0 };
        u32 Height{ 0 };

        constexpr Extent2D() = default;

        explicit constexpr Extent2D(u32 width, u32 height) noexcept
            : Width(width)
            , Height(height) {
        }

        friend constexpr bool operator==(const Extent2D &, const Extent2D &) = default;
    };

    struct Extent3D final : Extent2D {
        u32 Depth{ 0 };

        constexpr Extent3D() = default;

        explicit constexpr Extent3D(Extent2D extent2D, u32 depth) noexcept
            : Extent2D(extent2D.Width, extent2D.Height)
            , Depth(depth) {
        }

        explicit constexpr Extent3D(u32 width, u32 height, u32 depth) noexcept
            : Extent2D(width, height)
            , Depth(depth) {
        }

        friend constexpr bool operator==(const Extent3D &, const Extent3D &) = default;
    };

    // The defaulted `operator==` is used here so that this module defines it. GCC 16 crashes if a plain file that
    // imports this module is the first one to compare two of these.
    static_assert(Extent2D{} == Extent2D{});
    static_assert(Extent3D{} == Extent3D{});

    struct DirectorySettings {
        /** @brief The cache directory for the application. */
        std::optional<std::filesystem::path> CacheDirectory{ std::nullopt };

        /** @brief The shader assets directory for the application. */
        std::optional<std::filesystem::path> ShaderDirectory{ std::nullopt };
    };

    struct WindowProps final {
    public:
        /** @brief The dimensions for the window to be created. */
        Extent2D Dimensions;

        /** @brief Title of the window. */
        StaticString Title;

        /** @brief Whether to enable vertical synchronization (VSync) for the window. */
        bool EnableVSync = true;
    };

    struct ValidationSettings {
        /** @brief Whether the graphics API checks every call that the renderer makes. It is on in Debug builds and off
         * in Release. Running an app with `--validation=on` or `--validation=off` overrides it. */
#if defined(VE_DEBUG)
        bool Enabled = true;
#else
        bool Enabled = false;
#endif

        std::unordered_set<std::string> Features{
            // TODO: Read these from a config file instead.
            // "gpuav" (int64, timeline semaphores, scalar block layout, 8/16-bit storage)
            "core", "thread_safety", "sync", "sync_submit_time", "best_practices",
        };

        bool Has(const std::string &f) const {
            return Features.contains(f.data());
        }
    };

    struct GraphicsSettings {
        Vulkyrie::ValidationSettings ValidationSettings{};
        Extent2D WindowDimensions{ 800, 600 };
        GraphicsAPI API{ GraphicsAPI::Vulkan };
        bool EnableVSync{ false };

        /** @brief Only GPUs whose name contains this text are used, ignoring case. If it is empty, every GPU is
         * allowed. Running an app with `--device=<part of the name>` overrides it. */
        std::string DeviceName{};

        /** @brief Whether tools such as RenderDoc show GPU objects and passes by name. It is on in Debug builds and off
         * in Release. It is always on while validation is on, because the messages use the names. Running an app with
         * `--debug-names=on` or `--debug-names=off` overrides it. */
#if defined(VE_DEBUG)
        bool EnableDebugNames{ true };
#else
        bool EnableDebugNames{ false };
#endif
    };

    struct AudioSettings {
        u8 Volume{ 50 };
    };

    struct KeyboardSettings {};

    enum class MouseSensitivity : u8 { One = 1, Two, Three, Four, Five, Six, Seven, Eight, Nine, Ten };

    struct MouseSettings {
        MouseSensitivity SensitivityX = MouseSensitivity::One;
        MouseSensitivity SensitivityY = MouseSensitivity::One;
    };

    struct Version final {
        u32 Major{ 0 };
        u32 Minor{ 0 };
        u32 Patch{ 1 };

        constexpr Version() noexcept = default;

        constexpr Version(u32 major, u32 minor, u32 patch) noexcept
            : Major(major)
            , Minor(minor)
            , Patch(patch) {
        }

        std::string ToString() const {
            return std::format("v{}.{}.{}", Major, Minor, Patch);
        }
    };

    struct ApplicationInfo {
        StaticString Name;
        Vulkyrie::Version Version;
    };

    struct ApplicationSettings {
        ApplicationInfo GeneralSettings;
        Vulkyrie::GraphicsSettings GraphicsSettings;
        Vulkyrie::AudioSettings AudioSettings;
        Vulkyrie::KeyboardSettings KeyboardSettings;
        Vulkyrie::MouseSettings MouseSettings;
        Vulkyrie::DirectorySettings DirectorySettings;
    };

} // namespace Vulkyrie
