// The tests use the `main` in `tests/src/main.cpp` and not the one in `engine/main/main.cpp`. This listener therefore
// starts the job system before the first test, and shuts it down after the last one, before Catch2 cleans up.

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

import vulkyrie.jobs.job_system;

namespace {

    class JobSystemRunListener final : public Catch::EventListenerBase {
    public:
        using EventListenerBase::EventListenerBase;

        void testRunStarting(const Catch::TestRunInfo & /*testRunInfo*/) override {
            Vulkyrie::JobSystemConfig config{};
            // The machine may also run other programs, so let the operating system decide where the threads run.
            config.PinToCores = false;
            Vulkyrie::JobSystem::Initialize(config);
        }

        void testRunEnded(const Catch::TestRunStats & /*testRunStats*/) override {
            Vulkyrie::JobSystem::Shutdown();
        }
    };

} // namespace

CATCH_REGISTER_LISTENER(JobSystemRunListener)
