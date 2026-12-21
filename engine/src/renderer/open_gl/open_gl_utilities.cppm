module;

#include "vulkyrie_macros.h"

#include <glad/glad.h>

export module vulkyrie.renderer.open_gl.open_gl_utilities;

import vulkyrie.renderer.rhi.access;
import vulkyrie.renderer.rhi.pipeline_types;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.rhi.formats;

// #include "renderer/texture_sampler_wrap_mode.h"
// #include "renderer/texture_filter_mode.h"
export namespace Vulkyrie {

    [[nodiscard]] GLenum ToGLInternalFormat(Format format) noexcept;
    [[nodiscard]] GLenum ToGLBaseFormat(Format format) noexcept;
    [[nodiscard]] GLenum ToGLType(Format format) noexcept;
    [[nodiscard]] GLenum ToGLCompareOp(CompareOp compareOp) noexcept;
    [[nodiscard]] GLenum ToGLBlendFactor(BlendFactor blend) noexcept;
    [[nodiscard]] GLenum ToGLBlendOp(BlendOp blendOp) noexcept;
    [[nodiscard]] GLenum ToGLTopology(PrimitiveTopology topology) noexcept;

    // The whole barrier story on this tier: state -> glMemoryBarrier bit.
    [[nodiscard]] GLbitfield ToGLMemoryBarrierBit(ResourceState state) noexcept;

    // constexpr GLenum ToOpenGLSamplerWrapMode(TextureSamplerWrapMode mode) {
    //     switch (mode) {
    //         case TextureSamplerWrapMode::Repeat:
    //             return GL_REPEAT;
    //         case TextureSamplerWrapMode::MirroredRepeat:
    //             return GL_MIRRORED_REPEAT;
    //         case TextureSamplerWrapMode::ClampToEdge:
    //             return GL_CLAMP_TO_EDGE;
    //         case TextureSamplerWrapMode::ClampToBorder:
    //             return GL_CLAMP_TO_BORDER;
    //     }
    //
    //     return GL_REPEAT;
    // }
    //
    // constexpr GLenum ToOpenGLTextureFilterMode(TextureFilterMode mode) {
    //     switch (mode) {
    //         case TextureFilterMode::Nearest:
    //             return GL_NEAREST;
    //         case TextureFilterMode::Linear:
    //             return GL_LINEAR;
    //     }
    //
    //     return GL_LINEAR;
    // }

} // namespace Vulkyrie
