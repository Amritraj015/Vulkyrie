module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.rhi_types;

import std;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    // enum class IndexType : u8 { UInt8, UInt16, UInt32 };
    // enum class LoadOp : u8 { Load, Clear, DontCare };
    // enum class StoreOp : u8 { Store, DontCare, Resolve };

    /** @brief The stages a shader can run in. Each is one bit, so they can be combined. */
    enum class ShaderStage : u32 {
        None = 0,
        Vertex = BIT(0),
        TessellationControl = BIT(1),
        TessellationEvaluation = BIT(2),
        Geometry = BIT(3),
        Fragment = BIT(4),
        Compute = BIT(5),
        Task = BIT(6),
        Mesh = BIT(7),
        RayTracing = BIT(8),
    };

    /** @brief When a depth or stencil test passes: the new value on the left, the stored one on the right. */
    enum class CompareOp : u8 { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

    /** @brief The roles a GPU queue can have. `Count` is the number of roles, not a role. */
    enum class QueueType : u8 {
#define X(name) name,
        VE_RENDERER_QUEUE_TYPES(X)
#undef X

            Count,
    };

    // -------------------------------------------------------------------

    /** @brief The frame count and what the last frame cost. Only `FrameIndex` is filled in so far. */
    struct RendererStatistics {
        /** @brief How many frames were drawn. A skipped frame doesn't count. */
        u64 FrameIndex{ 0 };

        /** @brief The most GPU memory the frame graph's own resources took at once. */
        u64 TransientBytesPeak{ 0 };

        /** @brief How many passes were added to the frame graph. */
        u32 PassesDeclared{ 0 };

        /** @brief How many of them were left out, because nothing used their results. */
        u32 PassesCulled{ 0 };

        /** @brief How many times barriers were recorded. One batch can hold many. */
        u32 BarrierBatches{ 0 };

        /** @brief How many draw commands were recorded. */
        u32 DrawCalls{ 0 };

        /** @brief How many times a pipeline was bound. */
        u32 PipelineBinds{ 0 };

        /** @brief CPU time spent recording commands, in milliseconds. */
        f32 CpuRecordMs{ 0.0f };

        /** @brief CPU time spent compiling the frame graph, in milliseconds. */
        f32 GraphCompileMs{ 0.0f };

        /** @brief GPU time of the whole frame, in milliseconds. */
        f32 GpuFrameMs{ 0.0f };

        /** @brief Whether the frame graph reused the plan of an earlier frame. */
        bool PlanCacheHit{ false };
    };

    /** @brief One compiled shader. Owns nothing: the bytes and the name must outlive it. */
    struct ShaderBlob {
        /** @brief The compiled code. */
        std::span<const std::byte> bytes;

        /** @brief The stage it runs in. */
        ShaderStage stage = ShaderStage::Compute;

        /** @brief The function the GPU starts at. */
        std::string_view entryPoint = "main";

        /** @brief Identifies the contents. Computed when the shader is compiled, not when it's loaded. */
        u64 contentHash = 0;
    };

    // -------------------------------------------------------------------

    /** @brief The colour of one pixel, 0 to 255 per channel. */
    struct Rgba8 final {
        u8 R{ 0 };
        u8 G{ 0 };
        u8 B{ 0 };
        u8 A{ 0 };

        /** @brief Returns whether every channel is equal. */
        friend constexpr bool operator==(const Rgba8 &, const Rgba8 &) = default;
    };

    // Uses the defaulted `operator==` here, so the module defines it: GCC 16 crashes when a plain file that imports this
    // module is the first to compare two of these.
    static_assert(Rgba8{} == Rgba8{});

    /** @brief A picture copied from the GPU. */
    struct CapturedImage final {
        /** @brief The size in pixels. */
        Extent2D Extents{};

        /** @brief Every pixel, row by row from the top left, with nothing between the rows. */
        std::vector<Rgba8> Pixels;

        /** @brief Returns one pixel. Both coordinates must be inside the picture; nothing checks them.
         * @param x Counts from the left.
         * @param y Counts from the top. */
        [[nodiscard]] VE_INLINE const Rgba8 &At(usize x, usize y) const {
            return Pixels[y * Extents.Width + x];
        }
    };

    // -------------------------------------------------------------------

    /** @brief Everything a renderer needs to start. Set members by name; the defaults suit a normal application. */
    struct DeviceCreationInfo final {
        /** @brief The application's name and version, for the driver. */
        Vulkyrie::ApplicationInfo ApplicationInfo{};

        /** @brief The window to draw in. Required unless `Headless` is set. */
        Vulkyrie::WindowHandle WindowHandle{};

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
