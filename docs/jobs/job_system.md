# The Job System

A lock-free, work-stealing job system with dependency-graph scheduling. It is the engine's only
sanctioned way to run work across threads — physics islands, broadphase queries, asset loads,
anything that can be split into independent (or dependency-ordered) units of work goes through
`JobSystem`, not raw `std::thread`.

This document explains the public API, the terminology the code and its comments use, and how the
scheduler actually works internally. It is meant to be read alongside the modules, not instead of
them — code snippets here are illustrative; the modules are the source of truth.

## Table of contents

- [Design goals](#design-goals)
- [Terminology](#terminology)
- [Public API](#public-api)
  - [`JobHandle`](#jobhandle)
  - [`JobSystemConfig`](#jobsystemconfig)
  - [`JobSystem`](#jobsystem)
  - [`Job` (the payload container)](#job-the-payload-container)
  - [`ParallelFor` / `ParallelForRange`](#parallelfor--parallelforrange)
- [Building dependency graphs](#building-dependency-graphs)
- [Internals](#internals)
  - [Architecture at a glance](#architecture-at-a-glance)
  - [The job pool and generational handles](#the-job-pool-and-generational-handles)
  - [Scheduling: pending dependencies and the successor list](#scheduling-pending-dependencies-and-the-successor-list)
  - [The completion cascade](#the-completion-cascade)
  - [Dispatch: where a ready job actually runs](#dispatch-where-a-ready-job-actually-runs)
  - [The Chase-Lev work-stealing deque](#the-chase-lev-work-stealing-deque)
  - [The edge pool: a lock-free free list](#the-edge-pool-a-lock-free-free-list)
  - [Idle workers: spin, yield, sleep](#idle-workers-spin-yield-sleep)
  - [`Wait`: assisting instead of blocking](#wait-assisting-instead-of-blocking)
  - [Pool exhaustion and the stall guard](#pool-exhaustion-and-the-stall-guard)
  - [Lifecycle: explicit init, lazy bootstrap, foreign threads](#lifecycle-explicit-init-lazy-bootstrap-foreign-threads)
  - [Memory tag propagation](#memory-tag-propagation)
- [Design invariants worth remembering](#design-invariants-worth-remembering)
- [See also](#see-also)

## Design goals

- **Lock-free on the hot path.** No mutex is taken to create, schedule, or run a job. The only
  mutex in the system (`gLifecycleMutex`) guards `Initialize`/`Shutdown`, which are rare,
  serialized-by-nature operations.
- **Work-stealing.** Each participating thread owns a private queue; idle threads steal from
  others instead of contending on a shared one.
- **Dependency-graph scheduling**, not just a thread pool. A job can depend on others; the
  scheduler runs it exactly when its dependencies are met, with no central scheduler thread.
- **Graceful degradation.** With zero workers — or before `Initialize` is ever called — jobs run
  synchronously and deterministically on the calling thread. No code path spawns a thread without
  an explicit `Initialize`.
- **Allocation-free jobs.** A job's captured state lives inline in a fixed-size payload; a capture
  too large to fit is a compile error, never a silent heap allocation.

## Terminology

The code (and its comments) lean on a specific vocabulary. This section is the glossary; later
sections assume you've read it.

| Term | Meaning |
|---|---|
| **Job** | One schedulable unit of work: a type-erased callable plus scheduling state. Represented by the [`Job`](../../engine/jobs/job.cppm) struct, stored in a fixed pool. |
| **Slot** | A single element of the job pool (`Job[MaxJobs]`). Slots are claimed, used, and recycled — never allocated or freed individually. |
| **Handle** (`JobHandle`) | A `{index, generation}` pair identifying a job. Outlives the job itself; see [generational handles](#the-job-pool-and-generational-handles). |
| **Generation** | A counter bumped every time a slot is claimed. Distinguishes "this handle refers to the job that used to be in this slot" from "this handle refers to what's in the slot *now*". |
| **Create** | Claims a slot and stores a callable. The job exists but will not run until scheduled. |
| **Schedule** | Releases a created job to run once its dependencies are met. |
| **Run** | `Create` + `Schedule` in one call, for jobs with no dependencies. |
| **Dependency / predecessor / successor** | If job B depends on job A, A is B's *predecessor* and B is A's *successor*. B will not run until every predecessor it was told about (via `AddDependency`) has finished. |
| **Edge** | One dependency relationship, represented by a `JobEdge` node in the [edge pool](#the-edge-pool-a-lock-free-free-list). Threaded into the predecessor's *successor list*. |
| **Successor list** | The linked list of edges hanging off a job, threaded through `Job::FirstEdge`. Walked once, when the job finishes, to release everything waiting on it. |
| **PendingDependencies** | An atomic counter on each job: how many things must happen before it can run. Starts at 1 (held by `Create`, released by `Schedule`) plus one more per `AddDependency` call. The job becomes *ready* the instant this reaches 0. |
| **Ready** | A job whose `PendingDependencies` has reached zero. Ready jobs are immediately handed to the scheduler (see [dispatch](#dispatch-where-a-ready-job-actually-runs)) — there is no separate "ready but not yet dispatched" state. |
| **Dispatch** | The act of handing a ready job to `OnJobReady`, which either queues it or runs it inline. |
| **Finish** | What happens after a job's callable returns: its slot is marked reusable and its successor list is walked (see [the completion cascade](#the-completion-cascade)). |
| **Worker** | A thread owned by the job system: the main thread (worker 0) or a spawned pool thread (workers 1..N). Each owns exactly one queue. |
| **Foreign thread** | Any thread the job system does not own. Has no queue; work it schedules runs inline, synchronously, on that thread. |
| **Queue** ([`JobQueue`](../../engine/jobs/job_queue.cppm)) | A fixed-capacity Chase-Lev work-stealing deque, one per worker. Holds *packed handles* of ready jobs. |
| **Owner** | The thread that owns a given `JobQueue`. Only the owner pushes/pops at the deque's "bottom". |
| **Thief** | Any thread stealing from a queue it doesn't own, via the deque's "top". |
| **Assist** | Run one job found by scanning queues (own first, then random victims), rather than sleeping or blocking. Both idle workers and a thread inside `Wait` assist. |
| **Packed handle** | A `JobHandle` compressed into a single `u64` (`{generation:32, index:32}`) for cheap atomic transport through queues and edges. |
| **Synchronous / inline execution** | Running a job immediately on the calling thread instead of queuing it — the path taken with zero workers, on foreign threads, or when a queue is full. |
| **Chunk** (`ParallelFor`) | One contiguous sub-range of a parallel loop's index space, dispatched as one job. See [`ChunkCountFor`](../../engine/jobs/parallel_for.cppm)/`ChunkRangeFor`. |
| **Grain size** | The target number of loop items per chunk, passed to `ParallelFor`/`ParallelForRange`. |
| **Memory tag / scope** | The engine's allocation-attribution mechanism (`MemoryTag`, `VE_MEMORY_SCOPE`). The job system captures the submitting thread's tag and re-establishes it while the job runs, so worker-side allocations attribute correctly. |
| **Eventcount** | The `WorkSignal` atomic idle workers `wait()` on. Bumped on every push so a wakeup can never be missed, even if the sleeper hasn't started waiting yet. |
| **Futex-sleep** | Sleeping via `std::atomic<T>::wait`, which the standard library backs with a futex on Linux (an OS wait queue keyed on an address) rather than a spin loop. |
| **Treiber stack** | A classic lock-free stack (push/pop via CAS on a head pointer). Used for the edge free list. |
| **ABA tagging** | Pairing a Treiber stack's head index with a monotonically incrementing tag, so a CAS cannot be fooled by the head cycling back to a value it held before (the "ABA problem"). |
| **CAS** | Compare-and-swap: the atomic primitive (`compare_exchange_weak`/`_strong`) every lock-free structure here is built from. |
| **Stall guard** (`ExhaustionStallGuard`) | Detects a pool (jobs or edges) that has been exhausted with no possible way to recover, and aborts loudly rather than livelocking forever. |
| **Lazy bootstrap / implicit instance** | If any `JobSystem` entry point is used before `Initialize`, a zero-worker synchronous instance is created automatically. It is transparently replaced if `Initialize` is called later. |

## Public API

Everything here lives in [`job_system.cppm`](../../engine/jobs/job_system.cppm) unless noted.

### `JobHandle`

```cpp
struct JobHandle {
    std::size_t Index = INVALID_JOB_INDEX;
    u32 Generation = 0;

    bool IsValid() const;       // Index != INVALID_JOB_INDEX (does not prove non-stale)
    bool operator==(const JobHandle &) const = default;
};
```

A value type you pass around freely — store it in a container, hand it to another system, compare
it. `IsValid()` only tells you the handle names *some* slot; it says nothing about whether that
slot still holds the job the handle was minted for. See
[generational handles](#the-job-pool-and-generational-handles) for how staleness is actually
detected — every API below handles a stale or invalid handle safely (never a crash, never
undefined behavior).

### `JobSystemConfig`

```cpp
struct JobSystemConfig {
    u32 WorkerCount = 0;    // 0 => hardware_concurrency() - 1 (main thread is worker 0)
    bool PinToCores = true; // Pin worker i to core i. Failure is a warning, never fatal.
    u32 MaxJobs = 8192;     // Job pool size, rounded up to a power of two.
    u32 MaxEdges = 8192;    // Dependency-edge pool size.
};
```

Passed to `Initialize`. `MaxJobs`/`MaxEdges` must exceed **peak in-flight** jobs/edges — see
[pool exhaustion](#pool-exhaustion-and-the-stall-guard) for exactly what "in-flight" means and why
a builder that creates a whole graph before scheduling any of it needs headroom for the entire
graph.

### `JobSystem`

A static facade — there is no instance to construct, only global lifecycle calls and job
operations.

**Lifecycle**

```cpp
static StatusCode JobSystem::Initialize(const JobSystemConfig &config = {});
static void JobSystem::Shutdown();
static bool JobSystem::IsInitialized();
```

Call `Initialize` once, early (right after the memory subsystem), and `Shutdown` once, late (right
before its report). `Initialize` on top of an already-explicit instance returns
`StatusCode::JobSystemAlreadyInitialized` and changes nothing; on top of a
[lazily-bootstrapped](#lifecycle-explicit-init-lazy-bootstrap-foreign-threads) implicit instance it
silently replaces it and returns `StatusCode::Successful`.

**Introspection**

```cpp
static u32 JobSystem::WorkerCount();        // Spawned workers + 1 (the main thread)
static u32 JobSystem::CurrentWorkerIndex(); // 0 = main thread, 1..N = pool workers,
                                             // INVALID_WORKER_INDEX = a foreign thread
```

**Creating and scheduling work**

```cpp
template <typename TFunc> [[nodiscard]] static JobHandle JobSystem::Create(TFunc &&fn);
static void JobSystem::AddDependency(JobHandle job, JobHandle dependsOn);
static void JobSystem::Schedule(JobHandle job);
template <typename TFunc> static JobHandle JobSystem::Run(TFunc &&fn); // Create + Schedule
```

- `Create` claims a slot and stores `fn` (invoked as `fn()`); the job will not run until scheduled.
  `fn`'s decayed type must be nothrow-move-constructible and fit in `JOB_PAYLOAD_CAPACITY` (64
  bytes) — both are compile-time `static_assert`s in [`Job::Emplace`](../../engine/jobs/job.cppm), not runtime checks.
- `AddDependency(job, dependsOn)` must be called **after** creating `job` and **before**
  scheduling it. `dependsOn` may be in any state; if it has already finished, the dependency is
  satisfied immediately.
- `Schedule` releases the job to run once every dependency added via `AddDependency` is satisfied.
  A job with no dependencies runs as soon as it's scheduled (subject to queue availability).
- `Run` is the common case: no dependencies, run as soon as possible.

**Waiting and querying**

```cpp
static void JobSystem::Wait(JobHandle job);
[[nodiscard]] static bool JobSystem::IsComplete(JobHandle job);
```

`Wait` blocks the calling thread until `job` finishes — but it does so by
[**assisting**](#wait-assisting-instead-of-blocking) (running other jobs), not by parking. This is
what makes "a job creates and waits on another job" safe: the waiting thread stays useful instead
of deadlocking. Both functions treat invalid or stale handles as already finished.

### `Job` (the payload container)

[`job.cppm`](../../engine/jobs/job.cppm) defines the pool element itself. You rarely touch this type directly — `Create`
does — but its layout explains several of the internal invariants:

```mermaid
flowchart TB
    subgraph L0["Cache line 0 (64 bytes) — scheduling state, what other threads contend on"]
        direction TB
        A["PendingDependencies : atomic&lt;u32&gt;"]
        B["FirstEdge : atomic&lt;u64&gt;  { generation:32, edgeHead:32 }"]
        C["Generation : atomic&lt;u32&gt;"]
        D["Finished : atomic&lt;bool&gt;"]
        E["Tag : MemoryTag"]
        F["Invoke / Destroy : function pointers"]
    end
    subgraph L1["Cache line 1 (64 bytes) — inline payload"]
        G["Payload (64 bytes) : captured callable, placement-constructed"]
    end
```

A `static_assert` in `job.cppm` pins `sizeof(Job) == 2 * VE_CACHE_LINE_SIZE` — exactly two cache
lines, and `alignas(VE_CACHE_LINE_SIZE)` on the struct keeps neighboring pool slots from
false-sharing. Splitting scheduling state from payload this way means a thread spinning on another
job's `Finished`/`PendingDependencies` never touches the cache line holding that job's captured
data.

`JOB_PAYLOAD_CAPACITY` (64 bytes) is deliberately small: it forces jobs to capture *references to*
their working set (pointers, indices, small structs) rather than copies of it, which is both
cheaper and is what keeps jobs allocation-free.

### `ParallelFor` / `ParallelForRange`

[`parallel_for.cppm`](../../engine/jobs/parallel_for.cppm) is a convenience layer built entirely on the public
`JobSystem` API above — it introduces no new scheduling mechanism.

```cpp
template <typename TFunc> void ParallelForRange(u32 count, u32 grainSize, TFunc &&fn);
// fn(chunkIndex, begin, end) once per chunk

template <typename TFunc> void ParallelFor(u32 count, u32 grainSize, TFunc &&fn);
// fn(index) once per index — built on ParallelForRange
```

The partition is **pure and machine-independent**: `ChunkCountFor(count, grainSize)` and
`ChunkRangeFor(count, chunkCount, chunkIndex)` depend only on their arguments and the fixed
constant `MAX_PARALLEL_FOR_CHUNKS` (1024) — never on the hardware. The same loop produces the same
chunk boundaries on a 4-core machine and a 32-core machine; only *scheduling* differs. This is
what makes `ChunkedOutput<T>` (per-chunk output buffers, merged in ascending chunk order) a
deterministic collection primitive regardless of worker count.

Implementation, in full:

```cpp
template <typename TFunc> void ParallelForRange(u32 count, u32 grainSize, TFunc &&fn) {
    const u32 chunkCount = ChunkCountFor(count, grainSize);
    if (chunkCount == 0) return;
    if (chunkCount == 1) { fn(0, 0, count); return; }

    const JobHandle join = JobSystem::Create([] {});
    for (u32 chunk = 0; chunk < chunkCount; ++chunk) {
        const IndexRange range = ChunkRangeFor(count, chunkCount, chunk);
        const JobHandle handle = JobSystem::Create([&fn, chunk, range] { fn(chunk, range.Begin, range.End); });
        JobSystem::AddDependency(join, handle);
        JobSystem::Schedule(handle);
    }
    JobSystem::Schedule(join);
    JobSystem::Wait(join);
}
```

A single **fan-in**: one job per chunk, all gating an empty `join` job, then `Wait(join)` — which,
per the [assist mechanism](#wait-assisting-instead-of-blocking), means the calling thread runs
chunks itself rather than sitting idle. The chunk jobs capture `fn` by reference, which is safe
only because `ParallelForRange` does not return until every chunk (and therefore every use of
`fn`) has completed.

## Building dependency graphs

The three-call shape (`Create` → `AddDependency` → `Schedule`) composes into arbitrary DAGs.
**Scheduling order never matters — only edges do**; you can create a chain and schedule it tail
first, or schedule every node before any dependency resolves, and the result is identical.

**A chain** (`A → B → C`):

```mermaid
flowchart LR
    A[Job A] --> B[Job B] --> C[Job C]
```

```cpp
const JobHandle a = JobSystem::Create([] { /* ... */ });
const JobHandle b = JobSystem::Create([] { /* ... */ });
const JobHandle c = JobSystem::Create([] { /* ... */ });

JobSystem::AddDependency(b, a);
JobSystem::AddDependency(c, b);

JobSystem::Schedule(c); // order doesn't matter
JobSystem::Schedule(b);
JobSystem::Schedule(a);

JobSystem::Wait(c);
```

**A diamond** (fan-out then fan-in, `A → {B, C} → D`):

```mermaid
flowchart TD
    A[Job A] --> B[Job B]
    A --> C[Job C]
    B --> D[Job D]
    C --> D
```

```cpp
JobSystem::AddDependency(b, a);
JobSystem::AddDependency(c, a);
JobSystem::AddDependency(d, b);
JobSystem::AddDependency(d, c);
```

`D` runs exactly once, only after both `B` and `C` have finished — `PendingDependencies` on `D`
started at 3 (`Create`'s +1, plus one per `AddDependency`) and only reaches zero once `Schedule`
and both predecessors have each contributed a decrement.

**A job that creates and waits on another job** (safe, by design):

```cpp
const JobHandle outer = JobSystem::Run([] {
    const JobHandle inner = JobSystem::Run([] { /* ... */ });
    JobSystem::Wait(inner); // assists rather than blocking — cannot deadlock
});
JobSystem::Wait(outer);
```

## Internals

Everything below lives in [`job_system.cpp`](../../engine/jobs/job_system.cpp) (an anonymous
namespace holding all implementation detail) and the private module
[`job_queue.cppm`](../../engine/jobs/job_queue.cppm).

### Architecture at a glance

A single global `JobSystemState*` (`gState`), published through an atomic pointer so the
[lazy-bootstrap](#lifecycle-explicit-init-lazy-bootstrap-foreign-threads) check is race-free from
any thread. It owns:

- **The job pool** — `Job[MaxJobs]`, rounded up to a power of two.
- **The edge pool** — `JobEdge[MaxEdges]`.
- **One `JobQueue` per participating thread** — index 0 is the main thread's, 1..N are workers'.
- **The worker `std::jthread`s themselves.**
- **The counters that every new job changes:** the cursors for claiming slots and edges, the edge pool's free list, and
  `WorkSignal`. They have cache lines of their own, because a write takes a cache line away from every other core, and
  each worker that searches for work keeps reading the members above. They start at a multiple of two lines, because
  processors load them in pairs.

```mermaid
flowchart TB
    subgraph Pools["Preallocated pools (sized once, at Initialize)"]
        JP[("Job pool (MaxJobs slots)<br/>recycled by generation")]
        EP[("Edge pool (MaxEdges entries)<br/>recycled via a free list")]
    end

    subgraph Threads["One Chase-Lev deque per participating thread — any thread may steal from any other"]
        direction LR
        M["Main Thread<br/>(Worker 0) — JobQueue #0"]
        W1["Worker 1<br/>JobQueue #1"]
        W2["Worker 2<br/>JobQueue #2"]
        Wn["Worker N<br/>JobQueue #N"]
    end

    M <-.-> W1
    M <-.-> W2
    M <-.-> Wn
    W1 <-.-> W2
    W1 <-.-> Wn
    W2 <-.-> Wn

    Threads -.-> Pools
```

Every worker (`WorkerMain`) runs the same loop: try to find and run one job (own queue first, then
steal), and if nothing is found, spin briefly then futex-sleep. There is **no central scheduler
thread** — the scheduler is a property of how jobs release each other, described next.

### The job pool and generational handles

`AcquireSlot` (backing `Create`) claims a slot with a bump cursor (`NextJobSlot`, wrapping via
`JobIndexMask`) and a CAS on that slot's `Finished` flag (`true → false`, i.e. "free → claimed"):

```cpp
const u64 cursor = state.NextJobSlot.fetch_add(1, std::memory_order_relaxed);
const auto index = cursor & state.JobIndexMask;
Job &job = state.Jobs[index];

bool expected = true;
if (!job.Finished.compare_exchange_strong(expected, false, ...)) continue; // slot still in use, try the next
```

If the CAS wins, the slot is ours: bump its `Generation`, reset `PendingDependencies` to 1 (the
count `Schedule` will later release), reset `FirstEdge` to an empty, open successor list, capture
the calling thread's memory tag, and return `JobHandle{index, generation}`.

**Why the generation exists**: slots are recycled the moment a job finishes — there is no delay,
no epoch reclamation, no deferred free. A `JobHandle` can therefore easily outlive the job it names
(store it, and by the time you use it, that slot may hold a completely different job). Every API
that takes a handle (`ResolveJob`, `AddDependency`, `Schedule`, `Wait`, `IsComplete`) compares the
handle's `Generation` against the slot's *current* `Generation` before trusting it. A mismatch
means "stale" and is handled as "already finished" — never as undefined behavior, and never by
touching the wrong job's data.

### Scheduling: pending dependencies and the successor list

Every job's `PendingDependencies` (an `atomic<u32>`) is the entire scheduling mechanism — there is
no separate ready-queue-of-not-yet-ready-jobs. It starts at **1**, held by `Create` specifically so
a job can never start before `Schedule` releases it, even with zero declared dependencies.

`AddDependency(job, dependsOn)`:

1. Asserts `job`'s `PendingDependencies >= 1` (i.e. it hasn't been scheduled yet — the required
   call order).
2. If `dependsOn` has already finished (or is stale/invalid), does nothing further — the
   dependency is already satisfied.
3. Otherwise, increments `job`'s `PendingDependencies` and pushes a `JobEdge` onto `dependsOn`'s
   **successor list** (`Job::FirstEdge`, a lock-free singly-linked list built with a CAS loop).

`Schedule(job)` decrements `PendingDependencies` by exactly one (releasing `Create`'s hold).
**Whichever decrement — `Schedule`'s or a finishing predecessor's — brings the counter to zero
dispatches the job.** There's no ordering requirement between them; the last one to arrive wins the
race to call `OnJobReady`.

`Job::FirstEdge` packs two things into one `atomic<u64>` via `PackEdgeHead(generation, head)`:
the job's own generation, and the head index of its successor list (or the sentinels
`INVALID_JOB_EDGE` / `JOB_EDGE_LIST_CLOSED`). Tagging the head with the generation matters because
of a race window: a predecessor could finish and get recycled into a brand-new job *between* a
successor validating the handle and actually CAS-pushing its edge onto `FirstEdge`. Without the
generation check baked into that CAS, the edge could silently attach to a completely unrelated
later job.

### The completion cascade

`FinishJob` is where the scheduler actually "runs" — there's no other code that decides what to
execute next. It:

1. Atomically swaps `FirstEdge` to `JOB_EDGE_LIST_CLOSED` (grabbing the successor list's current
   head in the same operation) and sets `Finished = true` — after this, the slot is fair game for
   `AcquireSlot` to recycle.
2. Walks the successor list. For each edge: frees the edge back to the pool, decrements that
   successor's `PendingDependencies`, and if that decrement reaches zero, dispatches the successor
   via `OnJobReady`.

```mermaid
flowchart LR
    Exec["ExecutePackedJob(job)"] --> Fin["FinishJob(job)"]
    Fin --> Close["Swap FirstEdge → JOB_EDGE_LIST_CLOSED<br/>(atomically grabs the old head)"]
    Fin --> MarkDone["Finished = true<br/>(slot now recyclable)"]
    Close --> Walk["Walk successor edges"]
    Walk --> FreeE["FreeEdge(edge)"]
    Walk --> Dec["successor.PendingDependencies -= 1"]
    Dec -->|reaches 0| Ready["OnJobReady(successor)"]
    Dec -->|"still &gt; 0"| StillWaiting["still waiting on other predecessors"]
    Ready --> Exec
```

This is a **mutual recursion** — `ExecutePackedJob → FinishJob → OnJobReady → ExecutePackedJob` —
which is exactly what makes the fully-synchronous (zero-worker) mode work: with no queue to push
to, `OnJobReady` just calls `ExecutePackedJob` directly, so an entire dependency chain unwinds on
one call stack, in topological order, deterministically. (Measured at ~48 bytes of stack per chain
link at `-O2`; an 8 MiB stack comfortably handles chains into the ~10⁵ range.)

A closed successor list (`JOB_EDGE_LIST_CLOSED`) found at the *start* of `FinishJob` means the job
somehow finished twice — an upstream contract violation (e.g. `AddDependency` called after the
successor was already dispatched) — and is caught by a `VASSERT` rather than silently reading the
sentinel as a pool index.

### Dispatch: where a ready job actually runs

`OnJobReady` is the single decision point for "a job just became ready — what happens to it now?"
It picks exactly one of three destinations, in order:

1. **No workers at all** (`state.Workers.empty()`) → run it inline, immediately, on whichever
   thread made it ready. This is the fully-synchronous mode.
2. **Calling thread owns a queue, and that queue has room** → push it there (`TryPush`), then
   `WakeOne` a sleeping worker. This is the common threaded case — a thread schedules work onto
   *its own* deque.
3. **Otherwise** (a foreign thread, or the owning queue is momentarily full) → run it inline on
   the calling thread. A queue can only be full if every slot in the entire pool is simultaneously
   queued on one deque, which in practice means "logic error upstream", not a real workload — but
   the fallback keeps it *correct* rather than dropped.

Because every queue is sized to hold the entire job pool, `TryPush` failing is a defensive
fallback, not an expected event.

### The Chase-Lev work-stealing deque

[`JobQueue`](../../engine/jobs/job_queue.cppm) is a fixed-capacity ring buffer implementing the
Lê/Pop/Cocchini/Nardelli (PPoPP'13) Chase-Lev deque. One instance per participating thread.

```mermaid
flowchart LR
    subgraph Deque["One JobQueue — fixed-capacity ring buffer, power-of-two size"]
        direction LR
        Top["top<br/>(thieves CAS here)"] --- Mid["… buffer slots …"] --- Bottom["bottom<br/>(owner only)"]
    end
    Owner["Owning thread"] -- "TryPush / TryPop — LIFO" --> Bottom
    Thief["Any other thread"] -- "TrySteal — FIFO" --> Top
```

- **The owner** pushes and pops at the **bottom** — LIFO, cache-hot, and lock-free without any
  CAS in the common case (a single release-store publishes a push; a pop only needs a CAS when
  racing a thief for the very last element).
- **A thief** steals from the **top** — FIFO — via a CAS on `_top`, so any number of thieves can
  race for the oldest element and exactly one wins.

Why LIFO for the owner and FIFO for thieves: a thread that just pushed several dependent chunks
(think `ParallelFor`) tends to want the one it *just* produced — it's cache-hot and often the
continuation of what it was doing. Thieves take from the opposite end precisely so they don't
collide with the owner on the same element, and so they pick up the *oldest*, most "cold" work,
leaving the owner's freshest pushes alone.

Memory ordering follows the paper exactly: buffer slots are relaxed atomics (racy reads by a late
thief are still well-defined, just possibly stale), one `seq_cst` fence in `TryPop` orders the
owner's bottom-decrement against a thief's top-read, and `TrySteal` resolves the "who gets the last
element" race with a `seq_cst` CAS on `_top` — the same CAS `TryPop` falls back to when it detects
it's down to one element.

`AssistOne` is the only thing that ever consumes from a queue: pop from the calling thread's own
queue first; if empty, pick a **random** victim (xorshift32, reseeded per-thread from the thread
id) and scan every other queue starting there, stealing from the first non-empty one found.
Randomizing the start point is what keeps idle workers from all piling onto the same victim.

### The edge pool: a lock-free free list

`JobEdge` nodes are never individually allocated — the whole array is preallocated at `Initialize`
(`JobEdge[MaxEdges]`), and recycled edges are pushed/popped from an **ABA-tagged Treiber stack**
(`EdgeFreeListHead`, an `atomic<u64>` of `{tag:32, index:32}`).

```mermaid
flowchart LR
    Head["EdgeFreeListHead<br/>(tag, index)"] --> E5["Edge #5"] --> E2["Edge #2"] --> E9["Edge #9"] --> Null["INVALID_JOB_EDGE"]
```

Push (`FreeEdge`) and pop (inside `AllocateEdge`) are both simple CAS loops on the head. The `tag`
half exists purely to defeat the classic **ABA problem**: without it, thread T1 could read the
head, get preempted, and by the time it resumes and CASes, the head could have cycled back through
several pops/pushes to the *same index* it started with — the CAS would succeed, but T1's cached
"next" pointer might now be stale garbage. Incrementing the tag on every push guarantees the head
value is never repeated, so a successful CAS really does mean "nothing changed since I read it".

If the free list is empty, `AllocateEdge` bumps a fresh index from `NextEdge` (up to `MaxEdges`);
if that's exhausted too, it enters the [pool-exhaustion recovery path](#pool-exhaustion-and-the-stall-guard).

### Idle workers: spin, yield, sleep

`WorkerMain`'s loop, after a failed `AssistOne`:

```mermaid
flowchart TD
    Start(["loop"]) --> Assist{"AssistOne() succeeds?"}
    Assist -- yes --> Start
    Assist -- no --> Count["failedRounds++"]
    Count --> Spin{"failedRounds &lt; SPIN_ROUNDS_BEFORE_SLEEP (64)?"}
    Spin -- yes --> Yield["std::this_thread::yield()"]
    Yield --> Start
    Spin -- no --> Sleep["IdleWait(): futex-sleep on WorkSignal"]
    Sleep --> Start
```

`WorkSignal` is an **eventcount**: every successful `OnJobReady` push bumps it
(`fetch_add` + `notify_one`) *after* the push is published. `IdleWait` samples the current value,
does one last check for pending work (or a stop request), and only then `wait()`s on the sampled
value — so a push that lands in the gap between the sample and the actual sleep still changes the
value out from under the wait, and the sleep returns immediately instead of missing the wakeup.
This is the standard "check, sample, re-check, wait" eventcount pattern, and it's what makes the
sleep path immune to the lost-wakeup race that a naive condition-variable use is prone to.

### `Wait`: assisting instead of blocking

```cpp
void JobSystem::Wait(JobHandle job) {
    while (!IsComplete(job)) {
        if (!AssistOne(*state)) std::this_thread::yield();
    }
}
```

`Wait` never parks the calling thread on a condition variable or futex tied to the specific job —
it just keeps calling `AssistOne` (running *any* available job, not necessarily the one being
waited on) until the target completes. This is the mechanism that makes "a job creates and waits
on another job" deadlock-free by construction: the waiting thread is always making forward
progress on *something*, so there's no scenario where every thread is blocked and nothing runs.
The cost is that `Wait` is not literally free while blocked — it's busy, doing useful work, which
is the entire point.

### Pool exhaustion and the stall guard

Both `AcquireSlot` (jobs) and `AllocateEdge` (edges) can, in principle, run out of pool space. In
debug builds this is an immediate, loud `VASSERT` — pool sizing is a configuration bug, and it
should be caught in testing. In release builds, the code instead tries to **recover**:

1. Call `AssistOne` — maybe running a job frees up a slot or an edge.
2. If that made no progress, check `AnyJobDispatchedElsewhere`: is there a job running (or queued)
   *anywhere in the system*, outside of this thread's own call stack? If yes, the pool is merely
   busy — patience is warranted, since that job will eventually finish and free something.
3. If truly nothing is dispatched anywhere (every slot is held by a job that was `Create`d but
   never `Schedule`d, or has already deadlocked), the `ExhaustionStallGuard` starts a 5-second
   countdown. If the whole window passes with zero progress, it's not a temporary busy pool — it's
   a **permanent stall**, and the process aborts with a diagnostic (`VFATAL` + `std::abort()`)
   rather than hanging forever.

The `tExecutingDepth` subtlety in `AnyJobDispatchedElsewhere` matters: every job currently
executing on *this thread's own stack* (because it, in turn, is waiting inside `AcquireSlot` after
creating jobs) trivially counts as "dispatched" — but it can never make progress on its own, since
it's the very thing stuck. The guard only counts dispatched work *beyond* that thread's own depth,
so a builder job that exhausts the pool from inside its own body can't vouch for its own liveness
forever.

**Practical implication**: if you build an entire job graph before scheduling any of it, `MaxJobs`
(and `MaxEdges`) must be sized for the *whole graph*, not the steady-state in-flight count — a
created-but-unscheduled job holds its slot indefinitely (nothing can run it, so nothing can free
it), and the recovery path above cannot help.

### Lifecycle: explicit init, lazy bootstrap, foreign threads

- **Explicit**: `Initialize(config)` at startup, `Shutdown()` at teardown. `Shutdown` requests
  every worker to stop, wakes them via the eventcount, joins them, and (debug builds only) asserts
  every slot in the pool is `Finished` — an unfinished slot means something was `Create`d but never
  scheduled or waited on.
- **Lazy bootstrap**: the first call to any entry point before `Initialize` (typically `Create`,
  via `AcquireSlot`) creates a **zero-worker, fully synchronous** instance automatically
  (`EnsureState`). This is what makes it safe for library code to use the job system without
  forcing every executable to remember to call `Initialize` — including test binaries and tools
  that never do. It is marked `Implicit`, and a later explicit `Initialize` call silently tears it
  down and replaces it (rather than returning `JobSystemAlreadyInitialized`).
- **Foreign threads**: any thread that is neither the main thread nor a spawned worker has no
  queue (`tQueueIndex == -1` on it). `OnJobReady` on such a thread always falls through to the
  inline-execution branch — so a dedicated producer thread that schedules work off the main
  thread effectively serializes itself. Submit work from the main thread, or from inside jobs
  (which run on a worker), to actually get parallelism.

### Memory tag propagation

The engine attributes every allocation to a `MemoryTag` (`Physics`, `Rendering`, `Core`, ...) via a
thread-local scope stack (`VE_MEMORY_SCOPE`). Since a job's callable can run on a completely
different thread than the one that created it, `AcquireSlot` captures
`CurrentMemoryTag()` at `Create` time into `Job::Tag`, and `ExecutePackedJob` re-establishes it as
a `MemoryScope` around the callable's invocation:

```cpp
{
    MemoryScope memoryScope(job.Tag); // Re-enters the submitter's tag on whichever thread runs this.
    job.Invoke(job.Payload);
}
```

So a `VE_MEMORY_SCOPE(MemoryTag::Physics)` on the main thread correctly attributes allocations made
inside a job it submits, no matter which worker actually executes it.

## Design invariants worth remembering

- A `JobHandle`'s validity says nothing about staleness — always let the API (`Wait`,
  `IsComplete`, `AddDependency`) do the generation check; never assume a stored handle still
  refers to the job you created.
- `AddDependency(job, dependsOn)` must run after `Create(job)` and before `Schedule(job)` — never
  after. In debug builds this is asserted; in release it's contained (skipped) rather than
  corrupting an unrelated job's state, but the fix is always to reorder the caller's code.
  See the release-only [misuse tests](../../tests/src/jobs/job_misuse_release_tests.cpp)
  for exactly what "contained" means.
- A job's callable must not let an exception escape — on a worker thread that terminates the
  process; on the inline path it unwinds through the scheduler and leaks the slot.
- Size `MaxJobs`/`MaxEdges` for the whole graph if you build it before scheduling any of it, not
  for steady-state concurrency.
- `Wait` is not a passive block — the calling thread does real work while "waiting". Don't be
  surprised to see a thread inside `Wait` executing something unrelated to the job it's waiting on.
- Scheduling order never matters, only edges do. Build graphs in whatever order is convenient.

## See also

- [`job.cppm`](../../engine/jobs/job.cppm), [`job_system.cppm`](../../engine/jobs/job_system.cppm), [`parallel_for.cppm`](../../engine/jobs/parallel_for.cppm) — the
  public modules this document describes.
- [`job_system.cpp`](../../engine/jobs/job_system.cpp),
  [`job_queue.cppm`](../../engine/jobs/job_queue.cppm) — the implementation; heavily commented at
  the point of every non-obvious decision.
- [`tests/src/jobs/`](../../tests/src/jobs/) — correctness tests, including the
  graph-shape tests, the deque's exactly-once stress test, and the release-only misuse/recovery
  tests referenced above.
- [`benchmarks/src/jobs/`](../../benchmarks/src/jobs/) and
  [`benchmarks/README.md`](../../benchmarks/README.md) — throughput and scaling
  measurements for this system.
