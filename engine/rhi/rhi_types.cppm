module;

#include "vulkyrie_macros.hpp"

// This file is only for enums that several files in this library share. Everything else gets a file that is named after
// it.
export module vulkyrie.rhi.rhi_types;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief When a depth or stencil test passes. The comparison has the new value on the left and the stored value on
     * the right. */
    enum class CompareOp : u8 { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

    /** @brief The types of GPU queues. `Count` is the number of types, not a type. */
    enum class QueueType : u8 {
#define X(name) name,
        VE_RENDERER_QUEUE_TYPES(X)
#undef X

            Count,
    };

} // namespace Vulkyrie
