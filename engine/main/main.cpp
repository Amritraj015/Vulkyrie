#include "vulkyrie_macros.hpp"

import std;
import vulkyrie.application.application;
import vulkyrie.jobs.job_system;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.debug.profiler;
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

    // Initialize the memory sub-system (attribution already works via static storage; this sets up
    // reporting and, in later phases, budgets and third-party allocator hooks).
    Vulkyrie::MemorySystem::Initialize();

    // Initialize the job sub-system (worker pool + task graph). Must come after the memory
    // sub-system so the pools are tracked, and shut down before it so workers are joined before
    // the shutdown report is emitted.
    VE_TERMINATE_ON_FAILURE(Vulkyrie::JobSystem::Initialize());

    VLKY_PROFILE_BEGIN_SESSION("Game Loop", "profile_game_loop.json");
    const Vulkyrie::StatusCode statusCode = Vulkyrie::Engine::Run(std::span{ argv, static_cast<usize>(argc) });
    VLKY_PROFILE_END_SESSION();

    // Join every worker before the memory report so no counter is read mid-flight.
    Vulkyrie::JobSystem::Shutdown();

    // Emit the per-subsystem memory report (and, in later phases, the leak check).
    Vulkyrie::MemorySystem::Shutdown();

    return std::to_underlying(statusCode);
}
