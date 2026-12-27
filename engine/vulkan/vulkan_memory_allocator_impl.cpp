#include "vulkyrie_macros.hpp"

#include <volk.h>

#if defined(VE_DEBUG)
namespace Vulkyrie {
    /** @brief Logs a leak that VMA found. Its body needs the logger's import, which must come after VMA's header.
     * @param failedCheck The check that failed, as VMA wrote it. */
    static void logVmaLeak(const char *failedCheck);
} // namespace Vulkyrie

// Never stop the app here: the validation layer names what leaked only when the device is destroyed, which comes after this.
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
