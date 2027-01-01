// The benchmarks use the `main` of Catch2 and not the one in `engine/main/main.cpp`. This listener therefore starts the
// parts of the engine that must be initialized explicitly. It starts them once before the first benchmark and shuts
// them down after the last one.
//
// If a benchmark needs another part of the engine, initialize that part here.

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

import vulkyrie.jobs.job_system;
import vulkyrie.core.logger;

namespace {

    class BenchmarkRunListener final : public Catch::EventListenerBase {
    public:
        using EventListenerBase::EventListenerBase;

        void testRunStarting(const Catch::TestRunInfo & /*testRunInfo*/) override {
            // Without a logger, nobody would see the warnings of the engine. A benchmark could then measure a slow path
            // without anyone noticing, for example because a pool is exhausted or a thread couldn't be pinned to its
            // core.
            (void)Vulkyrie::Logger::InitializeLogger(Vulkyrie::LoggerType::Console);

            Vulkyrie::JobSystemConfig config{};
            config.PinToCores = false; // JobSystemScope explains why.
            Vulkyrie::JobSystem::Initialize(config);
        }

        void testRunEnded(const Catch::TestRunStats & /*testRunStats*/) override {
            Vulkyrie::JobSystem::Shutdown();
        }
    };

} // namespace

CATCH_REGISTER_LISTENER(BenchmarkRunListener)
