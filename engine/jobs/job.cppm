module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.jobs.job;

import std;
import vulkyrie.core.types;
import vulkyrie.memory.memory_tag;

export namespace Vulkyrie {

    /** @brief The cache line size that the job system assumes. It keeps job slots that different threads use at the
     * same time on separate cache lines, which prevents false sharing. It is a fixed constant instead of
     * `std::hardware_destructive_interference_size`, because that value may differ between compiler versions and would
     * change the ABI. */
    inline constexpr std::size_t VE_CACHE_LINE_SIZE = 64;

    /** @brief How many bytes of a job's captured callable can be stored inside the job. A larger capture is a compile
     * error, so a job never allocates heap memory. */
    inline constexpr std::size_t JOB_PAYLOAD_CAPACITY = 64;

    /** @brief The index of a `JobHandle` that refers to no job. */
    inline constexpr std::size_t INVALID_JOB_INDEX = ~std::size_t{ 0 };

    /** @brief The edge index that marks the end of a job's successor list. */
    inline constexpr u32 INVALID_JOB_EDGE = ~u32{ 0 };

    /** @brief The list head that is stored in `Job::FirstEdge` once the job has finished and the finishing thread has
     * taken its successor list. A dependency that is added after this point is already satisfied. */
    inline constexpr u32 JOB_EDGE_LIST_CLOSED = INVALID_JOB_EDGE - 1;

    /** @brief Packs a job's generation and the head of its successor list into the single `u64` that `Job::FirstEdge`
     * stores.
     *
     * The generation lets the CAS that adds an edge also check that the slot still belongs to the intended job. Without
     * it, a predecessor could finish and its slot could be reused between the handle check and the CAS. The edge would
     * then silently be added to an unrelated new job.
     * @param generation The generation of the slot that the head belongs to.
     * @param head The first edge index, `INVALID_JOB_EDGE`, or `JOB_EDGE_LIST_CLOSED`.
     * @returns The packed value for `Job::FirstEdge`.
     */
    [[nodiscard]] VE_INLINE constexpr u64 PackEdgeHead(u32 generation, u32 head) {
        return (static_cast<u64>(generation) << 32U) | static_cast<u64>(head);
    }

    /** @brief A handle to a job slot. The index locates the slot, and the generation tells apart the jobs that use the
     * same slot one after another. A stale handle is therefore always detected and never refers to a newer job by
     * accident. */
    struct JobHandle {
    public:
        std::size_t Index = INVALID_JOB_INDEX;
        u32 Generation = 0;

        /** @brief Returns whether this handle refers to a job slot. The handle may still be stale.
         * @returns True if the handle came from `JobSystem::Create` or `JobSystem::Run`.
         */
        [[nodiscard]] VE_INLINE constexpr bool IsValid() const {
            return Index != INVALID_JOB_INDEX;
        }

        [[nodiscard]] constexpr bool operator==(const JobHandle &) const = default;
    };

    /** @brief One unit of work. It holds a type-erased callable, which is stored without a heap allocation, and the
     * scheduling state: the dependency count, the head of the successor list, the completion flag and the generation.
     * The slots live in a fixed pool inside the job system and are reused, each time with a new generation.
     *
     * The first cache line holds the scheduling state and the function pointers, which several threads access at the
     * same time. The second cache line holds only the captured callable. `alignas` prevents false sharing between
     * neighboring slots.
     */
    struct alignas(VE_CACHE_LINE_SIZE) Job {
    public:
        using InvokeFn = void (*)(void *);

        /** @brief The number of unfinished prerequisites, plus one until the job is scheduled. `Create` sets that extra
         * one, so the job can never start before `Schedule` removes it. The job is ready when this reaches zero. */
        std::atomic<u32> PendingDependencies{ 0 };

        /** @brief The head of the lock-free successor list, tagged with the generation (see `PackEdgeHead`). The head
         * is `JOB_EDGE_LIST_CLOSED` once the finishing thread has taken the list, and in free slots. */
        std::atomic<u64> FirstEdge{ PackEdgeHead(0, JOB_EDGE_LIST_CLOSED) };

        /** @brief Increases each time the slot is claimed. Handles are checked against it. */
        std::atomic<u32> Generation{ 0 };

        /** @brief True once the job has run, and in free slots. */
        std::atomic<bool> Finished{ true };

        /** @brief The memory tag of the thread that created the job. The job runs under a `MemoryScope` with this tag,
         * so its allocations count for the right subsystem. */
        MemoryTag Tag = MemoryTag::Untagged;

        /** @brief Invokes the callable stored in `Payload`. */
        InvokeFn Invoke = nullptr;

        /** @brief Destroys the callable stored in `Payload`. It is null if the captures are trivially destructible. */
        InvokeFn Destroy = nullptr;

        /** @brief The storage for the captured callable. */
        alignas(VE_CACHE_LINE_SIZE) std::byte Payload[JOB_PAYLOAD_CAPACITY];

        /** @brief Move-constructs a callable into `Payload` and sets the two function pointers. The caller must own the
         * slot, which means that it was just claimed and isn't scheduled yet.
         * @tparam TFunc The callable type. Its decayed type must fit into `JOB_PAYLOAD_CAPACITY` bytes.
         * @param fn The callable to store. The job calls it as `fn()`.
         */
        template <typename TFunc> void Emplace(TFunc &&fn) {
            using TCallable = std::decay_t<TFunc>;

            static_assert(std::is_invocable_v<TCallable &>, "Job callables are invoked with no arguments: fn().");
            static_assert(sizeof(TCallable) <= JOB_PAYLOAD_CAPACITY,
                          "Job capture exceeds JOB_PAYLOAD_CAPACITY (64 bytes). Shrink the capture (capture pointers/indices, not values).");
            static_assert(alignof(TCallable) <= VE_CACHE_LINE_SIZE, "Job capture is over-aligned beyond the payload's cache-line alignment.");
            static_assert(std::is_nothrow_move_constructible_v<TCallable>, "Job captures must be nothrow-move-constructible.");

            std::construct_at(reinterpret_cast<TCallable *>(static_cast<void *>(Payload)), std::forward<TFunc>(fn));
            Invoke = &InvokeTrampoline<TCallable>;
            Destroy = std::is_trivially_destructible_v<TCallable> ? nullptr : &DestroyTrampoline<TCallable>;
        }

    private:
        template <typename TCallable> static void InvokeTrampoline(void *payload) {
            (*std::launder(reinterpret_cast<TCallable *>(payload)))();
        }

        template <typename TCallable> static void DestroyTrampoline(void *payload) {
            std::destroy_at(std::launder(reinterpret_cast<TCallable *>(payload)));
        }
    };

    static_assert(sizeof(Job) == 2 * VE_CACHE_LINE_SIZE, "Job is expected to occupy exactly two cache lines: state + payload.");

} // namespace Vulkyrie
