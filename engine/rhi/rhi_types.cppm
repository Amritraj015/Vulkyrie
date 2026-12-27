module;

#include "vulkyrie_macros.hpp"

// Only enums that several files in this library share. Anything else gets a file named after it.
export module vulkyrie.rhi.rhi_types;

import vulkyrie.core.types;

export namespace Vulkyrie {

    // enum class IndexType : u8 { UInt8, UInt16, UInt32 };
    // enum class LoadOp : u8 { Load, Clear, DontCare };
    // enum class StoreOp : u8 { Store, DontCare, Resolve };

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
