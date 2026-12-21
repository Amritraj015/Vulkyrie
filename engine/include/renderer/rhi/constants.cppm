module;

#include <limits>

export module vulkyrie.renderer.rhi.constants;

import vulkyrie.types;

export namespace Vulkyrie {

    inline constexpr u32 kInvalidRendererIndex = std::numeric_limits<u32>::max();

}
