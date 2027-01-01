# The profiler

It shows where the time of a frame goes, on the CPU and on the GPU, in any part of the engine or an app. This document
says how to measure something, how to read the times, what can mislead you, what measuring costs, and how it works
inside.

- [Measure something](#measure-something)
- [Which builds have it](#which-builds-have-it)
- [Look at the times](#look-at-the-times)
- [What can mislead you](#what-can-mislead-you)
- [What it costs](#what-it-costs)
- [How it works](#how-it-works)

## Measure something

Write one line where measuring should start. It ends with the block:

```cpp
void Broadphase::Update() {
    VE_PROFILE_SCOPE("Physics - Broadphase");

    // Everything from here to the end of the function is measured.
}
```

The file needs `#include "vulkyrie_macros.hpp"` and `import vulkyrie.core.debug.profiler;`. Every library links
`Vulkyrie::Core`, so this works in all of them, and in apps.

- **The name must be a string literal.** Scopes whose names have the same text add to the same row. Start the name with
  the part of the engine it belongs to, as in "Physics - Broadphase".
- **Any thread may measure.** What all threads took is added up.
- **Scopes can be inside each other.** The inner one's time is then in both rows.
- **Use `VE_PROFILE_WAIT` for a block that only waits,** such as "Renderer - Wait for the GPU". The frame's CPU time
  leaves out what the main thread waits, so that it says how much the CPU works.
- **Passes of the frame graph need nothing.** Each has a row with its name, for the CPU and for the GPU.
- **Measure work, not single operations.** A scope takes 11 ns itself, and 60 ns in a Debug build, so around something
  that takes 20 ns it would mostly measure itself.

## Which builds have it

The build decides it for all files at once, with `VE_PROFILING`:

| Preset | `VE_PROFILING` | What you get |
|---|---|---|
| `…-debug` | 1 | The profiler, off until you turn it on |
| `…-release` | 0 | None of its code, so nothing can turn it on |
| `…-release-profiling`, such as `clang-all-release-profiling` | 1 | A Release build with the profiler, off until you turn it on |

- **The macros can stay where they are.** They are empty in a build without the profiler.
- **Put `#if VE_PROFILING` around a line that uses `Profiler` itself.** A build without the profiler has no such class, so
  the line wouldn't compile.
- **Without a preset,** the profiler is in the build, unless you pass `-DVE_PROFILING=OFF` to `cmake`.

## Look at the times

**In the sandbox,** press F3 to start, and again to print a table and stop. F4 does the same for a timeline, which it
saves as `profile.json` in the working directory. In a build without the profiler, both keys do nothing.

**In code,** on the thread that runs the main loop, which is the one that runs layers:

```cpp
Profiler::SetEnabled(true);   // forgets all earlier times, and measures from the next frame on

// Later, but not in every frame:
for (const ProfileRow &row : Profiler::Rows()) {
    const TimeSummary cpu = row.Cpu.Summarize();
    std::println("{}: {:.3f} ms, 99% {:.3f}, worst {:.3f}", row.Name.View(), cpu.Average, cpu.Percentile99, cpu.Worst);
}
```

Put `#if VE_PROFILING` around such code, because [some builds have no `Profiler`](#which-builds-have-it).

| Function | What it returns |
|---|---|
| `Profiler::Rows()` | One row per name, in the order they first ran: its CPU and GPU times in the last 1,000 frames, and how often it ran in the last one |
| `Profiler::Frame()` | The same for whole frames. `Total` goes from the end of one frame to the end of the next. `Cpu` is the part of it that the main thread didn't wait. `Gpu` goes from the start of the first pass to the end of the last |

- **Look at the slow frames, not at the average.** At 300 FPS, a frame of 10 ms every half second adds only 0.04 ms to
  the average. `Percentile99` is the time that 99 of 100 frames stay under, and `Worst` is the longest.
- **Use a timeline to see what ran at the same time,** and what a slow frame waited for. Call `Profiler::BeginTrace()`,
  and some frames later `Profiler::EndTrace(file)`. Open the file in [ui.perfetto.dev](https://ui.perfetto.dev) or in
  `chrome://tracing`. It has one line per thread, and only CPU times.
- **Without measuring, nothing is kept.** A slow frame from before `SetEnabled(true)` is lost. After
  `SetEnabled(false)`, the times so far can still be read.

## What can mislead you

| What you see | Why |
|---|---|
| A row takes longer than the frame | It ran on several threads, whose times are added up |
| One frame shows far too much time for a job, and those before it none | A scope counts for the frame that it ends in, and this one ran through several frames |
| The newest GPU time of a pass doesn't fit its newest CPU time | It's from two frames before. The GPU works later than the CPU, and nothing waits for it |
| A pass that draws little takes long on the GPU | A pass's time starts where the last pass ended, so it includes what its barriers wait for |
| The GPU takes about 18 µs longer per frame while measuring, if passes are recorded on several threads | On an RX 6900 XT, [the Linux driver](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.3.3/src/amd/vulkan/radv_cmd_buffer.c#L8966) lets the GPU wait at the end of each command list that holds a timestamp |
| Everything in the renderer takes many times longer | Validation is on, which checks every call to Vulkan. It is by default in a Debug build. Start the app with `--validation=off` |
| No GPU times | The GPU can't measure the work of its graphics queue. The log has a warning about it |
| The compiler doesn't know `Profiler`, or F3 does nothing in the sandbox | It's a `…-release` preset, which [leaves the profiler out](#which-builds-have-it). Use the one named `…-release-profiling` |

## What it costs

Nothing in [a build without it](#which-builds-have-it). In the others, measured on an i9-9900K and an RX 6900 XT with the
benchmarks named below:

| What | Release | Debug |
|---|---|---|
| A scope while the profiler is off | 0.2 ns | 6 ns |
| A scope while it's on | 11 ns | 60 ns |
| The same on 16 threads at once, two per core | 18 ns | 110 ns |
| A scope while a timeline is recorded | 33 ns | 130 ns |
| The same on 16 threads at once, two per core | 52 ns | 240 ns |
| The end of a frame: 100 names, 1 thread | 0.4 µs | 6 µs |
| The end of a frame: 100 names, each on 16 threads | 3 µs | 65 µs |
| A frame of 10 passes, on the CPU | 1.3 µs | 5 µs |
| A frame of 100 passes, on the CPU | 6 µs | 20 µs |
| A frame of 100 passes, on the GPU | 4 µs | 6 µs |
| Looking at 100 rows of 1,000 frames, with `Summarize` | 0.4 ms | 6 ms |
| Saving a timeline, per million scopes | 0.4 s | 5 s |

- **The rows about passes say what measuring adds to the frame,** if one thread records and validation is off. With
  validation on, each pass adds about 3 µs on the CPU, because it checks the call that writes the timestamp.
- **Nothing allocates per frame** once every name has run.
- **Look at the rows at most once in 150 frames.** The frame that looks is longer by the time it takes. If more than one
  frame in 100 looked, `Percentile99` would show the looking.
- There is room for 1,022 names, and for 256 threads at a time. Every further name shares the row "Other names", and
  what further threads do is left out. The log says so if it happens.

`benchmarks "[profiler]"` measures the profiler itself. `benchmarks "[vulkan]"` measures whole frames of the renderer on
a real GPU, each with the profiler off and on. Run both after changing anything described below, from the presets
`clang-benchmarks-release-profiling` and `clang-benchmarks-debug`.

## How it works

- **Each thread adds to a table of its own,** with one sum per name, so measuring never waits for another thread. At the
  end of a frame, the main thread reads every table that changed, and subtracts what it read there last time. Nobody
  sets a sum back to 0, so a thread can go on measuring meanwhile.
- **`Engine` ends each frame** with `VE_PROFILE_END_FRAME()`, or with `VE_PROFILE_SKIP_FRAME()` if it wasn't drawn. A
  program with a main loop of its own, such as a benchmark, has to do that itself.
- **A name is found by the address of its text,** in a hash table that needs no lock. Only a text at a new address is
  compared with the other names.
- **The clock is the CPU's own counter** on x86-64, read with one instruction, and `std::chrono::steady_clock`
  elsewhere. It needs a counter that runs at one speed, whatever the clock of the core does. On Linux, `/proc/cpuinfo`
  then lists `constant_tsc` and `nonstop_tsc`.
- **All times of a frame are stored side by side,** so that the end of a frame writes to one place in memory. `Rows`
  puts them together by name, which is slower, but only runs when somebody looks.
- **The GPU writes one timestamp per pass,** when the pass ends, because that is also when the next one starts. Only the
  first pass of each command list needs a second one. They are read two frames later, when the GPU has finished.

| File | What is in it |
|---|---|
| `engine/core/debug/profiler.cppm` | `Profiler` and the scopes |
| `engine/core/debug/profile_times.cppm` | The rows, the times of the last 1,000 frames, and their summary |
| `engine/core/debug/profiler_core.cppm`, private | The names, each thread's table, and the end of a frame. It never reads the clock, so that tests can choose every time |
| `engine/core/debug/profile_trace.cppm`, private | The timeline |
| `engine/renderer/common/pass_timer.cppm` | The passes of the frame graph |
| `benchmarks/src/core/profiler_benchmarks.cpp`, `benchmarks/src/vulkan/renderer_benchmarks.cpp` | The benchmarks |
