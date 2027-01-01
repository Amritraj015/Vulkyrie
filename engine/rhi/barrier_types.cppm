module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.barrier_types;

import std;
import vulkyrie.core.types.handle;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    /** @brief The frame graph's own index for the resource that a planned barrier is for. A backend never sees it,
     * because `EmitBarriers` receives the real image or buffer in an `ImageBarrier` or a `BufferBarrier`. */
    using BarrierResourceID = Handle<struct BarrierResourceTag>;

    /** @brief The pipeline stages in which a resource can be accessed.
     *
     * These are the engine's own stages and not a copy of the flags of one API. Each backend maps them to its own
     * flags. Vulkan, for example, maps them to `VkPipelineStageFlags2`, which has 64 bits. If the engine ever needs
     * more than 32 stages, the underlying type can be widened without changing any code that uses it. */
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

    /** @brief How memory is accessed in those stages. This is separate from `PipelineStage`, as in every explicit
     * graphics API. The stage says when the access happens, and the access says which kind of hazard it can cause. */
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

    /** @brief Every access that writes. Add each new flag that writes here, because otherwise `IsWriteAccess` doesn't
     * recognize it. */
    inline constexpr AccessFlags kWriteAccessFlags = AccessFlags::ShaderStorageWrite | AccessFlags::ColorAttachmentWrite |
                                                     AccessFlags::DepthStencilAttachmentWrite | AccessFlags::TransferWrite | AccessFlags::HostWrite |
                                                     AccessFlags::AccelerationStructureWrite | AccessFlags::MemoryWrite;

    /** @brief Returns whether any of the accesses writes. The next access must wait for a write, even if it accesses
     * the resource in exactly the same way.
     * @param access The accesses to check.
     * @returns True if at least one of them writes. */
    [[nodiscard]] VE_INLINE constexpr bool IsWriteAccess(AccessFlags access) noexcept {
        return HasFlag(access, kWriteAccessFlags);
    }

    /** @brief The layout that an image must be in for an access. An image is always in exactly one layout, so these
     * aren't flags.
     *
     * `Undefined` has two meanings. In a usage, it says that no layout is required, which is the case for buffers and
     * for a usage that wasn't specified. As the old layout of a transition, it says that the contents of the image may
     * be discarded. */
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

    /** @brief How a pass accesses a resource. A backend can turn this into a barrier. */
    struct ResourceUsage {
    public:
        /** @brief The stages that access the resource. */
        PipelineStage Stages{ PipelineStage::None };

        /** @brief The kinds of access that those stages perform. */
        AccessFlags Access{ AccessFlags::None };

        /** @brief The layout that an image must be in. It is `Undefined` for buffers and for a usage that wasn't
         * specified. */
        ImageLayout Layout{ ImageLayout::Undefined };

        /** @brief The queue that the access happens on.
         *
         * Each pass runs on exactly one queue. If two accesses in the same pass name different queues, the graph
         * reports an error. */
        QueueType Queue{ QueueType::Graphics };

        friend constexpr bool operator==(const ResourceUsage &, const ResourceUsage &) = default;
    };

    static_assert(sizeof(ResourceUsage) == 12, "ResourceUsage is expected to pack into 12 bytes.");
    static_assert(std::is_trivially_copyable_v<ResourceUsage>, "ResourceUsage must be trivially copyable.");

    // The defaulted `operator==` is used here so that this module defines it. GCC 16 crashes if a plain file that
    // imports this module is the first one to need it.
    static_assert(ResourceUsage{} == ResourceUsage{});

    /** @brief A transition that the frame graph plans for a resource before a pass runs. During recording, it becomes
     * an `ImageBarrier` or a `BufferBarrier`. All barriers of a pass are then recorded with a single `EmitBarriers`
     * call. */
    struct ResourceBarrier {
    public:
        BarrierResourceID Entry{};

        /** @brief The usage that the resource is currently in. If the resource takes over memory from other resources,
         * this contains all stages and accesses of their last uses, and the layout is `Undefined`. */
        ResourceUsage Before{};

        /** @brief The usage that the next pass needs. */
        ResourceUsage After{};
    };

    /** @brief Moves an image from one usage to the next. If `Before.Layout` is `Undefined`, the old contents of the
     * image may be discarded.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct ImageBarrier final {
        TImage Image{};
        ResourceUsage Before{};
        ResourceUsage After{};
    };

    /** @brief Moves a buffer from one usage to the next. A buffer has no layout, so both layouts stay `Undefined`.
     * @tparam TBuffer The backend's buffer type. */
    template <typename TBuffer> struct BufferBarrier final {
        TBuffer Buffer{};
        ResourceUsage Before{};
        ResourceUsage After{};
    };

} // namespace Vulkyrie
