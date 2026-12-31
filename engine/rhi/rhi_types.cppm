module;

#include "vulkyrie_macros.hpp"

// Only enums that several files in this library share. Anything else gets a file named after it.
export module vulkyrie.rhi.rhi_types;

import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief When a depth or stencil test passes: the new value on the left, the stored one on the right. */
    enum class CompareOp : u8 { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

    /** @brief The roles a GPU queue can have. `Count` is the number of roles, not a role. */
    enum class QueueType : u8 {
#define X(name) name,
        VE_RENDERER_QUEUE_TYPES(X)
#undef X

            Count,
    };

} // namespace Vulkyrie
