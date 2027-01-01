module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.resource_types;

import std;
import vulkyrie.rhi.formats;
import vulkyrie.rhi.memory_types;
import vulkyrie.core.utilities.hash_builder;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
import vulkyrie.core.types.static_string;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    /** @brief The shape of a texture. It must match the way in which the shaders that read the texture declare it.
     *
     * `TextureDescriptor::Layers` is 1 for a shape that isn't an array, the number of elements for an array, and 6 for
     * each cube. An array may also have only one element. */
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

    struct TextureDescriptor final {
        Extent3D Extents{ 1, 1, 1 };
        u32 Mips{ 1 };
        u32 Layers{ 1 };
        Vulkyrie::Format Format{ Format::Undefined };
        TextureDimensions Dimension{ TextureDimensions::Texture2D };
        SampleCount Samples{ SampleCount::X1 };
        TextureUsage Usage{ TextureUsage::Sampled };

        friend constexpr bool operator==(const TextureDescriptor &, const TextureDescriptor &) = default;
    };

    struct BufferDescriptor final {
        u64 Size{ 0 };
        BufferUsage Usage{ BufferUsage::None };
        MemoryDomain Domain{ MemoryDomain::DeviceLocal };

        friend constexpr bool operator==(const BufferDescriptor &, const BufferDescriptor &) = default;
    };

    // Each defaulted `operator==` is used here so that this module defines it. GCC 16 crashes if a plain file that
    // imports this module is the first one to compare two of these.
    static_assert(TextureDescriptor{} == TextureDescriptor{});
    static_assert(BufferDescriptor{} == BufferDescriptor{});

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
