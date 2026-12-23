module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.shader_types;

import vulkyrie.core.utilities.hash_builder;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;

export namespace Vulkyrie {

    enum class ShaderTarget : u8 { SpirV, GlslEs, Count };

    struct ShaderKey final {
        u64 SourceHash = 0;
        u64 DefineHash = 0;
        Vulkyrie::ShaderStage ShaderStage = ShaderStage::None;
        Vulkyrie::ShaderTarget ShaderTarget = ShaderTarget::Count;

        [[nodiscard]] VE_INLINE constexpr bool Valid() const noexcept {
            return 0 != SourceHash;
        }

        friend bool operator==(const ShaderKey &, const ShaderKey &) = default;
    };

    [[nodiscard]] VE_INLINE constexpr u64 HashShaderKey(const ShaderKey &k) noexcept {
        HashBuilder hb;

        return hb.Value(k.SourceHash).Value(k.DefineHash).Value(k.ShaderStage).Value(k.ShaderTarget).Finish();
    }

    struct ShaderKeyHasher final {
        [[nodiscard]] VE_INLINE constexpr usize operator()(const ShaderKey &k) const noexcept {
            return static_cast<usize>(HashShaderKey(k));
        }
    };

} // namespace Vulkyrie
