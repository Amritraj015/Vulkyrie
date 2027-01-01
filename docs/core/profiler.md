# The profiler

The profiler shows how long each part of a frame takes on the CPU and on the GPU. You can use it in every part of the
engine and in every app.

This document shows how to measure your own code, how to look at the times, and what to keep in mind when you read them.
The last part explains how the profiler works inside.

## Contents

- [Measuring your code](#measuring-your-code)
- [Which builds have it](#which-builds-have-it)
- [Looking at the times](#looking-at-the-times)
- [Reading the times correctly](#reading-the-times-correctly)
- [What measuring costs](#what-measuring-costs)
- [How it works inside](#how-it-works-inside)
- [Where to find the code](#where-to-find-the-code)

## Measuring your code

Write `VE_PROFILE_SCOPE` at the place where measuring should start. It measures until the end of the block:

```cpp
#include "vulkyrie_macros.hpp"

import vulkyrie.core.debug.profiler;

void Broadphase::Update() {
    VE_PROFILE_SCOPE("Physics - Broadphase");

    // Everything from here to the end of the function is measured.
}
```

Such a line is called a scope. All scopes with the same name add up to one row in the results.

- **The name must be written directly in the code, as text in quotes.** Start it with the part of the engine that it
  belongs to, as in "Physics - Broadphase".
- **You can measure on every thread.** If several threads run the same scope in one frame, their times are added up.
- **A scope can be inside another one.** The time of the inner scope is then part of both rows.
- **Use `VE_PROFILE_WAIT` for a block that only waits,** such as one that waits for the GPU. The profiler then knows
  that the CPU wasn't working during that time.
- **Measure whole pieces of work, not single operations.** The measuring itself takes about 11 nanoseconds. If the code
  only takes 20 nanoseconds, you mostly see the cost of the profiler.

You don't have to measure the passes of the frame graph yourself. Each pass already has a row with its name.

## Which builds have it

The name of the CMake preset decides whether the profiler is part of the build:

| Preset | What you get |
| --- | --- |
| `clang-all-debug`, and all others that end in `debug` | The profiler is there. It measures nothing until you turn it on. |
| `clang-all-release`, and all others that end in `release` | The build contains no code of the profiler, so nothing can turn it on. |
| `clang-all-release-profiling`, and all others that end in `release-profiling` | This is a Release build with the profiler. It measures nothing until you turn it on. |

The macro `VE_PROFILING` is 1 in a build with the profiler and 0 in a build without it. If you build without a preset,
the profiler is there, unless you give `-DVE_PROFILING=OFF` to CMake.

You can leave `VE_PROFILE_SCOPE` in your code, because it does nothing in a build without the profiler. Code that uses
the class `Profiler` directly needs `#if VE_PROFILING` around it, because the class doesn't exist in such a build.

## Looking at the times

In the sandbox, press F3 to start measuring. Press it again to print a table of all times and to stop. F4 works the same
way, but it records a timeline and saves it as `profile.json` in the folder that you started the program from.

In your own app, turn the profiler on and read its rows later:

```cpp
#if VE_PROFILING
// This forgets all earlier times and starts measuring with the next frame.
Profiler::SetEnabled(true);

// Do this some seconds later, and not in every frame.
for (const ProfileRow &row : Profiler::Rows()) {
    const TimeSummary cpu = row.Cpu.Summarize();
    std::println("{}: {:.3f} ms on average, {:.3f} ms at worst", row.Name.View(), cpu.Average, cpu.Worst);
}
#endif
```

Call these functions on the main thread, for example in a layer. `Profiler::Rows()` returns one row per name, with the
times of the last 1,000 frames. `Profiler::Frame()` returns the same for whole frames:

- `Total` is the time from the end of one frame to the end of the next one.
- `Cpu` is the part of `Total` in which the main thread was working and not waiting.
- `Gpu` is the time that the GPU needed for all passes of the frame.

Don't look at the average alone. If one frame in 150 takes 10 milliseconds, the game visibly stutters, but the average
hardly changes. `Percentile99` is the time that 99 of 100 frames stay below, and `Worst` is the time of the slowest
frame.

A timeline shows which scopes ran at the same time, and on which thread. `Profiler::BeginTrace()` starts one, and
`Profiler::EndTrace(file)` saves it. Open the file at [ui.perfetto.dev](https://ui.perfetto.dev). The timeline only
contains the times of the CPU.

## Reading the times correctly

**A row can take longer than the whole frame.** This happens when the work ran on several threads, because their times
are added up.

**A job can take far too long in one frame, and no time at all in the frames before.** A scope counts for the frame in
which it ends. This job ran for several frames.

**The newest GPU time belongs to an older frame than the newest CPU time.** The GPU finishes a frame later than the CPU,
and the profiler doesn't wait for it. Its times arrive two frames later.

**A pass that draws very little can take long on the GPU.** The time of a pass starts when the pass before it has ended.
If the pass first has to wait for the result of an earlier one, the waiting is part of its time.

**In a Debug build, the renderer takes many times longer than in Release.** The main reason is the validation of Vulkan,
which checks every call. Start the app with `--validation=off` to measure without it.

**There are no GPU times at all.** Some GPUs can't measure their own work. The log then contains a warning.

**Measuring can make the GPU slower if passes are recorded on several threads.** On an RX 6900 XT under Linux, it adds
about 18 microseconds per frame. The
[driver](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.3/src/amd/vulkan/radv_cmd_buffer.c#L8966) lets the
GPU wait at the end of each command list that contains a timestamp.

## What measuring costs

A build without the profiler has no cost. In the other builds, these times were measured on an i9-9900K and an RX 6900
XT:

| What is measured | Release | Debug |
| --- | --- | --- |
| One scope while the profiler is off | 0.2 ns | 6 ns |
| One scope while the profiler is on | 11 ns | 60 ns |
| One scope while a timeline is recorded | 33 ns | 130 ns |
| All passes of a frame with 10 passes, on the CPU | 1.3 µs | 5 µs |
| All passes of a frame with 100 passes, on the CPU | 9 µs | 23 µs |
| All passes of a frame with 100 passes, on the GPU | 4 µs | 6 µs |

Reading the rows is much slower than measuring. For 100 rows, it takes 0.4 milliseconds in Release and 6 milliseconds in
Debug. If you show the times on the screen, update them at most twice per second. Otherwise, the frames that read the
rows become the slow frames that you see in the results.

The profiler can hold 1,022 different names and the times of 256 threads. If you use more names, the additional ones
share a row called "Other names". The log contains a warning when this happens.

Run the benchmarks after you change the profiler. `benchmarks "[profiler]"` measures the profiler itself, and
`benchmarks "[vulkan]"` measures whole frames on the GPU with the profiler off and on. Build them with the presets
`clang-benchmarks-release-profiling` and `clang-benchmarks-debug`.

## How it works inside

**Every thread has a table of its own.** It contains one sum for each name, and a scope adds its time to that sum. So no
thread ever waits for another one while it measures. At the end of a frame, the main thread reads the tables of all
threads that have measured something. It subtracts the sums that it read the last time, and the difference is the time
of this frame. It never sets a sum back to zero, because another thread might be adding to it at the same moment.

**The end of a frame comes from `Engine`.** It calls `VE_PROFILE_END_FRAME()` after each frame, or
`VE_PROFILE_SKIP_FRAME()` if nothing was drawn. A program with a main loop of its own, such as a benchmark, has to do
this itself.

**A name is found by the address of its text.** Comparing two addresses is much faster than comparing two texts. The
profiler only compares the texts when it sees an address for the first time.

**On x86-64, the time comes from the time stamp counter of the CPU.** The `rdtsc` instruction reads it, which is faster
than `std::chrono::steady_clock`. The counter has to run at a constant rate, even when the clock speed of the CPU
changes. This is the case if `/proc/cpuinfo` lists `constant_tsc` and `nonstop_tsc`. Other processors use
`steady_clock`.

**The GPU writes a timestamp at the end of each pass.** The next pass starts at that same moment, so one timestamp per
pass is enough. Only the first pass of each command list needs a second one. The CPU reads the timestamps two frames
later, when the GPU has certainly finished.

## Where to find the code

| File | What is in it |
| --- | --- |
| [`profiler.cppm`](../../engine/core/debug/profiler.cppm) | This file contains `Profiler` and the scopes. |
| [`profile_times.cppm`](../../engine/core/debug/profile_times.cppm) | This file contains the rows and the times of the last 1,000 frames. |
| [`profiler_core.cppm`](../../engine/core/debug/profiler_core.cppm) | This file contains the names, the tables of the threads, and the end of a frame. It is private. |
| [`profile_trace.cppm`](../../engine/core/debug/profile_trace.cppm) | This file contains the timeline. It is private. |
| [`pass_timer.cppm`](../../engine/renderer/common/pass_timer.cppm) | This file measures the passes of the frame graph. |
| [`profiler_benchmarks.cpp`](../../benchmarks/src/core/profiler_benchmarks.cpp) | This file contains the benchmarks of the profiler itself. |
| [`renderer_benchmarks.cpp`](../../benchmarks/src/vulkan/renderer_benchmarks.cpp) | This file contains the benchmarks of whole frames. |
