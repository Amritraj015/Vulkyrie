module;

#include "vulkyrie_macros.hpp"

module vulkyrie.memory.memory_system;

import vulkyrie.memory.memory_tracker;
import vulkyrie.core.logger;

namespace Vulkyrie {

    void MemorySystem::Initialize() {
        if constexpr (MemoryTracker::DeepTrackingEnabled()) {
            VINFO("Memory subsystem initialized (cheap-tier counters + deep per-allocation tracking{}).",
                  VE_MEMORY_CALLSTACKS != 0 ? " with callstacks" : ", callstacks off");
        } else {
            VINFO("Memory subsystem initialized (per-subsystem cheap-tier tracking active).");
        }
    }

    void MemorySystem::Shutdown() {
        MemoryTracker::ReportToLog();

        // TODO: This runs before static destruction, so the report still includes every global that hasn't been
        // destroyed yet. It is therefore only information and not a list of leaks (see ReportOutstandingToLog).
        if constexpr (MemoryTracker::DeepTrackingEnabled()) {
            MemoryTracker::ReportOutstandingToLog();
        }
    }

} // namespace Vulkyrie
