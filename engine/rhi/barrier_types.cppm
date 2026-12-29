module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.barrier_types;

import std;
import vulkyrie.core.types.handle;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    /** @brief Identifies the resource a barrier applies to, in whatever numbering the barrier's producer uses.
     *
     * The frame graph passes its resource-entry ids through here. A backend uses this only to correlate a barrier
     * with a resource it has already been handed - it is not an index into any backend-owned storage. */
    using BarrierResourceID = Handle<struct BarrierResourceTag>;

    /** @brief Pipeline stages an access can happen in.
     *
     * Engine-side and backend-agnostic: these are the stages the engine models, not a mirror of any one API's bits.
     * A backend maps them to its own - Vulkan to `VkPipelineStageFlags2`, which is 64 bits wide and sparsely
     * populated, so a dense engine enum both compresses better and survives that API's next expansion. The
     * underlying type is an implementation detail; widening it if the engine ever outgrows 32 stages changes no
     * call site. */
    enum class PipelineStage : u32 {
        None = 0,
        DrawIndirect = BIT(0),
        VertexInput = BIT(1),
        VertexShader = BIT(2),
        TessellationControlShader = BIT(3),
        TessellationEvaluationShader = BIT(4),
        GeometryShader = BIT(5),
        FragmentShader = BIT(6),
        EarlyFragmentTests = BIT(7),
        LateFragmentTests = BIT(8),
        ColorAttachmentOutput = BIT(9),
        ComputeShader = BIT(10),
        TaskShader = BIT(11),
        MeshShader = BIT(12),
        RayTracingShader = BIT(13),
        AccelerationStructureBuild = BIT(14),
        Copy = BIT(15),
        Blit = BIT(16),
        Resolve = BIT(17),
        Clear = BIT(18),
        Host = BIT(19),
        AllGraphics = BIT(20),
        AllCommands = BIT(21),
    };

    [[nodiscard]] VE_INLINE constexpr PipelineStage operator|(PipelineStage a, PipelineStage b) noexcept {
        return static_cast<PipelineStage>(static_cast<u32>(a) | static_cast<u32>(b));
    }

    VE_INLINE constexpr PipelineStage &operator|=(PipelineStage &a, PipelineStage b) noexcept {
        return a = a | b;
    }

    [[nodiscard]] VE_INLINE constexpr PipelineStage operator&(PipelineStage a, PipelineStage b) noexcept {
        return static_cast<PipelineStage>(static_cast<u32>(a) & static_cast<u32>(b));
    }

    [[nodiscard]] VE_INLINE constexpr bool HasFlag(PipelineStage a, PipelineStage b) noexcept {
        return 0 != (static_cast<u32>(a) & static_cast<u32>(b));
    }

    /** @brief How memory is touched in those stages. Separate from `PipelineStage` for the same reason the two are
     * separate in every explicit API: the stage says when, the access says what kind of hazard it can form. */
    enum class AccessFlags : u32 {
        None = 0,
        IndirectCommandRead = BIT(0),
        IndexRead = BIT(1),
        VertexAttributeRead = BIT(2),
        UniformRead = BIT(3),
        InputAttachmentRead = BIT(4),
        ShaderSampledRead = BIT(5),
        ShaderStorageRead = BIT(6),
        ShaderStorageWrite = BIT(7),
        ColorAttachmentRead = BIT(8),
        ColorAttachmentWrite = BIT(9),
        DepthStencilAttachmentRead = BIT(10),
        DepthStencilAttachmentWrite = BIT(11),
        TransferRead = BIT(12),
        TransferWrite = BIT(13),
        HostRead = BIT(14),
        HostWrite = BIT(15),
        AccelerationStructureRead = BIT(16),
        AccelerationStructureWrite = BIT(17),
        MemoryRead = BIT(18),
        MemoryWrite = BIT(19),
    };

    [[nodiscard]] VE_INLINE constexpr AccessFlags operator|(AccessFlags a, AccessFlags b) noexcept {
        return static_cast<AccessFlags>(static_cast<u32>(a) | static_cast<u32>(b));
    }

    VE_INLINE constexpr AccessFlags &operator|=(AccessFlags &a, AccessFlags b) noexcept {
        return a = a | b;
    }

    [[nodiscard]] VE_INLINE constexpr AccessFlags operator&(AccessFlags a, AccessFlags b) noexcept {
        return static_cast<AccessFlags>(static_cast<u32>(a) & static_cast<u32>(b));
    }

    [[nodiscard]] VE_INLINE constexpr bool HasFlag(AccessFlags a, AccessFlags b) noexcept {
        return 0 != (static_cast<u32>(a) & static_cast<u32>(b));
    }

    /** @brief Every access that writes. A new flag that writes must be added here, or `IsWriteAccess` misses it. */
    inline constexpr AccessFlags kWriteAccessFlags = AccessFlags::ShaderStorageWrite | AccessFlags::ColorAttachmentWrite |
                                                     AccessFlags::DepthStencilAttachmentWrite | AccessFlags::TransferWrite | AccessFlags::HostWrite |
                                                     AccessFlags::AccelerationStructureWrite | AccessFlags::MemoryWrite;

    /** @brief Tells whether any of the accesses writes. The next access must wait for a write, even if it does exactly the same.
     * @param access The accesses to check.
     * @returns True if at least one of them writes. */
    [[nodiscard]] VE_INLINE constexpr bool IsWriteAccess(AccessFlags access) noexcept {
        return HasFlag(access, kWriteAccessFlags);
    }

    /** @brief The layout an image must be in for an access. Not a flag set - an image is in exactly one layout.
     *
     * `Undefined` doubles as "no layout requirement", which is what a buffer access and an unspecified usage both
     * carry, and as the layout a discard transitions from. */
    enum class ImageLayout : u8 {
        Undefined = 0,
        General,
        ColorAttachment,
        DepthStencilAttachment,
        DepthStencilReadOnly,
        ShaderReadOnly,
        TransferSource,
        TransferDestination,
        Present,
    };

    /** @brief How a pass touches a resource, in terms a backend can turn into a barrier. */
    struct ResourceUsage {
    public:
        /** @brief The stages that touch the resource. */
        PipelineStage Stages{ PipelineStage::None };

        /** @brief The kinds of access those stages make. */
        AccessFlags Access{ AccessFlags::None };

        /** @brief The layout an image must be in; `Undefined` for buffers and for an unspecified usage. */
        ImageLayout Layout{ ImageLayout::Undefined };

        /** @brief The queue the access happens on.
         *
         * Really a property of the pass rather than of one access - a pass runs on exactly one queue - which is why
         * two accesses in a pass disagreeing about it is an assertion rather than something to merge. */
        QueueType Queue{ QueueType::Graphics };

        friend constexpr bool operator==(const ResourceUsage &, const ResourceUsage &) = default;
    };

    static_assert(sizeof(ResourceUsage) == 12, "ResourceUsage is expected to pack into 12 bytes.");
    static_assert(std::is_trivially_copyable_v<ResourceUsage>, "ResourceUsage must be trivially copyable.");

    // Uses the defaulted `operator==` here, so the module defines it: GCC 16 crashes when a plain file that imports this
    // module is the first to need it.
    static_assert(ResourceUsage{} == ResourceUsage{});

    /** @brief A single transition the backend must emit before a pass runs. The frame graph batches these so that
     * execution makes one `EmitBarriers` call per pass rather than one per resource. */
    struct ResourceBarrier {
    public:
        BarrierResourceID Entry{};

        /** @brief The usage the resource is currently in. If it takes over another resource's memory, this is instead
         * every stage and access of the previous owners' last uses, with the layout `Undefined`. */
        ResourceUsage Before{};

        /** @brief The usage the upcoming pass requires. */
        ResourceUsage After{};
    };

    /** @brief One image going from one use to the next. If `Before.Layout` is `Undefined`, its old contents don't matter.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct ImageBarrier final {
        TImage Image{};
        ResourceUsage Before{};
        ResourceUsage After{};
    };

    /** @brief One buffer going from one use to the next. A buffer has no layout, so both stay `Undefined`.
     * @tparam TBuffer The backend's buffer type. */
    template <typename TBuffer> struct BufferBarrier final {
        TBuffer Buffer{};
        ResourceUsage Before{};
        ResourceUsage After{};
    };

} // namespace Vulkyrie
