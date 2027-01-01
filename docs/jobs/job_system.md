# The job system

The job system spreads work over all CPU cores. You split the work into pieces that don't need each other,
and give each piece to the job system as a job. It decides which thread runs which job, and when.

All engine code that runs work on several threads should use the job system instead of creating threads of its own. The
renderer uses it to record a frame and to build pipelines.

This document first shows how to use the job system. The second half explains how it works inside, which you need when
you change it, or when you want to understand why something is slow. The comments in
[`job_system.cppm`](../../engine/jobs/job_system.cppm) and [`parallel_for.cppm`](../../engine/jobs/parallel_for.cppm)
describe every function in detail.

## Contents

- [Running a loop on several threads](#running-a-loop-on-several-threads)
- [Running single jobs](#running-single-jobs)
- [Jobs that depend on other jobs](#jobs-that-depend-on-other-jobs)
- [Starting and stopping the job system](#starting-and-stopping-the-job-system)
- [Rules for your code](#rules-for-your-code)
- [How it works inside](#how-it-works-inside)
  - [The life of a job](#the-life-of-a-job)
  - [An example: four jobs, step by step](#an-example-four-jobs-step-by-step)
  - [How threads find work](#how-threads-find-work)
  - [How threads sleep when there is no work](#how-threads-sleep-when-there-is-no-work)
  - [Why a handle contains a generation](#why-a-handle-contains-a-generation)
  - [How dependencies are stored](#how-dependencies-are-stored)
  - [What happens when the job system is full](#what-happens-when-the-job-system-is-full)
- [Where to find the code](#where-to-find-the-code)

## Running a loop on several threads

Most of the time, you have a loop and want to run it faster. `ParallelFor` runs the body of a loop on all threads, and
it returns when the whole loop is finished:

```cpp
import vulkyrie.jobs;

// This moves 10,000 particles. Each job handles about 256 of them.
ParallelFor(10'000, 256, [&](u32 index) {
    particles[index].Position += particles[index].Velocity * deltaTime;
});
```

The second argument is the grain size. It says how many items one job should handle. Starting a job costs a little time,
so a job should do enough work to be worth it. If each item only takes a few nanoseconds, choose a grain size of some
hundreds or thousands. If each item takes a millisecond, a grain size of 1 is fine.

The items that one job handles are called a chunk. A loop is split into at most 1,024 chunks, so in a very long loop
each job handles more items than the grain size says. The body runs on several threads at the same time, so two chunks
must never write to the same variable.

### Collecting results from a loop

A loop often produces a list, such as all pairs of objects that touch each other. The threads can't all add to one
`std::vector`, because that would corrupt it. `ChunkedOutput` solves this by giving each chunk a list of its own.
`ParallelForRange` is the version of the loop that tells you which chunk you are in:

```cpp
const u32 chunkCount = ChunkCountFor(objectCount, 64);
ChunkedOutput<ObjectPair> found(chunkCount);

ParallelForRange(objectCount, 64, [&](u32 chunk, u32 begin, u32 end) {
    for (u32 index = begin; index < end; ++index) {
        if (TouchesGround(objects[index])) {
            found.Chunk(chunk).push_back(ObjectPair{ ground, index });
        }
    }
});

std::vector<ObjectPair> pairs;
found.MergeInto(pairs);
```

The merged list has the same order on every computer and in every run. The chunks only depend on the number of items and
on the grain size, never on the number of cores, and `MergeInto` always puts them together in the same order.

## Running single jobs

`JobSystem::Run` starts one job and returns at once. `JobSystem::Wait` returns when that job is finished:

```cpp
const JobHandle job = JobSystem::Run([&] { LoadSounds(); });

LoadTextures();

JobSystem::Wait(job);
```

The `JobHandle` is a small value that stands for the job. You can copy it, store it and compare it.

A thread that calls `Wait` doesn't stand still. It runs other jobs until the one it waits for is finished. So a job may
start another job and wait for it, and this never leaves all threads stuck:

```cpp
const JobHandle outer = JobSystem::Run([] {
    const JobHandle inner = JobSystem::Run([] { /* ... */ });
    JobSystem::Wait(inner);
});

JobSystem::Wait(outer);
```

If you look at a thread in the debugger, you may therefore find it inside `Wait`, running a job that has nothing to do
with the one it waits for.

## Jobs that depend on other jobs

Some work has an order. Say that the positions of all objects have to be updated first. After that, the visible objects
and the sounds can be found at the same time. The frame can only be built when both are known:

```mermaid
flowchart LR
    move[Move objects] --> visible[Find visible objects]
    move --> sounds[Find sounds]
    visible --> build[Build frame]
    sounds --> build
```

To describe this, create the jobs without starting them, add the dependencies, and then schedule every job:

```cpp
const JobHandle move = JobSystem::Create([&] { MoveObjects(); });
const JobHandle visible = JobSystem::Create([&] { FindVisibleObjects(); });
const JobHandle sounds = JobSystem::Create([&] { FindSounds(); });
const JobHandle build = JobSystem::Create([&] { BuildFrame(); });

// The first job waits for the second one.
JobSystem::AddDependency(visible, move);
JobSystem::AddDependency(sounds, move);
JobSystem::AddDependency(build, visible);
JobSystem::AddDependency(build, sounds);

JobSystem::Schedule(build);
JobSystem::Schedule(sounds);
JobSystem::Schedule(visible);
JobSystem::Schedule(move);

JobSystem::Wait(build);
```

`Schedule` says that a job may run as soon as everything it depends on has finished. The order in which you schedule the
jobs makes no difference, and the example schedules them backward to show that. Only the dependencies count.

`JobSystem::Run` is the same as `Create` followed by `Schedule`.

## Starting and stopping the job system

A program that links `Vulkyrie::Main` doesn't have to do anything, because `main` starts and stops the job system. Other
programs call `JobSystem::Initialize` once at the start, after `MemorySystem::Initialize`, and `JobSystem::Shutdown`
once at the end.

`Initialize` takes a `JobSystemConfig` with these settings:

| Setting | Default | Meaning |
| --- | --- | --- |
| `WorkerCount` | 0 | This is the number of threads to create. The value 0 creates one less than the processor can run at once, because the main thread runs jobs too. There are never more than 128. |
| `PinToCores` | `true` | Each thread stays on one core, so that it finds its data in the cache of that core. |
| `MaxJobs` | 8192 | This is the number of jobs that can exist at the same time. It is rounded up to a power of two. |
| `MaxEdges` | 8192 | This is the number of dependencies that can exist at the same time. |

The job system also works if nobody has called `Initialize`. It then creates no threads, and every job runs immediately
on the thread that schedules it. Tools and small programs can therefore call engine code that uses jobs without any
preparation. If `Initialize` is called later, it replaces this simple version.

## Rules for your code

- **A job must not let an exception escape.** On a worker thread, that ends the program. On the main thread, the job
  never counts as finished.
- **Call `AddDependency` before you schedule the job that has to wait.** After that, it may already be running. A Debug
  build stops with a message if you get this wrong. A Release build gives no message.
- **Schedule every job that you create.** A job that is never scheduled occupies its place until the program ends. A
  Debug build reports such a job in `Shutdown`.
- **Capture pointers and indices, not large values.** The variables that a lambda captures have to fit into 64 bytes.
  Otherwise, the code doesn't compile. Thanks to this limit, creating a job never allocates memory.
- **Schedule jobs from the main thread or from inside another job.** A thread that you have created yourself can't hand
  work to other threads, so a job that is ready to run is run by that same thread, before `Schedule` returns.
- **Choose `MaxJobs` and `MaxEdges` large enough for a whole graph** if you create all of its jobs before you schedule
  the first one. A job that hasn't been scheduled yet can't run, so its place can't become free either.

Memory that a job allocates is counted for the part of the engine that created the job. If you create a job inside
`VE_MEMORY_SCOPE(MemoryTag::Physics)`, its allocations count as physics, whichever thread runs it.

## How it works inside

The implementation is in [`job_system.cpp`](../../engine/jobs/job_system.cpp). The queues are in
[`job_queue.cppm`](../../engine/jobs/job_queue.cppm), and a single job is in [`job.cppm`](../../engine/jobs/job.cppm).

The job system creates these things once, in `Initialize`, and never allocates memory for jobs afterwards:

- a pool of `MaxJobs` jobs, whose places are used again and again;
- a pool of `MaxEdges` dependencies, which the code calls edges;
- one queue for the main thread, and one for each thread that the job system creates, which is called a worker.

No part of it uses a lock while jobs run. There is a mutex, but only `Initialize`, `Shutdown` and the very first use of
the job system take it. All other parts use atomic variables, mostly with compare and swap. If another thread was
faster, the compare and swap fails, and the thread tries again.

### The life of a job

1. `Create` takes a free place in the pool and stores your function there.
2. `AddDependency` adds 1 to the number of things that the job still waits for.
3. `Schedule` says that the job may run.
4. When the job waits for nothing anymore, it is ready. It goes into the queue of the thread that made it ready.
5. Some thread takes it out of the queue and runs your function.
6. The job is marked as finished, and its place is free for a new job. Every job that waited for it now waits for one
   thing less.

Step 6 can make other jobs ready, which continue with step 4. This is how a whole graph runs. No thread has the task of
planning the work.

### An example: four jobs, step by step

This is what happens to the four jobs of [the example above](#jobs-that-depend-on-other-jobs). Each job has a counter
named `PendingDependencies`. It starts at 1, and only `Schedule` takes that 1 away. So a job can never start before it
has been scheduled, even if it depends on nothing.

| What happens | move | visible | sounds | build |
| --- | --- | --- | --- | --- |
| `Create` was called for every job | 1 | 1 | 1 | 1 |
| All four dependencies were added | 1 | 2 | 2 | 3 |
| `build`, `sounds` and `visible` were scheduled | 1 | 1 | 1 | 2 |
| `move` was scheduled. It has reached 0, so it runs | 0 | 1 | 1 | 2 |
| `move` has finished. `visible` and `sounds` are ready | 0 | 0 | 0 | 2 |
| `visible` has finished | 0 | 0 | 0 | 1 |
| `sounds` has finished. `build` is ready | 0 | 0 | 0 | 0 |

Whoever brings a counter to 0 puts that job into a queue. It doesn't matter whether this is the call of `Schedule` or
the last job that it waited for. That is why you can schedule the jobs in any order.

Without workers, a ready job isn't put into a queue. It runs immediately, and the jobs that it makes ready run inside
the same call. The whole graph then runs on one thread, always in the same order, which is useful in tests. The same
happens if the queue is full.

### How threads find work

Each worker and the main thread have a queue of their own. A thread puts the jobs that it makes ready into its own
queue. When it needs work, it first looks there. If its queue is empty, it looks into the queues of the other threads
and takes a job from one of them, which is called stealing. It starts at a random queue, so that idle threads don't all
try the same one.

```mermaid
flowchart LR
    owner["The thread that owns the queue"] -- "adds and takes the newest job" --> newest
    subgraph queue["One queue"]
        direction LR
        oldest["oldest job"] --- middle["..."] --- newest["newest job"]
    end
    thief["Any other thread"] -- "steals the oldest job" --> oldest
```

The owner takes the newest job, because the data of that job is probably still in the cache. Other threads take the
oldest job from the other end. So the owner and the thieves only get in each other's way when a single job is left. In
that case, both use compare and swap, and exactly one of them gets the job.

This kind of queue is known as a Chase-Lev deque. The code follows the version in the paper ["Correct and Efficient
Work-Stealing for Weak Memory Models"](https://fzn.fr/readings/ppopp13.pdf), including the memory order of every atomic
operation. Compare any change to the queue with the paper.

Each queue has room for all jobs of the pool, so it can only be full if there is a mistake somewhere else.

### How threads sleep when there is no work

A worker that finds no job tries 64 times, and lets other threads run in between. After that it goes to sleep, so that
an idle program doesn't use the processor.

There is a danger here. A worker could find all queues empty, then another thread adds a job and wakes the sleepers, and
only then does the worker fall asleep. It would sleep even though there is work. The counter `WorkSignal` prevents this:

1. Every thread that adds a job to a queue first adds the job, then adds 1 to `WorkSignal`, and then wakes one sleeper.
2. A worker reads `WorkSignal` before it looks at the queues for the last time.
3. It then goes to sleep with `std::atomic::wait`, which returns immediately if `WorkSignal` has changed since step 2.

### Why a handle contains a generation

The place of a finished job is used again right away. You may still hold the handle of the old job at that time. The
place alone doesn't say whether it still holds your job or a new one.

So each place has a counter, its generation, which goes up by 1 with every new job. A handle contains the number of the
place and the generation. If the generation of the place is different from the one in the handle, the old job must have
finished. `Wait` and `IsComplete` then treat it as finished, so you can use an old handle without danger.

`JobHandle::IsValid` only says whether the handle was ever set. It doesn't say whether the job is still there.

### How dependencies are stored

Each job has a list of the jobs that wait for it. The list is made of edges, and an edge contains the handle of one
waiting job and the number of the next edge. When a job finishes, the thread walks through the list, lowers the counter
of each waiting job, and gives the edges back to their pool.

Two details of these lists are easy to break:

- **A finishing job closes its list.** It replaces the start of the list with a special value. If another thread calls
  `AddDependency` at the same moment, it either adds its edge before that, or it sees that the list is closed and knows
  that there is nothing to wait for.
- **The start of a list is stored together with a second number.** In the list of a job, that number is the generation.
  It makes sure that an edge is never added to a new job that has just taken over the same place. In the list of free
  edges, it is a counter that goes up with every change. Without it, a thread could read the start of the list, be
  interrupted while others take and return edges, and then find the same start again. Its compare and swap would
  succeed, although the rest of the list has changed. This is known as the ABA problem.

### What happens when the job system is full

If more jobs or dependencies exist at the same time than there is room for, a Debug build stops with a message that
names the setting to raise. A Release build tries to go on:

1. The thread that needs a place runs other jobs, because each finished job frees a place.
2. If it finds none, it waits as long as any other thread still runs a job or has one in its queue.
3. If nothing is running and nothing is queued for 5 seconds, no place can ever become free. The program then ends with
   a message in the log, because it would otherwise hang forever.

Step 3 doesn't notice every case. If a job waits for something that never happens, it counts as running, and the program
keeps waiting. This is on purpose, because ending a program that still works would be worse.

## Where to find the code

| File | What is in it |
| --- | --- |
| [`job_system.cppm`](../../engine/jobs/job_system.cppm) | This file contains `JobSystem` and its settings. |
| [`parallel_for.cppm`](../../engine/jobs/parallel_for.cppm) | This file contains the parallel loops and `ChunkedOutput`. |
| [`job.cppm`](../../engine/jobs/job.cppm) | This file contains `JobHandle` and the memory layout of a job. |
| [`job_system.cpp`](../../engine/jobs/job_system.cpp) | This file contains the implementation. |
| [`job_queue.cppm`](../../engine/jobs/job_queue.cppm) | This file contains the queue of one thread. It is private to the job system. |
| [`tests/src/jobs/`](../../tests/src/jobs/) | This folder contains the tests. `job_queue_stress_tests.cpp` lets many threads steal from one queue at the same time. |
| [`benchmarks/src/jobs/`](../../benchmarks/src/jobs/) | This folder contains the benchmarks. [`benchmarks/README.md`](../../benchmarks/README.md) explains how to run them. |
