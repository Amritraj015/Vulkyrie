module;

#include "vulkyrie_macros.hpp"

export module benchmarks.support.benchmark_support;

import std;
import vulkyrie.jobs.job;
import vulkyrie.jobs.job_system;
import vulkyrie.core.types;

// The code that all benchmarks share: an amount of work that the compiler can't remove, a scope that changes the number
// of workers, and the list of worker counts for benchmarks that compare them.
export namespace Vulkyrie::Bench {

    /** @brief The worker count for `JobSystemScope` that means that there are no workers. All work then runs on the
     * calling thread. The results for other worker counts are compared with this one. */
    inline constexpr u32 SYNCHRONOUS = 0;

    /** @brief The alignment for a variable that several threads change. Without it, the result also depends on what is
     * next to the variable on the stack, and that changes with the length of the program's path. It is two cache lines,
     * because processors load them in pairs. */
    inline constexpr std::size_t SHARED_ALIGNMENT = 2 * VE_CACHE_LINE_SIZE;

    /** @brief How much work an item does, as a number of rounds of `BusyWork`. All benchmarks use these constants, so
     * that their results can be compared. The serial row of each benchmark shows how long a round takes on the current
     * machine. */
    inline constexpr u32 TINY_WORK = 8;
    inline constexpr u32 SMALL_WORK = 64;
    inline constexpr u32 MEDIUM_WORK = 512;

    /** @brief Does a fixed amount of work on the CPU and always returns the same result for the same arguments. Each
     * round is a step of a linear congruential generator followed by a shift. It needs the result of the previous
     * round, so the compiler can't vectorize the loop or move it out of another one. The compiler can't remove the work
     * either, as long as the caller uses the result.
     * @param seed The first value. Pass the index of the item, so that different items do different work.
     * @param rounds How much work to do, such as `TINY_WORK`.
     * @returns The final value, which the caller must use.
     */
    [[nodiscard]] inline u64 BusyWork(u64 seed, u32 rounds) {
        u64 value = seed;

        for (u32 i = 0; i < rounds; ++i) {
            value = (value * 6364136223846793005ULL) + 1442695040888963407ULL;
            value ^= value >> 33U;
        }

        return value;
    }

    /** @brief Restarts the job system with another number of workers, and restores the normal configuration at the end
     * of the scope. Create one before a `BENCHMARK` to measure a certain pool size.
     *
     * The destructor restores the configuration, so that this also happens if a benchmark throws. Otherwise, all later
     * benchmarks would run with the wrong number of workers.
     */
    class JobSystemScope final {
    public:
        /** @brief Restarts the job system with exactly `workerCount` workers.
         * @param workerCount The number of workers. For `SYNCHRONOUS`, the job system stays shut down, and the first
         * `Create` starts one without workers. `Initialize` can't do that, because 0 means "choose automatically"
         * there.
         * @param pinToCores Whether to pin each worker to a core. This makes the results more stable on an idle
         * machine, but distorts them on a busy one. It is off by default, as in the listener.
         */
        explicit JobSystemScope(u32 workerCount, bool pinToCores = false) {
            JobSystem::Shutdown();

            if (SYNCHRONOUS == workerCount) {
                return;
            }

            JobSystemConfig config{};
            config.WorkerCount = workerCount;
            config.PinToCores = pinToCores;
            JobSystem::Initialize(config);
        }

        /** @brief Restarts the job system with any configuration. Use this to change the sizes of its pools.
         * @param config The configuration. Unlike in the other constructor, a `WorkerCount` of 0 means "choose
         * automatically".
         */
        explicit JobSystemScope(const JobSystemConfig &config) {
            JobSystem::Shutdown();
            JobSystem::Initialize(config);
        }

        VE_DELETE_MOVE_AND_COPY(JobSystemScope);

        ~JobSystemScope() {
            JobSystem::Shutdown();

            JobSystemConfig config{};
            config.PinToCores = false;
            JobSystem::Initialize(config);
        }
    };

    /** @brief Returns the worker counts for a benchmark that compares different pool sizes: `SYNCHRONOUS`, then 1, 2,
     * 4, 8 and so on, and finally as many as the machine supports. The list doesn't contain any count twice.
     * @returns The worker counts in ascending order.
     */
    [[nodiscard]] inline std::vector<u32> ScalingWorkerCounts() {
        const u32 cores = std::max(std::thread::hardware_concurrency(), 2U);

        std::vector<u32> counts{ SYNCHRONOUS };

        for (u32 workers = 1; workers < cores; workers *= 2U) {
            counts.push_back(workers);
        }

        // The largest pool uses the whole machine. It has one worker fewer than there are cores, because the main
        // thread runs jobs too.
        counts.push_back(cores - 1U);

        std::sort(counts.begin(), counts.end());
        counts.erase(std::unique(counts.begin(), counts.end()), counts.end());

        return counts;
    }

    /** @brief Returns the text that describes a worker count in the name of a benchmark.
     * @param workerCount The worker count.
     * @returns `"synchronous"` for `SYNCHRONOUS`, and otherwise a text like `"4 workers"`.
     */
    [[nodiscard]] inline std::string WorkerLabel(u32 workerCount) {
        if (SYNCHRONOUS == workerCount) {
            return "synchronous";
        }

        return std::to_string(workerCount) + (1U == workerCount ? " worker" : " workers");
    }

} // namespace Vulkyrie::Bench
