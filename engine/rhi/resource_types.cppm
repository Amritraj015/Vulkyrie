module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.resource_types;

import std;
import vulkyrie.rhi.formats;
import vulkyrie.core.types.handle;
import vulkyrie.core.utilities.hash_builder;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    /** @brief The shape of a texture, which must match how the shaders that read it declare it.
     *
     * An array may have a single element. `TextureDescriptor::Layers` is 1 for a shape that isn't an array, the number of
     * elements for an array, and 6 for each cube. */
    enum class TextureDimensions : u8 {
        Texture1D,
        Texture1DArray,
        Texture2D,
        Texture2DArray,
        Texture3D,
        CubeMap,
        CubeMapArray,
    };

    enum class TextureUsage : u32 {
        None = 0,
        Sampled = BIT(0),
        Storage = BIT(1),
        RenderTarget = BIT(2),
        DepthStencil = BIT(3),
        CopySrc = BIT(4),
        CopyDst = BIT(5),
        TransientAttach = BIT(6)
    };

    [[nodiscard]] VE_INLINE constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) noexcept {
        return static_cast<TextureUsage>(static_cast<u32>(a) | static_cast<u32>(b));
    }

    [[nodiscard]] VE_INLINE constexpr bool HasFlag(TextureUsage a, TextureUsage b) noexcept {
        return 0 != (static_cast<u32>(a) & static_cast<u32>(b));
    }

    enum class BufferUsage : u32 {
        None = 0,
        Vertex = BIT(0),
        Index = BIT(1),
        Uniform = BIT(2),
        Storage = BIT(3),
        Indirect = BIT(4),
        CopySrc = BIT(5),
        CopyDst = BIT(6),
        DeviceAddress = BIT(7),
    };

    [[nodiscard]] VE_INLINE constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept {
        return static_cast<BufferUsage>(static_cast<u32>(a) | static_cast<u32>(b));
    }

    [[nodiscard]] VE_INLINE constexpr bool HasFlag(BufferUsage a, BufferUsage b) noexcept {
        return 0 != (static_cast<u32>(a) & static_cast<u32>(b));
    }

    enum class MemoryDomain : u8 {
        DeviceLocal,  // VRAM. Everything the GPU reads more than once.
        HostUpload,   // write-combined, CPU-write / GPU-read. Staging + per-frame constants.
        HostReadback, // cached, GPU-write / CPU-read. Query results, screenshots, GPU feedback.
        DeviceUpload, // resizable BAR: VRAM the CPU can write directly, or system memory when that is full. Best for small hot updates.
    };

    struct TextureDescriptor final {
        Extent3D Extents{ 1, 1, 1 };
        u32 Mips{ 1 };
        u32 Layers{ 1 };
        Vulkyrie::Format Format{ Format::Undefined };
        TextureDimensions Dimension{ TextureDimensions::Texture2D };
        SampleCount Samples{ SampleCount::X1 };
        TextureUsage Usage{ TextureUsage::Sampled };

        // StaticString DebugName;

        friend constexpr bool operator==(const TextureDescriptor &, const TextureDescriptor &) = default;
    };

    struct BufferDescriptor final {
        u64 Size{ 0 };
        BufferUsage Usage{ BufferUsage::None };
        MemoryDomain Domain{ MemoryDomain::DeviceLocal };

        // StaticString DebugName;

        friend constexpr bool operator==(const BufferDescriptor &, const BufferDescriptor &) = default;
    };

    // Uses each defaulted `operator==` here, so the module defines it: GCC 16 crashes when a plain file that
    // imports this module is the first to compare two of these.
    static_assert(TextureDescriptor{} == TextureDescriptor{});
    static_assert(BufferDescriptor{} == BufferDescriptor{});

    /** @brief Identifies a texture descriptor registered with the device.
     *
     * Registration is where a descriptor's identity is established - hashed once, deduplicated, sized by the
     * driver - so everything afterwards is an array index. Declaring a transient every frame therefore costs no
     * hashing and no map probing at all; see `TransientRegistry`. */
    using TransientTextureID = Handle<struct TransientTextureTag>;

    /** @brief Identifies a buffer descriptor registered with the device. See `TransientTextureID`. */
    using TransientBufferID = Handle<struct TransientBufferTag>;

    enum class Filter : u8 { Nearest, Linear };
    enum class MipmapMode : u8 { Nearest, Linear };
    enum class AddressMode : u8 { Repeat, MirroredRepeat, ClampToEdge, ClampToBorder };
    enum class BorderColor : u8 { TransparentBlack, OpaqueBlack, OpaqueWhite };

    struct SamplerDescriptor final {
        f32 MipLodBias{ 0.0f };
        f32 MaxAnisotropy{ 1.0f };
        f32 MinLod{ 0.0f };
        f32 MaxLod{ std::numeric_limits<f32>::max() };
        Filter MinFilter{ Filter::Linear };
        Filter MagFilter{ Filter::Linear };
        Vulkyrie::MipmapMode MipmapMode{ MipmapMode::Linear };
        AddressMode AddressU{ AddressMode::Repeat };
        AddressMode AddressV{ AddressMode::Repeat };
        AddressMode AddressW{ AddressMode::Repeat };
        Vulkyrie::BorderColor BorderColor{ BorderColor::TransparentBlack };
        Vulkyrie::CompareOp CompareOp{ CompareOp::Never };
        bool CompareEnable{ false };
    };

    /** @brief The execution-order interval over which a transient resource is live, as positions in the order its
     * producer walks. Two resources whose intervals are disjoint can share one underlying allocation.
     *
     * Shared between the frame graph, which derives the interval while compiling, and `TransientPool`, which uses
     * it to decide whether an existing resource can be handed out again within the same frame. */
    struct ResourceLifetime final {
        u32 FirstUse = 0;
        u32 LastUse = 0;

        [[nodiscard]] constexpr bool Valid() const noexcept {
            return LastUse >= FirstUse;
        }

        /** @brief Whether this interval and `other` never overlap, so one resource can back both. */
        [[nodiscard]] constexpr bool DisjointFrom(ResourceLifetime other) const noexcept {
            return FirstUse > other.LastUse || LastUse < other.FirstUse;
        }

        friend constexpr bool operator==(ResourceLifetime, ResourceLifetime) = default;
    };

    static_assert(std::is_trivially_copyable_v<ResourceLifetime>, "ResourceLifetime must be trivially copyable so it can be passed in registers.");

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const TextureDescriptor &d) noexcept {
        HashBuilder hb;

        return hb.Value(d.Extents.Width)
            .Value(d.Extents.Height)
            .Value(d.Extents.Depth)
            .Value(d.Mips)
            .Value(d.Layers)
            .Value(d.Format)
            .Value(d.Dimension)
            .Value(d.Samples)
            .Value(d.Usage)
            .Finish();
    }

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const BufferDescriptor &d) noexcept {
        HashBuilder hb;

        return hb.Value(d.Size).Value(d.Usage).Value(d.Domain).Finish();
    }

    [[nodiscard]] VE_INLINE constexpr u64 HashDescriptor(const SamplerDescriptor &d) noexcept {
        HashBuilder hb;

        return hb.Value(d.MipLodBias)
            .Value(d.MaxAnisotropy)
            .Value(d.MinLod)
            .Value(d.MaxLod)
            .Value(d.MinFilter)
            .Value(d.MagFilter)
            .Value(d.MipmapMode)
            .Value(d.AddressU)
            .Value(d.AddressV)
            .Value(d.AddressW)
            .Value(d.BorderColor)
            .Value(d.CompareOp)
            .Value(d.CompareEnable)
            .Finish();
    }

} // namespace Vulkyrie
