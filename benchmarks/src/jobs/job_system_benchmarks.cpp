// Measures what the scheduler costs, and whether more workers really finish more work. The benchmarks answer three
// questions, in this order:
// - What does a job cost that does nothing? This is the minimum for every other result in this file.
// - What does a dependency between two jobs add to that?
// - Does the same amount of work finish faster with more workers?
//
// Run them in Release. A Debug build measures the unoptimized code and not the design.

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/benchmark/catch_chronometer.hpp>
#include <catch2/catch_test_macros.hpp>

import std;
import benchmarks.support.benchmark_support;
import vulkyrie.jobs.job_system;
import vulkyrie.core.types;
import vulkyrie.jobs.job;

using namespace Vulkyrie;

namespace {

    /** The batches are much smaller than the default pool of 8,192 slots. If a benchmark used up all slots, it would
     * measure how the job system recovers from that, and not the scheduler. */
    constexpr u32 kBatchJobs = 1024;
    constexpr u32 kFanWidth = 256;
    constexpr u32 kChainLength = 256;
    constexpr u32 kScalingJobs = 512;

} // namespace

TEST_CASE("Job dispatch overhead", "[jobs]") {
    alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> sink{ 0 };

    // The time from submitting a single job until it is finished. This is what a caller pays that can't submit its jobs
    // as a batch. It includes the part of Wait that runs other jobs, because the calling thread often runs the job
    // itself.
    BENCHMARK("Run + Wait, one empty job") {
        const JobHandle handle = JobSystem::Run([&sink] { sink.fetch_add(1, std::memory_order_relaxed); });
        JobSystem::Wait(handle);
        return sink.load(std::memory_order_relaxed);
    };

    // This measures the throughput and not the latency, because all jobs are submitted before the first wait. Divide
    // the result by kBatchJobs to get the cost of scheduling one job.
    BENCHMARK_ADVANCED("Run + Wait, 1024 empty jobs")(Catch::Benchmark::Chronometer meter) {
        std::vector<JobHandle> handles;
        handles.reserve(kBatchJobs);

        meter.measure([&handles, &sink] {
            handles.clear();

            for (u32 i = 0; i < kBatchJobs; ++i) {
                handles.push_back(JobSystem::Run([&sink] { sink.fetch_add(1, std::memory_order_relaxed); }));
            }

            for (const JobHandle &handle : handles) {
                JobSystem::Wait(handle);
            }

            return handles.size();
        });
    };
}

TEST_CASE("Dependency graph shapes", "[jobs]") {
    alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> sink{ 0 };

    // Fan-in: one job depends on kFanWidth other jobs. The difference between this row and the one above with the same
    // number of jobs is the cost of AddDependency. It consists of allocating an edge, and of releasing the dependent
    // job when the others finish.
    BENCHMARK_ADVANCED("Fan-out 256 + join")(Catch::Benchmark::Chronometer meter) {
        meter.measure([&sink] {
            const JobHandle join = JobSystem::Create([] {});

            for (u32 i = 0; i < kFanWidth; ++i) {
                const JobHandle child = JobSystem::Create([&sink] { sink.fetch_add(1, std::memory_order_relaxed); });
                JobSystem::AddDependency(join, child);
                JobSystem::Schedule(child);
            }

            JobSystem::Schedule(join);
            JobSystem::Wait(join);

            return sink.load(std::memory_order_relaxed);
        });
    };

    // The opposite extreme: each job waits for the previous one, so nothing can run in parallel. This measures how
    // quickly a finished job releases the next one.
    BENCHMARK_ADVANCED("Chain of 256")(Catch::Benchmark::Chronometer meter) {
        std::vector<JobHandle> chain;
        chain.reserve(kChainLength);

        meter.measure([&chain, &sink] {
            chain.clear();

            for (u32 i = 0; i < kChainLength; ++i) {
                chain.push_back(JobSystem::Create([&sink] { sink.fetch_add(1, std::memory_order_relaxed); }));

                if (i > 0) {
                    JobSystem::AddDependency(chain[i], chain[i - 1]);
                }
            }

            // Schedule the last job first, so that nothing can run before the first job is scheduled.
            for (u32 i = kChainLength; i-- > 1;) {
                JobSystem::Schedule(chain[i]);
            }

            JobSystem::Schedule(chain[0]);
            JobSystem::Wait(chain[kChainLength - 1]);

            return chain.size();
        });
    };
}

TEST_CASE("Job throughput scales with worker count", "[jobs][scaling]") {
    // The most important measurement: a fixed amount of work, run with different pool sizes from no workers up to one
    // per core. Ideally, each doubling of the workers halves the time. Where that stops, the overhead per job starts to
    // outweigh the work per job.
    alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> sink{ 0 };

    for (const u32 workers : Bench::ScalingWorkerCounts()) {
        const Bench::JobSystemScope scope(workers);

        BENCHMARK_ADVANCED("512 jobs of MEDIUM_WORK - " + Bench::WorkerLabel(workers))(Catch::Benchmark::Chronometer meter) {
            std::vector<JobHandle> handles;
            handles.reserve(kScalingJobs);

            meter.measure([&handles, &sink] {
                handles.clear();

                for (u32 i = 0; i < kScalingJobs; ++i) {
                    handles.push_back(JobSystem::Run([&sink, i] { sink.fetch_add(Bench::BusyWork(i, Bench::MEDIUM_WORK), std::memory_order_relaxed); }));
                }

                for (const JobHandle &handle : handles) {
                    JobSystem::Wait(handle);
                }

                return sink.load(std::memory_order_relaxed);
            });
        };
    }
}
