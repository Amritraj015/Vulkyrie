#include "vulkyrie_macros.hpp"

#include <volk.h>

#if defined(VE_DEBUG)
namespace Vulkyrie {
    /** @brief Logs a memory leak that VMA has found. It is only declared here, because its body needs the logger, which
     * must be imported after VMA's header.
     * @param failedCheck The check that failed, as VMA has written it. */
    static void logVmaLeak(const char *failedCheck);
} // namespace Vulkyrie

// Never stop the app here. The validation layer only reports which objects leaked when the device is destroyed, which
// happens after this.
#define VMA_ASSERT_LEAK(expression)                                                                                                                            \
    do {                                                                                                                                                       \
        if (!(expression)) {                                                                                                                                   \
            Vulkyrie::logVmaLeak(#expression);                                                                                                                 \
        }                                                                                                                                                      \
    } while (false)
#endif

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

import std;
import vulkyrie.core.logger;

#if defined(VE_DEBUG)
namespace Vulkyrie {
    static void logVmaLeak(const char *failedCheck) {
        VERROR("[VMA] Leak: {}", failedCheck);
    }
} // namespace Vulkyrie
#endif
