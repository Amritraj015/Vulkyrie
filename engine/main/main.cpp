#include "vulkyrie_macros.hpp"

import std;
import vulkyrie.application.application;
import vulkyrie.jobs.job_system;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.memory.memory_system;
import vulkyrie.core.types;

#define VE_TERMINATE_ON_FAILURE(expr)                                                                                                                          \
    do {                                                                                                                                                       \
        Vulkyrie::StatusCode _s = (expr);                                                                                                                      \
        if (Vulkyrie::StatusCode::Successful != _s) return std::to_underlying(_s);                                                                             \
    } while (false)

int main(i32 argc, char **argv) {
    // Initialize the logger sub-system.
    VE_TERMINATE_ON_FAILURE(Vulkyrie::Logger::InitializeLogger(Vulkyrie::LoggerType::Console));

    // Initialize the memory sub-system. Allocations are already counted before this. Later phases will also set up
    // budgets and the allocator hooks of other libraries here.
    Vulkyrie::MemorySystem::Initialize();

    // Initialize the job sub-system. This must come after the memory sub-system, so that its pools are tracked. It must
    // also shut down before the memory sub-system, so that all workers have ended before the memory report is printed.
    VE_TERMINATE_ON_FAILURE(Vulkyrie::JobSystem::Initialize());

    const Vulkyrie::StatusCode statusCode = Vulkyrie::Engine::Run(std::span{ argv, static_cast<usize>(argc) });

    // Join every worker before the memory report, so that no counter changes while it is read.
    Vulkyrie::JobSystem::Shutdown();

    // Print the memory report of each sub-system. Later phases will also check for leaks here.
    Vulkyrie::MemorySystem::Shutdown();

    return std::to_underlying(statusCode);
}
