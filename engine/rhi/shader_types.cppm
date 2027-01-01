module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.shader_types;

import std;
import vulkyrie.core.utilities.hash_builder;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief The stages that a shader can run in. Each stage is one bit, so they can be combined. */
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

    enum class ShaderTarget : u8 { SpirV, Count };

    struct ShaderKey final {
        u64 SourceHash = 0;
        Vulkyrie::ShaderStage ShaderStage = ShaderStage::None;
        Vulkyrie::ShaderTarget ShaderTarget = ShaderTarget::Count;

        [[nodiscard]] VE_INLINE constexpr bool Valid() const noexcept {
            return 0 != SourceHash;
        }

        friend constexpr bool operator==(const ShaderKey &, const ShaderKey &) = default;
    };

    // The defaulted `operator==` is used here so that this module defines it, because GCC 16 crashes otherwise.
    static_assert(ShaderKey{} == ShaderKey{});

    [[nodiscard]] VE_INLINE constexpr u64 HashShaderKey(const ShaderKey &k) noexcept {
        HashBuilder hb;

        return hb.Value(k.SourceHash).Value(k.ShaderStage).Value(k.ShaderTarget).Finish();
    }

    struct ShaderKeyHasher final {
        [[nodiscard]] VE_INLINE constexpr usize operator()(const ShaderKey &k) const noexcept {
            return static_cast<usize>(HashShaderKey(k));
        }
    };

    /** @brief A compiled shader. It doesn't own the bytes or the name, so both must outlive it. */
    struct ShaderBlob {
        /** @brief The compiled code. */
        std::span<const std::byte> Bytes;

        /** @brief The stage it runs in. */
        ShaderStage Stage{ ShaderStage::Compute };

        /** @brief The name of the shader's entry point. */
        const char *EntryPoint = "main";
    };

} // namespace Vulkyrie
