# Vulkyrie benchmarks

The benchmarks measure how fast the parts of the engine are. They use [Catch2's support for
benchmarks](https://github.com/catchorg/Catch2/blob/devel/docs/benchmarks.md).

They are a separate program and not part of `tests`, because they only measure times and can't pass or fail. For the
same reason they aren't registered with CTest, so `ctest` never runs them.

## Running the benchmarks

The CMake option `VULKYRIE_BUILD_BENCHMARKS` builds the benchmarks. It is off by default, and the `benchmarks-*` and
`all-*` presets turn it on.

```bash
cmake --preset clang-benchmarks-release
cmake --build --preset clang-benchmarks-release
```

Run all benchmarks, which takes about 70 seconds:

```bash
build/clang-benchmarks-release/benchmarks/benchmarks
```

To run only some of them, pass a tag:

| Argument | What it runs |
|---|---|
| `"[jobs]"` | The benchmarks of one subsystem. Others are `[physics]`, `[framegraph]` and `[vulkan]` |
| `"[scaling]"` | The benchmarks that compare different numbers of worker threads |
| `"[framegraph-large]"` | Frame graphs with 200 to 600 passes. This takes about 14 seconds |
| `--list-tests` | Nothing. It lists all benchmarks with their tags, except the hidden ones |

These options of Catch2 are useful as well:

- `--benchmark-samples N` sets how many samples are taken. The default is 100. Lower it to get results faster while you
  are still changing the code.
- `--benchmark-warmup-time MS` sets how long each benchmark warms up.
- `--reporter xml` writes the results in a format that other programs can read.

The engine's log messages appear between the results. This is intended: a warning can tell you that a benchmark measured
a slow path, for example because a pool was exhausted or because a thread couldn't be pinned to its core. To hide the
harmless messages, add `| grep -v INFO` to the command.

### Measure Release builds

Always measure a Release build. The results of a Debug build describe unoptimized code and say little about the design,
and the benchmarks with the `[scaling]` tag take minutes instead of seconds. The `all-debug` presets only build the
benchmarks so that we notice when they don't compile anymore.

`[vulkan]` and `[profiler]` are the exceptions. The engine has a speed target for Debug builds too, and these benchmarks
show whether a change still meets it.

### Whole frames

The benchmarks with the `[vulkan]` tag draw frames without a window. For the CPU and for the GPU, they print the median
time of a frame, the time that 99 of 100 frames stay below, and the time of the slowest frame. The engine's speed target
is about the slow frames, and an average would hide them. On a machine without a Vulkan driver, these benchmarks are
skipped.

### The cost of the profiler

To measure what the profiler costs, build `clang-benchmarks-release-profiling`, because the other Release presets leave
the profiler out. In this build, `[vulkan]` measures rounds of frames, with the profiler off in one round and on in the
next, and prints the times of both. `[profiler]` measures the functions of the profiler itself.

### Hidden benchmarks

A benchmark with the tag `[.]` is hidden. Catch2 only runs it if you pass its name or one of its other tags, and skips
it if you run all benchmarks. `[framegraph-large]` is hidden: it shows how the time of each stage of
`FrameGraph::Compile` grows with the size of the graph. Run it when you change one of these stages. You don't need it to
find out whether a change made something slower.

Hide a new benchmark in the same way if it is slow and only answers a special question. The time of a run mostly depends
on the number of `BENCHMARK` blocks and not on how fast each of them is, because Catch2 spends a fixed time on the
warm-up and on estimating the clock's resolution for every block. A dozen blocks therefore take seconds, even if each of
them only measures an operation of 20 µs.

## Where the files are

The folders in `benchmarks/src/` have the same structure as the folders of the engine, as in `tests/src/`. The code that
all benchmarks share is in `benchmarks/src/support/`:

- `benchmark_support.cppm` has `BusyWork`, `JobSystemScope`, `ScalingWorkerCounts` and `WorkerLabel`.
- `benchmark_listener.cpp` starts the logger and the job system before the first benchmark, and shuts the job system
  down after the last one.

CMake finds new files by itself, so you don't have to change a `CMakeLists.txt` for them.

## Adding a benchmark

1. Create `benchmarks/src/<module>/<thing>_benchmarks.cpp`, in the same folder as the code has in the engine. An example
   is `benchmarks/src/physics/collision/broadphase/dynamic_aabb_tree_benchmarks.cpp`.
2. Include `<catch2/benchmark/catch_benchmark.hpp>` and `<catch2/catch_test_macros.hpp>`. Then import
   `benchmarks.support.benchmark_support` and the engine modules that the benchmark uses. All includes must come before
   the first `import`.
3. Give the `TEST_CASE` the tag of its subsystem, such as `[physics]`, so that it can be run on its own. Add `[scaling]`
   if it compares different numbers of worker threads.
4. If the benchmark needs another part of the engine to be initialized, do that in `benchmark_listener.cpp` and not in
   the benchmark. All benchmarks should measure the engine in its normal running state.

```cpp
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

import benchmarks.support.benchmark_support;

using namespace Vulkyrie;

TEST_CASE("Broadphase insertion", "[physics]") {
    BENCHMARK("Insert 1000 proxies") {
        // Return a value that depends on the work. Otherwise the compiler may remove all of it, and the benchmark
        // measures nothing.
        return DoTheWork();
    };

    // Everything outside of meter.measure() isn't measured.
    BENCHMARK_ADVANCED("Query a populated tree")(Catch::Benchmark::Chronometer meter) {
        auto tree = BuildTree();
        meter.measure([&tree] { return tree.Query(...); });
    };
}
```

## How to get results that you can trust

**Use the result of the work.** Return it from the benchmark, or the compiler may remove the work. If you only need some
work that takes time, use `Bench::BusyWork`. Each of its rounds needs the result of the previous one, so the compiler
can't vectorize or shorten it.

**Compare with a second benchmark in the same file.** A single number says little, but "687 µs in a serial loop and 63
µs with 15 workers" is a result. The benchmarks with the `[scaling]` tag always include a row called `synchronous`,
which has no worker threads.

**Don't measure the setup.** Use `BENCHMARK_ADVANCED`, and put only the code that you want to measure into
`meter.measure()`.

**Don't repeat an operation that only does its work once.** `FrameGraph::Compile` is an example: it returns immediately
if the graph is already compiled. A cache that is filled on first use is another one. If a benchmark calls such an
operation in a loop, almost all calls do nothing. The result looks normal, but it is much too fast. Prepare a new object
for every run before the measurement starts, and pick it with the index that `meter.measure([&](int run) { ... })`
passes. `DeclaredGraphPool` in `frame_graph_benchmarks.cpp` shows how.

**Align a variable that several threads change:**

```cpp
alignas(Bench::SHARED_ALIGNMENT) std::atomic<u64> sink{ 0 };
```

Without this, the result also depends on what is next to the variable on the stack, and that changes with the length of
the program's path. `Run + Wait, 1024 empty jobs` took between 191 and 259 µs in the same program for this reason. Even
with the alignment, benchmarks that use many threads differ by up to 8%. Before you compare two builds of the program,
put them into folders whose paths have the same length.

**Don't exhaust the pools of the job system.** By default, it has room for 8192 jobs. A benchmark that needs more
measures how the job system handles a full pool, and not the code that you want to measure. If you need larger pools,
pass a `JobSystemConfig` to `Bench::JobSystemScope`.

**Change the job system only through `Bench::JobSystemScope`.** Never call `JobSystem::Shutdown` yourself. The scope
restores the normal configuration at its end, even if the benchmark throws. Otherwise, all later benchmarks would run
with the wrong configuration.
