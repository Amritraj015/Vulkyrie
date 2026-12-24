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

    enum class CompareOp : u8 { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

    enum class DeviceStatus : u8 {
        Uninitialized,     // Nothing has been waited for yet
        Unknown,           // The driver failed without a reason; stop rendering
        Ok,                // Device OK
        Lost,              // Unrecoverable for this device; recreate everything
        OutOfDeviceMemory, // A submit or a wait ran out of GPU memory; stop rendering
        OutOfHostMemory,   // A submit or a wait ran out of CPU memory; stop rendering
        ValidationFailed,  // The graphics API's validation rejected the call; stop rendering
        Timeout,           // A wait gave up before the GPU finished
    };

    enum class QueueType : u8 {
#define X(name) name,
        VE_RENDERER_QUEUE_TYPES(X)
#undef X

            Count,
    };

    // -------------------------------------------------------------------
    struct RendererStatistics {
        u64 FrameIndex = 0;
        u64 TransientBytesPeak = 0;
        u32 PassesDeclared = 0;
        u32 PassesCulled = 0;
        u32 BarrierBatches = 0;
        u32 DrawCalls = 0;
        u32 PipelineBinds = 0;
        f32 CpuRecordMs = 0.0f;
        f32 GraphCompileMs = 0.0f;
        f32 GpuFrameMs = 0.0f;
        bool PlanCacheHit = false;
    };

    struct ShaderBlob {
        std::span<const std::byte> bytes;
        ShaderStage stage = ShaderStage::Compute;
        std::string_view entryPoint = "main";
        u64 contentHash = 0; // computed by the cooker, not at load time
    };

    // -------------------------------------------------------------------

    /** @brief Everything a renderer needs to start. Set members by name; the defaults suit a normal application. */
    struct DeviceCreationInfo final {
        Vulkyrie::ApplicationInfo ApplicationInfo{};
        Vulkyrie::WindowHandle WindowHandle{};

        /** @brief The size to draw at, in pixels. */
        Extent2D FramebufferSize{};

        /** @brief How many threads may record commands, including the main thread. Per-worker storage is sized from it. */
        u32 WorkerCount = 1;

        bool EnableVSync = false;

        Vulkyrie::ValidationSettings ValidationSettings{};

        u32 MaxBuffers = 65536;
        u32 MaxTransientBuffers = 128;
        u32 MaxTextures = 262144;
        u32 MaxTransientTextures = 128;
        u32 MaxPipelines = 16384;
        u32 MaxSamplers = 256;
    };

} // namespace Vulkyrie
