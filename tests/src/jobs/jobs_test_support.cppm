module;

#include "vulkyrie_macros.hpp"

export module tests.jobs.jobs_test_support;

import vulkyrie.jobs.job_system;

// Helpers for tests that restart the job system with their own configuration. The configuration is restored in a
// destructor, because a failed assertion leaves the test with an exception. Without that, all following tests would run
// with the wrong configuration, and one failure would cause many others.
export namespace Vulkyrie::Tests {

    /** @brief Restores the configuration of the run listener at the end of the scope, which is an automatic number of
     * workers without pinning. Create one in every test that calls `JobSystem::Shutdown` or `JobSystem::Initialize`. */
    class JobSystemConfigRestorer final {
    public:
        JobSystemConfigRestorer() = default;

        VE_DELETE_MOVE_AND_COPY(JobSystemConfigRestorer);

        ~JobSystemConfigRestorer() {
            JobSystem::Shutdown();

            // This must be the same configuration as in jobs_test_listener.cpp.
            JobSystemConfig config{};
            config.PinToCores = false;
            JobSystem::Initialize(config);
        }
    };

} // namespace Vulkyrie::Tests
